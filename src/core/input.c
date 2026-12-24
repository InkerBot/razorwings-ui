/* Event queue, and what events mean: they are interpreted against the previous picture. */
#include "internal.h"

#include <stdlib.h>
#include <string.h>

#define DRAG_THRESHOLD 6
#define DOUBLE_CLICK_MS 400
#define WHEEL_STEP RW_WHEEL_NOTCH
/* Scrolling on after a finger has let go: how much of the speed is left after each millisecond, and
 * the speeds, in pixels per millisecond, below which it does not start and stops. */
#define GLIDE_KEEPS 0.998f
#define GLIDE_START 0.15f
#define GLIDE_STOP 0.02f
#define GLIDE_REST_MS 60 /* a finger that has not moved for that long */
/* Scrolling while something is dragged near an edge. */
#define EDGE_ZONE 32
#define EDGE_MARGIN 16
#define EDGE_SPEED 0.6f
#define STEP_MAX_MS 100

/* ---- Queue ---- */

rwi_event *rwi_push_event(rw_ui *ui, rwi_event_type type, int x, int y) {
  rwi_event *last = ui->events.count > 0 ? &ui->events.at[ui->events.count - 1] : NULL, *e;
  /* Only the latest of consecutive moves matters, and of consecutive compositions. */
  if (last && last->type == type &&
      (type == RWI_EV_MOVE || type == RWI_EV_COMPOSE || type == RWI_EV_DRAG_OVER)) {
    free(last->long_text);
    e = last;
  } else {
    e = RWI_PUSH(ui->events);
  }
  memset(e, 0, sizeof(*e));
  e->type = type;
  e->x = x;
  e->y = y;
  return e;
}

static rwi_event *push_pointer(rw_ui *ui, rwi_event_type type, int px_x, int px_y) {
  return rwi_push_event(ui, type, px_x / ui->scale, px_y / ui->scale);
}

void rw_ui_pointer_move(rw_ui *ui, int x, int y) { push_pointer(ui, RWI_EV_MOVE, x, y); }
void rw_ui_pointer_down(rw_ui *ui, int x, int y) { push_pointer(ui, RWI_EV_DOWN, x, y); }
void rw_ui_touch_down(rw_ui *ui, int x, int y) { push_pointer(ui, RWI_EV_DOWN, x, y)->key = 1; }
void rw_ui_pointer_up(rw_ui *ui, int x, int y) { push_pointer(ui, RWI_EV_UP, x, y); }
void rw_ui_button_down(rw_ui *ui, rw_mouse_button button, int x, int y) {
  push_pointer(ui, RWI_EV_DOWN, x, y)->button = (uint8_t)button;
}
void rw_ui_button_up(rw_ui *ui, rw_mouse_button button, int x, int y) {
  push_pointer(ui, RWI_EV_UP, x, y)->button = (uint8_t)button;
}
void rw_ui_context_click(rw_ui *ui, int x, int y) { push_pointer(ui, RWI_EV_CONTEXT, x, y); }
void rw_ui_pointer_cancel(rw_ui *ui) { rwi_push_event(ui, RWI_EV_CANCEL, 0, 0); }
void rw_ui_pointer_leave(rw_ui *ui) { rwi_push_event(ui, RWI_EV_LEAVE, 0, 0); }

/* Steps in the same direction are added up, so that a fast wheel costs one run of the view. */
static void push_scroll(rw_ui *ui, int axis, int delta) {
  rwi_event *last = ui->events.count > 0 ? &ui->events.at[ui->events.count - 1] : NULL;
  if (last && last->type == RWI_EV_SCROLL) {
    int *d = axis == RWI_AXIS_X ? &last->x : &last->y;
    if (*d == 0 || (*d > 0) == (delta > 0)) {
      *d += delta;
      return;
    }
  }
  rwi_push_event(ui, RWI_EV_SCROLL, axis == RWI_AXIS_X ? delta : 0, axis == RWI_AXIS_Y ? delta : 0);
}

