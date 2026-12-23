/* Events, focus, identity, scrolling, overlays, timing and painting. */
#include "test.h"

#include <stdio.h>
#include <stdlib.h>

/* ---- Clicks, identity, disabled ---- */

typedef struct buttons {
  int a, b, runs;
  bool disabled, swap;
  rw_rect ra, rb;
} buttons;

static void buttons_view(rw_ui *ui, void *user) {
  buttons *m = user;
  ++m->runs;
  rw_disabled_begin(ui, m->disabled);
  rw_disabled_begin(ui, false);
  if (rw_button(ui, "Same"))
    ++m->a;
  m->ra = rw_last_rect(ui);
  rw_disabled_end(ui);
  rw_disabled_end(ui);
  if (rw_button(ui, "Same"))
    ++m->b;
  m->rb = rw_last_rect(ui);
}

static void test_clicks(void) {
  buttons m = {0};
  driver d = drive(buttons_view, &m);
  click(&d, m.ra);
  CHECK_INT(m.a, 1);
  CHECK_INT(m.b, 0);
  click(&d, m.rb);
  CHECK_INT(m.b, 1);

  /* Released elsewhere: no click. */
  press(&d, m.ra.x + 2, m.ra.y + 2);
  release(&d, 300, 200);
  press(&d, m.ra.x + 2, m.ra.y + 2);
  release(&d, m.rb.x + 2, m.rb.y + 2);
  CHECK_INT(m.a, 1);
  CHECK_INT(m.b, 1);

  m.disabled = true;
  rw_ui_invalidate(d.ui);
  update(&d);
  click(&d, m.ra);
  CHECK_INT(m.a, 1);

  /* Whole click in one batch, as after a slow frame. */
  m.disabled = false;
  rw_ui_invalidate(d.ui);
  rw_ui_pointer_down(d.ui, m.ra.x + 2, m.ra.y + 2);
  rw_ui_pointer_up(d.ui, m.ra.x + 2, m.ra.y + 2);
  rw_ui_pointer_down(d.ui, m.rb.x + 2, m.rb.y + 2);
  rw_ui_pointer_up(d.ui, m.rb.x + 2, m.rb.y + 2);
  update(&d);
  CHECK_INT(m.a, 2);
  CHECK_INT(m.b, 2);
  drive_end(&d);
}

static void test_idle(void) {
  buttons m = {0};
  driver d = drive(buttons_view, &m);
  int runs = m.runs;
  CHECK_INT(rw_ui_wake_delay(d.ui, d.now), -1);
  CHECK(!update(&d));
  wait_ms(&d, 100000);
  CHECK_INT(m.runs, runs);
  /* Moving within empty space neither runs the view nor repaints. */
  rw_ui_pointer_move(d.ui, 300, 200);
  CHECK(!update(&d));
  rw_ui_pointer_move(d.ui, 301, 200);
  CHECK(!update(&d));
  CHECK_INT(m.runs, runs);
  rw_ui_pointer_move(d.ui, m.ra.x + 1, m.ra.y + 1);
  CHECK(update(&d)); /* hover */
  CHECK_INT(rw_ui_get_cursor(d.ui), RW_CURSOR_HAND);
  rw_ui_pointer_leave(d.ui);
  CHECK(update(&d));
  CHECK_INT(rw_ui_get_cursor(d.ui), RW_CURSOR_ARROW);
  drive_end(&d);
}

static void test_focus(void) {
  buttons m = {0};
  driver d = drive(buttons_view, &m);
  key(&d, RW_KEY_TAB, 0u);
  key(&d, RW_KEY_ENTER, 0u);
  CHECK_INT(m.a, 1);
  key(&d, RW_KEY_TAB, 0u);
  key(&d, RW_KEY_SPACE, 0u);
  CHECK_INT(m.b, 1);
  key(&d, RW_KEY_TAB, 0u); /* wraps around */
  key(&d, RW_KEY_ENTER, 0u);
  CHECK_INT(m.a, 2);
  key(&d, RW_KEY_TAB, RW_MOD_SHIFT);
  key(&d, RW_KEY_ENTER, 0u);
  CHECK_INT(m.b, 2);
  drive_end(&d);
}

/* ---- Scrolling and virtual lists ---- */

typedef struct lists {
  int count, built, first, last, clicked;
  rw_rect area;
} lists;

