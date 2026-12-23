/* Scroll regions, lazy content, panes, trees and context menus. */
#include "test.h"

#include <razorwings/component.h>

#include <stdio.h>

/* ---- Both directions ---- */

typedef struct pan {
  rw_scroll_opts opts;
  int item_w, items, jump;
  rw_rect first, last;
} pan;

static void pan_view(rw_ui *ui, void *user) {
  pan *p = user;
  rw_scroll_begin_ex(ui, "area", p->opts);
  if (p->jump >= 0)
    rw_scroll_to(ui, p->jump);
  p->jump = -1;
  for (int i = 0; i < p->items; ++i) {
    rw_rect r = rw_layout(ui, p->item_w, 20);
    if (i == 0)
      p->first = r;
    p->last = r;
  }
  rw_scroll_end(ui);
}

static void test_sideways(void) {
  pan p = {.opts = {.height = 100, .content_w = RW_FIT}, .item_w = 600, .items = 2, .jump = -1};
  driver d = drive(pan_view, &p);
  CHECK_INT(p.first.w, 600); /* wider than the region: not shrunk */
  move_to(&d, 50, 50);
  rw_ui_scroll_x(d.ui, 100);
  update(&d);
  CHECK_INT(p.first.x, 12 - 100);
  CHECK_INT(p.first.y, 12);
  rw_ui_wheel_x(d.ui, 1.0f);
  update(&d);
  CHECK(p.first.x > 12 - 100);
  rw_ui_scroll_x(d.ui, 10000);
  update(&d);
  CHECK_INT(p.first.x + p.first.w, 388); /* the end, and not further */

  /* The bar below: the region is 100 high, 10 of which belong to the bar. */
  press(&d, 13, 12 + 90 + 6);
  move_to(&d, 0, 12 + 90 + 6);
  release(&d, 0, 12 + 90 + 6);
  CHECK_INT(p.first.x, 12);

  /* Narrow content does not scroll, and is as wide as the region if it wants to. */
  p.item_w = RW_FILL;
  rw_ui_invalidate(d.ui);
  update(&d);
  CHECK_INT(p.first.w, 376);
  rw_ui_scroll_x(d.ui, 100);
  update(&d);
  CHECK_INT(p.first.x, 12);

  /* A finger scrolls in the direction it moves most. */
  p.item_w = 600;
  p.items = 20;
  rw_ui_invalidate(d.ui);
  update(&d);
  rw_ui_pointer_down(d.ui, 200, 80);
  for (int i = 1; i <= 10; ++i)
    rw_ui_pointer_move(d.ui, 200 - 5 * i, 80 - i);
  rw_ui_pointer_up(d.ui, 150, 70);
  update(&d);
  CHECK(p.first.x < 12 && p.first.y == 12);
  drive_end(&d);
}

static void test_following(void) {
  pan p = {.opts = {.height = 100, .follow_end = true}, .item_w = RW_FILL, .items = 3, .jump = -1};
  driver d = drive(pan_view, &p);
  CHECK_INT(p.first.y, 12);
  for (int i = 0; i < 10; ++i) {
    ++p.items;
    rw_ui_invalidate(d.ui);
    update(&d);
  }
  CHECK_INT(p.last.y + p.last.h, 112); /* new lines are in view */
  move_to(&d, 50, 50);
  rw_ui_scroll(d.ui, -40);
  update(&d);
  CHECK_INT(p.last.y + p.last.h, 152);
  ++p.items;
  rw_ui_invalidate(d.ui);
  update(&d);
  CHECK_INT(p.last.y + p.last.h, 180); /* someone is reading: do not move */
  p.jump = 50;
  rw_ui_invalidate(d.ui);
  update(&d);
  CHECK_INT(p.first.y, 12 - 50);
  p.jump = 100000;
  rw_ui_invalidate(d.ui);
  update(&d);
  CHECK_INT(p.last.y + p.last.h, 112);
  drive_end(&d);
}

static void growing_view(rw_ui *ui, void *user) {
  pan *p = user;
  rw_max_height(ui, 80);
  RW_SCROLL(ui, "grows") {
    for (int i = 0; i < p->items; ++i)
      p->last = rw_layout(ui, RW_FILL, 20);
  }
  p->first = rw_layout(ui, RW_FILL, 10);
}

static void test_growing(void) {
  pan p = {.items = 1};
  driver d = drive(growing_view, &p);
  CHECK_INT(p.first.y, 12 + 20 + 8);
  p.items = 2;
  rw_ui_invalidate(d.ui);
  update(&d);
  CHECK_INT(p.first.y, 12 + 48 + 8);
  p.items = 9;
  rw_ui_invalidate(d.ui);
  update(&d);
  CHECK_INT(p.first.y, 12 + 80 + 8);
  drive_end(&d);
}

/* ---- Lazy content ---- */

typedef struct feed {
  int built, runs;
  int top[200], clicked;
} feed;

