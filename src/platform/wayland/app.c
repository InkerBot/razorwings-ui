/* Connection, window and main loop. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE 1
#endif

#include "client.h"

#include <dlfcn.h>
#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <unistd.h>

/* A window that cannot be seen is not asked for new pictures; its view runs this often. */
#define HIDDEN_INTERVAL_MS 100u
#define DIALOGS 8 /* open at the same time, that can wake us */

static bool load(xkb_api *api) {
  api->lib = dlopen("libxkbcommon.so.0", RTLD_LAZY);
  if (!api->lib)
    return false;
#define F(type, name, parameters)                                                                  \
  *(void **)&api->name = dlsym(api->lib, "xkb_" #name);                                            \
  if (!api->name)                                                                                  \
    return false;
  XKB_FUNCTIONS(F)
#undef F
  return true;
}

/* ---- Globals and seats ---- */

/* A pointer, keyboard or finger that has come or gone. */
static void update_device(wayland *x, uint32_t *device, bool present, rwi_wl_type type, int get,
                          int release) {
  if (present && !*device) {
    *device = rwi_wl_new(&x->wl, type);
    rwi_wl_send(&x->wl, x->seat, get, "u", *device);
  } else if (!present && *device) {
    if (x->seat_version >= 3u)
      rwi_wl_destroy(&x->wl, *device, release);
    *device = 0u;
  }
}

static void seat_capabilities(wayland *x, uint32_t has) {
  if (!(has & 1u))
    rwi_pointer_leave(x);
  if (!(has & 1u) && x->shape_device) {
    rwi_wl_destroy(&x->wl, x->shape_device, 0);
    x->shape_device = 0u;
  }
  update_device(x, &x->pointer, has & 1u, WL_POINTER, WL_SEAT_GET_POINTER, WL_POINTER_RELEASE);
  update_device(x, &x->keyboard, has & 2u, WL_KEYBOARD, WL_SEAT_GET_KEYBOARD, WL_KEYBOARD_RELEASE);
  update_device(x, &x->touch, has & 4u, WL_TOUCH, WL_SEAT_GET_TOUCH, WL_TOUCH_RELEASE);
  if (x->pointer && x->cursor_manager && !x->shape_device) {
    x->shape_device = rwi_wl_new(&x->wl, CURSOR_SHAPE_DEVICE);
    rwi_wl_send(&x->wl, x->cursor_manager, CURSOR_SHAPE_MANAGER_GET_POINTER, "uu", x->shape_device,
                x->pointer);
  }
  if (!x->keyboard)
    x->repeat_at = 0u;
}

uint32_t rwi_bind(wayland *x, uint32_t name, const char *interface, uint32_t version,
                  rwi_wl_type type) {
  uint32_t id = rwi_wl_new(&x->wl, type);
  rwi_wl_send(&x->wl, x->registry, WL_REGISTRY_BIND, "usuu", name, interface, version, id);
  return id;
}

static void add_global(wayland *x, uint32_t name, const char *interface, uint32_t version) {
  const struct {
    const char *interface;
    uint32_t *id;
    rwi_wl_type type;
    uint32_t at_least, at_most;
  } known[] = {
      {"wl_compositor", &x->compositor, WL_COMPOSITOR, 4, 6},
      {"wl_subcompositor", &x->subcompositor, WL_SUBCOMPOSITOR, 1, 1},
      {"wl_shm", &x->shm, WL_SHM, 1, 1},
      {"xdg_wm_base", &x->wm_base, XDG_WM_BASE, 1, 5},
      {"wl_seat", &x->seat, WL_SEAT, 1, 8},
      {"wl_data_device_manager", &x->data_manager, WL_DATA_DEVICE_MANAGER, 1, 3},
      {"zxdg_decoration_manager_v1", &x->decoration_manager, DECORATION_MANAGER, 1, 1},
      {"wp_viewporter", &x->viewporter, VIEWPORTER, 1, 1},
      {"wp_fractional_scale_manager_v1", &x->scale_manager, FRACTIONAL_SCALE_MANAGER, 1, 1},
      {"wp_cursor_shape_manager_v1", &x->cursor_manager, CURSOR_SHAPE_MANAGER, 1, 1},
      {"zwp_text_input_manager_v3", &x->text_manager, TEXT_INPUT_MANAGER, 1, 1},
      {"xdg_toplevel_icon_manager_v1", &x->icon_manager, ICON_MANAGER, 1, 1},
      {"zxdg_exporter_v2", &x->exporter, XDG_EXPORTER, 1, 1}};

  for (size_t i = 0u; i < sizeof(known) / sizeof(known[0]); ++i) {
    if (strcmp(interface, known[i].interface) == 0 && *known[i].id == 0u &&
        version >= known[i].at_least) {
      version = version < known[i].at_most ? version : known[i].at_most;
      *known[i].id = rwi_bind(x, name, interface, version, known[i].type);
      if (known[i].id == &x->seat)
        x->seat_version = version;
      if (known[i].id == &x->data_manager)
        x->data_version = version;
      return;
    }
  }
  if (strcmp(interface, "zwp_linux_dmabuf_v1") == 0) {
    x->dmabuf_name = name;
    x->dmabuf_version = version;
  }
  for (int i = 0; i < OUTPUTS && version >= 2u && strcmp(interface, "wl_output") == 0; ++i) {
    output *o = &x->outputs[i];
    if (o->id == 0u) {
      *o = (output){name, rwi_bind(x, name, interface, version < 4u ? version : 4u, WL_OUTPUT), 1};
      return;
    }
  }
}

/* Without fractional scaling: the largest scale of the screens that show the window. */
static void scale_from_outputs(window *v) {
  const wayland *x = v->x;
  int scale = 0;
  if (v->fractional_scale || v->scale_known)
    return;
  for (int i = 0; i < OUTPUTS; ++i) {
    if (x->outputs[i].id && v->on_output[i] && x->outputs[i].scale > scale)
      scale = x->outputs[i].scale;
  }
  if (scale > 0)
    v->scale = scale * 120;
}

static void remove_output(wayland *x, uint32_t name) {
  for (int i = 0; i < OUTPUTS; ++i) {
    if (!x->outputs[i].id || x->outputs[i].name != name)
      continue;
    x->wl.types[x->outputs[i].id] |= 0x80u; /* older versions cannot release it */
    memset(&x->outputs[i], 0, sizeof(x->outputs[i]));
    for (window *v = x->main; v; v = next_window(v))
      v->on_output[i] = false;
  }
}

static int output_of(const wayland *x, uint32_t id) {
  for (int i = 0; i < OUTPUTS; ++i) {
    if (id && x->outputs[i].id == id)
      return i;
  }
  return -1;
}

/* ---- Window ---- */

window *rwi_window_of(const wayland *x, uint32_t surface) {
  for (window *v = surface ? x->main : NULL; v; v = next_window(v)) {
    if (surface == v->surface || surface == v->bar)
      return v;
    for (int i = 0; i < 4; ++i) {
      if (surface == v->edges[i])
        return v;
    }
  }
  return NULL;
}

static void set_title(void *ctx, rwi_shell *s, const char *title) {
  wayland *x = ctx;
  window *v = (window *)(void *)s;
  rwi_wl_send(&x->wl, v->toplevel, XDG_TOPLEVEL_SET_TITLE, "s", title);
  v->bar_dirty = true;
}

/* An icon for which there is no protocol is the one of the .desktop file with the name of the
 * program. */
static void set_icon(void *ctx, rwi_shell *s, const rw_image *icon) {
  enum { SIZE = 128 };
  wayland *x = ctx;
  window *v = (window *)(void *)s;
  buffer *b = &v->icon_buffer;
  uint32_t id = 0u;
  if (!x->icon_manager)
    return;
  rwi_buffer_free(x, b); /* what is in it must not change */
  if (icon && rwi_buffer_resize(x, b, SIZE, SIZE, true)) {
    rwi_shell_scale_icon(icon, b->pixels, SIZE);
    for (int i = 0; i < SIZE * SIZE; ++i) { /* premultiplied */
      uint32_t c = b->pixels[i], a = c >> 24;
      b->pixels[i] = a << 24 | (c >> 16 & 0xffu) * a / 255u << 16 |
                     (c >> 8 & 0xffu) * a / 255u << 8 | (c & 0xffu) * a / 255u;
    }
    id = rwi_wl_new(&x->wl, TOPLEVEL_ICON);
    rwi_wl_send(&x->wl, x->icon_manager, ICON_MANAGER_CREATE_ICON, "u", id);
    rwi_wl_send(&x->wl, id, TOPLEVEL_ICON_ADD_BUFFER, "uu", b->id, 1u);
  }
  rwi_wl_send(&x->wl, x->icon_manager, ICON_MANAGER_SET_ICON, "uu", v->toplevel, id);
  rwi_wl_destroy(&x->wl, id, 0);
}

static void set_fullscreen(void *ctx, rwi_shell *s, bool on) {
  wayland *x = ctx;
  const window *v = (window *)(void *)s;
  if (on)
    rwi_wl_send(&x->wl, v->toplevel, XDG_TOPLEVEL_SET_FULLSCREEN, "u", 0u);
  else
    rwi_wl_send(&x->wl, v->toplevel, XDG_TOPLEVEL_UNSET_FULLSCREEN, "");
}

/* The portal shows the dialog above the window if it knows its name. */
static void ask_files(void *ctx, rwi_shell *s, const rw_file_opts *opts) {
  wayland *x = ctx;
  window *v = (window *)(void *)s;
  char parent[256] = "";
  if (x->exporter) {
    uint32_t id = rwi_wl_new(&x->wl, XDG_EXPORTED);
    rwi_wl_send(&x->wl, x->exporter, XDG_EXPORTER_EXPORT_TOPLEVEL, "uu", id, v->surface);
    rwi_round_trip(x);
    if (x->exported)
      snprintf(parent, sizeof(parent), "wayland:%s", x->exported);
    v->exported = id; /* until the dialog is over */
  }
  free(x->exported);
  x->exported = NULL;
  v->dialog = rwi_dialog_open(opts, parent);
  if (!v->dialog)
    rw_ui_files_chosen(s->ui, NULL, 0u);
}

static void update_dialog(window *v) {
  const char *files;
  size_t size;
  if (!v->dialog || !rwi_dialog_poll(v->dialog, &files, &size))
    return;
  rw_ui_files_chosen(v->shell.ui, files, size);
  rwi_dialog_close(v->dialog);
  v->dialog = NULL;
  rwi_wl_destroy(&v->x->wl, v->exported, 0);
  v->exported = 0u;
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
  wayland *x = ctx;
  window *v = calloc(1u, sizeof(*v));
  rwi_wl *w = &x->wl;
  float env = rwi_scale_from_env();
  const rw_app *app;

  if (!v)
    return NULL;
  v->x = x;
  v->scale = owner ? ((window *)(void *)owner)->scale : 120;
  v->can_maximize = v->can_minimize = v->can_menu = true;
  rwi_shell_start(&v->shell, given, owner, &platform, x, rwi_wake, &x->wake);
  rw_ui_set_clipboard(v->shell.ui, rwi_clipboard(x));
  if (!owner)
    x->main = v;
  app = &v->shell.app;

  v->floating_w = (int)((float)app->width * (env > 0.0f ? env : 1.0f));
  v->floating_h = (int)((float)app->height * (env > 0.0f ? env : 1.0f));
  v->surface = rwi_surface_create(x);
  v->xdg_surface = rwi_wl_new(w, XDG_SURFACE);
  rwi_wl_send(w, x->wm_base, XDG_WM_BASE_GET_XDG_SURFACE, "uu", v->xdg_surface, v->surface);
  v->toplevel = rwi_wl_new(w, XDG_TOPLEVEL);
  rwi_wl_send(w, v->xdg_surface, XDG_SURFACE_GET_TOPLEVEL, "u", v->toplevel);
  rwi_wl_send(w, v->toplevel, XDG_TOPLEVEL_SET_TITLE, "s", v->shell.title);
  rwi_wl_send(w, v->toplevel, XDG_TOPLEVEL_SET_APP_ID, "s", program_invocation_short_name);
  if (modal) /* the rest is up to us */
    rwi_wl_send(w, v->toplevel, XDG_TOPLEVEL_SET_PARENT, "u", ((window *)(void *)owner)->toplevel);
  if (rw_ui_wants_fullscreen(v->shell.ui)) {
    v->shell.fullscreen = true;
    set_fullscreen(x, &v->shell, true);
  }

  if (x->decoration_manager) { /* we ask, the compositor decides: see ON_DECORATION_MODE */
    v->decoration = rwi_wl_new(w, DECORATION);
    rwi_wl_send(w, x->decoration_manager, DECORATION_MANAGER_GET_DECORATION, "uu", v->decoration,
                v->toplevel);
    rwi_wl_send(w, v->decoration, DECORATION_SET_MODE, "u", 2u);
  } else {
    v->framed = true;
  }
  if (x->scale_manager && x->viewporter) {
    v->fractional_scale = rwi_wl_new(w, FRACTIONAL_SCALE);
    rwi_wl_send(w, x->scale_manager, FRACTIONAL_SCALE_MANAGER_GET_SCALE, "uu", v->fractional_scale,
                v->surface);
    v->viewport = rwi_surface_attach_viewport(x, v->surface);
  }
  rwi_surface_commit(x, v->surface); /* the first configuration is the answer */
  return &v->shell;
}

/* In the order that the protocol asks for: what belongs to something goes before it. */
static void close_window(void *ctx, rwi_shell *s) {
  wayland *x = ctx;
  window *v = (window *)(void *)s;
  rwi_wl *w = &x->wl;

  if (x->pointed == v)
    rwi_pointer_leave(x);
  if (x->touched == v) {
    x->touched = NULL;
    x->finger = -1;
  }
  if (x->focused == v) {
    x->focused = NULL;
    x->repeat_at = 0u;
  }
  if (x->text_window == v) {
    x->text_window = NULL;
    x->text_entered = false;
  }
  if (x->drag_over == v)
    x->drag_over = NULL;

  rwi_dialog_close(v->dialog);
  rwi_shell_stop(&v->shell); /* closes other windows if this is the main one */
  rwi_wl_destroy(w, v->exported, 0);
  rwi_wl_destroy(w, v->fractional_scale, 0);
  rwi_wl_destroy(w, v->viewport, 0);
  rwi_wl_destroy(w, v->decoration, 0);
  for (int i = 0; i < 4; ++i) {
    rwi_wl_destroy(w, v->edge_viewports[i], 0);
    rwi_wl_destroy(w, v->edge_subsurfaces[i], 0);
    rwi_wl_destroy(w, v->edges[i], 0);
  }
  rwi_wl_destroy(w, v->bar_viewport, 0);
  rwi_wl_destroy(w, v->bar_subsurface, 0);
  rwi_wl_destroy(w, v->bar, 0);
  rwi_wl_destroy(w, v->toplevel, 0);
  rwi_wl_destroy(w, v->xdg_surface, 0);
  rwi_wl_destroy(w, v->surface, 0);
  if (v->frame) /* has no destructor; the compositor frees it with the surface */
    w->types[v->frame] |= 0x80u;
  for (int i = 0; i < BUFFERS; ++i)
    rwi_buffer_free(x, &v->buffers[i]);
  for (int i = 0; i < 2; ++i)
    rwi_buffer_free(x, &v->bar_buffers[i]);
  rwi_buffer_free(x, &v->edge_buffer);
  rwi_buffer_free(x, &v->icon_buffer);
  if (x->main == v)
    x->main = NULL;
  free(v);
}

static void toplevel_configure(window *v) {
  rwi_wl *w = &v->x->wl;
  enum { MAXIMIZED = 1, FULLSCREEN = 2, ACTIVATED = 4, TILED_LEFT = 5, TILED_BOTTOM = 8 };
  const uint32_t *states;
  int count;
  v->wanted_w = rwi_wl_int(w);
  v->wanted_h = rwi_wl_int(w);
  states = rwi_wl_array(w, &count);
  v->maximized = v->fullscreen = v->tiled = v->activated = false;
  for (int i = 0; i < count; ++i) {
    v->maximized = v->maximized || states[i] == MAXIMIZED;
    v->fullscreen = v->fullscreen || states[i] == FULLSCREEN;
    v->activated = v->activated || states[i] == ACTIVATED;
    v->tiled = v->tiled || (states[i] >= TILED_LEFT && states[i] <= TILED_BOTTOM);
  }
  rwi_shell_fullscreen(&v->shell, v->fullscreen);
}

static int smaller(int a, int b) { return b > 0 && b < a ? b : a; }

/* The configuration is complete. */
static void configure(window *v, uint32_t serial) {
  float unit = ui_scale(v) * 120.0f / (float)v->scale; /* differs from 1 only with RW_UI_SCALE */
  int bar;
  if (v->framed)
    rwi_frame_create(v);
  v->framed = v->framed && v->bar;
  bar = bar_height(v);
  v->configured = serial;
  if (v->wanted_w > 0 && v->wanted_h > 0) {
    v->width = v->wanted_w;
    v->height = v->wanted_h - bar;
  } else {
    v->width = smaller(v->floating_w, v->bounds_w);
    v->height = smaller(v->floating_h, v->bounds_h - bar);
  }
  v->width = v->width > 1 ? v->width : 1;
  v->height = v->height > 1 ? v->height : 1;
  if (!v->maximized && !v->fullscreen && !v->tiled) {
    v->floating_w = v->width;
    v->floating_h = v->height;
  }
  rwi_wl_send(&v->x->wl, v->toplevel, XDG_TOPLEVEL_SET_MIN_SIZE, "uu",
              (int)((float)v->shell.app.min_width * unit),
              (int)((float)v->shell.app.min_height * unit) + bar);
  v->bar_dirty = v->visible = true;
}

/* Size and frame of the surface, for the next commit. */
static void update_geometry(window *v) {
  wayland *x = v->x;
  int bar = bar_height(v);
  if (v->width == v->shown_w && v->height == v->shown_h && v->scale == v->shown_scale &&
      bar == v->shown_bar)
    return;
  if (v->viewport)
    rwi_viewport_set_size(x, v->viewport, v->width, v->height);
  else
    rwi_wl_send(&x->wl, v->surface, WL_SURFACE_SET_BUFFER_SCALE, "u", v->scale / 120);
  rwi_wl_send(&x->wl, v->xdg_surface, XDG_SURFACE_SET_WINDOW_GEOMETRY, "uuuu", 0u, -bar, v->width,
              v->height + bar);
  if (bar == 0 && v->shown_bar > 0) {
    rwi_surface_attach(x, v->bar, NULL);
    rwi_surface_commit(x, v->bar);
  }
  v->bar_dirty = true;
  v->shown_w = v->width;
  v->shown_h = v->height;
  v->shown_scale = v->scale;
  v->shown_bar = bar;
}

/* Brings the window up to date. The content has to wait until the compositor wants a new picture
 * and there is a buffer to paint it into. */
static void present(window *v) {
  wayland *x = v->x;
  int w = to_pixels(v, v->width), h = to_pixels(v, v->height), n = 0;
  bool again = v->configured != 0u || (v->bar_dirty && bar_height(v) > 0), resized;
  const rw_rect *dirty = NULL;
  buffer *b = NULL;

  if (v->dirty && (!v->frame || v->configured)) {
    b = rwi_buffer_find(v->buffers, BUFFERS, w, h);
    if (!b)
      return;
    if (v->shell.display && rwi_dmabuf_paint(v, b, w, h, &dirty, &n))
      v->dirty = false;
    else
      n = 0;
  }
  if (v->dirty && b) {
    if (!rwi_buffer_resize(x, b, w, h, false))
      return;
    n = rw_ui_damage_rects(v->shell.ui, &dirty);
    for (int i = 0; i < n; ++i) {
      for (int k = 0; k < BUFFERS; ++k)
        rwi_buffer_stale(&v->buffers[k], dirty[i]);
    }
    for (int i = 0; i < b->stale_count && n > 0; ++i)
      rw_ui_paint_rect(v->shell.ui, b->pixels, w, RW_PIXEL_BGRX, b->stale[i]);
    v->dirty = false;
  }
  if (n == 0 && !again)
    return;
  if (v->configured)
    rwi_wl_send(&x->wl, v->xdg_surface, XDG_SURFACE_ACK_CONFIGURE, "u", v->configured);
  resized = v->width != v->shown_w || v->height != v->shown_h || bar_height(v) != v->shown_bar;
  update_geometry(v);
  if (bar_height(v) > 0 && v->bar_dirty)
    rwi_frame_show_bar(v);
  if (resized || v->configured)
    rwi_frame_show_edges(v);
  if (n > 0) {
    b->stale_count = 0;
    rwi_surface_attach(x, v->surface, b);
    for (int i = 0; i < n; ++i)
      rwi_surface_damage(x, v->surface, dirty[i]);
    if (!v->frame) {
      v->frame = rwi_wl_new(&x->wl, WL_CALLBACK);
      rwi_wl_send(&x->wl, v->surface, WL_SURFACE_FRAME, "u", v->frame);
    }
  }
  rwi_surface_commit(x, v->surface);
  v->configured = 0u;
}

/* ---- Events ---- */

static void release_buffer(wayland *x, uint32_t id) {
  for (window *v = x->main; v; v = next_window(v)) {
    for (int i = 0; i < BUFFERS; ++i) {
      if (v->buffers[i].id == id)
        v->buffers[i].busy = false;
    }
    for (int i = 0; i < 2; ++i) {
      if (v->bar_buffers[i].id == id)
        v->bar_buffers[i].busy = false;
    }
  }
}

/* The window that an object belongs to, or NULL. */
static window *window_with(const wayland *x, uint32_t object) {
  window *v = object ? x->main : NULL;
  while (v && object != v->surface && object != v->xdg_surface && object != v->toplevel &&
         object != v->decoration && object != v->fractional_scale && object != v->frame)
    v = next_window(v);
  return v;
}

/* What happens to a window. */
static void handle_window(window *v) {
  wayland *x = v->x;
  rwi_wl *w = &x->wl;
  switch (w->event) {
  case ON_CALLBACK_DONE:
    v->frame = 0u;
    break;
  case ON_SURFACE_ENTER:
  case ON_SURFACE_LEAVE: {
    int i = output_of(x, rwi_wl_uint(w));
    if (i >= 0)
      v->on_output[i] = w->event == ON_SURFACE_ENTER;
    scale_from_outputs(v);
    break;
  }
  case ON_SURFACE_PREFERRED_SCALE:
    if (!v->fractional_scale) {
      int scale = rwi_wl_int(w);
      v->scale = (scale > 1 ? scale : 1) * 120;
      v->scale_known = true;
    }
    break;
  case ON_FRACTIONAL_SCALE: {
    int scale = rwi_wl_int(w);
    v->scale = scale >= 30 ? scale : 120;
    break;
  }
  case ON_TOPLEVEL_CONFIGURE:
    toplevel_configure(v);
    break;
  case ON_TOPLEVEL_BOUNDS:
    v->bounds_w = rwi_wl_int(w);
    v->bounds_h = rwi_wl_int(w);
    break;
  case ON_TOPLEVEL_CAPABILITIES: {
    int count;
    const uint32_t *has = rwi_wl_array(w, &count);
    v->can_menu = v->can_maximize = v->can_minimize = false;
    for (int i = 0; i < count; ++i) {
      v->can_menu = v->can_menu || has[i] == 1u;
      v->can_maximize = v->can_maximize || has[i] == 2u;
      v->can_minimize = v->can_minimize || has[i] == 4u;
    }
    break;
  }
  case ON_TOPLEVEL_CLOSE:
    rw_ui_request_close(v->shell.ui);
    break;
  case ON_DECORATION_MODE:
    v->framed = rwi_wl_uint(w) == 1u;
    break;
  case ON_CONFIGURE:
    configure(v, rwi_wl_uint(w));
    break;
  default:
    break;
  }
}

static void handle(wayland *x) {
  rwi_wl *w = &x->wl;
  window *v = window_with(x, w->object);
  switch (w->event) {
  case ON_GLOBAL: {
    uint32_t name = rwi_wl_uint(w);
    const char *interface = rwi_wl_string(w);
    add_global(x, name, interface, rwi_wl_uint(w));
    break;
  }
  case ON_GLOBAL_REMOVE:
    remove_output(x, rwi_wl_uint(w));
    break;
  case ON_CALLBACK_DONE: /* the compositor frees the number by itself */
    if (w->object == x->sync)
      x->sync = 0u;
    else if (v)
      handle_window(v);
    break;
  case ON_BUFFER_RELEASE:
    release_buffer(x, w->object);
    break;
  case ON_OUTPUT_SCALE: {
    int i = output_of(x, w->object);
    if (i >= 0)
      x->outputs[i].scale = rwi_wl_int(w);
    for (v = x->main; v; v = next_window(v))
      scale_from_outputs(v);
    break;
  }
  case ON_SEAT_CAPABILITIES:
    seat_capabilities(x, rwi_wl_uint(w));
    break;
  case ON_PING:
    rwi_wl_send(w, x->wm_base, XDG_WM_BASE_PONG, "u", rwi_wl_uint(w));
    break;
  case ON_EXPORTED:
    free(x->exported);
    x->exported = strdup(rwi_wl_string(w));
    break;
  default:
    switch (w->event >> 8) {
    case WL_SURFACE:
    case XDG_SURFACE:
    case XDG_TOPLEVEL:
    case DECORATION:
    case FRACTIONAL_SCALE:
      if (v)
        handle_window(v);
      break;
    case WL_POINTER:
      rwi_pointer_event(x);
      break;
    case WL_TOUCH:
      rwi_touch_event(x);
      break;
    case WL_KEYBOARD:
      rwi_keyboard_event(x);
      break;
    case WL_DATA_DEVICE:
    case WL_DATA_OFFER:
    case WL_DATA_SOURCE:
      rwi_data_event(x);
      break;
    case TEXT_INPUT:
      rwi_text_event(x);
      break;
    case WL_DMABUF:
    case WL_DMABUF_FEEDBACK:
    case WL_DMABUF_PARAMS:
      rwi_dmabuf_event(x);
      break;
    default:
      break;
    }
  }
}

static void wait_for_events(wayland *x, int timeout_ms) {
  struct pollfd p[2 + DIALOGS] = {{x->wl.fd, POLLIN, 0}, {x->wake, POLLIN, 0}};
  nfds_t count = 2u;
  for (const window *v = x->main; v && count < 2u + DIALOGS; v = next_window(v)) {
    if (v->dialog)
      p[count++] = (struct pollfd){rwi_dialog_fd(v->dialog), POLLIN, 0};
  }
  rwi_wl_flush(&x->wl);
  if (x->wl.lost || poll(p, count, timeout_ms) <= 0)
    return;
  if (p[0].revents)
    rwi_wl_read(&x->wl);
  if (p[1].revents && rwi_woken(x->wake) && x->main)
    rwi_shell_wake(&x->main->shell);
}

bool rwi_round_trip(wayland *x) {
  x->sync = rwi_wl_new(&x->wl, WL_CALLBACK);
  rwi_wl_send(&x->wl, 1u, WL_DISPLAY_SYNC, "u", x->sync);
  while (x->sync && !x->wl.lost) {
    if (rwi_wl_next(&x->wl))
      handle(x);
    else
      wait_for_events(x, -1);
  }
  return !x->wl.lost;
}

/* ---- Main loop ---- */

static int sooner(int a, int b) { return a < 0 || (b >= 0 && b < a) ? b : a; }

/* Runs the view and shows what has changed. */
static void update(window *v) {
  const uint64_t now = rwi_now_ms();
  rw_ui *ui = v->shell.ui;
  if (rwi_shell_is_over(&v->shell))
    return;
  if (!v->frame || v->configured || now - v->updated_at >= HIDDEN_INTERVAL_MS) {
    v->updated_at = now;
    rw_ui_set_viewport(ui, to_pixels(v, v->width), to_pixels(v, v->height), ui_scale(v));
    if (rwi_shell_update(&v->shell, now))
      v->dirty = true;
    if (rwi_dmabuf_start(v)) { /* that has taken a while: first the events */
      rw_ui_invalidate(ui);
      return;
    }
  }
  present(v);
}

/* Milliseconds until something has to happen without an event. */
static int delay_of(const window *v) {
  const uint64_t now = rwi_now_ms();
  int delay = rwi_shell_delay(&v->shell, now);
  if (v->frame && delay >= 0) { /* until the compositor asks for the next picture */
    int hidden = (int)(v->updated_at + HIDDEN_INTERVAL_MS - now);
    delay = delay > hidden ? delay : hidden > 0 ? hidden : 0;
  }
  return delay;
}

static void loop(wayland *x) {
  while (!x->wl.lost) {
    int delay = -1;
    while (rwi_wl_next(&x->wl))
      handle(x);
    rwi_keyboard_repeat(x, rwi_now_ms());
    for (window *v = x->main; v; v = next_window(v)) {
      update_dialog(v);
      if (v->visible)
        update(v);
    }
    if (!rwi_shell_sync(&x->main->shell))
      return;
    rwi_cursor_update(x);
    rwi_drag_answer(x);
    rwi_text_update(x);
    for (window *v = x->main; v; v = next_window(v)) {
      if (v->visible)
        delay = sooner(delay, delay_of(v));
    }
    if (x->repeat_at) {
      const uint64_t now = rwi_now_ms();
      delay = sooner(delay, x->repeat_at > now ? (int)(x->repeat_at - now) : 0);
    }
    wait_for_events(x, delay);
  }
}

static bool connect_display(wayland *x) {
  rwi_wl *w = &x->wl;
  if (!load(&x->xkb) || !rwi_wl_connect(w))
    return false;
  x->registry = rwi_wl_new(w, WL_REGISTRY);
  rwi_wl_send(w, 1u, WL_DISPLAY_GET_REGISTRY, "u", x->registry);
  return rwi_round_trip(x) && x->compositor && x->shm && x->wm_base;
}

/* What belongs to the user rather than to a window. */
static void open_seat(wayland *x) {
  rwi_wl *w = &x->wl;
  if (x->data_manager && x->seat) {
    x->data_device = rwi_wl_new(w, WL_DATA_DEVICE);
    rwi_wl_send(w, x->data_manager, WL_DATA_DEVICE_MANAGER_GET_DEVICE, "uu", x->data_device,
                x->seat);
  }
  if (x->text_manager && x->seat) {
    x->text_input = rwi_wl_new(w, TEXT_INPUT);
    rwi_wl_send(w, x->text_manager, TEXT_INPUT_MANAGER_GET_TEXT_INPUT, "uu", x->text_input,
                x->seat);
  }
}

static void disconnect(wayland *x) {
  rwi_wl_flush(&x->wl);
  if (x->wl.fd > 0)
    rwi_wl_close(&x->wl); /* takes everything with it */
  for (int i = 0; i < CURSORS; ++i)
    rwi_buffer_free(x, &x->cursors[i]);
  rwi_keyboard_close(x);
  if (x->xkb.lib)
    dlclose(x->xkb.lib);
  free(x->owned);
  free(x->preedit);
  free(x->commit);
  free(x->surrounding);
  free(x->exported);
  if (x->wake >= 0)
    close(x->wake);
}

int rwi_run_wayland(const rw_app *app) {
  wayland *x = calloc(1u, sizeof(*x));
  char *owned = NULL;
  int result = RWI_NO_DISPLAY;
  if (!x)
    return 1;
  x->wl.fd = x->finger = x->cursor = x->axis_source = -1;
  x->wake = rwi_wake_open();
  x->repeat_rate = 25; /* until the compositor says otherwise */
  x->repeat_delay = 400;
  if (connect_display(x)) {
    rwi_keyboard_open(x);
    if (open_window(x, app, NULL, false)) {
      open_seat(x);
      loop(x);
    }
    result = !x->main || x->wl.lost ? 1 : 0;
    if (result == 0) {
      owned = x->owned;
      x->owned = NULL;
    }
    if (x->main)
      close_window(x, &x->main->shell);
  }
  disconnect(x);
  if (owned)
    rwi_hand_over_clipboard(owned);
  free(owned);
  free(x);
  return result;
}
