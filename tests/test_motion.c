/* Animations, what can be animated, and scrolling that goes on by itself. */
#include "test.h"

#include <stdlib.h>

static float distance(float a, float b) { return a < b ? b - a : a - b; }

/* ---- Curves and colors ---- */

static void test_curves(void) {
  for (int c = RW_EASE_OUT; c <= RW_LINEAR; ++c) {
    float highest = 0.0f, last = 0.0f;
    bool rises = true;
    CHECK(rw_ease((rw_curve)c, 0.0f) == 0.0f || c == RW_EASE_OUT_BACK);
    CHECK(distance(rw_ease((rw_curve)c, 0.0f), 0.0f) < 0.0001f);
    CHECK(rw_ease((rw_curve)c, 1.0f) == 1.0f);
    CHECK(rw_ease((rw_curve)c, 7.0f) == 1.0f);
    for (int i = 0; i <= 100; ++i) {
      float v = rw_ease((rw_curve)c, (float)i / 100.0f);
      rises = rises && v >= last;
      last = v;
      highest = v > highest ? v : highest;
    }
    CHECK(rises == (c != RW_EASE_OUT_BACK));
    CHECK((highest > 1.05f) == (c == RW_EASE_OUT_BACK));
  }
  CHECK(rw_mix(0x12345678u, 0xff00ff00u, 0.0f) == 0x12345678u);
  CHECK(rw_mix(0x12345678u, 0xff00ff00u, 1.0f) == 0xff00ff00u);
  CHECK(rw_mix(0x00000000u, 0xffffffffu, 0.5f) == 0x80808080u);
  CHECK(rw_mix(0xff000000u, 0xff0000ffu, 0.25f) == 0xff000040u);
}

/* ---- Values ---- */

typedef struct values {
  float target, value, appearing, spring;
  float highest;
  float bounce;
  rw_color color, wanted;
  bool shown, skip, wrong_first;
  int delay, runs, passes;
} values;

static void values_view(rw_ui *ui, void *user) {
  values *m = user;
  rw_motion motion = {100, m->delay, RW_LINEAR};
  float target = m->target;
  ++m->runs;
  if (m->wrong_first && m->passes++ == 0) { /* as before a layout has settled */
    target += 500.0f;
    rw_again(ui);
  }
  if (m->skip)
    return;
  m->value = rw_animate(ui, rw_make_id(ui, "value"), target, 100);
  m->appearing =
      rw_animate_ex(ui, rw_make_id(ui, "appearing"), 0.0f, m->shown ? 1.0f : 0.0f, motion);
  m->color = rw_animate_color(ui, rw_make_id(ui, "color"), m->wanted, 100);
  m->spring = rw_spring(ui, rw_make_id(ui, "spring"), m->target, 300, m->bounce);
  m->highest = m->spring > m->highest ? m->spring : m->highest;
}

static void set(driver *d) {
  rw_ui_invalidate(d->ui);
  update(d);
}

static void test_values(void) {
  values m = {.target = 10.0f, .wanted = 0xff000000u};
  driver d = drive(values_view, &m);
  float before;
  int runs;

  /* The first value is the target, and nothing is on its way. */
  CHECK(m.value == 10.0f && m.spring == 10.0f && m.appearing == 0.0f);
  CHECK_INT(rw_ui_wake_delay(d.ui, d.now), -1);

  m.target = 110.0f;
  m.wanted = 0xffffffffu;
  m.shown = true;
  set(&d);
  CHECK(m.value > 10.0f && m.value < 80.0f); /* the first step at once */
  CHECK_INT(rw_ui_wake_delay(d.ui, d.now), 16);
  runs = m.runs;
  CHECK(!update(&d)); /* at the same time: nothing to do */
  CHECK_INT(m.runs, runs);
  wait_ms(&d, 34);
  CHECK(distance(m.appearing, 0.5f) < 0.01f);
  CHECK((m.color & 0xffu) > 0x80u && (m.color & 0xffu) < 0xffu);

  /* Another target on the way: it goes on from where it is. */
  before = m.value;
  CHECK(before > 80.0f);
  m.target = 10.0f;
  rw_ui_invalidate(d.ui);
  update(&d);
  CHECK(m.value <= before && distance(m.value, before) < 45.0f);
  wait_ms(&d, 60);
  CHECK(m.value > 10.0f && m.value < 20.0f);
  settle(&d);
  CHECK(m.value == 10.0f && m.spring == 10.0f && m.appearing == 1.0f);
  CHECK_INT(m.color == 0xffffffffu, 1);
  CHECK_INT(rw_ui_wake_delay(d.ui, d.now), -1);

  /* Not asked for in one run: starts from the beginning. */
  m.skip = true;
  set(&d);
  m.skip = false;
  m.target = 70.0f;
  set(&d);
  CHECK(m.value == 70.0f);
  CHECK(m.appearing < 0.2f);
  settle(&d);

  /* Later, without running the view in the meantime. */
  m.shown = false;
  settle(&d);
  set(&d);
  settle(&d);
  m.shown = true;
  m.delay = 300;
  set(&d);
  CHECK(m.appearing == 0.0f);
  CHECK_INT(rw_ui_wake_delay(d.ui, d.now), 300);
  wait_ms(&d, 350);
  CHECK(distance(m.appearing, 0.5f) < 0.01f);
  settle(&d);

  /* Everything at once. */
  rw_set_motion(d.ui, false);
  m.target = -5.0f;
  m.shown = false;
  m.delay = 0;
  update(&d);
  CHECK(m.value == -5.0f && m.spring == -5.0f && m.appearing == 0.0f);
  CHECK_INT(rw_ui_wake_delay(d.ui, d.now), -1);
  drive_end(&d);
}

