/* Windows shell: Win32 and GDI, aware of per-monitor DPI. */
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN 1
#endif
#ifndef UNICODE
#define UNICODE 1
#endif

#include "shell.h"

#include <windows.h>
#include <windowsx.h>

#include <imm.h>
#include <ole2.h>
#include <shellapi.h>

#include <stdlib.h>
#include <string.h>

#ifndef WM_DPICHANGED
#define WM_DPICHANGED 0x02E0
#endif
#define WAKE_TIMER 1u
#define WM_WAKE WM_APP
#define FRAME_MS 16 /* a shorter wait than this is for the next picture of an animation */

typedef struct win32 {
  IDropTarget target; /* first: the system passes a pointer to it */
  const char *drag_type;
  bool animating;
  HRESULT(WINAPI *wait_for_picture)(void); /* NULL if there is no such thing */
  rwi_shell shell;
  HWND hwnd;
  volatile LONG woken; /* WM_WAKE is on its way */
  bool tracking;       /* WM_MOUSELEAVE requested */
  WCHAR surrogate;
  uint32_t text_session; /* that the input method knows about */
  bool ime_off;          /* there is nothing to compose for */
  rw_rect caret;         /* where the input method shows its candidates */
} win32;

/* ---- UTF-8 <-> UTF-16 ---- */

static WCHAR *to_wide(const char *s, UINT alloc_flags, HGLOBAL *global) {
  int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
  WCHAR *w;
  if (n <= 0)
    return NULL;
  if (global) {
    *global = GlobalAlloc(alloc_flags, (size_t)n * sizeof(WCHAR));
    w = *global ? GlobalLock(*global) : NULL;
  } else {
    w = malloc((size_t)n * sizeof(WCHAR));
  }
  if (w)
    MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n);
  return w;
}

static char *to_utf8(const WCHAR *w) {
  int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
  char *s = n > 0 ? malloc((size_t)n) : NULL;
  if (s)
    WideCharToMultiByte(CP_UTF8, 0, w, -1, s, n, NULL, NULL);
  return s;
}

/* ---- Clipboard ---- */

static bool clipboard_write(void *ctx, const char *text) {
  win32 *w = ctx;
  HGLOBAL memory = NULL;
  bool ok = false;
  if (!OpenClipboard(w->hwnd))
    return false;
  EmptyClipboard();
  if (to_wide(text, GMEM_MOVEABLE, &memory)) {
    GlobalUnlock(memory);
    ok = SetClipboardData(CF_UNICODETEXT, memory) != NULL;
  }
  if (!ok && memory)
    GlobalFree(memory);
  CloseClipboard();
  return ok;
}

static char *clipboard_read(void *ctx) {
  win32 *w = ctx;
  char *text = NULL;
  HANDLE memory;
  if (!OpenClipboard(w->hwnd))
    return NULL;
  memory = GetClipboardData(CF_UNICODETEXT);
  if (memory) {
    const WCHAR *wide = GlobalLock(memory);
    if (wide)
      text = to_utf8(wide);
    GlobalUnlock(memory);
  }
  CloseClipboard();
  return text;
}

/* ---- DPI; these functions do not exist on older systems ---- */

static FARPROC user32(const char *name) {
  return GetProcAddress(GetModuleHandleW(L"user32.dll"), name);
}

static void enable_hidpi(void) {
  BOOL(WINAPI * set_context)(HANDLE);
  BOOL(WINAPI * set_aware)(void);
  FARPROC p = user32("SetProcessDpiAwarenessContext");
  memcpy(&set_context, &p, sizeof(p));
  if (p && set_context((HANDLE)(intptr_t)-4)) /* per monitor, version 2 */
    return;
  p = user32("SetProcessDPIAware");
  memcpy(&set_aware, &p, sizeof(p));
  if (p)
    set_aware();
}

static float window_scale(HWND hwnd) {
  UINT(WINAPI * get_dpi)(HWND);
  FARPROC p = user32("GetDpiForWindow");
  int dpi = 0;
  memcpy(&get_dpi, &p, sizeof(p));
  if (p && hwnd)
    dpi = (int)get_dpi(hwnd);
  if (dpi <= 0) {
    HDC dc = GetDC(hwnd);
    dpi = GetDeviceCaps(dc, LOGPIXELSX);
    ReleaseDC(hwnd, dc);
  }
  return dpi >= 72 ? (float)dpi / 96.0f : 1.0f;
}