static void wheel(rw_ui *ui, int axis, float notches) {
  int whole;
  ui->wheel_rest[axis] -= notches * WHEEL_STEP;
  whole = (int)ui->wheel_rest[axis];
  if (whole != 0) {
    ui->wheel_rest[axis] -= (float)whole;
    push_scroll(ui, axis, whole);
  }
}

static void scroll(rw_ui *ui, int axis, int delta) {
  ui->scroll_rest[axis] += delta;
  if (ui->scroll_rest[axis] / ui->scale != 0) {
    push_scroll(ui, axis, ui->scroll_rest[axis] / ui->scale);
    ui->scroll_rest[axis] %= ui->scale;
  }
}

void rw_ui_wheel(rw_ui *ui, float notches) { wheel(ui, RWI_AXIS_Y, notches); }
void rw_ui_wheel_x(rw_ui *ui, float notches) { wheel(ui, RWI_AXIS_X, notches); }
void rw_ui_scroll(rw_ui *ui, int delta_y) { scroll(ui, RWI_AXIS_Y, delta_y); }
void rw_ui_scroll_x(rw_ui *ui, int delta_x) { scroll(ui, RWI_AXIS_X, delta_x); }

static int uppercase(int key) { return key >= 'a' && key <= 'z' ? key - 'a' + 'A' : key; }

void rw_ui_key(rw_ui *ui, int key, unsigned mods) {
  rwi_event *e = rwi_push_event(ui, RWI_EV_KEY, 0, 0);
  e->key = uppercase(key);
  e->mods = mods;
}

void rw_ui_key_state(rw_ui *ui, int key, bool down) {
  rwi_event *e;
  if (key <= RW_KEY_NONE || key >= RWI_KEYS)
    return;
  e = rwi_push_event(ui, RWI_EV_KEY_STATE, 0, 0);
  e->key = uppercase(key);
  e->down = down;
}

void rw_ui_keys_up(rw_ui *ui) {
  rwi_push_event(ui, RWI_EV_KEYS_UP, 0, 0);
  ui->pushed_mods = 0u;
}

void rw_ui_mods(rw_ui *ui, unsigned mods) {
  if (mods != ui->pushed_mods)
    rwi_push_event(ui, RWI_EV_MODS, 0, 0)->mods = mods;
  ui->pushed_mods = mods;
}

void rw_ui_text(rw_ui *ui, const char *utf8) {
  const char *p = utf8, *end = utf8 + strlen(utf8);
  rwi_event *e = NULL;
  size_t used = 0u;
  while (p < end) {
    const char *start = p;
    uint32_t cp = rw_utf8_next(&p, end);
    size_t n = (size_t)(p - start);
    if (cp < 32u || cp == 127u)
      continue;
    if (!e || used + n >= sizeof(e->text)) {
      e = rwi_push_event(ui, RWI_EV_TEXT, 0, 0);
      used = 0u;
    }
    memcpy(e->text + used, start, n);
    used += n;
  }
}

void rw_ui_compose(rw_ui *ui, const char *utf8, int cursor) {
  size_t len = strlen(utf8);
  rwi_event *e = rwi_push_event(ui, RWI_EV_COMPOSE, cursor, 0);
  if (len > 0u) {
    e->long_text = rwi_alloc(len + 1u);
    memcpy(e->long_text, utf8, len);
  }
}

void rw_ui_erase(rw_ui *ui, int before, int after) {
  if (before > 0 || after > 0)
    rwi_push_event(ui, RWI_EV_ERASE, rwi_max(before, 0), rwi_max(after, 0));
}

void rw_ui_select(rw_ui *ui, int anchor, int caret) {
  rwi_push_event(ui, RWI_EV_SELECT, anchor, caret);
}

/* ---- What is under the pointer ---- */

static const rwi_hit *hit_test(const rw_ui *ui, int x, int y) {
  const rwi_hit *best = NULL;
  for (int i = 0; i < ui->hits.count; ++i) {
    const rwi_hit *h = &ui->hits.at[i];
    if ((!best || h->layer >= best->layer) && rw_contains(h->rect, x, y))
      best = h;
  }
  return best;
}