static void list_view(rw_ui *ui, void *user) {
  lists *m = user;
  char name[16];
  rw_list l;
  rw_scroll_begin(ui, "list", 200);
  m->built = 0;
  m->first = -1;
  l = rw_list_begin(ui, m->count, 20);
  while (rw_list_next(ui, &l)) {
    if (m->first < 0)
      m->first = l.index;
    m->last = l.index;
    ++m->built;
    (void)snprintf(name, sizeof(name), "%d", l.index);
    rw_height(ui, 18);
    if (rw_button(ui, name))
      m->clicked = l.index;
  }
  rw_scroll_end(ui);
}

static void test_scrolling(void) {
  lists m = {.count = 1000000, .clicked = -1};
  driver d = drive(list_view, &m);
  CHECK_INT(m.first, 0);
  CHECK(m.built <= 12);

  move_to(&d, 100, 100);
  rw_ui_wheel(d.ui, -1.0f);
  update(&d);
  CHECK_INT(m.first, 48 / 20);
  rw_ui_wheel(d.ui, 5.0f);
  update(&d);
  CHECK_INT(m.first, 0);

  key(&d, RW_KEY_END, 0u);
  CHECK_INT(m.last, 999999);
  CHECK(m.built <= 12);
  key(&d, RW_KEY_HOME, 0u);

  /* Dragging the content scrolls and does not click. */
  press(&d, 20, 150);
  move_to(&d, 20, 50);
  release(&d, 20, 50);
  CHECK_INT(m.clicked, -1);
  CHECK_INT(m.first, 5);
  press(&d, 20, 13);
  release(&d, 20, 13);
  CHECK_INT(m.clicked, 5);

  /* Dragging the scroll bar to the end. */
  press(&d, 394, 20);
  move_to(&d, 394, 290);
  CHECK_INT(m.last, 999999);
  release(&d, 394, 290);

  /* Shrinking content pulls the position back. */
  m.count = 3;
  rw_ui_invalidate(d.ui);
  update(&d);
  CHECK_INT(m.first, 0);
  CHECK_INT(m.last, 2);

  /* High-resolution wheels accumulate small steps. */
  m.count = 100;
  rw_ui_invalidate(d.ui);
  update(&d);
  move_to(&d, 100, 100);
  for (int i = 0; i < 48; ++i)
    rw_ui_wheel(d.ui, -1.0f / 48.0f);
  update(&d);
  CHECK_INT(m.first, 48 / 20);
  drive_end(&d);
}

/* ---- Overlays ---- */

typedef struct overlays {
  bool modal, back;
  int behind, inside, item, shortcut;
  rw_rect r_behind, r_inside, r_menu, r_item;
} overlays;

static void overlay_view(rw_ui *ui, void *user) {
  overlays *m = user;
  if (rw_button(ui, "Behind"))
    ++m->behind;
  m->r_behind = rw_last_rect(ui);
  if (rw_shortcut(ui, 0u, 'S'))
    ++m->shortcut;
  RW_MODAL(ui, "Dialog", &m->modal) {
    if (rw_button(ui, "Inside"))
      ++m->inside;
    m->r_inside = rw_last_rect(ui);
    RW_MENU(ui, "Menu") {
      if (rw_menu_item(ui, "First"))
        m->item = 1;
      if (rw_menu_item(ui, "Second"))
        m->item = 2;
      m->r_item = rw_last_rect(ui);
    }
    if (!m->r_item.w)
      m->r_menu = rw_last_rect(ui);
  }
  if (rw_back_pressed(ui))
    m->back = true;
}