static SIZE outer_size(HWND hwnd, int width, int height) {
  float scale = window_scale(hwnd);
  RECT r = {0, 0, (LONG)((float)width * scale), (LONG)((float)height * scale)};
  SIZE size;
  AdjustWindowRectEx(&r, WS_OVERLAPPEDWINDOW, FALSE, 0);
  size.cx = r.right - r.left;
  size.cy = r.bottom - r.top;
  return size;
}

/* ---- Events ---- */

static unsigned current_mods(void) {
  return (GetKeyState(VK_SHIFT) < 0 ? RW_MOD_SHIFT : 0) |
         (GetKeyState(VK_CONTROL) < 0 ? RW_MOD_CTRL : 0) |
         (GetKeyState(VK_MENU) < 0 ? RW_MOD_ALT : 0);
}

/* For rw_wake: runs in any thread. */
static void wake(void *ctx) {
  win32 *w = ctx;
  HWND hwnd = (HWND)InterlockedCompareExchangePointer((PVOID volatile *)&w->hwnd, NULL, NULL);
  /* Without a window, the view has yet to run for the first time. */
  if (hwnd && !InterlockedExchange(&w->woken, 1) && !PostMessageW(hwnd, WM_WAKE, 0u, 0))
    InterlockedExchange(&w->woken, 0);
}

static void mouse_button(win32 *w, rw_mouse_button button, bool down, WPARAM wp, LPARAM lp) {
  if (down)
    SetCapture(w->hwnd);
  (down ? rw_ui_button_down : rw_ui_button_up)(w->shell.ui, button, GET_X_LPARAM(lp),
                                               GET_Y_LPARAM(lp));
  if (!(wp & (MK_LBUTTON | MK_RBUTTON | MK_MBUTTON)))
    ReleaseCapture();
}

static int translate_key(WPARAM vk) {
  UINT ch;
  if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9'))
    return (int)vk;
  if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9)
    return '0' + (int)(vk - VK_NUMPAD0);
  if (vk >= VK_F1 && vk <= VK_F12)
    return RW_KEY_F1 + (int)(vk - VK_F1);
  switch (vk) {
  case VK_UP:
    return RW_KEY_UP;
  case VK_DOWN:
    return RW_KEY_DOWN;
  case VK_LEFT:
    return RW_KEY_LEFT;
  case VK_RIGHT:
    return RW_KEY_RIGHT;
  case VK_PRIOR:
    return RW_KEY_PAGE_UP;
  case VK_NEXT:
    return RW_KEY_PAGE_DOWN;
  case VK_HOME:
    return RW_KEY_HOME;
  case VK_END:
    return RW_KEY_END;
  case VK_RETURN:
    return RW_KEY_ENTER;
  case VK_TAB:
    return RW_KEY_TAB;
  case VK_BACK:
    return RW_KEY_BACKSPACE;
  case VK_DELETE:
    return RW_KEY_DELETE;
  case VK_ESCAPE:
    return RW_KEY_ESCAPE;
  case VK_SPACE:
    return RW_KEY_SPACE;
  case VK_ADD:
    return '+';
  case VK_SUBTRACT:
    return '-';
  default:
    ch = MapVirtualKeyW((UINT)vk, MAPVK_VK_TO_CHAR) & 0xffffu;
    return ch > ' ' && ch < 127u ? (int)ch : RW_KEY_NONE;
  }
}

static void character(win32 *w, WCHAR c) {
  WCHAR wide[3] = {c, 0, 0};
  char *text;
  if (c >= 0xd800 && c <= 0xdbff) {
    w->surrogate = c;
    return;
  }
  if (c >= 0xdc00 && c <= 0xdfff) {
    wide[0] = w->surrogate;
    wide[1] = c;
  }
  text = to_utf8(wide);
  if (text)
    rw_ui_text(w->shell.ui, text);
  free(text);
}

/* ---- Input method ---- */

