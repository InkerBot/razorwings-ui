/* Positions and sizes that containers give to their content. */
#include "test.h"

#include <razorwings/component.h>

#include <stdio.h>

/* Default theme: padding 12, gap 8. The window is 400x300, its content 376x276. */
static rw_rect r[16];

static rw_rect item(rw_ui *ui, int w, int h) {
  rw_rect out = rw_layout(ui, w, h);
  return out;
}

static void check_rect(rw_rect a, int x, int y, int w, int h, int line) {
  test_check(a.x == x && a.y == y && a.w == w && a.h == h, __FILE__, line, "rectangle");
  if (a.x != x || a.y != y || a.w != w || a.h != h)
    test_check_int(a.x * 1000000L + a.y * 1000L + a.w, x * 1000000L + y * 1000L + w, __FILE__, line,
                   "x*10^6 + y*10^3 + w");
}
#define CHECK_RECT(a, x, y, w, h) check_rect((a), (x), (y), (w), (h), __LINE__)

static void show(rw_view_fn view) {
  driver d = drive(view, NULL);
  drive_end(&d);
}

static void column_view(rw_ui *ui, void *user) {
  (void)user;
  r[0] = item(ui, RW_FILL, 20);
  r[1] = item(ui, 50, 20);
  rw_space(ui, 10);
  r[2] = item(ui, 9999, 20);
  rw_width(ui, 70);
  rw_height(ui, 33);
  r[3] = item(ui, 10, 10);
  rw_flex(ui, 1);
  r[4] = item(ui, RW_FILL, 1); /* rest of the window */
  r[5] = item(ui, RW_FILL, 20);
}

static void row_view(rw_ui *ui, void *user) {
  (void)user;
  RW_ROW(ui) {
    r[0] = item(ui, 40, 10);
    rw_flex(ui, 1);
    r[1] = item(ui, RW_FILL, 30);
    rw_flex(ui, 3);
    r[2] = item(ui, RW_FILL, 20);
    r[3] = item(ui, 40, RW_FILL); /* as high as the row */
  }
  RW_ROW(ui) {
    r[4] = item(ui, 40, 10);
    rw_spacer(ui);
    r[5] = item(ui, 40, 10);
  }
  r[6] = item(ui, RW_FILL, 5);
}

static void wrap_view(rw_ui *ui, void *user) {
  (void)user;
  RW_WRAP(ui) {
    for (int i = 0; i < 4; ++i)
      r[i] = item(ui, 120, 20);
  }
  r[4] = item(ui, RW_FILL, 5);
}

static void grid_view(rw_ui *ui, void *user) {
  (void)user;
  RW_GRID(ui, 180) {
    r[0] = rw_box_begin(ui, (rw_box_opts){0});
    item(ui, RW_FILL, 20);
    rw_box_end(ui);
    r[1] = rw_box_begin(ui, (rw_box_opts){0});
    item(ui, RW_FILL, 50);
    rw_box_end(ui);
    r[2] = item(ui, RW_FILL, 20);
  }
}

static void split_view(rw_ui *ui, void *user) {
  (void)user;
  item(ui, RW_FILL, 20);
  rw_flex(ui, 1);
  RW_ROW(ui) {
    rw_flex(ui, 1);
    RW_COL(ui) {
      item(ui, RW_FILL, 40);
      RW_SCROLL(ui, "a") {
        for (int i = 0; i < 20; ++i)
          item(ui, RW_FILL, 30);
      }
      r[0] = item(ui, RW_FILL, 10);
    }
    rw_flex(ui, 1);
    RW_COL(ui) { r[1] = item(ui, RW_FILL, 10); }
  }
}

static void deep_view(rw_ui *ui, void *user) {
  (void)user;
  /* Content heights bubble up through nested boxes. */
  for (int i = 0; i < 5; ++i)
    r[i] = rw_box_begin(ui, (rw_box_opts){1, 1, 1, 1, 0});
  item(ui, RW_FILL, 10);
  for (int i = 0; i < 5; ++i)
    rw_box_end(ui);
  r[5] = item(ui, RW_FILL, 10);
}

/* ---- Fitting, limits, alignment ---- */

