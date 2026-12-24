/* The window of the view, more windows, and file dialogs. All this only takes down what the view
 * wants; the shell, or another host, does it. */
#include "window.h"
#include "internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *copy_of(const char *s) {
  size_t size = s ? strlen(s) + 1u : 0u;
  char *copy = s ? rwi_alloc(size) : NULL;
  if (copy)
    memcpy(copy, s, size);
  return copy;
}

static bool same(const char *a, const char *b) { return a && b ? strcmp(a, b) == 0 : a == b; }

static void replace(char **at, const char *s) {
  if (!same(*at, s)) {
    char *copy = copy_of(s);
    free(*at);
    *at = copy;
  }
}

/* ---- This window ---- */

/* What is said in a dialog that stands for another window is not about this one. */
void rw_set_title(rw_ui *ui, const char *title) {
  if (!ui->inner.on)
    replace(&ui->title, title);
}
void rw_set_icon(rw_ui *ui, const rw_image *icon) {
  if (!ui->inner.on)
    ui->icon = icon;
}
void rw_set_fullscreen(rw_ui *ui, bool on) {
  if (!ui->inner.on)
    ui->fullscreen_wanted = on;
}
bool rw_is_fullscreen(const rw_ui *ui) { return ui->fullscreen && !ui->inner.on; }

const char *rw_ui_get_title(const rw_ui *ui) { return ui->title; }
const rw_image *rw_ui_get_icon(const rw_ui *ui) { return ui->icon; }
bool rw_ui_wants_fullscreen(const rw_ui *ui) { return ui->fullscreen_wanted; }
void rw_ui_set_fullscreen(rw_ui *ui, bool on) {
  ui->fullscreen_wanted = on;
  if (ui->fullscreen != on)
    rw_ui_invalidate(ui);
  ui->fullscreen = on;
}

void rw_ui_request_close(rw_ui *ui) { rwi_push_event(ui, RWI_EV_CLOSE, 0, 0); }

bool rw_close_requested(rw_ui *ui) {
  if (ui->inner.on) {
    ui->inner.asked = true;
    return ui->inner.closing;
  }
  ui->close_asked = true;
  return ui->in.close;
}

void rw_quit(rw_ui *ui) {
  if (ui->inner.on)
    ui->inner.quit = true;
  else
    ui->quit = true;
}

void rwi_ui_block(rw_ui *ui, bool on) {
  if (on && !ui->blocked) { /* nobody will tell what happens to the pointer and the keys */
    rw_ui_pointer_cancel(ui);
    rw_ui_pointer_leave(ui);
    rw_ui_keys_up(ui);
  }
  ui->blocked = on;
}

bool rwi_is_blocked(const rw_ui *ui, const rwi_event *e) {
  if (!ui->blocked)
    return false;
  switch (e->type) {
  case RWI_EV_CANCEL:
  case RWI_EV_LEAVE:
  case RWI_EV_KEYS_UP:
  case RWI_EV_MODS:
  case RWI_EV_DRAG_LEAVE:
  case RWI_EV_FILES:
    return false;
  case RWI_EV_KEY_STATE:
    return e->down;
  default:
    return true;
  }
}

uint32_t rwi_ui_handled(const rw_ui *ui) { return ui->handled; }

/* ---- More windows ---- */

void rwi_ui_set_windows(rw_ui *ui, bool on) { ui->has_windows = on; }

int rwi_ui_windows(const rw_ui *ui, const rwi_window **at) {
  *at = ui->windows.at;
  return ui->windows.count;
}

static rwi_window *find(const rw_ui *ui, rw_id id, uint32_t number) {
  for (int i = 0; i < ui->windows.count; ++i) {
    rwi_window *w = &ui->windows.at[i];
    if (id ? w->id == id : w->number == number)
      return w;
  }
  return NULL;
}

const rwi_window *rwi_ui_window(const rw_ui *ui, uint32_t number) { return find(ui, 0u, number); }

void rwi_ui_window_closed(rw_ui *ui, uint32_t number) {
  rwi_window *w = find(ui, 0u, number);
  if (!w)
    return;
  w->closed = true;
  ++ui->handled; /* the view will change its state */
  rw_ui_invalidate(ui);
}

static void forget(rw_ui *ui, rwi_window *w) {
  free((char *)w->opts.title);
  *w = ui->windows.at[--ui->windows.count];
}

void rwi_windows_sweep(rw_ui *ui) {
  for (int i = ui->windows.count - 1; i >= 0; --i) {
    if (ui->windows.at[i].pass != ui->pass)
      forget(ui, &ui->windows.at[i]);
  }
}