static bool can_scroll(const int *axis, int delta) {
  int pos = axis[RWI_SCROLL_POS], max = axis[RWI_SCROLL_MAX];
  return max > 0 && (delta == 0 || (delta < 0 ? pos > 0 : pos < max));
}

int rwi_layer_at(const rw_ui *ui, int x, int y) {
  const rwi_hit *h = hit_test(ui, x, y);
  return rwi_max(h ? h->layer : 0, ui->floor);
}

/* The innermost region at a point that can move by `delta` along the axis (0 = that can move at
 * all), or if `wheel`, a widget that takes the wheel. */
static const rwi_region *region_at(const rw_ui *ui, int x, int y, int axis, int delta, bool wheel) {
  int layer = rwi_layer_at(ui, x, y);
  for (int i = ui->regions.count - 1; i >= 0; --i) {
    const rwi_region *r = &ui->regions.at[i];
    if (r->layer == layer && rw_contains(r->rect, x, y) &&
        (r->state ? can_scroll(r->state + axis * RWI_SCROLL_AXIS, delta) : wheel))
      return r;
  }
  return NULL;
}

/* Its scroll position. */
static int *scroll_at(const rw_ui *ui, int x, int y, int axis, int delta, const rwi_region **at) {
  const rwi_region *r = region_at(ui, x, y, axis, delta, false);
  if (at)
    *at = r;
  return r ? r->state + axis * RWI_SCROLL_AXIS : NULL;
}

static bool scroll_to(int *axis, int pos) {
  int next = rwi_clamp(pos, 0, axis[RWI_SCROLL_MAX]);
  bool moved = next != axis[RWI_SCROLL_POS];
  axis[RWI_SCROLL_POS] = next;
  return moved;
}

bool rwi_set_hot(rw_ui *ui, rw_id id) {
  if (ui->hot == id)
    return false;
  rwi_hot_changes(ui, id);
  rwi_option_hot(ui, id);
  ui->hot = id;
  ui->hot_since = ui->now;
  return true;
}

static rw_id id_under_pointer(const rw_ui *ui) {
  const bool there = ui->has_pointer && !ui->pointer_rests;
  const rwi_hit *h = there ? hit_test(ui, ui->mx, ui->my) : NULL;
  return h ? h->id : 0u;
}

bool rwi_update_hot(rw_ui *ui) {
  return !ui->dragging && !ui->drag.source && rwi_set_hot(ui, id_under_pointer(ui));
}

/* ---- Focus ---- */

void rwi_set_focus(rw_ui *ui, rw_id id, unsigned flags, bool by_key) {
  bool other = id != ui->focus;
  ui->focus = id;
  ui->focus_flags = id ? flags : 0u;
  ui->focus_ring = by_key;
  ui->focus_reveal = by_key;
  if (other)
    rwi_new_text_session(ui);
}

static void move_focus(rw_ui *ui, int step) {
  int n = ui->tab_stops.count, at = step > 0 ? -1 : n;
  for (int i = 0; i < n; ++i) {
    if (ui->tab_stops.at[i].id == ui->focus)
      at = i;
  }
  for (int i = 0; i < n; ++i) {
    at = (at + step + n) % n;
    if (ui->tab_stops.at[at].layer >= ui->floor) {
      rwi_set_focus(ui, ui->tab_stops.at[at].id, ui->tab_stops.at[at].flags, true);
      return;
    }
  }
}

/* ---- Pointer ---- */

/* Content follows a pointer that has moved far enough, along the axis it has moved most. */
static void begin_drag(rw_ui *ui, int dx, int dy) {
  int axis = abs(dx) > abs(dy) ? RWI_AXIS_X : RWI_AXIS_Y;
  ui->drag_scroll = scroll_at(ui, ui->press_x, ui->press_y, axis, 0, NULL);
  if (ui->drag_scroll) {
    ui->dragging = true;
    ui->drag_axis = axis;
    ui->drag_from = ui->drag_scroll[RWI_SCROLL_POS];
    ui->drag_last = axis == RWI_AXIS_X ? ui->press_x : ui->press_y;
    ui->drag_at = ui->down_at;
    ui->drag_speed = 0.0f;
    ui->active = 0u;
    rwi_set_hot(ui, 0u);
  }
}

