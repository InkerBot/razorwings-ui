/* Windows shell: Win32 and GDI, aware of per-monitor DPI. */
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN 1
#endif
#ifndef UNICODE
#define UNICODE 1
#endif

#include "../gpu/display.h"
#include "shell.h"

#include <windows.h>
#include <windowsx.h>

#include <imm.h>
#include <ole2.h>
#include <shellapi.h>
#include <shobjidl.h>

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef WM_DPICHANGED
#define WM_DPICHANGED 0x02E0
#endif
#define WAKE_TIMER 1u
#define WM_WAKE WM_APP
#define WM_REFRESH (WM_APP + 1) /* the view has to run */
#define FRAME_MS 16 /* a shorter wait than this is for the next picture of an animation */

typedef struct process {
  HINSTANCE instance;
  HRESULT(WINAPI *wait_for_picture)(void); /* NULL if there is no such thing */
  bool ole, still;                         /* still: the user wants no animations */
  struct win32 *main;
} process;

typedef struct win32 {
  rwi_shell shell; /* first: see rwi_platform */
  IDropTarget target;
  process *p;
  const char *drag_type;
  bool animating;
  HWND hwnd;
  HWND picture; /* what the GPU shows is in a window of its own, which covers the content */
  bool exposed; /* and has to be shown again */
  HICON icons[2];
  LONG framed; /* the style, and the place, before the window filled the screen */
  WINDOWPLACEMENT place;
  volatile LONG woken; /* WM_WAKE is on its way */
  bool tracking;       /* WM_MOUSELEAVE requested */
  WCHAR surrogate;
  uint32_t text_session; /* that the input method knows about */
  bool ime_off;          /* there is nothing to compose for */
  rw_rect caret;         /* where the input method shows its candidates */
} win32;

static win32 *of_shell(rwi_shell *s) { return (win32 *)(void *)s; }

/* The window whose drop target this is. */
static win32 *of_target(IDropTarget *t) {
  return (win32 *)(void *)((char *)t - offsetof(win32, target));
}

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

static const WCHAR picture_class[] = L"RazorWingsPicture";

/* Invisible for the mouse. */
static LRESULT CALLBACK picture_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  win32 *w;
  switch (msg) {
  case WM_NCHITTEST:
    return HTTRANSPARENT;
  case WM_ERASEBKGND:
    return 1;
  case WM_PAINT: /* what was in it is lost */
    ValidateRect(hwnd, NULL);
    w = (win32 *)GetWindowLongPtrW(GetParent(hwnd), GWLP_USERDATA);
    if (w) {
      w->exposed = true;
      PostMessageW(w->hwnd, WM_REFRESH, 0u, 0);
    }
    return 0;
  default:
    return DefWindowProcW(hwnd, msg, wp, lp);
  }
}

/* A window in which OpenGL has drawn cannot be painted in the usual way any more. So it gets one
 * that can be thrown away if the GPU fails. */
static bool show_by_gpu(win32 *w, int width, int height) {
  const UINT flags = SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOCOPYBITS | SWP_SHOWWINDOW;
  const rw_rect *dirty;
  int count;
  rwi_native native = {0};
  if (!w->shell.no_gpu && rwi_display_wanted(w->shell.ui)) {
    if (!w->picture)
      w->picture = CreateWindowExW(WS_EX_NOPARENTNOTIFY, picture_class, L"", WS_CHILD, 0, 0, width,
                                   height, w->hwnd, NULL, w->p->instance, NULL);
    native.window = (uintptr_t)w->picture;
    if (w->picture && rwi_shell_use_gpu(&w->shell, &native)) {
      SetWindowPos(w->picture, NULL, 0, 0, width, height, flags);
      if (w->exposed)
        rwi_display_expose(w->shell.display);
      w->exposed = false;
      if (rwi_shell_show(&w->shell, 0, &dirty, &count))
        return true;
    }
  }
  if (w->picture) {
    rwi_shell_lose_gpu(&w->shell);
    DestroyWindow(w->picture);
    w->picture = NULL;
    w->exposed = false;
  }
  return false;
}

