/* X11 shell. libX11 is loaded at run time, so binaries also start on systems without it. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE 1
#endif

#include "../gpu/display.h"
#include "linux.h"

#if defined(__has_include)
#if __has_include(<X11/Xlib.h>) && __has_include(<X11/Xutil.h>)
#define HAVE_X11 1
#endif
#endif

#ifndef HAVE_X11

int rwi_run_x11(const rw_app *app) { /* built without the X11 headers */
  (void)app;
  return RWI_NO_DISPLAY;
}

#else

#include <X11/XKBlib.h>
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/cursorfont.h>
#include <X11/keysym.h>

#include <dlfcn.h>
#include <errno.h>
#include <locale.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define PASTE_TIMEOUT_MS 500
#define CURSORS (RW_CURSOR_FORBIDDEN + 1)
#define XDND_VERSION 5
#define DIALOGS 8 /* open at the same time, that can wake us */

/* Functions used, without their X prefix. */
#define X11_FUNCTIONS(F)                                                                           \
  F(OpenDisplay)                                                                                   \
  F(CloseDisplay)                                                                                  \
  F(CreateSimpleWindow)                                                                            \
  F(DestroyWindow)                                                                                 \
  F(SelectInput)                                                                                   \
  F(StoreName)                                                                                     \
  F(ChangeProperty)                                                                                \
  F(SetWMNormalHints)                                                                              \
  F(SetClassHint)                                                                                  \
  F(SetTransientForHint)                                                                           \
  F(DeleteProperty)                                                                                \
  F(MapWindow)                                                                                     \
  F(InternAtom)                                                                                    \
  F(SetWMProtocols)                                                                                \
  F(Pending)                                                                                       \
  F(NextEvent)                                                                                     \
  F(FilterEvent)                                                                                   \
  F(CheckTypedWindowEvent)                                                                         \
  F(InitImage)                                                                                     \
  F(PutImage)                                                                                      \
  F(LookupString)                                                                                  \
  F(utf8LookupString)                                                                              \
  F(ResourceManagerString)                                                                         \
  F(Flush)                                                                                         \
  F(Sync)                                                                                          \
  F(SetErrorHandler)                                                                               \
  F(SetSelectionOwner)                                                                             \
  F(GetSelectionOwner)                                                                             \
  F(ConvertSelection)                                                                              \
  F(GetWindowProperty)                                                                             \
  F(SendEvent)                                                                                     \
  F(TranslateCoordinates)                                                                          \
  F(Free)                                                                                          \
  F(CreateFontCursor)                                                                              \
  F(DefineCursor)                                                                                  \
  F(SetLocaleModifiers)                                                                            \
  F(OpenIM)                                                                                        \
  F(CloseIM)                                                                                       \
  F(CreateIC)                                                                                      \
  F(DestroyIC)                                                                                     \
  F(SetICFocus)                                                                                    \
  F(UnsetICFocus)                                                                                  \
  F(utf8ResetIC)                                                                                   \
  F(GetIMValues)                                                                                   \
  F(GetICValues)                                                                                   \
  F(SetICValues)                                                                                   \
  F(VaCreateNestedList)                                                                            \
  F(VisualIDFromVisual)                                                                            \
  F(kbSetDetectableAutoRepeat)

typedef struct x11_api {
  void *lib;
#define F(name) __typeof__(&X##name) name;
  X11_FUNCTIONS(F)
#undef F
} x11_api;

/* Messages of the drag and drop protocol, and more names. */
enum {
  ENTER,
  POSITION,
  STATUS,
  LEAVE,
  DROP,
  FINISHED,
  SELECTION,
  COPY,
  TYPE_LIST,
  AWARE,
  WM_NAME, /* from here on for the window manager */
  WM_ICON,
  WM_STATE,
  WM_FULLSCREEN,
  WM_MODAL,
  WM_TYPE,
  WM_DIALOG,
  WM_PID,
  ATOMS
};
static const char *const atom_names[ATOMS] = {"XdndEnter",
                                              "XdndPosition",
                                              "XdndStatus",
                                              "XdndLeave",
                                              "XdndDrop",
                                              "XdndFinished",
                                              "XdndSelection",
                                              "XdndActionCopy",
                                              "XdndTypeList",
                                              "XdndAware",
                                              "_NET_WM_NAME",
                                              "_NET_WM_ICON",
                                              "_NET_WM_STATE",
                                              "_NET_WM_STATE_FULLSCREEN",
                                              "_NET_WM_STATE_MODAL",
                                              "_NET_WM_WINDOW_TYPE",
                                              "_NET_WM_WINDOW_TYPE_DIALOG",
                                              "_NET_WM_PID"};

typedef struct x11 {
  x11_api api;
  int wake; /* see rwi_wake_open */
  Display *dpy;
  int screen;
  float scale;
  XIM im;
  Cursor cursors[CURSORS]; /* by rw_cursor */
  Atom wm_delete, clipboard, targets, utf8, transfer, uri_list, atoms[ATOMS];
  char *owned; /* clipboard text we offer to other programs, NULL if we are not the owner */
  struct x11_window *main; /* the first of the list that begins with its shell */
} x11;

