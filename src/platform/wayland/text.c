/* Clipboard, drag and drop, and input method. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE 1
#endif

#include "client.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>

#define PASTE_TIMEOUT_MS 500

static const char *const text_types[] = {"text/plain;charset=utf-8", "UTF8_STRING", "text/plain",
                                         "STRING", "TEXT"};
#define TEXT_TYPES ((int)(sizeof(text_types) / sizeof(text_types[0])))

/* ---- Clipboard ---- */

static bool clipboard_write(void *ctx, const char *text) {
  wayland *x = ctx;
  if (!x->data_device)
    return false;
  rwi_wl_destroy(&x->wl, x->source, WL_DATA_SOURCE_DESTROY);
  free(x->owned);
  x->owned = strdup(text);
  x->source = rwi_wl_new(&x->wl, WL_DATA_SOURCE);
  rwi_wl_send(&x->wl, x->data_manager, WL_DATA_DEVICE_MANAGER_CREATE_SOURCE, "u", x->source);
  for (int i = 0; i < TEXT_TYPES; ++i)
    rwi_wl_send(&x->wl, x->source, WL_DATA_SOURCE_OFFER, "s", text_types[i]);
  rwi_wl_send(&x->wl, x->data_device, WL_DATA_DEVICE_SET_SELECTION, "uu", x->source,
              x->press_serial);
  return x->owned != NULL;
}

/* All that arrives in a pipe, NUL-terminated. */
static char *read_all(int fd) {
  size_t len = 0u, cap = 4096u;
  char *text = malloc(cap);
  while (text) {
    struct pollfd p = {fd, POLLIN, 0};
    ssize_t n;
    if (poll(&p, 1, PASTE_TIMEOUT_MS) <= 0)
      break;
    if (cap - len < 2048u) {
      char *more = realloc(text, cap *= 2u);
      if (!more)
        break;
      text = more;
    }
    n = read(fd, text + len, cap - len - 1u);
    if (n < 0 && errno == EINTR)
      continue;
    if (n <= 0)
      break;
    len += (size_t)n;
  }
  if (text)
    text[len] = '\0';
  return text;
}

static char *receive(wayland *x, uint32_t from, const char *type) {
  char *text;
  int ends[2];
  if (pipe2(ends, O_CLOEXEC) != 0)
    return NULL;
  rwi_wl_send(&x->wl, from, WL_DATA_OFFER_RECEIVE, "sh", type, ends[1]);
  close(ends[1]);
  text = read_all(ends[0]);
  close(ends[0]);
  return text;
}

static char *clipboard_read(void *ctx) {
  wayland *x = ctx;
  if (x->owned)
    return strdup(x->owned);
  return x->selection.id && x->selection.type < TEXT_TYPES
             ? receive(x, x->selection.id, text_types[x->selection.type])
             : NULL;
}

static void replace_offer(wayland *x, offer *o, uint32_t id) {
  rwi_wl_destroy(&x->wl, o->id, WL_DATA_OFFER_DESTROY);
  o->id = id;
  o->type = id && id == x->incoming.id ? x->incoming.type : TEXT_TYPES;
  o->files = id && id == x->incoming.id && x->incoming.files;
  if (id == x->incoming.id)
    x->incoming.id = 0u;
}

/* ---- Drag and drop ---- */

static const char file_list[] = "text/uri-list";

/* What it is to us, NULL if it is of no use. */
static const char *drag_type(const wayland *x) {
  return x->drag.files ? RW_DRAG_FILES : x->drag.type < TEXT_TYPES ? RW_DRAG_TEXT : NULL;
}

static void drag_moved(wayland *x, int fixed_x, int fixed_y) {
  if (!x->drag_over)
    return;
  x->drag_x = fixed_to_pixels(x->drag_over, fixed_x);
  x->drag_y = fixed_to_pixels(x->drag_over, fixed_y);
  if (x->drag.id && drag_type(x))
    rw_ui_drag_over(x->drag_over->shell.ui, drag_type(x), x->drag_x, x->drag_y);
}

static void drag_ends(wayland *x) {
  if (x->drag_over)
    rw_ui_drag_leave(x->drag_over->shell.ui); /* means nothing after a drop */
  x->drag_over = NULL;
  replace_offer(x, &x->drag, 0u);
}

