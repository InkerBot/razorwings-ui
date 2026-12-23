/* Connection, window and main loop. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE 1
#endif

#include "client.h"

#include <dlfcn.h>
#include <errno.h>
#include <poll.h>
#include <unistd.h>

/* A window that cannot be seen is not asked for new pictures; its view runs this often. */
#define HIDDEN_INTERVAL_MS 100u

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
      {"zwp_text_input_manager_v3", &x->text_manager, TEXT_INPUT_MANAGER, 1, 1}};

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
      *o = (output){name, rwi_bind(x, name, interface, version < 4u ? version : 4u, WL_OUTPUT), 1,
                    false};
      return;
    }
  }
}

static void remove_output(wayland *x, uint32_t name) {
  for (int i = 0; i < OUTPUTS; ++i) {
    if (x->outputs[i].id && x->outputs[i].name == name) {
      x->wl.types[x->outputs[i].id] |= 0x80u; /* older versions cannot release it */
      memset(&x->outputs[i], 0, sizeof(x->outputs[i]));
    }
  }
}

/* Without fractional scaling: the largest scale of the screens that show the window. */
static void scale_from_outputs(wayland *x) {
  int scale = 0;
  if (x->fractional_scale || x->scale_known)
    return;
  for (int i = 0; i < OUTPUTS; ++i) {
    if (x->outputs[i].id && x->outputs[i].shows_us && x->outputs[i].scale > scale)
      scale = x->outputs[i].scale;
  }
  if (scale > 0)
    x->scale = scale * 120;
}

static output *output_of(wayland *x, uint32_t id) {
  static output none;
  for (int i = 0; i < OUTPUTS; ++i) {
    if (id && x->outputs[i].id == id)
      return &x->outputs[i];
  }
  return &none;
}

/* ---- Window ---- */

static bool open_window(wayland *x) {
  const rw_app *app = &x->shell.app;
  rwi_wl *w = &x->wl;
  float env = rwi_scale_from_env();

  x->floating_w = (int)((float)app->width * (env > 0.0f ? env : 1.0f));
  x->floating_h = (int)((float)app->height * (env > 0.0f ? env : 1.0f));
  x->surface = rwi_surface_create(x);
  x->xdg_surface = rwi_wl_new(w, XDG_SURFACE);
  rwi_wl_send(w, x->wm_base, XDG_WM_BASE_GET_XDG_SURFACE, "uu", x->xdg_surface, x->surface);
  x->toplevel = rwi_wl_new(w, XDG_TOPLEVEL);
  rwi_wl_send(w, x->xdg_surface, XDG_SURFACE_GET_TOPLEVEL, "u", x->toplevel);
  rwi_wl_send(w, x->toplevel, XDG_TOPLEVEL_SET_TITLE, "s", app->title);
  rwi_wl_send(w, x->toplevel, XDG_TOPLEVEL_SET_APP_ID, "s", program_invocation_short_name);

  if (x->decoration_manager) { /* we ask, the compositor decides: see ON_DECORATION_MODE */
    x->decoration = rwi_wl_new(w, DECORATION);
    rwi_wl_send(w, x->decoration_manager, DECORATION_MANAGER_GET_DECORATION, "uu", x->decoration,
                x->toplevel);
    rwi_wl_send(w, x->decoration, DECORATION_SET_MODE, "u", 2u);
  } else {
    x->framed = true;
  }
  if (x->scale_manager && x->viewporter) {
    x->fractional_scale = rwi_wl_new(w, FRACTIONAL_SCALE);
    rwi_wl_send(w, x->scale_manager, FRACTIONAL_SCALE_MANAGER_GET_SCALE, "uu", x->fractional_scale,
                x->surface);
    x->viewport = rwi_surface_attach_viewport(x, x->surface);
  }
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
  rwi_surface_commit(x, x->surface); /* the first configuration is the answer */
  return !w->lost;
}