static void fit_view(rw_ui *ui, void *user) {
  (void)user;
  RW_ROW(ui) {
    rw_width(ui, RW_FIT);
    RW_ROW(ui) {
      r[0] = item(ui, 30, 10);
      r[1] = item(ui, 50, 20);
    }
    rw_spacer(ui);
    rw_width(ui, RW_FIT);
    RW_COL(ui) {
      r[2] = item(ui, 40, 10);
      r[3] = item(ui, RW_FILL, 10); /* as wide as the widest */
      RW_ROW(ui) {
        item(ui, 20, 5);
        r[4] = item(ui, 26, 5);
      }
    }
  }
  rw_align_self(ui, RW_ALIGN_CENTER);
  rw_width(ui, RW_FIT);
  r[5] = rw_box_begin(ui, (rw_box_opts){10, 5, 10, 5, 0});
  item(ui, 80, 10);
  rw_box_end(ui);
}

static void limits_view(rw_ui *ui, void *user) {
  (void)user;
  RW_ROW(ui) {
    rw_set_gap(ui, 0);
    rw_max_width(ui, 50);
    r[0] = item(ui, RW_FILL, 10);
    rw_flex(ui, 1);
    r[1] = item(ui, RW_FILL, 10);
    rw_flex(ui, 1);
    rw_min_width(ui, 200);
    RW_COL(ui) { r[2] = item(ui, RW_FILL, 10); }
  }
  rw_max_width(ui, 100);
  r[3] = item(ui, RW_FILL, 10);
  rw_flex(ui, 1);
  rw_max_height(ui, 60);
  r[4] = item(ui, RW_FILL, 1);
  rw_flex(ui, 1);
  r[5] = item(ui, RW_FILL, 1);
}

static void align_view(rw_ui *ui, void *user) {
  (void)user;
  RW_ROW(ui) {
    rw_set_align(ui, RW_ALIGN_START);
    r[0] = item(ui, 10, 10);
    r[1] = item(ui, 10, 40);
    rw_align_self(ui, RW_ALIGN_END);
    r[2] = item(ui, 10, 10);
    rw_align_self(ui, RW_ALIGN_STRETCH);
    r[3] = item(ui, 10, 10);
    rw_align_self(ui, RW_ALIGN_CENTER);
    r[4] = rw_box_begin(ui, (rw_box_opts){0});
    item(ui, 10, 20);
    rw_box_end(ui);
  }
  RW_COL(ui) {
    rw_set_align(ui, RW_ALIGN_END);
    r[5] = item(ui, 100, 10);
    rw_align_self(ui, RW_ALIGN_CENTER);
    r[6] = item(ui, 100, 10);
    rw_align_self(ui, RW_ALIGN_STRETCH);
    r[7] = item(ui, 100, 10);
  }
}

static void anchor_view(rw_ui *ui, void *user) {
  (void)user;
  RW_ROW(ui) {
    rw_width(ui, 100);
    RW_COL(ui) {
      r[0] = item(ui, RW_FILL, 60);
      rw_anchor(ui, RW_ALIGN_END, RW_ALIGN_START, 4, -4);
      r[1] = item(ui, 10, 10);
      rw_anchor(ui, RW_ALIGN_CENTER, RW_ALIGN_CENTER, 0, 0);
      RW_COL(ui) { r[2] = item(ui, 30, 20); }
      rw_anchor(ui, RW_ALIGN_START, RW_ALIGN_END, 5, 0);
      r[3] = item(ui, 10, 10);
    }
  }
  r[4] = item(ui, RW_FILL, 10);
}

static void columns_view(rw_ui *ui, void *user) {
  static const int form[] = {RW_FIT, RW_FILL, 40, RW_SHARE(2)};
  (void)user;
  RW_COLUMNS(ui, form) {
    r[0] = item(ui, 30, 10);
    r[1] = item(ui, RW_FILL, 24);
    r[2] = item(ui, RW_FILL, 10);
    r[3] = item(ui, RW_FILL, 10);
    r[4] = item(ui, 56, 10);
    rw_span(ui, 2);
    r[5] = item(ui, RW_FILL, 10);
    rw_span(ui, 2); /* only one column left: next row */
    r[6] = item(ui, RW_FILL, 10);
  }
  r[7] = item(ui, RW_FILL, 5);
}