static void update(win32 *w) {
  RECT rc;
  bool changed;
  int delay;
  if (rwi_shell_is_over(&w->shell))
    return;
  GetClientRect(w->hwnd, &rc);
  if (rc.right > 0 && rc.bottom > 0)
    rw_ui_set_viewport(w->shell.ui, rc.right, rc.bottom, window_scale(w->hwnd));
  changed = rwi_shell_update(&w->shell, GetTickCount64()) || w->exposed;
  if (changed && rc.right > 0 && rc.bottom > 0 && !show_by_gpu(w, rc.right, rc.bottom)) {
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
  win32 *w = of_target(t);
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
  win32 *w = of_target(t);
  FORMATETC files = drag_format(CF_HDROP), text = drag_format(CF_UNICODETEXT);
  w->drag_type = data->lpVtbl->QueryGetData(data, &files) == S_OK  ? RW_DRAG_FILES
                 : data->lpVtbl->QueryGetData(data, &text) == S_OK ? RW_DRAG_TEXT
                                                                   : NULL;
  return target_over(t, keys, at, effect);
}

static HRESULT STDMETHODCALLTYPE target_leave(IDropTarget *t) {
  win32 *w = of_target(t);
  rw_ui_drag_leave(w->shell.ui);
  update(w);
  return S_OK;
}

static HRESULT STDMETHODCALLTYPE target_drop(IDropTarget *t, IDataObject *data, DWORD keys,
                                             POINTL at, DWORD *effect) {
  win32 *w = of_target(t);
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
    rwi_shell_wake(&w->shell);
    break;
  case WM_REFRESH:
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
  case WM_CLOSE:
    rw_ui_request_close(ui);
    break;
  default:
    return DefWindowProcW(hwnd, msg, wp, lp);
  }
  update(w);
  return 0;
}

/* ---- What views want from their windows ---- */

static void set_title(void *ctx, rwi_shell *s, const char *title) {
  WCHAR *wide = to_wide(title, 0u, NULL);
  (void)ctx;
  if (wide)
    SetWindowTextW(of_shell(s)->hwnd, wide);
  free(wide);
}

static HICON make_icon(const rw_image *icon, int size) {
  BITMAPV5HEADER header;
  ICONINFO info;
  void *pixels = NULL;
  HICON made = NULL;
  ZeroMemory(&header, sizeof(header));
  header.bV5Size = sizeof(header);
  header.bV5Width = size;
  header.bV5Height = -size; /* top-down */
  header.bV5Planes = 1;
  header.bV5BitCount = 32;
  header.bV5Compression = BI_BITFIELDS;
  header.bV5RedMask = 0x00ff0000u;
  header.bV5GreenMask = 0x0000ff00u;
  header.bV5BlueMask = 0x000000ffu;
  header.bV5AlphaMask = 0xff000000u;
  ZeroMemory(&info, sizeof(info));
  info.fIcon = TRUE;
  info.hbmColor =
      CreateDIBSection(NULL, (const BITMAPINFO *)&header, DIB_RGB_COLORS, &pixels, NULL, 0u);
  info.hbmMask = CreateBitmap(size, size, 1u, 1u, NULL);
  if (info.hbmColor && info.hbmMask && pixels) {
    rwi_shell_scale_icon(icon, pixels, size);
    made = CreateIconIndirect(&info);
  }
  if (info.hbmColor)
    DeleteObject(info.hbmColor);
  if (info.hbmMask)
    DeleteObject(info.hbmMask);
  return made;
}

static void set_icon(void *ctx, rwi_shell *s, const rw_image *icon) {
  win32 *w = of_shell(s);
  (void)ctx;
  for (int i = 0; i < 2; ++i) { /* ICON_SMALL, ICON_BIG */
    HICON old = w->icons[i];
    int size = GetSystemMetrics(i == ICON_BIG ? SM_CXICON : SM_CXSMICON);
    w->icons[i] = icon ? make_icon(icon, size) : NULL;
    SendMessageW(w->hwnd, WM_SETICON, (WPARAM)i, (LPARAM)w->icons[i]);
    if (old)
      DestroyIcon(old);
  }
}