static void drag_dropped(wayland *x) {
  char *data = receive(x, x->drag.id, x->drag.files ? file_list : text_types[x->drag.type]);
  if (!data)
    return;
  rw_ui_drag_drop(x->drag_over->shell.ui, drag_type(x), x->drag_x, x->drag_y, data,
                  x->drag.files ? rwi_files_of_uris(data) : strlen(data));
  free(data);
  if (x->data_version >= 3u && x->drag_accepted && x->drag_action != 0u)
    rwi_wl_send(&x->wl, x->drag.id, WL_DATA_OFFER_FINISH, "");
}

void rwi_drag_answer(wayland *x) {
  enum { COPY = 1 };
  bool accepted = x->drag.id && x->drag_over && rw_ui_drag_accepted(x->drag_over->shell.ui);
  if (!x->drag.id || accepted == x->drag_accepted)
    return;
  x->drag_accepted = accepted;
  rwi_wl_send(&x->wl, x->drag.id, WL_DATA_OFFER_ACCEPT, "us", x->drag_serial,
              !accepted       ? NULL
              : x->drag.files ? file_list
                              : text_types[x->drag.type]);
  if (x->data_version >= 3u)
    rwi_wl_send(&x->wl, x->drag.id, WL_DATA_OFFER_SET_ACTIONS, "uu", accepted ? COPY : 0,
                accepted ? COPY : 0);
}

void rwi_data_event(wayland *x) {
  rwi_wl *w = &x->wl;
  switch (w->event) {
  case ON_DATA_OFFER:
    replace_offer(x, &x->incoming, 0u);
    x->incoming.id = rwi_wl_uint(w);
    x->incoming.type = TEXT_TYPES;
    x->incoming.files = false;
    break;
  case ON_OFFER_TYPE: {
    const char *type = rwi_wl_string(w);
    for (int i = 0; i < x->incoming.type && w->object == x->incoming.id; ++i) {
      if (strcmp(type, text_types[i]) == 0)
        x->incoming.type = i;
    }
    if (w->object == x->incoming.id && strcmp(type, file_list) == 0)
      x->incoming.files = true;
    break;
  }
  case ON_SELECTION:
    replace_offer(x, &x->selection, rwi_wl_uint(w));
    break;
  case ON_DRAG_ENTER: {
    int fx, fy;
    uint32_t surface;
    x->drag_serial = rwi_wl_uint(w);
    surface = rwi_wl_uint(w);
    x->drag_over = rwi_window_of(x, surface);
    if (x->drag_over && x->drag_over->surface != surface)
      x->drag_over = NULL;
    fx = rwi_wl_int(w);
    fy = rwi_wl_int(w);
    replace_offer(x, &x->drag, rwi_wl_uint(w));
    x->drag_accepted = false;
    x->drag_action = 0u;
    drag_moved(x, fx, fy);
    break;
  }
  case ON_DRAG_MOTION: {
    int fx;
    (void)rwi_wl_uint(w);
    fx = rwi_wl_int(w);
    drag_moved(x, fx, rwi_wl_int(w));
    break;
  }
  case ON_OFFER_ACTION:
    if (w->object == x->drag.id)
      x->drag_action = rwi_wl_uint(w);
    break;
  case ON_DRAG_LEAVE:
    if (x->drag.id)
      drag_ends(x);
    break;
  case ON_DROP:
    if (x->drag.id && x->drag_over && drag_type(x))
      drag_dropped(x);
    if (x->drag.id)
      drag_ends(x);
    break;
  case ON_SOURCE_SEND: {
    int fd;
    (void)rwi_wl_string(w);
    fd = rwi_wl_fd(w);
    if (fd >= 0) {
      if (x->owned && w->object == x->source)
        rwi_write_all(fd, x->owned, strlen(x->owned));
      close(fd);
    }
    break;
  }
  case ON_SOURCE_CANCELLED: /* another program owns the clipboard now */
    if (w->object == x->source) {
      free(x->owned);
      x->owned = NULL;
      x->source = 0u;
    }
    rwi_wl_destroy(w, w->object, WL_DATA_SOURCE_DESTROY);
    break;
  default:
    break;
  }
}

/* ---- Input method ---- */

static void replace_text(char **slot, const char *text) {
  free(*slot);
  *slot = text && text[0] ? strdup(text) : NULL;
}

static window *text_window(const wayland *x) { return x->text_window ? x->text_window : x->main; }

