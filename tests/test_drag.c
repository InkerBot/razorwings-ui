/* Drag and drop, lists that can be sorted, and things that come from other programs. */
#include "test.h"

#include <razorwings/drag.h>

#include <stdlib.h>

/* ---- Between widgets ---- */

typedef struct desk {
  int clicks, dragged_runs, context;
  int in_box, in_inner, in_other; /* value + 1 of what was dropped */
  bool over_box, over_inner, away, preview, any, hovered, gone;
  rw_rect source, box, inner, other, shown;
  int seen;
} desk;

static void desk_view(rw_ui *ui, void *user) {
  desk *m = user;
  int value = 41;
  rw_drop drop;
  const int *data;
  m->any = rw_dragged(ui, "thing") != NULL;
  if (!m->gone) {
    RW_CARD(ui) {
      m->source = rw_item_rect(ui);
      m->away = rw_drag_source(ui, "thing", &value, sizeof(value));
      m->clicks += rw_button(ui, "Source");
      m->hovered = rw_hovered(ui);
      m->context += rw_context_clicked(ui);
    }
  }
  value = 0; /* the data has been copied */
  RW_CARD(ui) {
    m->box = rw_item_rect(ui);
    drop = rw_drop_target(ui, "thing");
    m->over_box = drop.over;
    if (drop.dropped)
      m->in_box = *(const int *)drop.data + 1;
    rw_text(ui, "Box");
    rw_layout(ui, 100, 30);
    m->inner = rw_item_rect(ui);
    drop = rw_drop_target(ui, "thing");
    m->over_inner = drop.over;
    if (drop.dropped)
      m->in_inner = *(const int *)drop.data + 1;
    if (drop.data)
      m->seen = *(const int *)drop.data;
  }
  rw_layout(ui, 100, 30);
  m->other = rw_item_rect(ui);
  drop = rw_drop_target(ui, "other");
  CHECK(!drop.over && !drop.data);
  if (drop.dropped)
    m->in_other = 1;
  m->shown = (rw_rect){0, 0, 0, 0};
  if (m->preview && (data = rw_dragged_begin(ui, "thing")) != NULL) {
    CHECK_INT(*data, 41);
    (void)rw_button(ui, "Source"); /* not in the way of what is below */
    m->shown = rw_last_rect(ui);
    CHECK(rw_dragged_begin(ui, "thing") == NULL);
    rw_dragged_end(ui);
  }
}

static int mid_x(rw_rect r) { return r.x + r.w / 2; }
static int mid_y(rw_rect r) { return r.y + r.h / 2; }