typedef struct x11_window {
  rwi_shell shell;
  x11 *x;
  Window win;
  int width, height;
  bool mapped;
  XIC ic;
  XPoint spot; /* where the input method shows its candidates */
  XIMCallback composing[4];
  wchar_t composition[256]; /* text that the input method is composing */
  int composition_len;
  uint32_t text_session; /* that the input method knows about */
  rw_cursor cursor;
  rw_rect exposed; /* part of the window that has lost its content */
  rwi_dialog *dialog;
  /* What another program drags over the window */
  Window drag_source;
  Atom drag_type; /* in which we want to have it, or None */
  int drag_x, drag_y;
  bool drag_asks; /* it is waiting for an answer */
} x11_window;

static x11_window *next_window(const x11_window *w) { return (x11_window *)(void *)w->shell.next; }

static x11_window *window_of(const x11 *x, Window win) {
  x11_window *w = x->main;
  while (w && w->win != win)
    w = next_window(w);
  return w;
}

static bool load(x11_api *api) {
  api->lib = dlopen("libX11.so.6", RTLD_LAZY);
  if (!api->lib)
    api->lib = dlopen("libX11.so", RTLD_LAZY);
  if (!api->lib)
    return false;
#define F(name)                                                                                    \
  *(void **)&api->name = dlsym(api->lib, "X" #name);                                               \
  if (!api->name)                                                                                  \
    return false;
  X11_FUNCTIONS(F)
#undef F
  return true;
}

/* ---- Clipboard ---- */

static int ignore_error(Display *dpy, XErrorEvent *e) {
  (void)dpy;
  (void)e;
  return 0;
}

static bool clipboard_write(void *ctx, const char *text) {
  x11 *x = ctx;
  free(x->owned);
  x->owned = strdup(text);
  x->api.SetSelectionOwner(x->dpy, x->clipboard, x->main->win, CurrentTime);
  return x->owned && x->api.GetSelectionOwner(x->dpy, x->clipboard) == x->main->win;
}

/* Another program asks for our clipboard text. */
static void answer_selection_request(x11 *x, const XSelectionRequestEvent *req) {
  Atom prop = req->property != None ? req->property : req->target;
  XErrorHandler previous = x->api.SetErrorHandler(ignore_error); /* it may be gone already */
  XEvent reply;

  memset(&reply, 0, sizeof(reply));
  reply.xselection.type = SelectionNotify;
  reply.xselection.requestor = req->requestor;
  reply.xselection.selection = req->selection;
  reply.xselection.target = req->target;
  reply.xselection.time = req->time;
  if (x->owned && req->target == x->targets) {
    Atom offered[3] = {x->targets, x->utf8, XA_STRING};
    x->api.ChangeProperty(x->dpy, req->requestor, prop, XA_ATOM, 32, PropModeReplace,
                          (const unsigned char *)offered, 3);
    reply.xselection.property = prop;
  } else if (x->owned && (req->target == x->utf8 || req->target == XA_STRING)) {
    x->api.ChangeProperty(x->dpy, req->requestor, prop, req->target, 8, PropModeReplace,
                          (const unsigned char *)x->owned, (int)strlen(x->owned));
    reply.xselection.property = prop;
  }
  x->api.SendEvent(x->dpy, req->requestor, False, 0, &reply);
  x->api.Sync(x->dpy, False);
  x->api.SetErrorHandler(previous);
}

/* Text that another program has. */
static char *fetch(x11 *x, Atom selection, Atom as, Time time) {
  uint64_t deadline = rwi_now_ms() + PASTE_TIMEOUT_MS;
  unsigned char *data = NULL;
  unsigned long count = 0, rest = 0;
  Atom type = None;
  int format = 0;
  char *text = NULL;
  XEvent e;

  if (x->api.GetSelectionOwner(x->dpy, selection) == None)
    return NULL;
  x->api.ConvertSelection(x->dpy, selection, as, x->transfer, x->main->win, time);
  x->api.Flush(x->dpy);
  while (!x->api.CheckTypedWindowEvent(x->dpy, x->main->win, SelectionNotify, &e)) {
    struct pollfd fd = {ConnectionNumber(x->dpy), POLLIN, 0};
    if (rwi_now_ms() >= deadline)
      return NULL;
    (void)poll(&fd, 1, 20);
  }
  if (e.xselection.property == None)
    return NULL;
  if (x->api.GetWindowProperty(x->dpy, x->main->win, x->transfer, 0, 0x1fffffff, True,
                               AnyPropertyType, &type, &format, &count, &rest, &data) == Success &&
      data && format == 8)
    text = strndup((const char *)data, count);
  if (data)
    x->api.Free(data);
  return text;
}

static char *clipboard_read(void *ctx) {
  x11 *x = ctx;
  return x->owned ? strdup(x->owned) : fetch(x, x->clipboard, x->utf8, CurrentTime);
}

/* ---- Drag and drop: what other programs drag over the window ---- */

static void drag_reply(x11_window *w, int message, long flags, bool accepted) {
  x11 *x = w->x;
  XErrorHandler previous = x->api.SetErrorHandler(ignore_error); /* it may be gone already */
  XEvent e;
  memset(&e, 0, sizeof(e));
  e.xclient.type = ClientMessage;
  e.xclient.window = w->drag_source;
  e.xclient.message_type = x->atoms[message];
  e.xclient.format = 32;
  e.xclient.data.l[0] = (long)w->win;
  e.xclient.data.l[1] = flags | (accepted ? 1 : 0);
  e.xclient.data.l[message == STATUS ? 4 : 2] = accepted ? (long)x->atoms[COPY] : None;
  x->api.SendEvent(x->dpy, w->drag_source, False, 0, &e);
  x->api.Sync(x->dpy, False);
  x->api.SetErrorHandler(previous);
}

/* Files are better than text. */
static void drag_offers(x11_window *w, Atom type) {
  if (type == w->x->uri_list || (type == w->x->utf8 && w->drag_type == None))
    w->drag_type = type;
}

static void drag_enter(x11_window *w, const long *data) {
  x11 *x = w->x;
  w->drag_source = (Window)data[0];
  w->drag_type = None;
  if (data[1] & 1) { /* too many for the message */
    XErrorHandler previous = x->api.SetErrorHandler(ignore_error);
    unsigned char *list = NULL;
    unsigned long count = 0, rest = 0;
    Atom type = None;
    int format = 0;
    if (x->api.GetWindowProperty(x->dpy, w->drag_source, x->atoms[TYPE_LIST], 0, 1024, False,
                                 XA_ATOM, &type, &format, &count, &rest, &list) == Success &&
        list && format == 32) {
      for (unsigned long i = 0; i < count; ++i)
        drag_offers(w, ((const Atom *)(void *)list)[i]);
    }
    if (list)
      x->api.Free(list);
    x->api.SetErrorHandler(previous);
  } else {
    for (int i = 2; i < 5; ++i)
      drag_offers(w, (Atom)data[i]);
  }
}

static const char *drag_name(const x11_window *w) {
  return w->drag_type == w->x->uri_list ? RW_DRAG_FILES : RW_DRAG_TEXT;
}

static void drag_position(x11_window *w, const long *data) {
  x11 *x = w->x;
  Window child;
  x->api.TranslateCoordinates(x->dpy, RootWindow(x->dpy, x->screen), w->win,
                              (int)(data[2] >> 16 & 0xffff), (int)(data[2] & 0xffff), &w->drag_x,
                              &w->drag_y, &child);
  w->drag_asks = true; /* answered when the view has run */
  if (w->drag_type != None)
    rw_ui_drag_over(w->shell.ui, drag_name(w), w->drag_x, w->drag_y);
}

static void drag_drop(x11_window *w, const long *data) {
  x11 *x = w->x;
  bool accepted = rw_ui_drag_accepted(w->shell.ui);
  char *text = accepted ? fetch(x, x->atoms[SELECTION], w->drag_type, (Time)data[2]) : NULL;
  if (text)
    rw_ui_drag_drop(w->shell.ui, drag_name(w), w->drag_x, w->drag_y, text,
                    w->drag_type == x->uri_list ? rwi_files_of_uris(text) : strlen(text));
  else
    rw_ui_drag_leave(w->shell.ui);
  free(text);
  drag_reply(w, FINISHED, 0, text != NULL);
  w->drag_source = None;
}

static void client_message(x11_window *w, const XClientMessageEvent *e) {
  const x11 *x = w->x;
  const long *data = e->data.l;
  if (e->message_type == x->atoms[ENTER])
    drag_enter(w, data);
  else if ((Atom)data[0] == x->wm_delete)
    rw_ui_request_close(w->shell.ui);
  else if (w->drag_source == None || (Window)data[0] != w->drag_source)
    return;
  else if (e->message_type == x->atoms[POSITION])
    drag_position(w, data);
  else if (e->message_type == x->atoms[DROP])
    drag_drop(w, data);
  else if (e->message_type == x->atoms[LEAVE]) {
    rw_ui_drag_leave(w->shell.ui);
    w->drag_source = None;
  }
}

/* ---- Input method ---- */

static int smaller(int a, int b) { return a < b ? a : b; }

/* Shows the composition. The text cursor is before character `caret`. */
static void show_composition(x11_window *w, int caret) {
  char text[4 * sizeof(w->composition) / sizeof(w->composition[0]) + 1u];
  int n = 0, cursor = 0;
  for (int i = 0; i < w->composition_len; ++i) {
    uint32_t c = (uint32_t)w->composition[i];
    if (i == caret)
      cursor = n;
    if (c < 0x80u) {
      text[n++] = (char)c;
      continue;
    }
    if (c >= 0x10000u)
      text[n++] = (char)(0xf0u | (c >> 18 & 0x07u));
    if (c >= 0x800u)
      text[n++] = (char)(c >= 0x10000u ? 0x80u | (c >> 12 & 0x3fu) : 0xe0u | (c >> 12 & 0x0fu));
    text[n++] = (char)(c >= 0x800u ? 0x80u | (c >> 6 & 0x3fu) : 0xc0u | (c >> 6 & 0x1fu));
    text[n++] = (char)(0x80u | (c & 0x3fu));
  }
  text[n] = '\0';
  rw_ui_compose(w->shell.ui, text, caret >= w->composition_len ? n : cursor);
}

static int composing_starts(XIC ic, XPointer data, XPointer unused) {
  (void)ic;
  (void)unused;
  ((x11_window *)(void *)data)->composition_len = 0;
  return -1; /* any length */
}

static void composing_ends(XIC ic, XPointer data, XPointer unused) {
  (void)composing_starts(ic, data, unused);
  show_composition((x11_window *)(void *)data, 0);
}

/* Replaces a part of the composition. */
static void composing_changes(XIC ic, XPointer data, XPointer call) {
  x11_window *w = (x11_window *)(void *)data;
  const XIMPreeditDrawCallbackStruct *change = (const XIMPreeditDrawCallbackStruct *)(void *)call;
  const int most = (int)(sizeof(w->composition) / sizeof(w->composition[0]));
  int first = smaller(change->chg_first, w->composition_len);
  int end = smaller(first + change->chg_length, w->composition_len), n = 0;
  wchar_t added[256];

  (void)ic;
  if (change->text && !change->text->string.multi_byte)
    return; /* only looks different */
  if (change->text) {
    n = smaller(change->text->length, most - (w->composition_len - (end - first)));
    if (change->text->encoding_is_wchar)
      memcpy(added, change->text->string.wide_char, (size_t)n * sizeof(wchar_t));
    else
      n = (int)mbstowcs(added, change->text->string.multi_byte, (size_t)n);
    n = n > 0 ? n : 0;
  }
  memmove(w->composition + first + n, w->composition + end,
          (size_t)(w->composition_len - end) * sizeof(wchar_t));
  memcpy(w->composition + first, added, (size_t)n * sizeof(wchar_t));
  w->composition_len += n - (end - first);
  show_composition(w, change->caret);
}

static void composing_moves(XIC ic, XPointer data, XPointer call) {
  XIMPreeditCaretCallbackStruct *move = (XIMPreeditCaretCallbackStruct *)(void *)call;
  (void)ic;
  if (move->direction == XIMAbsolutePosition)
    show_composition((x11_window *)(void *)data, move->position);
}

/* Optional. Prefers to show the composition in the text field rather than in a window. */
static void open_input_method(x11_window *w) {
  x11 *x = w->x;
  const XIMStyle preferred[] = {XIMPreeditCallbacks | XIMStatusNothing,
                                XIMPreeditNothing | XIMStatusNothing};
  const XIMProc handlers[4] = {(XIMProc)(void (*)(void))composing_starts, (XIMProc)composing_ends,
                               (XIMProc)composing_changes, (XIMProc)composing_moves};
  XIMStyles *offered = NULL;
  XVaNestedList list;

  if (!x->im) {
    x->api.SetLocaleModifiers("");
    x->im = x->api.OpenIM(x->dpy, NULL, NULL, NULL);
  }
  if (!x->im || x->api.GetIMValues(x->im, XNQueryInputStyle, &offered, (void *)NULL) || !offered)
    return;
  for (int i = 0; i < 4; ++i)
    w->composing[i] = (XIMCallback){(XPointer)w, handlers[i]};
  list =
      x->api.VaCreateNestedList(0, XNPreeditStartCallback, &w->composing[0], XNPreeditDoneCallback,
                                &w->composing[1], XNPreeditDrawCallback, &w->composing[2],
                                XNPreeditCaretCallback, &w->composing[3], (void *)NULL);
  for (int i = 0; i < 2 && !w->ic; ++i) {
    for (int k = 0; k < offered->count_styles && !w->ic; ++k) {
      if (offered->supported_styles[k] == preferred[i])
        w->ic = x->api.CreateIC(x->im, XNInputStyle, preferred[i], XNClientWindow, w->win,
                                XNFocusWindow, w->win, i == 0 ? XNPreeditAttributes : NULL, list,
                                (void *)NULL);
    }
  }
  x->api.Free(list);
  x->api.Free(offered);
}

/* Input methods get keys only while there is something to type into, and no passwords. */
static bool wants_input_method(const x11_window *w) {
  unsigned flags = rw_ui_text_flags(w->shell.ui);
  return (flags & RW_TEXT_INPUT) && !(flags & RW_TEXT_SECRET);
}

static void update_input_method(x11_window *w) {
  x11 *x = w->x;
  uint32_t session = rw_ui_text_session(w->shell.ui);
  rw_rect caret = rwi_shell_caret(&w->shell);
  XPoint spot = {(short)caret.x, (short)(caret.y + caret.h)};
  XVaNestedList list;

  if (!w->ic)
    return;
  if (session != w->text_session) { /* another field: what was being composed is lost */
    char *rest = x->api.utf8ResetIC(w->ic);
    if (rest)
      x->api.Free(rest);
    w->composition_len = 0;
    w->text_session = session;
  }
  if (caret.h == 0 || (spot.x == w->spot.x && spot.y == w->spot.y))
    return;
  w->spot = spot;
  list = x->api.VaCreateNestedList(0, XNSpotLocation, &spot, (void *)NULL);
  x->api.SetICValues(w->ic, XNPreeditAttributes, list, (void *)NULL);
  x->api.Free(list);
}

/* ---- Window ---- */

static float detect_scale(x11 *x) {
  const char *resources = x->api.ResourceManagerString(x->dpy);
  const char *dpi_text = resources ? strstr(resources, "Xft.dpi:") : NULL;
  int width = DisplayWidth(x->dpy, x->screen), mm = DisplayWidthMM(x->dpy, x->screen);
  float scale = rwi_scale_from_env();

  if (scale > 0.0f)
    return scale;
  if (dpi_text) {
    float dpi = (float)atof(dpi_text + 8);
    if (dpi >= 72.0f && dpi <= 480.0f)
      return dpi / 96.0f;
  }
  if (width > 0 && mm > 80) {
    float dpi = (float)width * 25.4f / (float)mm;
    if (dpi >= 135.0f && dpi <= 384.0f)
      return dpi / 96.0f;
  }
  return 1.0f;
}

static bool connect_display(x11 *x) {
  int depth;
  x->dpy = getenv("DISPLAY") ? x->api.OpenDisplay(NULL) : NULL;
  if (!x->dpy)
    return false;
  x->screen = DefaultScreen(x->dpy);
  depth = DefaultDepth(x->dpy, x->screen);
  return depth == 24 || depth == 32;
}

/* What does not change, for all windows. */
static void prepare(x11 *x) {
  static const unsigned shapes[CURSORS] = {
      XC_left_ptr,          XC_hand2, XC_xterm, XC_sb_h_double_arrow,
      XC_sb_v_double_arrow, XC_fleur, XC_fleur, XC_circle};
  x->scale = detect_scale(x);
  x->wm_delete = x->api.InternAtom(x->dpy, "WM_DELETE_WINDOW", False);
  x->clipboard = x->api.InternAtom(x->dpy, "CLIPBOARD", False);
  x->targets = x->api.InternAtom(x->dpy, "TARGETS", False);
  x->utf8 = x->api.InternAtom(x->dpy, "UTF8_STRING", False);
  x->transfer = x->api.InternAtom(x->dpy, "RAZORWINGS_PASTE", False);
  x->uri_list = x->api.InternAtom(x->dpy, "text/uri-list", False);
  for (int i = 0; i < ATOMS; ++i)
    x->atoms[i] = x->api.InternAtom(x->dpy, atom_names[i], False);
  for (int i = 0; i < CURSORS; ++i)
    x->cursors[i] = x->api.CreateFontCursor(x->dpy, shapes[i]);
  /* A key that repeats does not go up in between. */
  x->api.kbSetDetectableAutoRepeat(x->dpy, True, NULL);
}

static void set_atoms(x11_window *w, int property, const Atom *value, int count) {
  w->x->api.ChangeProperty(w->x->dpy, w->win, w->x->atoms[property], XA_ATOM, 32, PropModeReplace,
                           (const unsigned char *)value, count);
}

static void set_title(void *ctx, rwi_shell *s, const char *title) {
  const x11 *x = ctx;
  const x11_window *w = (x11_window *)(void *)s;
  x->api.StoreName(x->dpy, w->win, title);
  x->api.ChangeProperty(x->dpy, w->win, x->atoms[WM_NAME], x->utf8, 8, PropModeReplace,
                        (const unsigned char *)title, (int)strlen(title));
}

static void set_icon(void *ctx, rwi_shell *s, const rw_image *icon) {
  static const int sizes[] = {16, 32, 48, 128};
  const x11 *x = ctx;
  const x11_window *w = (x11_window *)(void *)s;
  uint32_t pixels[128 * 128];
  unsigned long *all, *to; /* 32 bits each, whatever the size of a long is */
  size_t count = 0u;
  if (!icon) {
    x->api.DeleteProperty(x->dpy, w->win, x->atoms[WM_ICON]);
    return;
  }
  for (int i = 0; i < 4; ++i)
    count += (size_t)(sizes[i] * sizes[i]) + 2u;
  to = all = malloc(count * sizeof(*all));
  if (!all)
    return;
  for (int i = 0; i < 4; ++i) {
    rwi_shell_scale_icon(icon, pixels, sizes[i]);
    *to++ = (unsigned long)sizes[i];
    *to++ = (unsigned long)sizes[i];
    for (int k = 0; k < sizes[i] * sizes[i]; ++k)
      *to++ = pixels[k];
  }
  x->api.ChangeProperty(x->dpy, w->win, x->atoms[WM_ICON], XA_CARDINAL, 32, PropModeReplace,
                        (const unsigned char *)all, (int)count);
  free(all);
}

/* The window manager does it. Before the window is shown, it looks at the property. */
static void set_fullscreen(void *ctx, rwi_shell *s, bool on) {
  const x11 *x = ctx;
  x11_window *w = (x11_window *)(void *)s;
  XEvent e;
  if (!w->mapped)
    return;
  memset(&e, 0, sizeof(e));
  e.xclient.type = ClientMessage;
  e.xclient.window = w->win;
  e.xclient.message_type = x->atoms[WM_STATE];
  e.xclient.format = 32;
  e.xclient.data.l[0] = on ? 1 : 0;
  e.xclient.data.l[1] = (long)x->atoms[WM_FULLSCREEN];
  e.xclient.data.l[3] = 1; /* from an application */
  x->api.SendEvent(x->dpy, RootWindow(x->dpy, x->screen), False,
                   SubstructureNotifyMask | SubstructureRedirectMask, &e);
}

/* The state of the window has changed. */
static void read_state(x11_window *w) {
  x11 *x = w->x;
  unsigned char *list = NULL;
  unsigned long count = 0, rest = 0;
  Atom type = None;
  int format = 0;
  bool fullscreen = false;
  if (x->api.GetWindowProperty(x->dpy, w->win, x->atoms[WM_STATE], 0, 64, False, XA_ATOM, &type,
                               &format, &count, &rest, &list) == Success &&
      list && format == 32) {
    for (unsigned long i = 0; i < count; ++i)
      fullscreen = fullscreen || ((const Atom *)(void *)list)[i] == x->atoms[WM_FULLSCREEN];
  }
  if (list)
    x->api.Free(list);
  rwi_shell_fullscreen(&w->shell, fullscreen);
}

static void ask_files(void *ctx, rwi_shell *s, const rw_file_opts *opts) {
  x11_window *w = (x11_window *)(void *)s;
  char parent[32];
  (void)ctx;
  snprintf(parent, sizeof(parent), "x11:%lx", w->win);
  w->dialog = rwi_dialog_open(opts, parent);
  if (!w->dialog)
    rw_ui_files_chosen(s->ui, NULL, 0u);
}

static rwi_shell *open_window(void *ctx, const rw_app *app, rwi_shell *owner, bool modal);
static void close_window(void *ctx, rwi_shell *s);

static const rwi_platform platform = {.open = open_window,
                                      .close = close_window,
                                      .set_title = set_title,
                                      .set_icon = set_icon,
                                      .set_fullscreen = set_fullscreen,
                                      .ask_files = ask_files};

static rwi_shell *open_window(void *ctx, const rw_app *given, rwi_shell *owner, bool modal) {
  x11 *x = ctx;
  x11_window *w = calloc(1u, sizeof(*w));
  const rw_clipboard clipboard = {x, clipboard_write, clipboard_read};
  const Atom version = XDND_VERSION;
  const long pid = (long)getpid();
  const rw_app *app;
  Atom states[2];
  int state_count = 0;
  rw_color bg;
  XSizeHints hints;
  XClassHint class_hint;
  int screen_w = DisplayWidth(x->dpy, x->screen), screen_h = DisplayHeight(x->dpy, x->screen);
  long events = ExposureMask | StructureNotifyMask | KeyPressMask | ButtonPressMask |
                ButtonReleaseMask | PointerMotionMask | LeaveWindowMask | FocusChangeMask |
                KeyReleaseMask | PropertyChangeMask;

  if (!w)
    return NULL;
  w->x = x;
  rwi_shell_start(&w->shell, given, owner, &platform, x, rwi_wake, &x->wake);
  rw_ui_set_clipboard(w->shell.ui, clipboard);
  if (!owner)
    x->main = w;
  app = &w->shell.app;
  bg = rw_get_theme(w->shell.ui)->background & 0xffffffu;
  w->width = smaller((int)((float)app->width * x->scale), screen_w * 9 / 10);
  w->height = smaller((int)((float)app->height * x->scale), screen_h * 9 / 10);
  w->win = x->api.CreateSimpleWindow(x->dpy, RootWindow(x->dpy, x->screen), 0, 0,
                                     (unsigned)w->width, (unsigned)w->height, 0, bg, bg);
  memset(&hints, 0, sizeof(hints));
  hints.flags = PMinSize;
  hints.min_width = (int)((float)app->min_width * x->scale);
  hints.min_height = (int)((float)app->min_height * x->scale);
  x->api.SetWMNormalHints(x->dpy, w->win, &hints);
  class_hint.res_name = class_hint.res_class = program_invocation_short_name;
  x->api.SetClassHint(x->dpy, w->win, &class_hint);
  if (modal) {
    x->api.SetTransientForHint(x->dpy, w->win, ((x11_window *)(void *)owner)->win);
    set_atoms(w, WM_TYPE, &x->atoms[WM_DIALOG], 1);
    states[state_count++] = x->atoms[WM_MODAL];
  }
  if (rw_ui_wants_fullscreen(w->shell.ui)) {
    w->shell.fullscreen = true;
    states[state_count++] = x->atoms[WM_FULLSCREEN];
  }
  if (state_count > 0)
    set_atoms(w, WM_STATE, states, state_count);
  set_title(x, &w->shell, w->shell.title);
  x->api.ChangeProperty(x->dpy, w->win, x->atoms[WM_PID], XA_CARDINAL, 32, PropModeReplace,
                        (const unsigned char *)&pid, 1);
  x->api.SetWMProtocols(x->dpy, w->win, &x->wm_delete, 1);
  x->api.ChangeProperty(x->dpy, w->win, x->atoms[AWARE], XA_ATOM, 32, PropModeReplace,
                        (const unsigned char *)&version, 1);

  open_input_method(w);
  if (w->ic) {
    long wanted = 0;
    x->api.GetICValues(w->ic, XNFilterEvents, &wanted, (void *)NULL);
    events |= wanted;
  }
  x->api.SelectInput(x->dpy, w->win, events);
  x->api.MapWindow(x->dpy, w->win);
  w->mapped = true;
  return &w->shell;
}

static void close_window(void *ctx, rwi_shell *s) {
  const x11 *x = ctx;
  x11_window *w = (x11_window *)(void *)s;
  rwi_dialog_close(w->dialog);
  rwi_shell_stop(&w->shell); /* the GPU still needs the window */
  if (w->ic)
    x->api.DestroyIC(w->ic);
  x->api.DestroyWindow(x->dpy, w->win);
  free(w);
}

static void disconnect(x11 *x) {
  if (x->im)
    x->api.CloseIM(x->im);
  if (x->dpy)
    x->api.CloseDisplay(x->dpy);
  free(x->owned);
  if (x->api.lib)
    dlclose(x->api.lib);
}

/* ---- Events ---- */

static unsigned mods_of(unsigned state) {
  return ((state & ShiftMask) ? RW_MOD_SHIFT : 0) | ((state & ControlMask) ? RW_MOD_CTRL : 0) |
         ((state & Mod1Mask) ? RW_MOD_ALT : 0);
}

/* Events come with the state before them, which a key can change by itself. */
static void update_mods(x11_window *w, const XKeyEvent *e, KeySym key) {
  unsigned mods = mods_of(e->state);
  unsigned own = key == XK_Shift_L || key == XK_Shift_R       ? RW_MOD_SHIFT
                 : key == XK_Control_L || key == XK_Control_R ? RW_MOD_CTRL
                 : key == XK_Alt_L || key == XK_Alt_R         ? RW_MOD_ALT
                                                              : 0u;
  rw_ui_mods(w->shell.ui, e->type == KeyPress ? mods | own : mods & ~own);
}

static void key_release(x11_window *w, XKeyEvent *e) {
  const x11 *x = w->x;
  char text[8];
  KeySym ks = 0;
  (void)x->api.LookupString(e, text, (int)sizeof(text), &ks, NULL);
  update_mods(w, e, ks);
  rwi_shell_key_up(&w->shell, e->keycode);
}

static void key_press(x11_window *w, XKeyEvent *e) {
  const x11 *x = w->x;
  char buffer[128], *text = buffer;
  KeySym ks = 0;
  int n, key;
  unsigned mods = mods_of(e->state);
  if (w->ic) {
    Status status;
    n = x->api.utf8LookupString(w->ic, e, text, (int)sizeof(buffer) - 1, &ks, &status);
    if (status == XBufferOverflow) { /* a whole sentence; n is its length */
      text = malloc((size_t)n + 1u);
      if (!text)
        return;
      n = x->api.utf8LookupString(w->ic, e, text, n, &ks, &status);
    }
  } else {
    n = x->api.LookupString(e, text, (int)sizeof(buffer) - 1, &ks, NULL);
    if (n == 1 && (unsigned char)text[0] >= 0x80u) { /* Latin-1 */
      unsigned char c = (unsigned char)text[0];
      text[0] = (char)(0xc0u | (c >> 6));
      text[1] = (char)(0x80u | (c & 0x3fu));
      n = 2;
    }
  }
  update_mods(w, e, ks);
  key = rwi_key_of_symbol(ks);
  if (e->keycode != 0u) /* otherwise it is text from an input method */
    rwi_shell_key_down(&w->shell, e->keycode, key);
  if (key != RW_KEY_NONE)
    rw_ui_key(w->shell.ui, key, mods);
  if (n > 0 && !(mods & (RW_MOD_CTRL | RW_MOD_ALT))) {
    text[n] = '\0';
    rw_ui_text(w->shell.ui, text);
  }
  if (text != buffer)
    free(text);
}

static rw_rect unite(rw_rect a, rw_rect b) {
  int x0 = a.x < b.x ? a.x : b.x, y0 = a.y < b.y ? a.y : b.y;
  int x1 = a.x + a.w > b.x + b.w ? a.x + a.w : b.x + b.w;
  int y1 = a.y + a.h > b.y + b.h ? a.y + a.h : b.y + b.h;
  return a.w <= 0 ? b : (rw_rect){x0, y0, x1 - x0, y1 - y0};
}

static void handle(x11 *x, x11_window *w, XEvent *e) {
  static const rw_mouse_button buttons[] = {RW_BUTTON_LEFT, RW_BUTTON_MIDDLE, RW_BUTTON_RIGHT};
  rw_ui *ui = w->shell.ui;
  switch (e->type) {
  case Expose:
    w->exposed = unite(w->exposed,
                       (rw_rect){e->xexpose.x, e->xexpose.y, e->xexpose.width, e->xexpose.height});
    break;
  case ConfigureNotify:
    w->width = e->xconfigure.width;
    w->height = e->xconfigure.height;
    break;
  case ClientMessage:
    client_message(w, &e->xclient);
    break;
  case PropertyNotify:
    if (e->xproperty.atom == x->atoms[WM_STATE])
      read_state(w);
    break;
  case FocusIn:
    if (w->ic)
      x->api.SetICFocus(w->ic);
    break;
  case FocusOut:
    if (w->ic)
      x->api.UnsetICFocus(w->ic);
    rwi_shell_keys_up(&w->shell);
    break;
  case SelectionRequest:
    answer_selection_request(x, &e->xselectionrequest);
    break;
  case SelectionClear:
    free(x->owned);
    x->owned = NULL;
    break;
  case MotionNotify:
    rw_ui_mods(ui, mods_of(e->xmotion.state));
    rw_ui_pointer_move(ui, e->xmotion.x, e->xmotion.y);
    break;
  case LeaveNotify:
    if (e->xcrossing.mode == NotifyNormal)
      rw_ui_pointer_leave(ui);
    break;
  case ButtonPress:
    rw_ui_mods(ui, mods_of(e->xbutton.state));
    if (e->xbutton.button >= Button1 && e->xbutton.button <= Button3)
      rw_ui_button_down(ui, buttons[e->xbutton.button - Button1], e->xbutton.x, e->xbutton.y);
    else if (e->xbutton.button >= Button4 && e->xbutton.button <= 7) /* 6 and 7 are sideways */
      (e->xbutton.button >= 6 || (e->xbutton.state & ShiftMask) ? rw_ui_wheel_x : rw_ui_wheel)(
          ui, e->xbutton.button % 2 == 0 ? 1.0f : -1.0f);
    break;
  case ButtonRelease:
    if (e->xbutton.button >= Button1 && e->xbutton.button <= Button3)
      rw_ui_button_up(ui, buttons[e->xbutton.button - Button1], e->xbutton.x, e->xbutton.y);
    break;
  case KeyRelease:
    key_release(w, &e->xkey);
    break;
  case KeyPress:
    key_press(w, &e->xkey);
    break;
  default:
    break;
  }
}

static int byte_order(void) {
  const uint32_t one = 1u;
  return *(const unsigned char *)&one ? LSBFirst : MSBFirst;
}

/* Copies a part of the buffer into the window. */
static void show(const x11_window *w, rw_rect r) {
  const x11 *x = w->x;
  const rwi_shell *s = &w->shell;
  XImage image;
  r = rw_intersect(r, (rw_rect){0, 0, s->width, s->height});
  if (!s->pixels || r.w <= 0 || r.h <= 0)
    return;
  memset(&image, 0, sizeof(image));
  image.width = s->width;
  image.height = s->height;
  image.format = ZPixmap;
  image.data = (char *)s->pixels;
  image.byte_order = image.bitmap_bit_order = byte_order();
  image.bitmap_unit = image.bitmap_pad = image.bits_per_pixel = 32;
  image.depth = DefaultDepth(x->dpy, x->screen);
  image.bytes_per_line = s->width * 4;
  if (x->api.InitImage(&image))
    x->api.PutImage(x->dpy, w->win, DefaultGC(x->dpy, x->screen), &image, r.x, r.y, r.x, r.y,
                    (unsigned)r.w, (unsigned)r.h);
}

static void repaint(x11_window *w) {
  const x11 *x = w->x;
  Visual *visual = DefaultVisual(x->dpy, x->screen);
  const rwi_native native = {x->dpy, w->win, x->api.VisualIDFromVisual(visual), 0u};
  const rw_rect *dirty;
  int n;
  if (rwi_shell_use_gpu(&w->shell, &native)) {
    if (w->exposed.w > 0)
      rwi_display_expose(w->shell.display);
    if (rwi_shell_show(&w->shell, 0, &dirty, &n)) {
      w->exposed.w = 0;
      return;
    }
  }
  n = rwi_shell_repaint(&w->shell, w->width, w->height,
                        visual->red_mask == 0xffu ? RW_PIXEL_RGBA : RW_PIXEL_BGRX, &dirty);
  for (int i = 0; i < n; ++i)
    show(w, dirty[i]);
}

static void update(x11_window *w) {
  x11 *x = w->x;
  rw_ui *ui = w->shell.ui;
  if (rwi_shell_is_over(&w->shell))
    return;
  rw_ui_set_viewport(ui, w->width, w->height, x->scale);
  if (rwi_shell_update(&w->shell, rwi_now_ms()))
    repaint(w);
  if (rw_ui_should_quit(ui))
    return;
  if (w->drag_asks && w->drag_source != None)
    drag_reply(w, STATUS, 2, rw_ui_drag_accepted(ui)); /* 2: tell us about every movement */
  w->drag_asks = false;
  if (rw_ui_get_cursor(ui) != w->cursor) {
    w->cursor = rw_ui_get_cursor(ui);
    x->api.DefineCursor(x->dpy, w->win, x->cursors[w->cursor]);
  }
  update_input_method(w);
  if (w->exposed.w > 0 && w->shell.display)
    repaint(w);
  else if (w->exposed.w > 0) /* nothing to paint, it is all in the buffer */
    show(w, w->exposed);
  w->exposed.w = 0;
}

static void update_dialog(x11_window *w) {
  const char *files;
  size_t size;
  if (!w->dialog || !rwi_dialog_poll(w->dialog, &files, &size))
    return;
  rw_ui_files_chosen(w->shell.ui, files, size);
  rwi_dialog_close(w->dialog);
  w->dialog = NULL;
}

/* Sleeps for as long as nothing happens. */
static void wait_for_events(x11 *x) {
  struct pollfd fds[2 + DIALOGS] = {{ConnectionNumber(x->dpy), POLLIN, 0}, {x->wake, POLLIN, 0}};
  nfds_t count = 2u;
  int delay = -1;
  for (x11_window *w = x->main; w; w = next_window(w)) {
    int d = rwi_shell_delay(&w->shell, rwi_now_ms());
    delay = delay < 0 || (d >= 0 && d < delay) ? d : delay;
    if (w->dialog && count < 2u + DIALOGS)
      fds[count++] = (struct pollfd){rwi_dialog_fd(w->dialog), POLLIN, 0};
  }
  (void)poll(fds, count, delay);
}

static void loop(x11 *x) {
  for (;;) {
    while (x->api.Pending(x->dpy) > 0) {
      XEvent e;
      x11_window *w;
      x->api.NextEvent(x->dpy, &e);
      w = window_of(x, e.xany.window);
      if (((e.type == KeyPress || e.type == KeyRelease) && w && !wants_input_method(w)) ||
          !x->api.FilterEvent(&e, None)) {
        if (w)
          handle(x, w, &e);
      }
    }
    if (rwi_woken(x->wake))
      rwi_shell_wake(&x->main->shell);
    for (x11_window *w = x->main; w; w = next_window(w)) {
      update_dialog(w);
      update(w);
    }
    if (!rwi_shell_sync(&x->main->shell))
      return;
    x->api.Flush(x->dpy);
    if (x->api.Pending(x->dpy) == 0)
      wait_for_events(x);
  }
}

int rwi_run_x11(const rw_app *app) {
  x11 x;
  int result = RWI_NO_DISPLAY;
  memset(&x, 0, sizeof(x));
  x.wake = rwi_wake_open();
  if (load(&x.api) && connect_display(&x)) {
    if (strcmp(setlocale(LC_CTYPE, NULL), "C") == 0)
      setlocale(LC_CTYPE, ""); /* input methods need the user's locale */
    prepare(&x);
    result = 1;
    if (open_window(&x, app, NULL, false)) {
      loop(&x);
      rwi_hand_over_clipboard(x.owned);
      close_window(&x, &x.main->shell);
      result = 0;
    }
  }
  disconnect(&x);
  if (x.wake >= 0)
    close(x.wake);
  return result;
}

#endif /* HAVE_X11 */
