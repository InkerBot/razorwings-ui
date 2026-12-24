/* Pointer, touch and keyboard. */
#include "client.h"

#include <sys/mman.h>
#include <unistd.h>

/* ---- Pointer and touch ---- */

static place place_of(const window *v, uint32_t surface) {
  return !v || surface == 0u     ? NOWHERE
         : surface == v->surface ? CONTENT
         : surface == v->bar     ? BAR
                                 : EDGES;
}

/* `surface` is where the pointer or finger is, and the origin of the position. */
static void locate(wayland *x, const window *v, uint32_t surface, int fixed_x, int fixed_y) {
  if (v && surface == v->surface) {
    x->pointer_x = fixed_to_pixels(v, fixed_x);
    x->pointer_y = fixed_to_pixels(v, fixed_y);
    return;
  }
  x->pointer_x = fixed_x >> 8;
  x->pointer_y = fixed_y >> 8;
  if (v)
    rwi_frame_locate(v, surface, &x->pointer_x, &x->pointer_y);
}

static void pointer_button(wayland *x, uint32_t serial, uint32_t code, bool down) {
  enum { LEFT = 0x110, RIGHT, MIDDLE };
  window *v = x->pointed;
  int px = x->pointer_x, py = x->pointer_y;
  if (down)
    x->press_serial = serial;
  if (!v)
    return;
  if (x->over == CONTENT) {
    if (code >= LEFT && code <= MIDDLE)
      (down ? rw_ui_button_down : rw_ui_button_up)(
          v->shell.ui, (rw_mouse_button)(RW_BUTTON_LEFT + (code - LEFT)), px, py);
  } else if (x->over == BAR && code == LEFT) {
    if (down)
      rwi_frame_press(v, serial);
    else
      rwi_frame_release(v);
  } else if (x->over == BAR && code == RIGHT && down && v->can_menu) {
    rwi_wl_send(&x->wl, v->toplevel, XDG_TOPLEVEL_SHOW_WINDOW_MENU, "uuuu", x->seat, serial, px,
                py - BAR_H);
  } else if (x->over == EDGES && code == LEFT && down) {
    rwi_wl_send(&x->wl, v->toplevel, XDG_TOPLEVEL_RESIZE, "uuu", x->seat, serial,
                rwi_frame_edges_at(v, px, py));
  }
}

/* Everything the wheel or the touchpad did at once. */
static void pointer_axes(wayland *x) {
  enum { WHEEL = 0, WHEEL_TILT = 3 };
  const window *v = x->pointed;
  bool wheel = x->axis_source == WHEEL || x->axis_source == WHEEL_TILT;
  bool sideways = x->key_state &&
                  x->xkb.state_mod_name_is_active(x->key_state, "Shift", XKB_MODS_EFFECTIVE) > 0;
  for (int axis = 0; axis < 2 && x->over == CONTENT; ++axis) {
    float notches = (float)x->axis_notches[axis] / 120.0f;
    int pixels = (int)(x->axis_distance[axis] * (float)v->scale / 120.0f);
    if (wheel && notches == 0.0f)
      notches = x->axis_distance[axis] / 10.0f; /* old compositors only tell the distance */
    if (wheel && notches != 0.0f)
      (axis == 1 || sideways ? rw_ui_wheel_x : rw_ui_wheel)(v->shell.ui, -notches);
    else if (!wheel && pixels != 0)
      (axis == 1 ? rw_ui_scroll_x : rw_ui_scroll)(v->shell.ui, pixels);
    if (!wheel) /* the rest counts next time */
      x->axis_distance[axis] -= (float)pixels * 120.0f / (float)v->scale;
    else
      x->axis_distance[axis] = 0.0f;
    x->axis_notches[axis] = 0;
  }
  x->axis_source = -1;
}

void rwi_pointer_leave(wayland *x) {
  window *v = x->pointed;
  if (v && x->over == CONTENT)
    rw_ui_pointer_leave(v->shell.ui);
  if (v) {
    v->bar_dirty = v->bar_dirty || x->over == BAR;
    v->bar_hot = v->bar_down = NO_BUTTON;
  }
  x->over = NOWHERE;
  x->pointed = NULL;
}