/* The composition is shown in the text field, and only the candidates in a window of the system. */

static WCHAR *composition_string(HIMC ime, DWORD which) {
  LONG size = ImmGetCompositionStringW(ime, which, NULL, 0u);
  WCHAR *text = size > 0 ? calloc((size_t)size / sizeof(WCHAR) + 1u, sizeof(WCHAR)) : NULL;
  if (text)
    ImmGetCompositionStringW(ime, which, text, (DWORD)size);
  return text;
}

static void composition_changed(win32 *w, LPARAM what) {
  HIMC ime = ImmGetContext(w->hwnd);
  WCHAR *wide;
  char *text;
  if (!ime)
    return;
  if (what & GCS_RESULTSTR) {
    wide = composition_string(ime, GCS_RESULTSTR);
    text = wide ? to_utf8(wide) : NULL;
    if (text)
      rw_ui_text(w->shell.ui, text);
    free(text);
    free(wide);
  }
  if ((what & GCS_COMPSTR) || !(what & GCS_RESULTSTR)) { /* nothing at all: given up */
    int cursor = 0;
    wide = (what & GCS_COMPSTR) ? composition_string(ime, GCS_COMPSTR) : NULL;
    text = wide ? to_utf8(wide) : NULL;
    if (text) {
      int units = (int)(ImmGetCompositionStringW(ime, GCS_CURSORPOS, NULL, 0u) & 0xffff);
      if (units > lstrlenW(wide))
        units = lstrlenW(wide);
      cursor = units > 0 ? WideCharToMultiByte(CP_UTF8, 0, wide, units, NULL, 0, NULL, NULL) : 0;
    }
    rw_ui_compose(w->shell.ui, text ? text : "", cursor);
    free(text);
    free(wide);
  }
  ImmReleaseContext(w->hwnd, ime);
}

static void place_candidates(win32 *w, HIMC ime) {
  rw_rect r = w->caret;
  POINT below = {r.x, r.y + r.h};
  RECT keep_clear = {r.x, r.y, r.x + r.w, r.y + r.h};
  COMPOSITIONFORM composition = {CFS_POINT, {r.x, r.y}, {0, 0, 0, 0}};
  CANDIDATEFORM candidates = {0u, CFS_EXCLUDE, below, keep_clear};
  ImmSetCompositionWindow(ime, &composition); /* some look at this one */
  ImmSetCandidateWindow(ime, &candidates);
}

/* Tells the input method about the focused text field. It is off without one, so that shortcuts
 * work whatever it is set to, and for passwords. */
static void update_input_method(win32 *w) {
  unsigned flags = rw_ui_text_flags(w->shell.ui);
  uint32_t session = rw_ui_text_session(w->shell.ui);
  bool off = !(flags & RW_TEXT_INPUT) || (flags & RW_TEXT_SECRET);
  bool restart = session != w->text_session;
  rw_rect caret = rwi_shell_caret(&w->shell);
  bool moved = memcmp(&caret, &w->caret, sizeof(caret)) != 0;
  HIMC ime;

  w->text_session = session; /* first: the calls below come back with messages */
  w->caret = caret;
  if (restart && !w->ime_off && (ime = ImmGetContext(w->hwnd)) != NULL) {
    ImmNotifyIME(ime, NI_COMPOSITIONSTR, CPS_CANCEL, 0u);
    ImmReleaseContext(w->hwnd, ime);
  }
  if (off != w->ime_off) {
    w->ime_off = off;
    ImmAssociateContextEx(w->hwnd, NULL, off ? 0u : IACE_DEFAULT);
  }
  if (!off && caret.h > 0 && (moved || restart) && (ime = ImmGetContext(w->hwnd)) != NULL) {
    place_candidates(w, ime);
    ImmReleaseContext(w->hwnd, ime);
  }
}

/* ---- Frame ---- */