static void test_overlays(void) {
  overlays m = {0};
  driver d = drive(overlay_view, &m);
  key(&d, 's', 0u);
  CHECK_INT(m.shortcut, 1);

  m.modal = true;
  rw_ui_invalidate(d.ui);
  update(&d);
  key(&d, 's', 0u); /* the dialog blocks shortcuts of the view below */
  CHECK_INT(m.shortcut, 1);
  click(&d, m.r_inside);
  CHECK_INT(m.inside, 1);

  /* Focus stays inside. */
  for (int i = 0; i < 6; ++i)
    key(&d, RW_KEY_TAB, 0u);
  CHECK_INT(m.behind, 0);

  /* Menu on top of the dialog; Escape closes the innermost first. */
  click(&d, m.r_menu);
  CHECK(m.r_item.w > 0);
  key(&d, RW_KEY_ESCAPE, 0u);
  CHECK(m.modal);
  m.r_item.w = 0;
  rw_ui_invalidate(d.ui);
  update(&d);
  CHECK_INT(m.r_item.w, 0);
  click(&d, m.r_menu);
  click(&d, m.r_item);
  CHECK_INT(m.item, 2);
  CHECK(m.modal);

  key(&d, RW_KEY_ESCAPE, 0u);
  CHECK(!m.modal);
  CHECK(!m.back);

  /* A click outside closes the dialog without reaching what is below. */
  m.modal = true;
  rw_ui_invalidate(d.ui);
  update(&d);
  click(&d, m.r_behind);
  CHECK(!m.modal);
  CHECK_INT(m.behind, 0);
  click(&d, m.r_behind);
  CHECK_INT(m.behind, 1);

  key(&d, RW_KEY_BACK, 0u);
  CHECK(m.back);
  CHECK(!rw_ui_should_quit(d.ui));
  drive_end(&d);
}

static void plain_view(rw_ui *ui, void *user) {
  (void)user;
  rw_text(ui, "x");
  if (rw_button(ui, "Toast"))
    rw_toast(ui, RW_TONE_ACCENT, "Hello");
  rw_tooltip(ui, "Tip");
}

static void test_timers(void) {
  driver d = drive(plain_view, NULL);
  rw_ui_pointer_move(d.ui, 20, 45);
  CHECK(update(&d));
  CHECK_INT(rw_ui_wake_delay(d.ui, d.now), 16); /* it fades in */
  settle(&d);
  CHECK_INT(rw_ui_wake_delay(d.ui, d.now), 500 - (int)(d.now - 10000u));
  d.now = 10500u;
  CHECK(update(&d)); /* tooltip appears */
  CHECK_INT(rw_ui_wake_delay(d.ui, d.now), -1);

  press(&d, 20, 45);
  release(&d, 20, 45);
  rw_ui_pointer_leave(d.ui);
  update(&d);
  settle(&d);
  CHECK(rw_ui_wake_delay(d.ui, d.now) > 1000);
  wait_ms(&d, rw_ui_wake_delay(d.ui, d.now));
  CHECK_INT(rw_ui_wake_delay(d.ui, d.now), 16); /* it fades out */
  settle(&d);
  CHECK_INT(rw_ui_wake_delay(d.ui, d.now), -1);

  key(&d, RW_KEY_BACK, 0u); /* nobody wants it: leave the app */
  CHECK(rw_ui_should_quit(d.ui));
  drive_end(&d);
}

/* ---- Zoom, resizing, painting ---- */

static void test_painting(void) {
  enum { W = 400, H = 300 };
  uint32_t *px = calloc(W * H, sizeof(*px));
  uint32_t bg = rw_theme_dark.background & 0xffffffu;
  bool any = false;
  buttons m = {0};
  driver d = drive(buttons_view, &m);
  int width = m.ra.w;

  rw_ui_paint(d.ui, px, W, RW_PIXEL_BGRX);
  CHECK_INT(px[0] & 0xffffffu, bg);
  CHECK_INT(px[W * H - 1] & 0xffffffu, bg);
  for (int i = 0; i < W * H; ++i)
    any = any || (px[i] & 0xffffffu) != bg;
  CHECK(any);

  key(&d, '+', RW_MOD_CTRL);
  CHECK_INT(m.ra.w, width);
  rw_ui_paint(d.ui, px, W, RW_PIXEL_BGRX);
  click(&d, (rw_rect){m.ra.x * 2, m.ra.y * 2, m.ra.w * 2, m.ra.h * 2});
  CHECK_INT(m.a, 1);
  key(&d, '0', RW_MOD_CTRL);
  click(&d, m.ra);
  CHECK_INT(m.a, 2);

  /* Absurd window sizes. */
  rw_ui_set_viewport(d.ui, 1, 1, 1.0f);
  update(&d);
  rw_ui_paint(d.ui, px, W, RW_PIXEL_BGRX);
  rw_ui_set_viewport(d.ui, 30, 20, 3.0f);
  rw_ui_set_insets(d.ui, 50, 50, 50, 50);
  update(&d);
  rw_ui_paint(d.ui, px, W, RW_PIXEL_RGBA);
  drive_end(&d);
  free(px);
}

void test_ui(void) {
  test_clicks();
  test_idle();
  test_focus();
  test_scrolling();
  test_overlays();
  test_timers();
  test_painting();
}