void rwi_text_event(wayland *x) {
  rwi_wl *w = &x->wl;
  rw_ui *ui = text_window(x)->shell.ui;
  switch (w->event) {
  case ON_TEXT_ENTER:
  case ON_TEXT_LEAVE:
    x->text_entered = w->event == ON_TEXT_ENTER;
    x->text_session = 0u; /* everything has to be told again */
    rw_ui_compose(ui, "", 0);
    x->text_window = x->text_entered ? rwi_window_of(x, rwi_wl_uint(w)) : NULL;
    break;
  case ON_TEXT_PREEDIT:
    replace_text(&x->preedit, rwi_wl_string(w));
    x->preedit_cursor = rwi_wl_int(w);
    break;
  case ON_TEXT_COMMIT:
    replace_text(&x->commit, rwi_wl_string(w));
    break;
  case ON_TEXT_DELETE:
    x->delete_before = rwi_wl_int(w);
    x->delete_after = rwi_wl_int(w);
    break;
  case ON_TEXT_DONE:
    if (x->text_session) {
      rw_ui_erase(ui, x->delete_before, x->delete_after);
      if (x->commit)
        rw_ui_text(ui, x->commit);
      rw_ui_compose(ui, x->preedit ? x->preedit : "", x->preedit_cursor);
      x->text_changed_by_method = true;
    }
    replace_text(&x->preedit, NULL);
    replace_text(&x->commit, NULL);
    x->preedit_cursor = x->delete_before = x->delete_after = 0;
    break;
  default:
    break;
  }
}

void rwi_text_update(wayland *x) {
  enum { HIDDEN = 0x40, SENSITIVE = 0x80, MULTILINE = 0x200, NORMAL = 0, PASSWORD = 8 };
  rwi_wl *w = &x->wl;
  const window *v = text_window(x);
  rw_ui *ui = v->shell.ui;
  uint32_t session = rw_ui_text_session(ui);
  bool fresh = session != x->text_session;
  rw_rect caret = rwi_shell_caret(&v->shell);
  int at, anchor;
  const char *text;

  if (!x->text_input || !x->text_entered || (!session && !fresh))
    return;
  x->text_session = session;
  if (!session) {
    rwi_wl_send(w, x->text_input, TEXT_INPUT_DISABLE, "");
    rwi_wl_send(w, x->text_input, TEXT_INPUT_COMMIT, "");
    return;
  }
  text = rw_ui_get_surrounding(ui, &at, &anchor);
  if (!fresh && memcmp(&caret, &x->text_caret, sizeof(caret)) == 0 && at == x->surrounding_caret &&
      anchor == x->surrounding_anchor && strcmp(text, x->surrounding ? x->surrounding : "") == 0)
    return;
  if (fresh) {
    unsigned flags = rw_ui_text_flags(ui);
    bool secret = (flags & RW_TEXT_SECRET) != 0u;
    rwi_wl_send(w, x->text_input, TEXT_INPUT_ENABLE, "");
    rwi_wl_send(w, x->text_input, TEXT_INPUT_SET_CONTENT_TYPE, "uu",
                (secret ? HIDDEN | SENSITIVE : 0) | (flags & RW_TEXT_LINES ? MULTILINE : 0),
                secret ? PASSWORD : NORMAL);
  }
  replace_text(&x->surrounding, text);
  x->surrounding_caret = at;
  x->surrounding_anchor = anchor;
  x->text_caret = caret;
  if (!(rw_ui_text_flags(ui) & RW_TEXT_SECRET)) {
    rwi_wl_send(w, x->text_input, TEXT_INPUT_SET_SURROUNDING_TEXT, "suu", text, at, anchor);
    rwi_wl_send(w, x->text_input, TEXT_INPUT_SET_TEXT_CHANGE_CAUSE, "u",
                x->text_changed_by_method ? 0u : 1u);
  }
  rwi_wl_send(w, x->text_input, TEXT_INPUT_SET_CURSOR_RECTANGLE, "uuuu", caret.x * 120 / v->scale,
              caret.y * 120 / v->scale, (caret.w * 120 + v->scale - 1) / v->scale,
              (caret.h * 120 + v->scale - 1) / v->scale);
  rwi_wl_send(w, x->text_input, TEXT_INPUT_COMMIT, "");
  x->text_changed_by_method = false;
}

rw_clipboard rwi_clipboard(wayland *x) {
  return (rw_clipboard){x, clipboard_write, clipboard_read};
}