static void update(win32 *w) {
  RECT rc;
  int delay;
  GetClientRect(w->hwnd, &rc);
  if (rc.right > 0 && rc.bottom > 0)
    rw_ui_set_viewport(w->shell.ui, rc.right, rc.bottom, window_scale(w->hwnd));
  if (rwi_shell_update(&w->shell, GetTickCount64())) {
    const rw_rect *dirty;
    int n = rwi_shell_repaint(&w->shell, rc.right, rc.bottom, RW_PIXEL_BGRX, &dirty);
    for (int i = 0; i < n; ++i) {
      RECT r = {dirty[i].x, dirty[i].y, dirty[i].x + dirty[i].w, dirty[i].y + dirty[i].h};
      InvalidateRect(w->hwnd, &r, FALSE);
    }
  }
  update_input_method(w);
  delay = rwi_shell_delay(&w->shell, GetTickCount64());
  w->animating = delay >= 0 && delay <= FRAME_MS;
  if (delay >= 0)
    SetTimer(w->hwnd, WAKE_TIMER, (UINT)delay, NULL);
  else
    KillTimer(w->hwnd, WAKE_TIMER);
  if (rw_ui_should_quit(w->shell.ui))
    DestroyWindow(w->hwnd);
}

/* Copies the buffer; update() has painted it. */
static void paint(win32 *w) {
  const rwi_shell *s = &w->shell;
  PAINTSTRUCT ps;
  HDC dc = BeginPaint(w->hwnd, &ps);
  rw_rect all = {0, 0, s->width, s->height};
  rw_rect r = {ps.rcPaint.left, ps.rcPaint.top, ps.rcPaint.right - ps.rcPaint.left,
               ps.rcPaint.bottom - ps.rcPaint.top};
  r = rw_intersect(r, all);
  if (s->pixels && r.w > 0 && r.h > 0) {
    BITMAPINFO info;
    ZeroMemory(&info, sizeof(info));
    info.bmiHeader.biSize = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth = s->width;
    info.bmiHeader.biHeight = -r.h; /* top-down, and only the rows needed */
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    StretchDIBits(dc, r.x, r.y, r.w, r.h, r.x, 0, r.w, r.h,
                  s->pixels + (size_t)r.y * (size_t)s->width, &info, DIB_RGB_COLORS, SRCCOPY);
  }
  EndPaint(w->hwnd, &ps);
}

static LPCWSTR cursor_name(rw_cursor shape) {
  switch (shape) {
  case RW_CURSOR_HAND:
    return (LPCWSTR)IDC_HAND;
  case RW_CURSOR_TEXT:
    return (LPCWSTR)IDC_IBEAM;
  case RW_CURSOR_RESIZE_H:
    return (LPCWSTR)IDC_SIZEWE;
  case RW_CURSOR_RESIZE_V:
    return (LPCWSTR)IDC_SIZENS;
  case RW_CURSOR_GRAB:
  case RW_CURSOR_GRABBING:
    return (LPCWSTR)IDC_SIZEALL;
  case RW_CURSOR_FORBIDDEN:
    return (LPCWSTR)IDC_NO;
  default:
    return (LPCWSTR)IDC_ARROW;
  }
}

/* ---- Drag and drop: what other programs drag over the window ---- */