static void pointer_moved(wayland *x) {
  window *v = x->pointed;
  if (x->over == CONTENT) {
    rw_ui_pointer_move(v->shell.ui, x->pointer_x, x->pointer_y);
  } else if (x->over == BAR) {
    button hot = rwi_frame_button_at(v, x->pointer_x, x->pointer_y);
    v->bar_dirty = v->bar_dirty || hot != v->bar_hot;
    v->bar_hot = hot;
  }
}

void rwi_pointer_event(wayland *x) {
  rwi_wl *w = &x->wl;
  switch (w->event) {
  case ON_POINTER_ENTER: {
    int fx, fy;
    x->enter_serial = rwi_wl_uint(w);
    x->over_surface = rwi_wl_uint(w);
    fx = rwi_wl_int(w);
    fy = rwi_wl_int(w);
    x->pointed = rwi_window_of(x, x->over_surface);
    x->over = place_of(x->pointed, x->over_surface);
    x->cursor = -1;
    locate(x, x->pointed, x->over_surface, fx, fy);
    pointer_moved(x);
    break;
  }
  case ON_POINTER_LEAVE:
    rwi_pointer_leave(x);
    break;
  case ON_POINTER_MOTION: {
    int fx, fy;
    (void)rwi_wl_uint(w);
    fx = rwi_wl_int(w);
    fy = rwi_wl_int(w);
    locate(x, x->pointed, x->over_surface, fx, fy);
    pointer_moved(x);
    break;
  }
  case ON_POINTER_BUTTON: {
    uint32_t serial = rwi_wl_uint(w), code;
    (void)rwi_wl_uint(w);
    code = rwi_wl_uint(w);
    pointer_button(x, serial, code, rwi_wl_uint(w) != 0u);
    break;
  }
  case ON_POINTER_AXIS: {
    uint32_t axis;
    (void)rwi_wl_uint(w);
    axis = rwi_wl_uint(w) & 1u;
    x->axis_distance[axis] += (float)rwi_wl_int(w) / 256.0f;
    break;
  }
  case ON_POINTER_AXIS_SOURCE:
    x->axis_source = rwi_wl_int(w);
    break;
  case ON_POINTER_AXIS_DISCRETE: {
    uint32_t axis = rwi_wl_uint(w) & 1u;
    x->axis_notches[axis] += rwi_wl_int(w) * 120;
    break;
  }
  case ON_POINTER_AXIS_VALUE120: {
    uint32_t axis = rwi_wl_uint(w) & 1u;
    x->axis_notches[axis] += rwi_wl_int(w);
    break;
  }
  case ON_POINTER_FRAME:
    pointer_axes(x);
    break;
  default:
    break;
  }
}

void rwi_touch_event(wayland *x) {
  rwi_wl *w = &x->wl;
  if (w->event == ON_TOUCH_DOWN) {
    uint32_t serial = rwi_wl_uint(w), surface;
    window *v;
    int finger, fx, fy;
    (void)rwi_wl_uint(w);
    surface = rwi_wl_uint(w);
    finger = rwi_wl_int(w);
    fx = rwi_wl_int(w);
    fy = rwi_wl_int(w);
    v = rwi_window_of(x, surface);
    if (x->finger >= 0 || !v)
      return;
    x->press_serial = serial;
    locate(x, v, surface, fx, fy);
    if (place_of(v, surface) == CONTENT) {
      x->finger = finger;
      x->touched = v;
      rwi_shell_touch_down(&v->shell, x->pointer_x, x->pointer_y, ui_scale(v), rwi_now_ms());
    } else if (place_of(v, surface) == BAR) {
      rwi_frame_press(v, serial);
      rwi_frame_release(v);
    }
  } else if (w->event == ON_TOUCH_UP) {
    (void)rwi_wl_uint(w);
    (void)rwi_wl_uint(w);
    if (rwi_wl_int(w) == x->finger) {
      rwi_shell_touch_up(&x->touched->shell, x->pointer_x, x->pointer_y);
      x->finger = -1;
    }
  } else if (w->event == ON_TOUCH_MOTION) {
    int finger, fx, fy;
    (void)rwi_wl_uint(w);
    finger = rwi_wl_int(w);
    fx = rwi_wl_int(w);
    fy = rwi_wl_int(w);
    if (finger == x->finger) {
      locate(x, x->touched, x->touched->surface, fx, fy);
      rwi_shell_touch_move(&x->touched->shell, x->pointer_x, x->pointer_y);
    }
  } else if (w->event == ON_TOUCH_CANCEL && x->finger >= 0) {
    rwi_shell_touch_cancel(&x->touched->shell);
    x->finger = -1;
  }
}