static void test_between(void) {
  desk m = {0};
  driver d = drive(desk_view, &m);
  int x = m.source.x + 20, y = m.source.y + 20;

  /* A click is still a click, and so is one that trembles. */
  press(&d, x, y);
  move_to(&d, x + 3, y);
  release(&d, x + 3, y);
  CHECK_INT(m.clicks, 1);

  /* Starting on the button inside. */
  press(&d, x, y);
  move_to(&d, x + 10, y);
  CHECK(m.away && m.any && !m.hovered);
  CHECK_INT(m.seen, 41);
  CHECK_INT(rw_ui_get_cursor(d.ui), RW_CURSOR_FORBIDDEN);
  move_to(&d, mid_x(m.box), m.box.y + 5);
  CHECK(m.over_box && !m.over_inner);
  CHECK_INT(rw_ui_get_cursor(d.ui), RW_CURSOR_GRABBING);
  move_to(&d, mid_x(m.inner), mid_y(m.inner)); /* the innermost one */
  CHECK(!m.over_box && m.over_inner);
  release(&d, mid_x(m.inner), mid_y(m.inner));
  CHECK_INT(m.in_inner, 42);
  CHECK_INT(m.in_box, 0);
  CHECK_INT(m.clicks, 1);
  CHECK(!m.away && !m.any);
  CHECK_INT(rw_ui_get_cursor(d.ui), RW_CURSOR_ARROW);
  settle(&d);
  CHECK_INT(rw_ui_wake_delay(d.ui, d.now), -1);

  /* Not onto something of another type, not outside. */
  m.in_inner = 0;
  press(&d, x, y);
  move_to(&d, mid_x(m.other), mid_y(m.other));
  release(&d, mid_x(m.other), mid_y(m.other));
  CHECK_INT(m.in_other + m.in_inner + m.in_box, 0);

  /* Escape, and nothing more until the button is released. */
  press(&d, x, y);
  move_to(&d, mid_x(m.box), m.box.y + 5);
  key(&d, RW_KEY_ESCAPE, 0u);
  CHECK(!m.away && !m.over_box);
  move_to(&d, x, y);
  CHECK(!m.away);
  release(&d, x, y);
  CHECK_INT(m.in_box, 0);
  CHECK_INT(m.clicks, 1);

  /* The window has lost the pointer. */
  press(&d, x, y);
  move_to(&d, mid_x(m.box), m.box.y + 5);
  rw_ui_pointer_cancel(d.ui);
  update(&d);
  CHECK(!m.away);
  CHECK_INT(m.in_box, 0);

  /* All in one batch. */
  rw_ui_pointer_move(d.ui, x, y);
  rw_ui_pointer_down(d.ui, x, y);
  rw_ui_pointer_move(d.ui, mid_x(m.box), m.box.y + 5);
  rw_ui_pointer_up(d.ui, mid_x(m.box), m.box.y + 5);
  update(&d);
  CHECK_INT(m.in_box, 42);

  /* What is shown at the pointer keeps its distance to it, and is as wide as the source. */
  m.preview = true;
  press(&d, x, y);
  move_to(&d, x + 50, y + 60);
  CHECK_INT(m.shown.x, m.source.x + 50);
  CHECK_INT(m.shown.y, m.source.y + 60);
  move_to(&d, mid_x(m.box), m.box.y + 5);
  CHECK(m.over_box);

  /* The source may go away in the meantime. */
  m.gone = true;
  m.in_box = 0;
  rw_ui_invalidate(d.ui);
  update(&d);
  move_to(&d, mid_x(m.box), m.box.y + 6);
  release(&d, mid_x(m.box), m.box.y + 6);
  CHECK_INT(m.in_box, 42);
  drive_end(&d);
}

static void test_finger(void) {
  desk m = {0};
  driver d = drive(desk_view, &m);
  int x = m.source.x + 20, y = m.source.y + 20;

  /* Moving at once would scroll. */
  rw_ui_touch_down(d.ui, x, y);
  update(&d);
  move_to(&d, mid_x(m.box), m.box.y + 5);
  CHECK(!m.away);
  release(&d, mid_x(m.box), m.box.y + 5);
  CHECK_INT(m.in_box, 0);

  /* Resting first. */
  rw_ui_touch_down(d.ui, x, y);
  rw_ui_context_click(d.ui, x, y);
  update(&d);
  CHECK(m.away);
  CHECK_INT(m.context, 0);
  move_to(&d, mid_x(m.box), m.box.y + 5);
  CHECK(m.over_box);
  release(&d, mid_x(m.box), m.box.y + 5);
  CHECK_INT(m.in_box, 42);
  CHECK_INT(m.context, 0);

  /* Resting and letting go: a context menu, as without anything to drag. */
  rw_ui_touch_down(d.ui, x, y);
  rw_ui_context_click(d.ui, x, y);
  update(&d);
  move_to(&d, x + 2, y);
  release(&d, x + 2, y);
  CHECK(!m.away);
  CHECK_INT(m.context, 1);
  CHECK_INT(m.clicks, 0);
  drive_end(&d);
}

/* ---- From other programs ---- */

typedef struct inbox {
  char names[3][32];
  int count, texts;
  bool over, coming;
  rw_rect zone;
} inbox;

static void inbox_view(rw_ui *ui, void *user) {
  inbox *m = user;
  rw_drop drop;
  m->coming = rw_dragged(ui, RW_DRAG_FILES) != NULL;
  rw_layout(ui, 200, 50);
  m->zone = rw_item_rect(ui);
  drop = rw_drop_target(ui, RW_DRAG_FILES);
  m->over = drop.over;
  if (drop.dropped) {
    m->count = 0;
    for (const char *f = NULL; (f = rw_drop_file(&drop, f)) != NULL && m->count < 3;)
      strcpy(m->names[m->count++], f);
  }
  drop = rw_drop_target(ui, RW_DRAG_TEXT);
  if (drop.dropped) {
    ++m->texts;
    CHECK_STR(drop.data, "Hello");
  }
}