static void toplevel_configure(wayland *x) {
  enum { MAXIMIZED = 1, FULLSCREEN = 2, ACTIVATED = 4, TILED_LEFT = 5, TILED_BOTTOM = 8 };
  const uint32_t *states;
  int count;
  x->wanted_w = rwi_wl_int(&x->wl);
  x->wanted_h = rwi_wl_int(&x->wl);
  states = rwi_wl_array(&x->wl, &count);
  x->maximized = x->fullscreen = x->tiled = x->activated = false;
  for (int i = 0; i < count; ++i) {
    x->maximized = x->maximized || states[i] == MAXIMIZED;
    x->fullscreen = x->fullscreen || states[i] == FULLSCREEN;
    x->activated = x->activated || states[i] == ACTIVATED;
    x->tiled = x->tiled || (states[i] >= TILED_LEFT && states[i] <= TILED_BOTTOM);
  }
}

static int smaller(int a, int b) { return b > 0 && b < a ? b : a; }

/* The configuration is complete. */
static void configure(wayland *x, uint32_t serial) {
  float unit = ui_scale(x) * 120.0f / (float)x->scale; /* differs from 1 only with RW_UI_SCALE */
  int bar;
  if (x->framed)
    rwi_frame_create(x);
  x->framed = x->framed && x->bar;
  bar = bar_height(x);
  x->configured = serial;
  if (x->wanted_w > 0 && x->wanted_h > 0) {
    x->width = x->wanted_w;
    x->height = x->wanted_h - bar;
  } else {
    x->width = smaller(x->floating_w, x->bounds_w);
    x->height = smaller(x->floating_h, x->bounds_h - bar);
  }
  x->width = x->width > 1 ? x->width : 1;
  x->height = x->height > 1 ? x->height : 1;
  if (!x->maximized && !x->fullscreen && !x->tiled) {
    x->floating_w = x->width;
    x->floating_h = x->height;
  }
  rwi_wl_send(&x->wl, x->toplevel, XDG_TOPLEVEL_SET_MIN_SIZE, "uu",
              (int)((float)x->shell.app.min_width * unit),
              (int)((float)x->shell.app.min_height * unit) + bar);
  x->bar_dirty = x->visible = true;
}

/* Size and frame of the surface, for the next commit. */
static void update_geometry(wayland *x) {
  int bar = bar_height(x);
  if (x->width == x->shown_w && x->height == x->shown_h && x->scale == x->shown_scale &&
      bar == x->shown_bar)
    return;
  if (x->viewport)
    rwi_viewport_set_size(x, x->viewport, x->width, x->height);
  else
    rwi_wl_send(&x->wl, x->surface, WL_SURFACE_SET_BUFFER_SCALE, "u", x->scale / 120);
  rwi_wl_send(&x->wl, x->xdg_surface, XDG_SURFACE_SET_WINDOW_GEOMETRY, "uuuu", 0u, -bar, x->width,
              x->height + bar);
  if (bar == 0 && x->shown_bar > 0) {
    rwi_surface_attach(x, x->bar, NULL);
    rwi_surface_commit(x, x->bar);
  }
  x->bar_dirty = true;
  x->shown_w = x->width;
  x->shown_h = x->height;
  x->shown_scale = x->scale;
  x->shown_bar = bar;
}

/* Brings the window up to date. The content has to wait until the compositor wants a new picture
 * and there is a buffer to paint it into. */