static void measure_speed(rw_ui *ui, int at) {
  int ms = rwi_clamp((int)(ui->now - ui->drag_at), 0, 1000);
  if (ms > 0) {
    float speed = (float)(ui->drag_last - at) / (float)ms;
    ui->drag_speed = ms > GLIDE_REST_MS ? speed : 0.7f * speed + 0.3f * ui->drag_speed;
    ui->drag_last = at;
    ui->drag_at = ui->now;
  }
}

static bool pointer_move(rw_ui *ui) {
  int dx = ui->mx - ui->press_x, dy = ui->my - ui->press_y;
  bool far = rwi_max(abs(dx), abs(dy)) >= DRAG_THRESHOLD;
  if (rwi_drags(ui)) {
    ui->drag.resting = ui->drag.resting && !far;
    (void)rwi_drag_update(ui);
    return true;
  }
  if (ui->drag.source) { /* the pointer is back: nothing comes from outside any more */
    rwi_drag_end(ui, false);
    return true;
  }
  ui->strayed = ui->strayed || (ui->down && far);
  if (ui->down && !ui->dragging && far && !(ui->active_flags & RW_DRAGGABLE) &&
      ui->button == RW_BUTTON_LEFT) {
    if (ui->press_source.id && !ui->touch) {
      rwi_drag_begin(ui, false);
      return true;
    }
    begin_drag(ui, dx, dy);
  }
  if (ui->dragging)
    measure_speed(ui, ui->drag_axis == RWI_AXIS_X ? ui->mx : ui->my);
  if (ui->dragging)
    return scroll_to(ui->drag_scroll, ui->drag_from - (ui->drag_axis == RWI_AXIS_X ? dx : dy));
  return rwi_update_hot(ui) || (ui->active && (ui->active_flags & RW_DRAGGABLE));
}

static bool context_click(rw_ui *ui) {
  ui->in.context = id_under_pointer(ui);
  rwi_set_hot(ui, ui->in.context);
  return ui->in.context != 0u;
}

static bool pointer_down(rw_ui *ui, uint8_t button, bool touch) {
  /* Stopping what is on the move is all that a finger does then. */
  const rwi_hit *h = ui->glide && touch ? NULL : hit_test(ui, ui->mx, ui->my);
  rw_id id = h ? h->id : 0u;
  bool same_spot = abs(ui->mx - ui->press_x) + abs(ui->my - ui->press_y) <= DRAG_THRESHOLD;

  if (button != RW_BUTTON_LEFT) {
    if (ui->down && ui->button != button) /* one at a time; the left one takes over */
      return pointer_move(ui);
    if (!h || !(h->flags & RW_ANY_BUTTON))
      return button == RW_BUTTON_RIGHT ? context_click(ui) : rwi_update_hot(ui);
  }
  ui->click_count = id == ui->down_id && same_spot && button == ui->button &&
                            ui->now - ui->down_at < DOUBLE_CLICK_MS
                        ? ui->click_count + 1
                        : 1;
  ui->button = button;
  ui->strayed = false;
  ui->down_id = id;
  ui->down_at = ui->now;
  ui->down = true;
  ui->touch = touch;
  ui->glide = NULL;
  ui->press_x = ui->mx;
  ui->press_y = ui->my;
  ui->active = id;
  ui->active_flags = h ? h->flags : 0u;
  ui->in.pressed = id;
  rwi_drag_end(ui, false); /* in case the end of the last one was missed */
  if (button == RW_BUTTON_LEFT)
    rwi_drag_press(ui);
  rwi_set_hot(ui, id);
  if (ui->composition) /* the text cursor may move */
    rwi_new_text_session(ui);

  if (ui->active_flags & RW_FOCUSABLE)
    rwi_set_focus(ui, id, ui->active_flags, false);
  else if (ui->active_flags & RW_OPTION)
    rwi_option_pressed(ui, id);
  else if (ui->popup_count == 0) /* choosing from a popup leaves the focus on its owner */
    rwi_set_focus(ui, 0u, 0u, false);
  return true;
}