/* What the first pass gets wrong must not be visible. */
static void test_settling(void) {
  values m = {.target = 10.0f, .wrong_first = true};
  driver d = drive(values_view, &m);
  CHECK(m.value == 10.0f && m.spring == 10.0f);
  CHECK_INT(rw_ui_wake_delay(d.ui, d.now), -1);
  wait_ms(&d, 100);
  m.passes = 0;
  set(&d);
  CHECK(m.value == 10.0f);
  drive_end(&d);
}

static void test_springs(void) {
  for (int i = 0; i < 2; ++i) {
    values m = {.bounce = i ? 0.6f : 0.0f};
    driver d = drive(values_view, &m);
    int steps = 0;
    m.target = 100.0f;
    set(&d);
    while (rw_ui_wake_delay(d.ui, d.now) >= 0 && steps++ < 500)
      wait_ms(&d, 16);
    CHECK(m.spring == 100.0f);
    CHECK(i ? m.highest > 105.0f && m.highest < 180.0f : m.highest < 100.5f);
    CHECK(steps > 5 && steps < 120);
    drive_end(&d);
  }
}

/* ---- Folding, moving, fading, floating ---- */

typedef struct parts {
  bool open;
  int dx, clicks, in_fold;
  float opacity;
  rw_rect moved, below, floating, last;
  bool floats, inside, visible;
} parts;

static void parts_view(rw_ui *ui, void *user) {
  parts *m = user;
  m->inside = false;
  rw_text(ui, "First");
  RW_FOLD(ui, m->open) {
    m->inside = true;
    for (int i = 0; i < 3; ++i) {
      rw_push_id_int(ui, i);
      m->in_fold += rw_button(ui, "Inside");
      m->visible = rw_visible(ui, rw_last_rect(ui));
      m->last = rw_last_rect(ui);
      rw_pop_id(ui);
    }
  }
  rw_layout(ui, 10, 10);
  m->below = rw_item_rect(ui);
  RW_ROW(ui) {
    rw_offset(ui, m->dx, 0);
    m->clicks += rw_button(ui, "Moved");
    m->moved = rw_last_rect(ui);
    (void)rw_button(ui, "Neighbour");
  }
  RW_OPACITY(ui, 0.5f)
  RW_OPACITY(ui, m->opacity) rw_draw_rect(ui, (rw_rect){390, 290, 10, 10}, RW_RGB(255, 255, 255));
  if (m->floats) {
    m->floating = rw_float_begin(ui, rw_make_id(ui, "float"), m->moved.x, m->moved.y);
    if (rw_button(ui, "Above"))
      m->clicks += 100;
    rw_float_end(ui);
  }
}

static void test_parts(void) {
  static uint32_t px[400 * 300];
  parts m = {.opacity = 1.0f};
  driver d = drive(parts_view, &m);
  int closed = m.below.y, y, steps = 0;
  rw_rect rest = m.moved;

  CHECK(!m.inside);
  m.open = true;
  set(&d);
  CHECK(m.inside && !m.visible); /* it is there, but not to be seen yet */
  for (y = m.below.y; rw_ui_wake_delay(d.ui, d.now) >= 0; ++steps) {
    wait_ms(&d, 16);
    CHECK(m.below.y >= y);
    CHECK(m.below.y - y < 60);
    y = m.below.y;
  }
  CHECK(steps > 3);
  CHECK(m.visible);
  CHECK_INT(m.below.y, closed + 3 * 24 + 3 * 8);
  m.open = false;
  set(&d);
  CHECK(m.inside);
  settle(&d);
  CHECK(!m.inside);
  CHECK_INT(m.below.y, closed);

  /* The neighbours stay, the clicks move along. */
  m.dx = 220;
  rest = m.moved;
  set(&d);
  CHECK_INT(m.moved.x, rest.x + 220);
  CHECK_INT(m.moved.y, rest.y);
  click(&d, rest);
  CHECK_INT(m.clicks, 0);
  click(&d, m.moved);
  CHECK_INT(m.clicks, 1);

  /* On top of the button, also for clicks. */
  m.floats = true;
  set(&d);
  CHECK(m.floating.w > 20 && m.floating.w < 120);
  CHECK_INT(m.floating.h, 24);
  click(&d, m.floating);
  CHECK_INT(m.clicks, 101);
  m.floats = false;
  set(&d);

  rw_ui_paint(d.ui, px, 400, RW_PIXEL_BGRX);
  y = (int)(px[295 * 400 + 395] & 0xffu);
  CHECK(y > 0x7f && y < 0xa0);
  m.opacity = 0.0f;
  set(&d);
  rw_ui_paint(d.ui, px, 400, RW_PIXEL_BGRX);
  CHECK((px[295 * 400 + 395] & 0xffffffu) == (rw_theme_dark.background & 0xffffffu));
  drive_end(&d);
}