static void present(wayland *x) {
  int w = to_pixels(x, x->width), h = to_pixels(x, x->height), n = 0;
  bool again = x->configured != 0u || (x->bar_dirty && bar_height(x) > 0), resized;
  const rw_rect *dirty = NULL, all = {0, 0, w, h};
  buffer *b = NULL;

  if (x->dirty && (!x->frame || x->configured)) {
    b = rwi_buffer_find(x->buffers, BUFFERS, w, h);
    if (!b)
      return;
    if (x->shell.display && rwi_dmabuf_paint(x, b, w, h)) {
      dirty = &all;
      n = 1;
      x->dirty = false;
    }
  }
  if (x->dirty && b) {
    if (!rwi_buffer_resize(x, b, w, h, false))
      return;
    n = rw_ui_damage_rects(x->shell.ui, &dirty);
    for (int i = 0; i < n; ++i) {
      for (int k = 0; k < BUFFERS; ++k)
        rwi_buffer_stale(&x->buffers[k], dirty[i]);
    }
    for (int i = 0; i < b->stale_count && n > 0; ++i)
      rw_ui_paint_rect(x->shell.ui, b->pixels, w, RW_PIXEL_BGRX, b->stale[i]);
    x->dirty = false;
  }
  if (n == 0 && !again)
    return;
  if (x->configured)
    rwi_wl_send(&x->wl, x->xdg_surface, XDG_SURFACE_ACK_CONFIGURE, "u", x->configured);
  resized = x->width != x->shown_w || x->height != x->shown_h || bar_height(x) != x->shown_bar;
  update_geometry(x);
  if (bar_height(x) > 0 && x->bar_dirty)
    rwi_frame_show_bar(x);
  if (resized || x->configured)
    rwi_frame_show_edges(x);
  if (n > 0) {
    b->stale_count = 0;
    rwi_surface_attach(x, x->surface, b);
    for (int i = 0; i < n; ++i)
      rwi_surface_damage(x, x->surface, dirty[i]);
    if (!x->frame) {
      x->frame = rwi_wl_new(&x->wl, WL_CALLBACK);
      rwi_wl_send(&x->wl, x->surface, WL_SURFACE_FRAME, "u", x->frame);
    }
  }
  rwi_surface_commit(x, x->surface);
  x->configured = 0u;
}

/* ---- Events ---- */

static void release_buffer(wayland *x, uint32_t id) {
  for (int i = 0; i < BUFFERS; ++i) {
    if (x->buffers[i].id == id)
      x->buffers[i].busy = false;
  }
  for (int i = 0; i < 2; ++i) {
    if (x->bar_buffers[i].id == id)
      x->bar_buffers[i].busy = false;
  }
}