static FORMATETC drag_format(CLIPFORMAT format) {
  FORMATETC f = {format, NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
  return f;
}

static char *dropped_text(HGLOBAL memory, size_t *size) {
  const WCHAR *wide = GlobalLock(memory);
  char *text = wide ? to_utf8(wide) : NULL;
  GlobalUnlock(memory);
  *size = text ? strlen(text) : 0u;
  return text;
}

/* The names one after the other. */
static char *dropped_files(HDROP drop, size_t *size) {
  UINT count = DragQueryFileW(drop, 0xffffffffu, NULL, 0u);
  char *all = NULL;
  *size = 0u;
  for (UINT i = 0u; i < count; ++i) {
    UINT units = DragQueryFileW(drop, i, NULL, 0u);
    WCHAR *wide = calloc((size_t)units + 1u, sizeof(WCHAR));
    char *name = wide && DragQueryFileW(drop, i, wide, units + 1u) ? to_utf8(wide) : NULL;
    size_t len = name ? strlen(name) + 1u : 0u;
    char *more = len ? realloc(all, *size + len) : NULL;
    if (more) {
      memcpy(more + *size, name, len);
      *size += len;
      all = more;
    }
    free(name);
    free(wide);
  }
  return all;
}

static POINT drag_point(const win32 *w, POINTL screen) {
  POINT p = {screen.x, screen.y};
  ScreenToClient(w->hwnd, &p);
  return p;
}

static HRESULT STDMETHODCALLTYPE target_query(IDropTarget *t, REFIID id, void **out) {
  bool known = IsEqualIID(id, &IID_IUnknown) || IsEqualIID(id, &IID_IDropTarget);
  *out = known ? t : NULL;
  return known ? S_OK : E_NOINTERFACE;
}

/* It lives as long as the window. */
static ULONG STDMETHODCALLTYPE target_count(IDropTarget *t) {
  (void)t;
  return 1u;
}

static HRESULT STDMETHODCALLTYPE target_over(IDropTarget *t, DWORD keys, POINTL at, DWORD *effect) {
  win32 *w = (win32 *)(void *)t;
  POINT p = drag_point(w, at);
  (void)keys;
  if (w->drag_type) {
    rw_ui_drag_over(w->shell.ui, w->drag_type, p.x, p.y);
    update(w);
  }
  *effect = w->drag_type && rw_ui_drag_accepted(w->shell.ui) ? *effect & DROPEFFECT_COPY
                                                             : DROPEFFECT_NONE;
  return S_OK;
}

static HRESULT STDMETHODCALLTYPE target_enter(IDropTarget *t, IDataObject *data, DWORD keys,
                                              POINTL at, DWORD *effect) {
  win32 *w = (win32 *)(void *)t;
  FORMATETC files = drag_format(CF_HDROP), text = drag_format(CF_UNICODETEXT);
  w->drag_type = data->lpVtbl->QueryGetData(data, &files) == S_OK  ? RW_DRAG_FILES
                 : data->lpVtbl->QueryGetData(data, &text) == S_OK ? RW_DRAG_TEXT
                                                                   : NULL;
  return target_over(t, keys, at, effect);
}

static HRESULT STDMETHODCALLTYPE target_leave(IDropTarget *t) {
  win32 *w = (win32 *)(void *)t;
  rw_ui_drag_leave(w->shell.ui);
  update(w);
  return S_OK;
}

static HRESULT STDMETHODCALLTYPE target_drop(IDropTarget *t, IDataObject *data, DWORD keys,
                                             POINTL at, DWORD *effect) {
  win32 *w = (win32 *)(void *)t;
  bool files = w->drag_type && strcmp(w->drag_type, RW_DRAG_FILES) == 0;
  FORMATETC format = drag_format(files ? CF_HDROP : CF_UNICODETEXT);
  POINT p = drag_point(w, at);
  STGMEDIUM medium;
  char *bytes = NULL;
  size_t size = 0u;

  target_over(t, keys, at, effect);
  if (*effect == DROPEFFECT_NONE || data->lpVtbl->GetData(data, &format, &medium) != S_OK)
    return target_leave(t);
  bytes = files ? dropped_files((HDROP)medium.hGlobal, &size) : dropped_text(medium.hGlobal, &size);
  ReleaseStgMedium(&medium);
  if (bytes)
    rw_ui_drag_drop(w->shell.ui, w->drag_type, p.x, p.y, bytes, size);
  free(bytes);
  return target_leave(t); /* means nothing after a drop */
}

static uint32_t scan_code(LPARAM lp) { return (uint32_t)(lp >> 16) & 0x1ffu; }

static LRESULT CALLBACK window_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  win32 *w = (win32 *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
  rw_ui *ui;

  if (msg == WM_NCCREATE) {
    w = ((CREATESTRUCTW *)lp)->lpCreateParams;
    InterlockedExchangePointer((PVOID volatile *)&w->hwnd, hwnd);
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)w);
  }
  if (!w)
    return DefWindowProcW(hwnd, msg, wp, lp);
  ui = w->shell.ui;
  if ((msg >= WM_MOUSEFIRST && msg <= WM_MOUSELAST) || (msg >= WM_KEYFIRST && msg <= WM_KEYLAST))
    rw_ui_mods(ui, current_mods());

  switch (msg) {
  case WM_ERASEBKGND:
    return 1;
  case WM_PAINT:
    paint(w);
    return 0;
  case WM_SIZE:
  case WM_TIMER:
    update(w);
    return 0;
  case WM_GETMINMAXINFO: {
    SIZE min = outer_size(hwnd, w->shell.app.min_width, w->shell.app.min_height);
    ((MINMAXINFO *)lp)->ptMinTrackSize.x = min.cx;
    ((MINMAXINFO *)lp)->ptMinTrackSize.y = min.cy;
    return 0;
  }
  case WM_DPICHANGED: {
    const RECT *r = (const RECT *)lp;
    SetWindowPos(hwnd, NULL, r->left, r->top, r->right - r->left, r->bottom - r->top,
                 SWP_NOZORDER | SWP_NOACTIVATE);
    update(w);
    return 0;
  }
  case WM_SETCURSOR:
    if (LOWORD(lp) != HTCLIENT)
      break;
    SetCursor(LoadCursorW(NULL, cursor_name(rw_ui_get_cursor(ui))));
    return TRUE;
  case WM_MOUSEMOVE:
    if (!w->tracking) {
      TRACKMOUSEEVENT track = {sizeof(track), TME_LEAVE, hwnd, 0};
      w->tracking = TrackMouseEvent(&track) != 0;
    }
    rw_ui_pointer_move(ui, GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
    break;
  case WM_MOUSELEAVE:
    w->tracking = false;
    rw_ui_pointer_leave(ui);
    break;
  case WM_LBUTTONDOWN:
  case WM_LBUTTONUP:
    mouse_button(w, RW_BUTTON_LEFT, msg == WM_LBUTTONDOWN, wp, lp);
    break;
  case WM_RBUTTONDOWN:
  case WM_RBUTTONUP:
    mouse_button(w, RW_BUTTON_RIGHT, msg == WM_RBUTTONDOWN, wp, lp);
    break;
  case WM_MBUTTONDOWN:
  case WM_MBUTTONUP:
    mouse_button(w, RW_BUTTON_MIDDLE, msg == WM_MBUTTONDOWN, wp, lp);
    break;
  case WM_CAPTURECHANGED: /* harmless after a regular release */
    rw_ui_pointer_cancel(ui);
    break;
  case WM_MOUSEWHEEL:
    ((GET_KEYSTATE_WPARAM(wp) & MK_SHIFT) ? rw_ui_wheel_x : rw_ui_wheel)(
        ui, (float)GET_WHEEL_DELTA_WPARAM(wp) / (float)WHEEL_DELTA);
    break;
  case WM_MOUSEHWHEEL: /* positive is to the right */
    rw_ui_wheel_x(ui, -(float)GET_WHEEL_DELTA_WPARAM(wp) / (float)WHEEL_DELTA);
    break;
  case WM_KEYDOWN: {
    int key = translate_key(wp);
    rwi_shell_key_down(&w->shell, scan_code(lp), key);
    if (key != RW_KEY_NONE)
      rw_ui_key(ui, key, current_mods());
    break;
  }
  case WM_KEYUP:
    rwi_shell_key_up(&w->shell, scan_code(lp));
    break;
  case WM_SYSKEYDOWN: /* with Alt; the system has a use for them */
  case WM_SYSKEYUP:
    if (msg == WM_SYSKEYUP)
      rwi_shell_key_up(&w->shell, scan_code(lp));
    update(w);
    return DefWindowProcW(hwnd, msg, wp, lp);
  case WM_KILLFOCUS:
    rwi_shell_keys_up(&w->shell);
    break;
  case WM_WAKE:
    InterlockedExchange(&w->woken, 0);
    rw_ui_invalidate(ui);
    break;
  case WM_IME_SETCONTEXT: /* no window for the composition */
    return DefWindowProcW(hwnd, msg, wp, lp & ~(LPARAM)ISC_SHOWUICOMPOSITIONWINDOW);
  case WM_IME_STARTCOMPOSITION: {
    HIMC ime = ImmGetContext(hwnd);
    if (ime) {
      place_candidates(w, ime);
      ImmReleaseContext(hwnd, ime);
    }
    return 0;
  }
  case WM_IME_COMPOSITION:
    composition_changed(w, lp);
    break;
  case WM_IME_ENDCOMPOSITION:
    rw_ui_compose(ui, "", 0);
    break;
  case WM_CHAR:
    if (wp >= 32u && !((current_mods() & RW_MOD_CTRL) && !(current_mods() & RW_MOD_ALT)))
      character(w, (WCHAR)wp);
    break;
  case WM_DESTROY:
    RevokeDragDrop(hwnd);
    PostQuitMessage(0);
    return 0;
  default:
    return DefWindowProcW(hwnd, msg, wp, lp);
  }
  update(w);
  return 0;
}