static void pointer_up(rw_ui *ui, bool cancel) {
  rw_id id = id_under_pointer(ui);
  if (rwi_drags(ui)) {
    bool rested = ui->drag.resting && !cancel;
    rwi_drag_end(ui, !cancel && !rested);
    if (rested) /* a long press after all */
      ui->in.context = id;
  }
  if (ui->dragging && ui->touch && !cancel && !ui->still &&
      ui->now - ui->drag_at <= GLIDE_REST_MS &&
      ui->drag_speed * ui->drag_speed > GLIDE_START * GLIDE_START) {
    ui->glide = ui->drag_scroll;
    ui->glide_speed = ui->drag_speed;
    ui->glide_rest = 0.0f;
    ui->glided_at = ui->now;
  }
  if (!cancel && !ui->dragging && ui->active && ui->active == id) {
    ui->in.clicked = id;
    if (ui->button == RW_BUTTON_RIGHT && !ui->strayed)
      ui->in.context = id;
  }
  ui->in.let_go = ui->active;
  ui->active = 0u;
  ui->active_flags = 0u;
  ui->down = ui->dragging = false;
  ui->drag_scroll = NULL;
  rwi_set_hot(ui, id);
}

/* ---- Scrolling without events ---- */

/* How far the pointer is into the zone near an edge, from -1 to 1. What lies along the edge of the
 * window can also be scrolled from outside. */
static float edge_depth(const rw_ui *ui, int axis, int **scroll) {
  int x = rwi_clamp(ui->mx, EDGE_MARGIN, rwi_max(ui->w - 1 - EDGE_MARGIN, EDGE_MARGIN));
  int y = rwi_clamp(ui->my, EDGE_MARGIN, rwi_max(ui->h - 1 - EDGE_MARGIN, EDGE_MARGIN));
  for (int way = -1; way <= 1 && ui->drag.source && !ui->drag.resting; way += 2) {
    const rwi_region *r = NULL;
    int size, zone, into;
    *scroll = scroll_at(ui, x, y, axis, way, &r);
    if (!*scroll)
      continue;
    size = axis == RWI_AXIS_X ? r->rect.w : r->rect.h;
    zone = rwi_clamp(size / 4, 1, EDGE_ZONE);
    into = axis == RWI_AXIS_X ? ui->mx - r->rect.x : ui->my - r->rect.y;
    into = rwi_min(zone - (way < 0 ? into : size - 1 - into), zone);
    if (into > 0)
      return (float)(way * into) / (float)zone;
  }
  return 0.0f;
}

bool rwi_glides(const rw_ui *ui) {
  int *scroll;
  return ui->glide || edge_depth(ui, RWI_AXIS_Y, &scroll) != 0.0f ||
         edge_depth(ui, RWI_AXIS_X, &scroll) != 0.0f;
}

void rwi_glide(rw_ui *ui) {
  int ms = (int)(ui->now - ui->glided_at < STEP_MAX_MS ? ui->now - ui->glided_at : STEP_MAX_MS);
  int *scroll, whole;
  ui->glided_at = ui->now;
  if (ui->glide) {
    for (int i = 0; i < ms; ++i) {
      ui->glide_rest += ui->glide_speed;
      ui->glide_speed *= GLIDE_KEEPS;
    }
    whole = (int)ui->glide_rest;
    ui->glide_rest -= (float)whole;
    if ((whole && !scroll_to(ui->glide, ui->glide[RWI_SCROLL_POS] + whole)) ||
        ui->glide_speed * ui->glide_speed < GLIDE_STOP * GLIDE_STOP)
      ui->glide = NULL;
  }
  for (int axis = RWI_AXIS_Y; axis <= RWI_AXIS_X; ++axis) {
    float depth = edge_depth(ui, axis, &scroll);
    ui->edge_rest[axis] =
        depth != 0.0f ? ui->edge_rest[axis] + depth * EDGE_SPEED * (float)ms : 0.0f;
    whole = (int)ui->edge_rest[axis];
    ui->edge_rest[axis] -= (float)whole;
    if (whole)
      (void)scroll_to(scroll, scroll[RWI_SCROLL_POS] + whole);
  }
}