static void set_fullscreen(void *ctx, rwi_shell *s, bool on) {
  win32 *w = of_shell(s);
  MONITORINFO screen;
  (void)ctx;
  ZeroMemory(&screen, sizeof(screen));
  screen.cbSize = sizeof(screen);
  if (on && !w->framed &&
      GetMonitorInfoW(MonitorFromWindow(w->hwnd, MONITOR_DEFAULTTONEAREST), &screen)) {
    const RECT r = screen.rcMonitor;
    w->place.length = sizeof(w->place);
    GetWindowPlacement(w->hwnd, &w->place);
    w->framed = GetWindowLongW(w->hwnd, GWL_STYLE);
    SetWindowLongW(w->hwnd, GWL_STYLE, w->framed & ~(LONG)WS_OVERLAPPEDWINDOW);
    SetWindowPos(w->hwnd, HWND_TOP, r.left, r.top, r.right - r.left, r.bottom - r.top,
                 SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
  } else if (!on && w->framed) {
    /* It may have been shown since. */
    SetWindowLongW(w->hwnd, GWL_STYLE,
                   w->framed | (GetWindowLongW(w->hwnd, GWL_STYLE) & (LONG)WS_VISIBLE));
    w->framed = 0;
    SetWindowPlacement(w->hwnd, &w->place);
    SetWindowPos(w->hwnd, NULL, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
  }
  rwi_shell_fullscreen(s, w->framed != 0);
}

static void set_enabled(void *ctx, rwi_shell *s, bool on) {
  (void)ctx;
  EnableWindow(of_shell(s)->hwnd, on);
}

static void refresh(void *ctx, rwi_shell *s) {
  (void)ctx;
  PostMessageW(of_shell(s)->hwnd, WM_REFRESH, 0u, 0);
}

/* ---- File dialogs ---- */

#define TYPES 16

/* "png jpg" to "*.png;*.jpg" */
static WCHAR *patterns_of(const char *extensions) {
  char patterns[1024];
  size_t n = 0u;
  for (const char *e = extensions + strspn(extensions, " "); *e && n + 260u < sizeof(patterns);) {
    size_t len = strcspn(e, " ");
    n +=
        (size_t)snprintf(patterns + n, sizeof(patterns) - n, "%s*.%.*s", n ? ";" : "", (int)len, e);
    e += len + strspn(e + len, " ");
  }
  patterns[n] = '\0';
  return to_wide(n ? patterns : "*.*", 0u, NULL);
}

static void set_types(IFileDialog *d, const char *types) {
  COMDLG_FILTERSPEC specs[TYPES];
  WCHAR *names[TYPES], *patterns[TYPES];
  UINT count = 0u;
  while (types && count < TYPES) {
    char name[128], extensions[256];
    types = rwi_shell_next_type(types, name, extensions);
    names[count] = to_wide(name, 0u, NULL);
    patterns[count] = patterns_of(extensions);
    if (count == 0u && extensions[0] && extensions[0] != '*') { /* added to a name without one */
      WCHAR *first;
      extensions[strcspn(extensions, " ")] = '\0';
      first = to_wide(extensions, 0u, NULL);
      if (first)
        d->lpVtbl->SetDefaultExtension(d, first);
      free(first);
    }
    specs[count].pszName = names[count] ? names[count] : L"";
    specs[count].pszSpec = patterns[count] ? patterns[count] : L"*.*";
    ++count;
  }
  if (count > 0u)
    d->lpVtbl->SetFileTypes(d, count, specs);
  while (count > 0u) {
    --count;
    free(names[count]);
    free(patterns[count]);
  }
}

static void set_folder(IFileDialog *d, const char *folder) {
  WCHAR *wide = to_wide(folder, 0u, NULL);
  IShellItem *item = NULL;
  for (WCHAR *c = wide; c && *c; ++c)
    *c = *c == L'/' ? L'\\' : *c;
  if (wide && SUCCEEDED(SHCreateItemFromParsingName(wide, NULL, &IID_IShellItem, (void **)&item))) {
    d->lpVtbl->SetFolder(d, item);
    item->lpVtbl->Release(item);
  }
  free(wide);
}

/* Appends the path of a file, with its end. Releases the file. */
static void add_file(IShellItem *item, char **all, size_t *size) {
  WCHAR *wide = NULL;
  char *path = NULL, *more;
  if (SUCCEEDED(item->lpVtbl->GetDisplayName(item, SIGDN_FILESYSPATH, &wide)))
    path = to_utf8(wide);
  if (path && (more = realloc(*all, *size + strlen(path) + 1u)) != NULL) {
    memcpy(more + *size, path, strlen(path) + 1u);
    *size += strlen(path) + 1u;
    *all = more;
  }
  free(path);
  CoTaskMemFree(wide);
  item->lpVtbl->Release(item);
}

static void take_files(IFileDialog *d, bool several, char **all, size_t *size) {
  IFileOpenDialog *open = NULL;
  IShellItemArray *items = NULL;
  IShellItem *item = NULL;
  DWORD count = 0u;
  if (!several) {
    if (SUCCEEDED(d->lpVtbl->GetResult(d, &item)))
      add_file(item, all, size);
    return;
  }
  if (FAILED(d->lpVtbl->QueryInterface(d, &IID_IFileOpenDialog, (void **)&open)))
    return;
  if (SUCCEEDED(open->lpVtbl->GetResults(open, &items))) {
    items->lpVtbl->GetCount(items, &count);
    for (DWORD i = 0u; i < count; ++i) {
      if (SUCCEEDED(items->lpVtbl->GetItemAt(items, i, &item)))
        add_file(item, all, size);
    }
    items->lpVtbl->Release(items);
  }
  open->lpVtbl->Release(open);
}

/* Returns when the dialog is over. Until then it handles the messages of all windows, and this one
 * is disabled. */
static void ask_files(void *ctx, rwi_shell *s, const rw_file_opts *o) {
  const bool save = o->mode == RW_FILE_SAVE, several = o->mode == RW_FILE_OPEN_SEVERAL;
  WCHAR *title = o->title ? to_wide(o->title, 0u, NULL) : NULL;
  WCHAR *name = o->name ? to_wide(o->name, 0u, NULL) : NULL;
  IFileDialog *d = NULL;
  DWORD options = 0u;
  char *all = NULL;
  size_t size = 0u;
  (void)ctx;
  if (SUCCEEDED(CoCreateInstance(save ? &CLSID_FileSaveDialog : &CLSID_FileOpenDialog, NULL,
                                 CLSCTX_INPROC_SERVER, &IID_IFileDialog, (void **)&d))) {
    d->lpVtbl->GetOptions(d, &options);
    options |= FOS_FORCEFILESYSTEM | FOS_NOCHANGEDIR | (several ? FOS_ALLOWMULTISELECT : 0u) |
               (o->mode == RW_FILE_FOLDER ? FOS_PICKFOLDERS : 0u);
    d->lpVtbl->SetOptions(d, options);
    if (title)
      d->lpVtbl->SetTitle(d, title);
    if (name && save)
      d->lpVtbl->SetFileName(d, name);
    if (o->folder)
      set_folder(d, o->folder);
    if (o->mode != RW_FILE_FOLDER)
      set_types(d, o->types);
    if (d->lpVtbl->Show(d, of_shell(s)->hwnd) == S_OK)
      take_files(d, several, &all, &size);
    d->lpVtbl->Release(d);
  }
  free(title);
  free(name);
  rw_ui_files_chosen(s->ui, all, size);
  free(all);
}

/* ---- Windows ---- */

static const WCHAR class_name[] = L"RazorWingsWindow";

static rwi_shell *open_window(void *ctx, const rw_app *app, rwi_shell *owner, bool modal);

/* The structure lives longer than the window: no more messages are for it. */
static void close_window(void *ctx, rwi_shell *s) {
  win32 *w = of_shell(s);
  (void)ctx;
  RevokeDragDrop(w->hwnd);
  SetWindowLongPtrW(w->hwnd, GWLP_USERDATA, 0);
  rwi_shell_lose_gpu(s); /* it uses a part of the window */
  DestroyWindow(w->hwnd);
  rwi_shell_stop(s);
  for (int i = 0; i < 2; ++i) {
    if (w->icons[i])
      DestroyIcon(w->icons[i]);
  }
  free(w);
}

static const rwi_platform platform = {.open = open_window,
                                      .close = close_window,
                                      .set_title = set_title,
                                      .set_icon = set_icon,
                                      .set_fullscreen = set_fullscreen,
                                      .set_enabled = set_enabled,
                                      .refresh = refresh,
                                      .ask_files = ask_files};

static rwi_shell *open_window(void *ctx, const rw_app *app, rwi_shell *owner, bool modal) {
  static IDropTargetVtbl target = {target_query, target_count, target_count, target_enter,
                                   target_over,  target_leave, target_drop};
  process *p = ctx;
  win32 *w = calloc(1u, sizeof(*w));
  const rw_clipboard clipboard = {w, clipboard_write, clipboard_read};
  WCHAR *title;
  SIZE size;
  if (!w)
    return NULL;
  w->p = p;
  rwi_shell_start(&w->shell, app, owner, &platform, p, wake, w);
  rw_ui_set_clipboard(w->shell.ui, clipboard);
  if (p->still)
    rw_set_motion(w->shell.ui, false);
  title = to_wide(w->shell.title, 0u, NULL);
  size = outer_size(owner ? of_shell(owner)->hwnd : NULL, w->shell.app.width, w->shell.app.height);
  CreateWindowExW(0, class_name, title ? title : L"", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT,
                  CW_USEDEFAULT, size.cx, size.cy, modal ? of_shell(owner)->hwnd : NULL, NULL,
                  p->instance, w); /* sets w->hwnd */
  free(title);
  if (!w->hwnd) {
    /* Not in the list of windows any more, if it was one of several. */
    for (rwi_shell *s = &p->main->shell; owner && s; s = s->next) {
      if (s->next == &w->shell)
        s->next = NULL;
    }
    rwi_shell_stop(&w->shell);
    free(w);
    return NULL;
  }
  w->target.lpVtbl = &target;
  if (p->ole)
    RegisterDragDrop(w->hwnd, &w->target);
  ShowWindow(w->hwnd, owner ? SW_SHOW : SW_SHOWDEFAULT);
  return &w->shell;
}

/* The timer of the system is too coarse for smooth motion. Returns false if there is nothing to
 * wait for, as without a desktop compositor. */
static bool wait_for_picture(const process *p) {
  LARGE_INTEGER before, after, per_second;
  bool animating = false;
  for (win32 *w = p->main; w; w = of_shell(w->shell.next)) {
    animating = animating || w->animating;
    if (w->animating)
      UpdateWindow(w->hwnd);
  }
  if (!animating || !p->wait_for_picture)
    return false;
  QueryPerformanceFrequency(&per_second);
  for (int i = 0; i < 2; ++i) { /* the first time it may be about to happen anyway */
    QueryPerformanceCounter(&before);
    if (p->wait_for_picture() != S_OK)
      return false;
    QueryPerformanceCounter(&after);
    if (after.QuadPart - before.QuadPart > per_second.QuadPart / 2000)
      return true;
  }
  return false;
}

static void loop(process *p) {
  MSG msg;
  for (;;) {
    while (PeekMessageW(&msg, NULL, 0u, 0u, PM_REMOVE)) {
      if (msg.message == WM_QUIT)
        return;
      TranslateMessage(&msg);
      DispatchMessageW(&msg);
    }
    if (!rwi_shell_sync(&p->main->shell))
      return;
    if (wait_for_picture(p)) {
      for (win32 *w = p->main; w; w = of_shell(w->shell.next)) {
        if (w->animating)
          update(w);
      }
    } else {
      WaitMessage();
    }
  }
}

int rw_app_run(const rw_app *app) {
  process p;
  WNDCLASSEXW wc;
  DWORD processes[2];
  BOOL animations = TRUE;
  FARPROC flush;

  ZeroMemory(&p, sizeof(p));
  p.instance = GetModuleHandleW(NULL);
  /* A console opened only for us (double click in Explorer) is of no use. */
  if (GetConsoleProcessList(processes, 2u) == 1u)
    FreeConsole();
  enable_hidpi();
  p.still = SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0u, &animations, 0u) && !animations;
  flush = GetProcAddress(LoadLibraryW(L"dwmapi.dll"), "DwmFlush");
  memcpy(&p.wait_for_picture, &flush, sizeof(flush));

  ZeroMemory(&wc, sizeof(wc));
  wc.cbSize = sizeof(wc);
  wc.style = CS_HREDRAW | CS_VREDRAW;
  wc.lpfnWndProc = window_proc;
  wc.hInstance = p.instance;
  wc.hIcon = LoadIconW(NULL, (LPCWSTR)IDI_APPLICATION);
  wc.lpszClassName = class_name;
  RegisterClassExW(&wc);
  wc.style |= CS_OWNDC;
  wc.lpfnWndProc = picture_proc;
  wc.lpszClassName = picture_class;
  RegisterClassExW(&wc);

  p.ole = SUCCEEDED(OleInitialize(NULL));
  p.main = of_shell(open_window(&p, app, NULL, false));
  if (p.main) {
    loop(&p);
    close_window(&p, &p.main->shell);
  }
  if (p.ole)
    OleUninitialize();
  return p.main ? 0 : 1;
}