/* ---- Hovering ---- */

typedef struct fades {
  float level[12];
  int runs;
} fades;

static void fades_view(rw_ui *ui, void *user) {
  fades *m = user;
  ++m->runs;
  for (int i = 0; i < 12; ++i) {
    rw_interact(ui, rw_child_id(1u, &"abcdefghijkl"[i]), (rw_rect){0, i * 20, 100, 20}, 0u);
    m->level[i] = rw_hover_fade(ui);
  }
}

static void test_hovering(void) {
  fades m = {0};
  driver d = drive(fades_view, &m);
  float left;
  int runs;
  move_to(&d, 50, 10);
  CHECK(m.level[0] > 0.0f && m.level[0] < 1.0f);
  settle(&d);
  CHECK(m.level[0] == 1.0f);
  CHECK_INT(rw_ui_wake_delay(d.ui, d.now), -1);

  move_to(&d, 50, 30);
  wait_ms(&d, 40);
  left = m.level[0];
  CHECK(left > 0.3f && left < 1.0f && m.level[1] > 0.5f);
  move_to(&d, 50, 10); /* back: from there, not from the start */
  CHECK(m.level[0] >= left);
  settle(&d);
  CHECK(m.level[0] == 1.0f && m.level[1] == 0.0f);

  /* More of them than are remembered. */
  for (int i = 0; i < 12; ++i)
    move_to(&d, 50, 10 + i * 20);
  settle(&d);
  for (int i = 0; i < 12; ++i)
    CHECK(m.level[i] == (i == 11 ? 1.0f : 0.0f));

  /* Many events that mean nothing do not lead to more pictures than needed. */
  move_to(&d, 50, 10);
  runs = m.runs;
  for (int i = 0; i < 60; ++i) {
    ++d.now;
    move_to(&d, 40 + i % 2, 10);
  }
  CHECK(m.runs - runs >= 3 && m.runs - runs <= 5);
  drive_end(&d);
}

/* ---- A finger that lets go while scrolling ---- */

typedef struct feed {
  int top, clicked;
} feed;

static void feed_view(rw_ui *ui, void *user) {
  feed *m = user;
  RW_SCROLL(ui, "feed") {
    for (int i = 0; i < 200; ++i) {
      rw_push_id_int(ui, i);
      m->clicked += rw_button(ui, "Row");
      if (i == 0)
        m->top = rw_last_rect(ui).y;
      rw_pop_id(ui);
    }
  }
}

static void flick(driver *d, int step, int rest_ms) {
  rw_ui_touch_down(d->ui, 30, 200);
  update(d);
  for (int i = 1; i <= 8; ++i) {
    d->now += 10u;
    move_to(d, 30, 200 - i * step);
  }
  d->now += (uint64_t)rest_ms;
  release(d, 30, 200 - 8 * step);
  rw_ui_pointer_leave(d->ui);
  update(d);
}

static void test_gliding(void) {
  feed m = {0};
  driver d = drive(feed_view, &m);
  int start = m.top, let_go, at;
  flick(&d, 10, 5); /* 1 pixel per millisecond */
  let_go = m.top;
  CHECK_INT(let_go, start - 80);
  wait_ms(&d, 50);
  CHECK(m.top <= let_go - 40 && m.top >= let_go - 50);
  settle(&d);
  CHECK(m.top < let_go - 400 && m.top > let_go - 520);
  CHECK_INT(rw_ui_wake_delay(d.ui, d.now), -1);

  /* It had come to rest before. */
  at = m.top;
  flick(&d, 10, 200);
  settle(&d);
  CHECK_INT(m.top, at - 80);

  /* A finger stops it and does nothing else. */
  flick(&d, 10, 5);
  wait_ms(&d, 32);
  rw_ui_touch_down(d.ui, 30, 100);
  update(&d);
  at = m.top;
  wait_ms(&d, 100);
  release(&d, 30, 100);
  settle(&d);
  CHECK_INT(m.top, at);
  CHECK_INT(m.clicked, 0);

  /* Ends at the edge. */
  for (int i = 0; i < 5; ++i)
    flick(&d, -20, 0);
  settle(&d);
  CHECK_INT(m.top, start);

  /* A mouse does not throw. */
  press(&d, 30, 200);
  for (int i = 1; i <= 8; ++i) {
    d.now += 10u;
    move_to(&d, 30, 200 - i * 10);
  }
  release(&d, 30, 120);
  settle(&d);
  CHECK_INT(m.top, start - 80);
  drive_end(&d);
}

void test_motion(void) {
  test_curves();
  test_values();
  test_settling();
  test_springs();
  test_parts();
  test_hovering();
  test_gliding();
}