static void feed_view(rw_ui *ui, void *user) {
  feed *f = user;
  f->built = 0;
  ++f->runs;
  RW_SCROLL(ui, "feed") {
    for (int i = 0; i < 200; ++i) {
      rw_push_id_int(ui, i);
      RW_LAZY(ui, 30) {
        char text[32];
        ++f->built;
        f->top[i] = rw_layout(ui, RW_FILL, 20 + i % 7 * 15).y; /* estimates are wrong */
        snprintf(text, sizeof(text), "Button %d", i);
        if (rw_button(ui, text))
          f->clicked = i;
      }
      rw_pop_id(ui);
    }
  }
}

static void test_lazy(void) {
  feed f = {.clicked = -1};
  driver d = drive(feed_view, &f);
  int most = f.built, before;
  move_to(&d, 100, 100);
  CHECK(f.built > 3 && f.built < 20);
  for (int i = 0; i < 100; ++i) {
    rw_ui_scroll(d.ui, 90);
    update(&d);
    most = f.built > most ? f.built : most;
  }
  CHECK(most < 20);
  /* To the end, and back up through parts never seen before: what is visible must not jump. */
  rw_ui_scroll(d.ui, 1000000);
  update(&d);
  CHECK(f.top[199] > 0 && f.top[199] < 288);
  {
    feed g = {.clicked = -1};
    driver e = drive(feed_view, &g);
    int jumps = 0;
    move_to(&e, 100, 100);
    rw_ui_scroll(e.ui, 1000000);
    update(&e);
    memset(g.top, 0, sizeof(g.top)); /* forget the passes before it settled */
    rw_ui_invalidate(e.ui);
    update(&e);
    for (int step = 0; step < 100; ++step) {
      int at = 0;
      while (at < 199 && (g.top[at] < 100 || g.top[at] > 288))
        ++at;
      before = g.top[at];
      memset(g.top, 0, sizeof(g.top));
      rw_ui_scroll(e.ui, -40);
      update(&e);
      jumps += g.top[at] != before + 40;
    }
    CHECK_INT(jumps, 0);
    drive_end(&e);
  }
  drive_end(&d);

  /* Tab gets to parts that have not been built. */
  memset(&f, 0, sizeof(f));
  d = drive(feed_view, &f);
  for (int i = 0; i <= 60; ++i)
    key(&d, RW_KEY_TAB, 0u);
  key(&d, RW_KEY_ENTER, 0u);
  CHECK_INT(f.clicked, 60);
  drive_end(&d);
}

/* ---- Panes, trees, context menus ---- */

typedef struct ide {
  int left, right, bottom, changes, deleted, clicks;
  rw_rect center, bar_l, bar_r, bar_b, leaf, node, item;
  bool shown;
} ide;

static void ide_view(rw_ui *ui, void *user) {
  ide *m = user;
  rw_flex(ui, 1);
  RW_ROW(ui) {
    rw_width(ui, m->left);
    RW_COL(ui) {
      m->shown = false;
      RW_TREE(ui, "src", true) {
        m->node = rw_last_rect(ui);
        RW_TREE(ui, "core", false) rw_text(ui, "hidden");
        m->clicks += rw_button(ui, "leaf");
        m->leaf = rw_last_rect(ui);
        m->shown = true;
        RW_CONTEXT_MENU(ui, "leaf menu") {
          rw_menu_item(ui, "Rename to something rather long, wider than the menu usually is");
          if (rw_menu_item(ui, "Delete"))
            ++m->deleted;
          m->item = rw_last_rect(ui);
        }
      }
    }
    m->changes += rw_splitter(ui, "l", &m->left, 60, 150);
    m->bar_l = rw_last_rect(ui);
    rw_flex(ui, 1);
    RW_COL(ui) {
      rw_flex(ui, 1);
      m->center = rw_layout(ui, RW_FILL, 1);
      m->changes += rw_splitter(ui, "b", &m->bottom, 20, 200);
      m->bar_b = rw_last_rect(ui);
      rw_height(ui, m->bottom);
      RW_COL(ui) rw_text(ui, "output");
    }
    m->changes += rw_splitter(ui, "r", &m->right, 40, 150);
    m->bar_r = rw_last_rect(ui);
    rw_width(ui, m->right);
    RW_COL(ui) rw_text(ui, "properties");
  }
}

static void drag(driver *d, rw_rect r, int dx, int dy) {
  int x = r.x + r.w / 2, y = r.y + r.h / 2;
  move_to(d, x, y);
  press(d, x, y);
  move_to(d, x + dx, y + dy);
  release(d, x + dx, y + dy);
}