void rwi_windows_free(rw_ui *ui) {
  while (ui->windows.count > 0)
    forget(ui, &ui->windows.at[0]);
  free(ui->windows.at);
  free(ui->title);
  free(ui->files.data);
  free((char *)ui->files.opts.title);
  free((char *)ui->files.opts.folder);
  free((char *)ui->files.opts.name);
  free((char *)ui->files.opts.types);
}

/* There is only one window, so it is a dialog. */
static void inside(rw_ui *ui, const char *id, bool *open, const rw_window_opts *opts) {
  const rwi_inner outer = ui->inner;
  char title[160];
  bool stay = true;
  snprintf(title, sizeof(title), "%.120s###window", opts->title ? opts->title : "");
  rw_push_id(ui, id);
  rw_width(ui, opts->width);
  if (rw_modal_begin(ui, title, &stay)) {
    ui->inner = (rwi_inner){.on = true, .closing = !stay};
    opts->view(ui, opts->user);
    if (ui->inner.quit || (!stay && !ui->inner.asked)) {
      *open = false;
      ui->again = true;
    }
    ui->inner = outer;
    rw_modal_end(ui);
  }
  rw_pop_id(ui);
}

void rw_window(rw_ui *ui, const char *id, bool *open, rw_window_opts opts) {
  rw_id key;
  rwi_window *w;
  char *title;
  opts.width = opts.width > 0 ? opts.width : 480;
  opts.height = opts.height > 0 ? opts.height : 360;
  opts.min_width = opts.min_width > 0 ? opts.min_width : 160;
  opts.min_height = opts.min_height > 0 ? opts.min_height : 120;
  if (!*open || !opts.view)
    return;
  if (!ui->has_windows) {
    inside(ui, id, open, &opts);
    return;
  }
  key = rw_make_id(ui, id);
  w = find(ui, key, 0u);
  if (w && w->closed) {
    forget(ui, w);
    *open = false;
    ui->again = true;
    return;
  }
  if (!w) {
    w = RWI_PUSH(ui->windows);
    memset(w, 0, sizeof(*w));
    w->id = key;
    w->number = ++ui->window_number;
  }
  title = (char *)w->opts.title;
  replace(&title, opts.title);
  w->opts = opts;
  w->opts.title = title;
  w->pass = ui->pass;
}

/* ---- File dialogs ---- */

static rw_id name_id(const char *name) {
  uint32_t h = 2166136261u;
  for (; *name; ++name)
    h = (h ^ (unsigned char)*name) * 16777619u;
  return h | 1u;
}

void rw_ui_set_file_dialogs(rw_ui *ui, bool on) { ui->files.possible = on; }

bool rw_file_dialog(rw_ui *ui, const char *id, rw_file_opts opts) {
  rwi_files *f = &ui->files;
  char *title = (char *)f->opts.title, *folder = (char *)f->opts.folder;
  char *name = (char *)f->opts.name, *types = (char *)f->opts.types;
  if (!f->possible || f->open)
    return false;
  replace(&title, opts.title);
  replace(&folder, opts.folder);
  replace(&name, opts.name);
  replace(&types, opts.types);
  f->opts = (rw_file_opts){opts.mode, title, folder, name, types};
  f->id = name_id(id);
  f->open = f->requested = true;
  return true;
}

const rw_file_opts *rw_ui_file_request(rw_ui *ui) {
  bool requested = ui->files.requested;
  ui->files.requested = false;
  return requested ? &ui->files.opts : NULL;
}

void rw_ui_files_chosen(rw_ui *ui, const char *paths, size_t size) {
  rwi_event *e = rwi_push_event(ui, RWI_EV_FILES, 0, 0);
  if (size == 0u)
    return;
  e->long_text = rwi_alloc(size + 1u);
  memcpy(e->long_text, paths, size);
  e->size = size;
}

bool rwi_files_chosen(rw_ui *ui, rwi_event *e) {
  rwi_files *f = &ui->files;
  f->open = false;
  free(f->data);
  f->data = e->long_text;
  f->size = e->size;
  e->long_text = NULL;
  ui->in.files = f->size > 0u ? f->id : 0u;
  return ui->in.files != 0u;
}

const char *rw_chosen_file(rw_ui *ui, const char *id, const char *previous) {
  const rwi_files *f = &ui->files;
  const char *next = previous ? previous + strlen(previous) + 1u : f->data;
  if (ui->in.files != name_id(id))
    return NULL;
  ui->again = true; /* the view will change its state */
  return next < f->data + f->size ? next : NULL;
}