/* ---- Keys ---- */

static void key_down(rw_ui *ui, const rwi_event *e) {
  const bool all = (ui->focus_flags & RW_ALL_KEYS) != 0u;
  ui->in.key = e->key;
  ui->in.mods = e->mods;
  if (rwi_drags(ui) && (e->key == RW_KEY_ESCAPE || e->key == RW_KEY_BACK)) {
    rwi_drag_end(ui, false);
    ui->active_flags = RW_DRAGGABLE; /* the pointer does nothing more until it is let go */
    ui->in.key_taken = true;
  } else if (e->key == RW_KEY_TAB &&
             (e->mods & ~(unsigned)RW_MOD_SHIFT) == (all ? RW_MOD_CTRL : 0u)) {
    move_focus(ui, (e->mods & RW_MOD_SHIFT) ? -1 : 1);
    ui->in.key_taken = true;
  } else if (rwi_options_key(ui, e->key, e->mods)) {
    ui->in.key_taken = true;
  } else if ((e->key == RW_KEY_ENTER || e->key == RW_KEY_SPACE) && e->mods == 0u && ui->focus &&
             !all && !(ui->focus_flags & RW_TEXT_INPUT)) {
    ui->in.clicked = ui->focus;
    ui->in.by_key = true;
    ui->in.key_taken = true;
  }
}

/* Default meaning of a key the view had no use for. */
bool rwi_key_fallback(rw_ui *ui, int key, unsigned mods) {
  const rwi_region *r = NULL;
  int *s, page;

  if (key == RW_KEY_BACK) {
    rw_ui_request_close(ui);
    return false;
  }
  if (mods & RW_MOD_CTRL) {
    if (key == '+' || key == '=')
      rw_zoom_by(ui, 1);
    else if (key == '-')
      rw_zoom_by(ui, -1);
    else if (key == '0')
      rw_zoom_reset(ui);
    return ui->invalid;
  }
  if (mods || (ui->focus_flags & RW_TEXT_INPUT))
    return false;

  if (key == RW_KEY_LEFT || key == RW_KEY_RIGHT) {
    s = scroll_at(ui, ui->mx, ui->my, RWI_AXIS_X, 0, NULL);
    return s && scroll_to(s, s[RWI_SCROLL_POS] + (key == RW_KEY_LEFT ? -WHEEL_STEP : WHEEL_STEP));
  }
  s = scroll_at(ui, ui->mx, ui->my, RWI_AXIS_Y, 0, &r);
  for (int i = 0; !s && i < ui->regions.count; ++i) {
    r = &ui->regions.at[i];
    if (r->state && r->layer >= ui->floor && r->state[RWI_SCROLL_MAX] > 0)
      s = r->state;
  }
  if (!s)
    return false;
  page = rwi_max(r->rect.h - 40, WHEEL_STEP);
  switch (key) {
  case RW_KEY_UP:
    return scroll_to(s, s[RWI_SCROLL_POS] - WHEEL_STEP);
  case RW_KEY_DOWN:
    return scroll_to(s, s[RWI_SCROLL_POS] + WHEEL_STEP);
  case RW_KEY_PAGE_UP:
    return scroll_to(s, s[RWI_SCROLL_POS] - page);
  case RW_KEY_PAGE_DOWN:
    return scroll_to(s, s[RWI_SCROLL_POS] + page);
  case RW_KEY_HOME:
    return scroll_to(s, 0);
  case RW_KEY_END:
    return scroll_to(s, s[RWI_SCROLL_MAX]);
  default:
    return false;
  }
}

/* ---- Dispatch ---- */

static bool scroll_event(rw_ui *ui, int axis, int delta) {
  const rwi_region *r = delta ? region_at(ui, ui->mx, ui->my, axis, delta, true) : NULL;
  int *s;
  if (!r)
    return false;
  if (!r->state) {
    ui->in.wheel = r->id;
    *(axis == RWI_AXIS_X ? &ui->in.wheel_x : &ui->in.wheel_y) = delta;
    return true;
  }
  s = r->state + axis * RWI_SCROLL_AXIS;
  return scroll_to(s, s[RWI_SCROLL_POS] + delta);
}