/* The timer of the system is too coarse for smooth motion. Returns false if there is nothing to
 * wait for, as without a desktop compositor. */
static bool wait_for_picture(win32 *w) {
  LARGE_INTEGER before, after, per_second;
  if (!w->animating || !w->wait_for_picture)
    return false;
  UpdateWindow(w->hwnd);
  QueryPerformanceFrequency(&per_second);
  for (int i = 0; i < 2; ++i) { /* the first time it may be about to happen anyway */
    QueryPerformanceCounter(&before);
    if (w->wait_for_picture() != S_OK)
      return false;
    QueryPerformanceCounter(&after);
    if (after.QuadPart - before.QuadPart > per_second.QuadPart / 2000)
      return true;
  }
  return false;
}

static void loop(win32 *w) {
  MSG msg;
  for (;;) {
    while (PeekMessageW(&msg, NULL, 0u, 0u, PM_REMOVE)) {
      if (msg.message == WM_QUIT)
        return;
      TranslateMessage(&msg);
      DispatchMessageW(&msg);
    }
    if (wait_for_picture(w))
      update(w);
    else
      WaitMessage();
  }
}

int rw_app_run(const rw_app *app) {
  static IDropTargetVtbl target = {target_query, target_count, target_count, target_enter,
                                   target_over,  target_leave, target_drop};
  static const WCHAR class_name[] = L"RazorWingsWindow";
  win32 *w = calloc(1u, sizeof(*w));
  rw_clipboard clipboard = {w, clipboard_write, clipboard_read};
  WNDCLASSEXW wc;
  WCHAR *title;
  DWORD processes[2];
  SIZE size;
  HWND hwnd;
  BOOL animations = TRUE;
  FARPROC flush;

  if (!w)
    return 1;
  /* A console opened only for us (double click in Explorer) is of no use. */
  if (GetConsoleProcessList(processes, 2u) == 1u)
    FreeConsole();
  enable_hidpi();
  rwi_shell_start(&w->shell, app, wake, w);
  rw_ui_set_clipboard(w->shell.ui, clipboard);
  if (SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0u, &animations, 0u) && !animations)
    rw_set_motion(w->shell.ui, false);
  flush = GetProcAddress(LoadLibraryW(L"dwmapi.dll"), "DwmFlush");
  memcpy(&w->wait_for_picture, &flush, sizeof(flush));

  ZeroMemory(&wc, sizeof(wc));
  wc.cbSize = sizeof(wc);
  wc.style = CS_HREDRAW | CS_VREDRAW;
  wc.lpfnWndProc = window_proc;
  wc.hInstance = GetModuleHandleW(NULL);
  wc.hIcon = LoadIconW(NULL, (LPCWSTR)IDI_APPLICATION);
  wc.lpszClassName = class_name;
  RegisterClassExW(&wc);

  title = to_wide(w->shell.app.title, 0u, NULL);
  size = outer_size(NULL, w->shell.app.width, w->shell.app.height);
  hwnd = CreateWindowExW(0, class_name, title ? title : L"", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT,
                         CW_USEDEFAULT, size.cx, size.cy, NULL, NULL, wc.hInstance, w);
  free(title);
  if (hwnd) {
    bool ole = SUCCEEDED(OleInitialize(NULL));
    w->target.lpVtbl = &target;
    if (ole)
      RegisterDragDrop(hwnd, &w->target);
    ShowWindow(hwnd, SW_SHOWDEFAULT);
    loop(w);
    if (ole)
      OleUninitialize();
  }
  rwi_shell_stop(&w->shell);
  free(w);
  return hwnd ? 0 : 1;
}