/* ---- Keyboard ---- */

static void set_keymap(wayland *x, uint32_t format, int fd, uint32_t size) {
  const xkb_api *k = &x->xkb;
  char *text = fd >= 0 && size > 0u ? mmap(NULL, size, PROT_READ, MAP_PRIVATE, fd, 0) : MAP_FAILED;
  void *keymap = NULL;
  if (text != MAP_FAILED) {
    if (format == XKB_KEYMAP_TEXT_V1 && text[size - 1u] == '\0')
      keymap = k->keymap_new_from_string(x->xkb_context, text, XKB_KEYMAP_TEXT_V1, 0);
    munmap(text, size);
  }
  if (fd >= 0)
    close(fd);
  if (!keymap)
    return;
  k->state_unref(x->key_state);
  k->keymap_unref(x->keymap);
  x->keymap = keymap;
  x->key_state = k->state_new(keymap);
  x->repeat_at = 0u;
}

/* The key for a shortcut on a keyboard without Latin letters: what another layout has there. */
static int key_in_other_layout(wayland *x, uint32_t code) {
  uint32_t layouts = x->xkb.keymap_num_layouts_for_key(x->keymap, code);
  for (uint32_t i = 0u; i < layouts; ++i) {
    const uint32_t *symbols;
    int n = x->xkb.keymap_key_get_syms_by_level(x->keymap, code, i, 0u, &symbols);
    int key = n == 1 ? rwi_key_of_symbol(symbols[0]) : RW_KEY_NONE;
    if (key != RW_KEY_NONE)
      return key;
  }
  return RW_KEY_NONE;
}

static unsigned active_mods(const wayland *x) {
  static const struct {
    const char *name;
    unsigned mod;
  } names[] = {{"Shift", RW_MOD_SHIFT}, {"Control", RW_MOD_CTRL}, {"Mod1", RW_MOD_ALT}};
  unsigned mods = 0u;
  for (int i = 0; i < 3; ++i) {
    if (x->xkb.state_mod_name_is_active(x->key_state, names[i].name, XKB_MODS_EFFECTIVE) > 0)
      mods |= names[i].mod;
  }
  return mods;
}

static void hold_key(wayland *x, uint32_t code) {
  int key = rwi_key_of_symbol(x->xkb.state_key_get_one_sym(x->key_state, code));
  rwi_shell_key_down(&rwi_focused(x)->shell, code,
                     key != RW_KEY_NONE ? key : key_in_other_layout(x, code));
}

static void press_key(wayland *x, uint32_t code) {
  const xkb_api *k = &x->xkb;
  uint32_t symbol = k->state_key_get_one_sym(x->key_state, code);
  unsigned mods = active_mods(x);
  char text[64] = "";
  int key;

  k->state_key_get_utf8(x->key_state, code, text, sizeof(text));
  if (x->compose) { /* accents that are typed before their letter */
    k->compose_state_feed(x->compose, symbol);
    switch (k->compose_state_get_status(x->compose)) {
    case COMPOSE_COMPOSING:
      return;
    case COMPOSE_CANCELLED:
      k->compose_state_reset(x->compose);
      return;
    case COMPOSE_COMPOSED:
      k->compose_state_get_utf8(x->compose, text, sizeof(text));
      k->compose_state_reset(x->compose);
      rw_ui_text(rwi_focused(x)->shell.ui, text);
      return;
    default:
      break;
    }
  }
  key = rwi_key_of_symbol(symbol);
  if (key == RW_KEY_NONE && (mods & (RW_MOD_CTRL | RW_MOD_ALT)))
    key = key_in_other_layout(x, code);
  if (key != RW_KEY_NONE)
    rw_ui_key(rwi_focused(x)->shell.ui, key, mods);
  if (text[0] && !(mods & (RW_MOD_CTRL | RW_MOD_ALT)))
    rw_ui_text(rwi_focused(x)->shell.ui, text);
}