static void handle(wayland *x) {
  rwi_wl *w = &x->wl;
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
    x->sync = w->object == x->sync ? 0u : x->sync;
    x->frame = w->object == x->frame ? 0u : x->frame;
    break;
  case ON_BUFFER_RELEASE:
    release_buffer(x, w->object);
    break;
  case ON_SURFACE_ENTER:
  case ON_SURFACE_LEAVE:
    if (w->object == x->surface)
      output_of(x, rwi_wl_uint(w))->shows_us = w->event == ON_SURFACE_ENTER;
    scale_from_outputs(x);
    break;
  case ON_OUTPUT_SCALE:
    output_of(x, w->object)->scale = rwi_wl_int(w);
    scale_from_outputs(x);
    break;
  case ON_SURFACE_PREFERRED_SCALE:
    if (w->object == x->surface && !x->fractional_scale) {
      int scale = rwi_wl_int(w);
      x->scale = (scale > 1 ? scale : 1) * 120;
      x->scale_known = true;
    }
    break;
  case ON_FRACTIONAL_SCALE: {
    int scale = rwi_wl_int(w);
    x->scale = scale >= 30 ? scale : 120;
    break;
  }
  case ON_SEAT_CAPABILITIES:
    seat_capabilities(x, rwi_wl_uint(w));
    break;
  case ON_PING:
    rwi_wl_send(w, x->wm_base, XDG_WM_BASE_PONG, "u", rwi_wl_uint(w));
    break;
  case ON_TOPLEVEL_CONFIGURE:
    toplevel_configure(x);
    break;
  case ON_TOPLEVEL_BOUNDS:
    x->bounds_w = rwi_wl_int(w);
    x->bounds_h = rwi_wl_int(w);
    break;
  case ON_TOPLEVEL_CAPABILITIES: {
    int count;
    const uint32_t *has = rwi_wl_array(w, &count);
    x->can_menu = x->can_maximize = x->can_minimize = false;
    for (int i = 0; i < count; ++i) {
      x->can_menu = x->can_menu || has[i] == 1u;
      x->can_maximize = x->can_maximize || has[i] == 2u;
      x->can_minimize = x->can_minimize || has[i] == 4u;
    }
    break;
  }
  case ON_TOPLEVEL_CLOSE:
    x->running = false;
    break;
  case ON_DECORATION_MODE:
    x->framed = rwi_wl_uint(w) == 1u;
    break;
  case ON_CONFIGURE:
    configure(x, rwi_wl_uint(w));
    break;
  default:
    switch (w->event >> 8) {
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
  struct pollfd p[2] = {{x->wl.fd, POLLIN, 0}, {x->wake, POLLIN, 0}};
  rwi_wl_flush(&x->wl);
  if (x->wl.lost || poll(p, 2, timeout_ms) <= 0)
    return;
  if (p[0].revents)
    rwi_wl_read(&x->wl);
  if (p[1].revents && rwi_woken(x->wake))
    rw_ui_invalidate(x->shell.ui);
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

/* Runs the view. Returns the milliseconds until something has to happen without an event. */
static int update(wayland *x) {
  uint64_t now = rwi_now_ms();
  rw_ui *ui = x->shell.ui;
  bool shown = !x->frame || x->configured;
  int delay;

  rwi_keyboard_repeat(x, now);
  if (shown || now - x->updated_at >= HIDDEN_INTERVAL_MS) {
    x->updated_at = now;
    rw_ui_set_viewport(ui, to_pixels(x, x->width), to_pixels(x, x->height), ui_scale(x));
    if (rwi_shell_update(&x->shell, now))
      x->dirty = true;
    if (rw_ui_should_quit(ui))
      x->running = false;
    if (rwi_dmabuf_start(x))
      return 0;
  }
  present(x);
  rwi_cursor_update(x);
  rwi_drag_answer(x);
  rwi_text_update(x);

  now = rwi_now_ms();
  delay = rwi_shell_delay(&x->shell, now);
  if (x->frame && delay >= 0) { /* until the compositor asks for the next picture */
    int hidden = (int)(x->updated_at + HIDDEN_INTERVAL_MS - now);
    delay = delay > hidden ? delay : hidden > 0 ? hidden : 0;
  }
  if (x->repeat_at) {
    int left = x->repeat_at > now ? (int)(x->repeat_at - now) : 0;
    delay = delay < 0 || left < delay ? left : delay;
  }
  return delay;
}

static void loop(wayland *x) {
  x->running = true;
  while (x->running && !x->wl.lost) {
    int delay = -1;
    while (x->running && rwi_wl_next(&x->wl))
      handle(x);
    if (x->running && x->visible)
      delay = update(x);
    if (x->running)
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

static void close_window(wayland *x) {
  rwi_wl_flush(&x->wl);
  if (x->wl.fd > 0)
    rwi_wl_close(&x->wl); /* takes everything with it */
  for (int i = 0; i < BUFFERS; ++i)
    rwi_buffer_free(x, &x->buffers[i]);
  for (int i = 0; i < 2; ++i)
    rwi_buffer_free(x, &x->bar_buffers[i]);
  for (int i = 0; i < CURSORS; ++i)
    rwi_buffer_free(x, &x->cursors[i]);
  rwi_buffer_free(x, &x->edge_buffer);
  rwi_keyboard_close(x);
  if (x->xkb.lib)
    dlclose(x->xkb.lib);
  free(x->owned);
  free(x->preedit);
  free(x->commit);
  free(x->surrounding);
  if (x->wake >= 0)
    close(x->wake);
}

int rwi_run_wayland(const rw_app *app) {
  wayland *x = calloc(1u, sizeof(*x));
  int result = RWI_NO_DISPLAY;
  if (!x)
    return 1;
  x->wl.fd = x->finger = x->cursor = x->axis_source = -1;
  x->wake = rwi_wake_open();
  x->scale = 120;
  x->repeat_rate = 25; /* until the compositor says otherwise */
  x->repeat_delay = 400;
  x->can_maximize = x->can_minimize = x->can_menu = true;
  if (connect_display(x)) {
    rwi_shell_start(&x->shell, app, rwi_wake, &x->wake);
    rw_ui_set_clipboard(x->shell.ui, rwi_clipboard(x));
    rwi_keyboard_open(x);
    if (open_window(x))
      loop(x);
    result = x->wl.lost ? 1 : 0;
    rwi_shell_stop(&x->shell);
    rwi_wl_flush(&x->wl);
  }
  if (result == 0) {
    char *owned = x->owned;
    x->owned = NULL;
    close_window(x);
    rwi_hand_over_clipboard(owned);
    free(owned);
  } else {
    close_window(x);
  }
  free(x);
  return result;
}