static void test_panes(void) {
  ide m = {.left = 100, .right = 80, .bottom = 60};
  driver d = drive(ide_view, &m);
  int center = 376 - 100 - 80 - 4 * 8 - 2;
  CHECK_INT(m.center.w, center);
  drag(&d, m.bar_l, 20, 0);
  CHECK_INT(m.left, 120);
  CHECK_INT(m.center.w, center - 20);
  drag(&d, m.bar_l, 500, 0);
  CHECK_INT(m.left, 150);
  drag(&d, m.bar_l, -500, 0);
  CHECK_INT(m.left, 60);
  drag(&d, m.bar_r, -20, 0); /* belongs to the pane after it: grows to the left */
  CHECK_INT(m.right, 100);
  drag(&d, m.bar_b, 0, -30);
  CHECK_INT(m.bottom, 90);
  move_to(&d, m.bar_b.x + 5, m.bar_b.y);
  CHECK_INT(rw_ui_get_cursor(d.ui), RW_CURSOR_RESIZE_V);
  move_to(&d, m.bar_l.x, m.bar_l.y + 50);
  CHECK_INT(rw_ui_get_cursor(d.ui), RW_CURSOR_RESIZE_H);
  m.changes = 0;
  rw_ui_invalidate(d.ui);
  update(&d);
  CHECK_INT(m.changes, 0);
  drive_end(&d);
}

static void test_trees(void) {
  ide m = {.left = 150, .right = 80, .bottom = 60};
  driver d = drive(ide_view, &m);
  CHECK(m.shown);
  CHECK(m.leaf.x > m.node.x);
  click(&d, m.node);
  settle(&d);
  CHECK(!m.shown);
  click(&d, m.node);
  CHECK(m.shown);
  drive_end(&d);
}

static void test_context_menu(void) {
  ide m = {.left = 150, .right = 80, .bottom = 60};
  driver d = drive(ide_view, &m);
  static uint32_t with[400 * 300], without[400 * 300];
  int x = m.leaf.x + 5, y = m.leaf.y + 5, widest = 0;
  move_to(&d, x, y);
  settle(&d);
  rw_ui_paint(d.ui, without, 400, RW_PIXEL_BGRX);
  rw_ui_context_click(d.ui, x, y);
  update(&d);
  settle(&d);
  rw_ui_paint(d.ui, with, 400, RW_PIXEL_BGRX);
  for (int i = 0; i < 400 * 300; ++i)
    widest = with[i] != without[i] && i % 400 > widest ? i % 400 : widest;
  CHECK(widest - x > 300); /* the menu is as wide as its longest item */
  /* A second right click somewhere else closes it, a left click chooses. */
  rw_ui_context_click(d.ui, 390, 290);
  update(&d);
  rw_ui_paint(d.ui, with, 400, RW_PIXEL_BGRX);
  CHECK(memcmp(with + 400 * 200, without + 400 * 200, 400 * 50 * 4) == 0);
  rw_ui_context_click(d.ui, x, y);
  update(&d);
  click(&d, m.item);
  CHECK_INT(m.deleted, 1);

  /* A finger that rests: opens the menu, and lifting it does not click. */
  press(&d, x, y);
  rw_ui_context_click(d.ui, x, y);
  update(&d);
  release(&d, x, y);
  CHECK_INT(m.clicks, 0);
  click(&d, m.item);
  CHECK_INT(m.deleted, 2);
  click(&d, m.leaf);
  CHECK_INT(m.clicks, 1);
  /* While something is being dragged, resting means nothing. */
  x = m.bar_l.x + 4, y = m.bar_l.y + 100;
  move_to(&d, x, y);
  press(&d, x, y);
  rw_ui_context_click(d.ui, x, y);
  update(&d);
  move_to(&d, x - 20, y);
  release(&d, x - 20, y);
  CHECK_INT(m.left, 130);
  drive_end(&d);
}

/* ---- State ---- */

static int first_row;

static void rows_view(rw_ui *ui, void *user) {
  rw_list l;
  (void)user;
  rw_scroll_begin(ui, "list", 200);
  l = rw_list_begin(ui, 1000, 20);
  first_row = -1;
  while (rw_list_next(ui, &l)) {
    if (first_row < 0)
      first_row = l.index;
    rw_button(ui, "x");
  }
  rw_scroll_end(ui);
}

/* State that is in use must survive any number of updates that do not run the view. */
static void test_idle_updates(void) {
  driver d = drive(rows_view, NULL);
  int before;
  move_to(&d, 100, 100);
  rw_ui_wheel(d.ui, -5.0f);
  update(&d);
  before = first_row;
  CHECK(before > 0);
  for (int i = 0; i < 9000; ++i)
    move_to(&d, 300 + i % 2, 280);
  move_to(&d, 100, 100);
  rw_ui_wheel(d.ui, -1.0f);
  update(&d);
  CHECK(first_row > before);
  drive_end(&d);
}

void test_scroll(void) {
  test_sideways();
  test_following();
  test_growing();
  test_lazy();
  test_panes();
  test_trees();
  test_context_menu();
  test_idle_updates();
}