static void check_containers(void) {
  show(fit_view);
  CHECK_RECT(r[0], 12, 17, 30, 10);
  CHECK_RECT(r[1], 50, 12, 50, 20);
  CHECK_RECT(r[2], 388 - 54, 12, 40, 10); /* 20 + 8 + 26 is wider than 40 */
  CHECK_RECT(r[3], 388 - 54, 30, 54, 10);
  CHECK_RECT(r[4], 388 - 26, 48, 26, 5);
  CHECK_RECT(r[5], 12 + (376 - 100) / 2, 61, 100, 20);

  show(limits_view);
  CHECK_RECT(r[0], 12, 12, 50, 10);
  CHECK_RECT(r[1], 62, 12, 126, 10); /* 376 - 50 - 200 */
  CHECK_RECT(r[2], 188, 12, 200, 10);
  CHECK_RECT(r[3], 12, 30, 100, 10);
  CHECK_RECT(r[4], 12, 48, 376, 60);
  CHECK_RECT(r[5], 12, 116, 376, 288 - 116);

  show(align_view);
  CHECK_RECT(r[0], 12, 12, 10, 10);
  CHECK_RECT(r[2], 48, 42, 10, 10);
  CHECK_RECT(r[3], 66, 12, 10, 40);
  CHECK_INT(r[4].y, 22);
  CHECK_INT(r[4].h, 20);
  CHECK_RECT(r[5], 288, 60, 100, 10);
  CHECK_RECT(r[6], 150, 78, 100, 10);
  CHECK_RECT(r[7], 12, 96, 376, 10);

  show(anchor_view);
  CHECK_RECT(r[1], 112 - 10 + 4, 8, 10, 10);
  CHECK_RECT(r[2], 12 + 35, 12 + 20, 30, 20);
  CHECK_RECT(r[3], 17, 62, 10, 10);
  CHECK_RECT(r[4], 12, 80, 376, 10); /* anchored items take no space */

  show(columns_view); /* 376 - 3 * 8 - 56 - 40 = 256 for three shares */
  CHECK_RECT(r[0], 12, 19, 30, 10);
  CHECK_RECT(r[1], 76, 12, 85, 24);
  CHECK_RECT(r[2], 169, 19, 40, 10);
  CHECK_RECT(r[3], 217, 19, 171, 10);
  CHECK_RECT(r[4], 12, 44, 56, 10);
  CHECK_RECT(r[5], 76, 44, 133, 10);
  CHECK_RECT(r[6], 12, 62, 149, 10);
  CHECK_RECT(r[7], 12, 80, 376, 5);
}

/* ---- Random layouts ----
 * Whatever is nested in whatever: the layout has to settle, which means that running the view once
 * more does not lead to yet another run. */

typedef struct tree {
  unsigned seed, rng;
  int runs, budget;
} tree;

static int pick(tree *t, int n) {
  t->rng = t->rng * 1103515245u + 12345u;
  return (int)((t->rng >> 16) % (unsigned)n);
}

static void random_modifiers(rw_ui *ui, tree *t) {
  if (pick(t, 3) == 0)
    rw_flex(ui, 1 + pick(t, 3));
  if (pick(t, 5) == 0)
    rw_width(ui, pick(t, 2) ? RW_FIT : 10 + pick(t, 200));
  if (pick(t, 8) == 0)
    rw_height(ui, 10 + pick(t, 100));
  if (pick(t, 5) == 0)
    rw_min_width(ui, pick(t, 150));
  if (pick(t, 5) == 0)
    rw_max_width(ui, 20 + pick(t, 200));
  if (pick(t, 6) == 0)
    rw_min_height(ui, pick(t, 60));
  if (pick(t, 6) == 0)
    rw_max_height(ui, 20 + pick(t, 80));
  if (pick(t, 5) == 0)
    rw_align_self(ui, (rw_align)pick(t, 5));
  if (pick(t, 5) == 0)
    rw_span(ui, pick(t, 4));
  if (pick(t, 10) == 0)
    rw_anchor(ui, (rw_align)pick(t, 5), (rw_align)pick(t, 5), pick(t, 20) - 10, pick(t, 20) - 10);
}