void rwi_keyboard_repeat(wayland *x, uint64_t now) {
  uint64_t interval;
  if (!x->repeat_at || now < x->repeat_at || x->repeat_rate <= 0)
    return;
  interval = 1000u / (uint64_t)x->repeat_rate;
  x->repeat_at += interval > 0u ? interval : 1u;
  if (x->repeat_at < now) /* never catches up in a burst */
    x->repeat_at = now;
  press_key(x, x->repeat_key);
}

void rwi_keyboard_event(wayland *x) {
  rwi_wl *w = &x->wl;
  switch (w->event) {
  case ON_KEYBOARD_KEYMAP: {
    uint32_t format = rwi_wl_uint(w);
    int fd = rwi_wl_fd(w);
    set_keymap(x, format, fd, rwi_wl_uint(w));
    break;
  }
  case ON_KEYBOARD_ENTER:
  case ON_KEYBOARD_LEAVE:
    x->repeat_at = 0u;
    (void)rwi_wl_uint(w);
    rwi_shell_keys_up(&rwi_focused(x)->shell);
    x->focused = w->event == ON_KEYBOARD_ENTER ? rwi_window_of(x, rwi_wl_uint(w)) : NULL;
    if (x->compose)
      x->xkb.compose_state_reset(x->compose);
    break;
  case ON_KEYBOARD_KEY: {
    uint32_t serial = rwi_wl_uint(w), code;
    (void)rwi_wl_uint(w);
    code = rwi_wl_uint(w) + 8u; /* from the numbers of the kernel to those of X11 */
    if (rwi_wl_uint(w) == 0u) {
      rwi_shell_key_up(&rwi_focused(x)->shell, code);
      if (code == x->repeat_key)
        x->repeat_at = 0u;
    } else if (x->key_state) {
      x->press_serial = serial;
      if (x->xkb.keymap_key_repeats(x->keymap, code) && x->repeat_rate > 0) {
        x->repeat_key = code;
        x->repeat_at = rwi_now_ms() + (uint64_t)x->repeat_delay;
      }
      hold_key(x, code);
      press_key(x, code);
    }
    break;
  }
  case ON_KEYBOARD_MODIFIERS: {
    uint32_t depressed, latched, locked;
    (void)rwi_wl_uint(w);
    depressed = rwi_wl_uint(w);
    latched = rwi_wl_uint(w);
    locked = rwi_wl_uint(w);
    if (x->key_state) {
      x->xkb.state_update_mask(x->key_state, depressed, latched, locked, 0u, 0u, rwi_wl_uint(w));
      rw_ui_mods(rwi_focused(x)->shell.ui, active_mods(x));
    }
    break;
  }
  case ON_KEYBOARD_REPEAT_INFO:
    x->repeat_rate = rwi_wl_int(w);
    x->repeat_delay = rwi_wl_int(w);
    break;
  default:
    break;
  }
}

void rwi_keyboard_open(wayland *x) {
  const char *names[] = {getenv("LC_ALL"), getenv("LC_CTYPE"), getenv("LANG"), "C"};
  const char *locale = NULL;
  void *table;
  x->xkb_context = x->xkb.context_new(0);
  for (int i = 0; i < 4 && !locale; ++i)
    locale = names[i] && names[i][0] ? names[i] : NULL;
  table = x->xkb_context ? x->xkb.compose_table_new_from_locale(x->xkb_context, locale, 0) : NULL;
  if (table) {
    x->compose = x->xkb.compose_state_new(table, 0);
    x->xkb.compose_table_unref(table);
  }
}

void rwi_keyboard_close(wayland *x) {
  if (x->xkb_context) {
    x->xkb.compose_state_unref(x->compose);
    x->xkb.state_unref(x->key_state);
    x->xkb.keymap_unref(x->keymap);
    x->xkb.context_unref(x->xkb_context);
  }
}