static void test_outside(void) {
  inbox m = {0};
  driver d = drive(inbox_view, &m);
  int x = m.zone.x + 5, y = m.zone.y + 5;
  rw_ui_drag_over(d.ui, RW_DRAG_FILES, 300, 200);
  update(&d);
  CHECK(m.coming && !m.over && !rw_ui_drag_accepted(d.ui));
  rw_ui_drag_over(d.ui, RW_DRAG_FILES, x, y);
  CHECK(update(&d) || m.over);
  CHECK(m.over && rw_ui_drag_accepted(d.ui));
  rw_ui_drag_leave(d.ui);
  update(&d);
  CHECK(!m.coming && !m.over && !rw_ui_drag_accepted(d.ui));

  rw_ui_drag_over(d.ui, RW_DRAG_FILES, x, y);
  rw_ui_drag_drop(d.ui, RW_DRAG_FILES, x, y, "/a b\0/c", 8u);
  update(&d);
  CHECK_INT(m.count, 2);
  CHECK_STR(m.names[0], "/a b");
  CHECK_STR(m.names[1], "/c");
  CHECK(!m.coming && !m.over);
  rw_ui_drag_drop(d.ui, RW_DRAG_FILES, x, y, "", 0u); /* nothing, and never announced */
  update(&d);
  CHECK_INT(m.count, 0);
  rw_ui_drag_drop(d.ui, RW_DRAG_TEXT, x, y, "Hello", 5u);
  update(&d);
  CHECK_INT(m.texts, 1);
  rw_ui_drag_drop(d.ui, "unknown", x, y, "Hello", 5u);
  update(&d);

  /* The mouse is back although nobody said that the thing is gone. */
  rw_ui_drag_over(d.ui, RW_DRAG_FILES, x, y);
  update(&d);
  move_to(&d, 300, 200);
  CHECK(!m.coming);
  drive_end(&d);
}

/* ---- Near an edge ---- */

static void long_view(rw_ui *ui, void *user) {
  int *top = user;
  int i = 0;
  RW_SCROLL(ui, "long") {
    rw_layout(ui, 100, 30);
    *top = rw_item_rect(ui).y;
    (void)rw_drag_source(ui, "x", &i, sizeof(i));
    rw_layout(ui, 100, 3000);
  }
}

static void test_edges(void) {
  int top = 0, start, at;
  driver d = drive(long_view, &top);
  start = top;
  press(&d, 20, 20);
  move_to(&d, 20, 150);
  wait_ms(&d, 200);
  CHECK_INT(top, start);
  CHECK_INT(rw_ui_wake_delay(d.ui, d.now), -1);
  move_to(&d, 20, 280);
  CHECK_INT(rw_ui_wake_delay(d.ui, d.now), 16);
  for (int i = 0; i < 20; ++i)
    wait_ms(&d, 16);
  CHECK(top < start - 50 && top > start - 200);
  at = top;
  move_to(&d, 20, 500); /* beyond the window: as fast as possible */
  for (int i = 0; i < 20; ++i)
    wait_ms(&d, 16);
  CHECK(top < at - 170 && top > at - 220);
  move_to(&d, 20, 13);
  for (int i = 0; i < 100; ++i)
    wait_ms(&d, 16);
  CHECK_INT(top, start);
  CHECK_INT(rw_ui_wake_delay(d.ui, d.now), -1); /* there is nowhere to go */
  release(&d, 20, 13);
  drive_end(&d);
}

/* ---- Sorting ---- */

typedef struct order {
  char items[8];
  int count, moves;
  bool sideways, uneven;
  rw_rect rects[8];
} order;

static void order_view(rw_ui *ui, void *user) {
  order *m = user;
  rw_sort sort;
  if (m->sideways)
    rw_row_begin(ui);
  sort = rw_sort_begin(ui, "list", m->count);
  while (rw_sort_next(ui, &sort)) {
    int size = m->uneven ? 10 + 12 * (m->items[sort.index] - 'a') : 20;
    if (m->sideways)
      m->rects[m->items[sort.index] - 'a'] = rw_layout(ui, size, 20);
    else
      m->rects[m->items[sort.index] - 'a'] = rw_layout(ui, RW_FILL, size);
  }
  if (rw_sort_end(ui, &sort)) {
    ++m->moves;
    rw_sort_apply(&sort, m->items, 1u);
  }
  if (m->sideways)
    rw_row_end(ui);
}