/* Returns whether the view wants to know. */
static bool key_state(rw_ui *ui, const rwi_event *e) {
  if (e->type == RWI_EV_KEYS_UP) {
    memcpy(ui->in.released, ui->held, sizeof(ui->held));
    memset(ui->held, 0, sizeof(ui->held));
    ui->mods = 0u;
  } else if (e->type == RWI_EV_MODS) {
    ui->mods = e->mods;
  } else if (e->down) {
    ui->held[e->key / 32] |= 1u << (e->key % 32);
  } else {
    ui->in.released[e->key / 32] = ui->held[e->key / 32] & 1u << (e->key % 32);
    ui->held[e->key / 32] &= ~(1u << (e->key % 32));
  }
  return ui->watches_keys;
}

bool rwi_interpret(rw_ui *ui, rwi_event *e) {
  if (e->type <= RWI_EV_CONTEXT) {
    if (e->type != RWI_EV_MOVE || e->x != ui->mx || e->y != ui->my)
      ui->pointer_rests = false;
    ui->mx = e->x;
    ui->my = e->y;
    ui->has_pointer = true;
  } else if (e->type == RWI_EV_DRAG_OVER || e->type == RWI_EV_DRAG_DROP) {
    ui->mx = e->x;
    ui->my = e->y;
  }
  switch (e->type) {
  case RWI_EV_MOVE:
    return pointer_move(ui);
  case RWI_EV_DOWN:
    return pointer_down(ui, e->button, e->key != 0);
  case RWI_EV_UP:
    if (e->button != (ui->down ? ui->button : RW_BUTTON_LEFT))
      return pointer_move(ui);
    /* fall through */
  case RWI_EV_CANCEL:
    pointer_up(ui, e->type == RWI_EV_CANCEL);
    return true;
  case RWI_EV_CONTEXT:
    if (rwi_drags(ui) || (ui->down && (ui->dragging || (ui->active_flags & RW_DRAGGABLE))))
      return false; /* a finger that rests for a moment */
    if (ui->down && ui->touch && ui->press_source.id) {
      rwi_drag_begin(ui, true);
      return true;
    }
    return context_click(ui);
  case RWI_EV_LEAVE:
    ui->has_pointer = ui->down;
    return !ui->down && rwi_set_hot(ui, 0u);
  case RWI_EV_SCROLL: {
    bool moved = scroll_event(ui, RWI_AXIS_Y, e->y);
    ui->glide = NULL;
    return scroll_event(ui, RWI_AXIS_X, e->x) || moved;
  }
  case RWI_EV_KEY:
    key_down(ui, e);
    return true;
  case RWI_EV_KEY_STATE:
  case RWI_EV_KEYS_UP:
  case RWI_EV_MODS:
    return key_state(ui, e);
  case RWI_EV_TEXT:
    if (ui->drop_text) {
      ui->drop_text = false;
      return false;
    }
    memcpy(ui->in.text, e->text, sizeof(ui->in.text));
    rwi_drop_composition(ui); /* this is its result */
    return ui->focus != 0u;
  case RWI_EV_COMPOSE:
    return rwi_compose(ui, e);
  case RWI_EV_ERASE:
    ui->in.erase_before = e->x;
    ui->in.erase_after = e->y;
    return ui->focus != 0u;
  case RWI_EV_CLOSE:
    ui->in.close = true;
    return true;
  case RWI_EV_FILES:
    return rwi_files_chosen(ui, e);
  case RWI_EV_SELECT:
    ui->in.select = true;
    ui->in.select_anchor = e->x;
    ui->in.select_caret = e->y;
    return ui->focus != 0u;
  case RWI_EV_DRAG_OVER:
  case RWI_EV_DRAG_LEAVE:
  case RWI_EV_DRAG_DROP:
    return rwi_drag_outside(ui, e);
  }
  return false;
}