static void random_items(rw_ui *ui, tree *t, int depth) {
  static const char *const words[] = {"a", "some words to wrap", "one\ntwo", "unbreakable_text"};
  static const int widths[] = {RW_FIT, RW_FILL, 30, RW_SHARE(3)};
  int n = 1 + pick(t, 5);
  if (pick(t, 4) == 0)
    rw_set_align(ui, (rw_align)pick(t, 5));
  if (pick(t, 6) == 0)
    rw_set_gap(ui, pick(t, 12));
  for (int i = 0; i < n && t->budget > 0; ++i) {
    --t->budget;
    random_modifiers(ui, t);
    switch (depth > 5 ? pick(t, 4) : pick(t, 13)) {
    case 0:
      item(ui, pick(t, 120), pick(t, 40));
      break;
    case 1:
      item(ui, RW_FILL, 1 + pick(t, 40));
      break;
    case 2:
      rw_text(ui, words[pick(t, 4)]);
      break;
    case 3:
      rw_spacer(ui);
      break;
    case 4:
    case 5:
      RW_ROW(ui) random_items(ui, t, depth + 1);
      break;
    case 6:
    case 7:
      RW_COL(ui) random_items(ui, t, depth + 1);
      break;
    case 8:
      RW_WRAP(ui) random_items(ui, t, depth + 1);
      break;
    case 9:
      RW_GRID(ui, 20 + pick(t, 100)) random_items(ui, t, depth + 1);
      break;
    case 10:
      RW_COLUMNS(ui, widths) random_items(ui, t, depth + 1);
      break;
    case 11: {
      rw_scroll_opts opts = {pick(t, 2) * pick(t, 80),
                             pick(t, 3)   ? 0
                             : pick(t, 2) ? RW_FIT
                                          : 300,
                             pick(t, 2) == 0};
      rw_scroll_begin_ex(ui, "scroll", opts);
      random_items(ui, t, depth + 1);
      rw_scroll_end(ui);
      break;
    }
    default:
      RW_CARD(ui) random_items(ui, t, depth + 1);
      break;
    }
  }
}

static void random_view(rw_ui *ui, void *user) {
  tree *t = user;
  ++t->runs;
  t->rng = t->seed;
  t->budget = 60;
  random_items(ui, t, 0);
}

static void test_settling(void) {
  int unsettled = 0, most = 0;
  long runs = 0;
  enum { LAYOUTS = 4000 };
  for (unsigned seed = 1; seed <= LAYOUTS; ++seed) {
    tree t = {.seed = seed * 2654435761u};
    driver d = drive(random_view, &t);
    for (int size = 0; size < 3; ++size) { /* and again after resizing in both directions */
      if (size > 0)
        rw_ui_set_viewport(d.ui, size == 1 ? 150 : 700, size == 1 ? 120 : 500, 1.0f);
      t.runs = size == 0 ? t.runs : 0;
      update(&d);
      most = t.runs > most ? t.runs : most;
      runs += t.runs;
      t.runs = 0;
      rw_ui_invalidate(d.ui);
      update(&d);
      if (t.runs != 1) {
        if (unsettled++ < 5)
          fprintf(stderr, "    layout %u, size %d: %d more runs\n", seed, size, t.runs);
      }
    }
    drive_end(&d);
  }
  CHECK_INT(unsettled, 0);
  printf("random layouts: %.1f runs on average, %d at most\n", (double)runs / (3.0 * LAYOUTS),
         most);
}

void test_layout(void) {
  show(column_view);
  CHECK_RECT(r[0], 12, 12, 376, 20);
  CHECK_RECT(r[1], 12, 40, 50, 20);
  CHECK_RECT(r[2], 12, 78, 376, 20);
  CHECK_RECT(r[3], 12, 106, 70, 33);
  CHECK_RECT(r[4], 12, 147, 376, 288 - 28 - 147);
  CHECK_RECT(r[5], 12, 268, 376, 20);

  show(row_view);
  CHECK_RECT(r[0], 12, 22, 40, 10);
  CHECK_RECT(r[1], 60, 12, 68, 30); /* (376 - 80 - 3 * 8) / 4 */
  CHECK_RECT(r[2], 136, 17, 204, 20);
  CHECK_RECT(r[3], 348, 12, 40, 30);
  CHECK_RECT(r[5], 348, 50, 40, 10);
  CHECK_RECT(r[6], 12, 68, 376, 5);

  show(wrap_view);
  CHECK_RECT(r[2], 268, 12, 120, 20);
  CHECK_RECT(r[3], 12, 40, 120, 20);
  CHECK_RECT(r[4], 12, 68, 376, 5);

  show(grid_view);
  CHECK_RECT(r[0], 12, 12, 184, 50); /* as high as its neighbour */
  CHECK_RECT(r[1], 204, 12, 184, 50);
  CHECK_RECT(r[2], 12, 70, 184, 20);

  show(split_view);
  CHECK_RECT(r[0], 12, 278, 184, 10);
  CHECK_RECT(r[1], 204, 40, 184, 10);

  show(deep_view);
  CHECK_RECT(r[0], 12, 12, 376, 20);
  CHECK_RECT(r[4], 16, 16, 368, 12);
  CHECK_RECT(r[5], 12, 40, 376, 10);

  check_containers();
  test_settling();
}