/* No item may ever jump: in one picture it moves at most this far. */
static void watch(driver *d, const order *m, int most) {
  for (int i = 0; i < 40; ++i) {
    order before = *m;
    wait_ms(d, 16);
    for (int k = 0; k < m->count; ++k) {
      int step =
          m->sideways ? m->rects[k].x - before.rects[k].x : m->rects[k].y - before.rects[k].y;
      CHECK(abs(step) <= most);
    }
  }
}

static int held_x, held_y; /* where the pointer is */

static void carry(driver *d, const order *m, char item, int by) {
  rw_rect r = m->rects[item - 'a'];
  int x = mid_x(r), y = mid_y(r), n = 8;
  press(d, x, y);
  for (int i = 1; i <= n; ++i) {
    wait_ms(d, 10);
    held_x = x + (m->sideways ? by * i / n : 0);
    held_y = y + (m->sideways ? 0 : by * i / n);
    move_to(d, held_x, held_y);
  }
  watch(d, m, 20);
}

static void test_sorting(void) {
  for (int variant = 0; variant < 4; ++variant) {
    order m = {.items = "abcde", .count = 5, .sideways = variant & 1, .uneven = variant & 2};
    driver d = drive(order_view, &m);
    order rest = m;
    int step = m.uneven ? 0 : 28;

    /* Too little to change anything: it goes back. */
    carry(&d, &m, 'b', 8);
    release(&d, held_x, held_y);
    watch(&d, &m, 20);
    CHECK_STR(m.items, "abcde");
    CHECK_INT(m.moves, 0);
    CHECK(memcmp(m.rects, rest.rects, sizeof(m.rects)) == 0);

    /* To the end, wherever the pointer is across the list. */
    carry(&d, &m, 'b', 230);
    {
      order held = m;
      release(&d, held_x + (m.sideways ? 0 : 40), held_y + (m.sideways ? 40 : 0));
      for (int k = 0; k < 5; ++k) { /* when it is let go, nothing jumps */
        CHECK(k == 1 || abs(m.rects[k].x - held.rects[k].x) <= 1);
        CHECK(k == 1 || abs(m.rects[k].y - held.rects[k].y) <= 1);
      }
    }
    CHECK_STR(m.items, "acdeb");
    CHECK_INT(m.moves, 1);
    settle(&d);
    if (step)
      CHECK_INT(m.sideways ? m.rects[1].x - m.rects[0].x : m.rects[1].y - m.rects[0].y, 4 * step);
    CHECK_INT(rw_ui_wake_delay(d.ui, d.now), -1);

    /* Up by one. */
    carry(&d, &m, 'e', m.uneven ? -40 : -28);
    release(&d, held_x, held_y);
    settle(&d);
    CHECK_STR(m.items, "acedb");

    /* Escape: everything glides back. */
    rest = m;
    carry(&d, &m, 'c', 200);
    key(&d, RW_KEY_ESCAPE, 0u);
    CHECK_STR(m.items, rest.items);
    settle(&d);
    CHECK(memcmp(m.rects, rest.rects, sizeof(m.rects)) == 0);
    release(&d, 100, 200);
    CHECK_STR(m.items, rest.items);
    drive_end(&d);
  }
}

static void test_apply(void) {
  static const char *const want[3][3] = {
      {"abc", "bac", "bca"}, {"bac", "abc", "acb"}, {"cab", "acb", "abc"}};
  for (int from = 0; from < 3; ++from) {
    for (int to = 0; to < 3; ++to) {
      int items[3] = {'a', 'b', 'c'};
      char text[4] = {0};
      rw_sort s = {.from = from, .to = to};
      rw_sort_apply(&s, items, sizeof(items[0]));
      for (int i = 0; i < 3; ++i)
        text[i] = (char)items[i];
      CHECK_STR(text, want[from][to]);
    }
  }
}

void test_drag(void) {
  test_between();
  test_finger();
  test_outside();
  test_edges();
  test_sorting();
  test_apply();
}
