/* Fields and tables that consist of several parts. */
#include "test.h"

#include <stdlib.h>

static void focus_first(driver *d) { key(d, RW_KEY_TAB, 0u); }

/* ---- Choosing by typing ---- */

static const char *const cities[] = {"Amsterdam", "Beijing \xe5\x8c\x97\xe4\xba\xac", "Berlin",
                                     "\xc3\x84gypten", "Oslo"};

typedef struct combos {
  int city, changes, submits;
  char free[32];
  rw_rect r_city, r_free;
} combos;

static void combos_view(rw_ui *ui, void *user) {
  combos *m = user;
  m->changes += rw_combo(ui, "City", cities, 5, &m->city);
  m->r_city = rw_item_rect(ui);
  m->changes += rw_input_suggest(ui, "Free", m->free, sizeof(m->free), cities, 5);
  m->submits += rw_submitted(ui);
  m->r_free = rw_item_rect(ui);
}

static void test_combo(void) {
  combos m = {.city = 4};
  driver d = drive(combos_view, &m);
  focus_first(&d);
  type(&d, "ber"); /* replaces the text, which was selected */
  CHECK_INT(m.city, 4);
  key(&d, RW_KEY_ENTER, 0u); /* the first match is marked */
  CHECK_INT(m.city, 2);
  CHECK_INT(m.changes, 1);

  type(&d, "e"); /* Amsterdam, Beijing, Berlin, ... contain it */
  key(&d, RW_KEY_DOWN, 0u);
  key(&d, RW_KEY_ENTER, 0u);
  CHECK_INT(m.city, 1);
  type(&d, "\xe5\x8c\x97");
  key(&d, RW_KEY_ENTER, 0u);
  CHECK_INT(m.city, 1);
  type(&d, "\xc3\xa4"); /* without regard to case */
  key(&d, RW_KEY_ENTER, 0u);
  CHECK_INT(m.city, 3);

  type(&d, "nothing like that");
  key(&d, RW_KEY_ENTER, 0u);
  CHECK_INT(m.city, 3);
  key(&d, RW_KEY_ESCAPE, 0u);
  type(&d, "x"); /* the old text had come back and been typed over at the end */
  key(&d, RW_KEY_ESCAPE, 0u);
  key(&d, RW_KEY_DOWN, 0u); /* everything, starting at the current one */
  key(&d, RW_KEY_DOWN, 0u);
  key(&d, RW_KEY_ENTER, 0u);
  CHECK_INT(m.city, 4);

  /* With the mouse. */
  click(&d, (rw_rect){m.r_city.x + m.r_city.w - 20, m.r_city.y + 18, 16, 24});
  settle(&d);
  click(&d, (rw_rect){m.r_city.x + 20, m.r_city.y + m.r_city.h + 7 + 22, 50, 22});
  CHECK_INT(m.city, 1);

  click(&d, m.r_free);
  type(&d, "os");
  key(&d, RW_KEY_ENTER, 0u); /* nothing is marked, so this is what the user wants */
  CHECK_STR(m.free, "os");
  CHECK_INT(m.submits, 1);
  key(&d, RW_KEY_DOWN, 0u);
  key(&d, RW_KEY_ENTER, 0u);
  CHECK_STR(m.free, "Oslo");
  CHECK_INT(m.submits, 1);
  drive_end(&d);
}

/* ---- Numbers ---- */

typedef struct numbers {
  double weight;
  int count;
  double any;
} numbers;

static void numbers_view(rw_ui *ui, void *user) {
  numbers *m = user;
  rw_number(ui, "Weight", &m->weight,
            (rw_number_opts){.min = -5.0, .max = 20.0, .step = 0.5, .decimals = 2, .unit = "kg"});
  rw_number_int(ui, "Count", &m->count, 1, 10);
  rw_number(ui, "Any", &m->any, (rw_number_opts){0});
}

static void test_number(void) {
  numbers m = {1.0, 5, 0.0};
  driver d = drive(numbers_view, &m);
  focus_first(&d);
  type(&d, "12,345"); /* a comma is fine */
  CHECK(m.weight == 12.35 || m.weight == 12.34);
  key(&d, RW_KEY_UP, 0u);
  CHECK(m.weight > 12.8 && m.weight < 12.9);
  key(&d, RW_KEY_PAGE_UP, 0u);
  CHECK(m.weight > 17.8 && m.weight < 17.9);
  key(&d, RW_KEY_PAGE_UP, 0u);
  CHECK(m.weight == 20.0);
  key(&d, 'a', RW_MOD_CTRL);
  type(&d, "-3.5"); /* "-3" on the way */
  CHECK(m.weight == -3.5);
  key(&d, 'a', RW_MOD_CTRL);
  type(&d, "abc");
  CHECK(m.weight == -3.5);
  key(&d, RW_KEY_TAB, 0u);
  CHECK(m.weight == -3.5);

  type(&d, "99"); /* 9 is allowed, 99 is not until the field is left */
  CHECK_INT(m.count, 9);
  key(&d, RW_KEY_TAB, 0u);
  CHECK_INT(m.count, 10);
  type(&d, "-1234567890123");
  CHECK(m.any == -1234567890123.0);
  type(&d, "99999");
  key(&d, RW_KEY_TAB, 0u); /* as many digits as a double can have */
  CHECK(m.any == -123456789012399.0);
  drive_end(&d);
}

/* ---- Dates ---- */

static void test_date_numbers(void) {
  int wrong = 0;
  CHECK_INT(rw_date_to_days((rw_date){1970, 1, 1}), 0);
  CHECK_INT(rw_date_to_days((rw_date){2000, 3, 1}), 11017);
  for (int days = -719162; days < 2932896; days += 1) { /* years 1 to 9999 */
    const rw_date date = rw_date_from_days(days);
    wrong += !rw_date_valid(date) || rw_date_to_days(date) != days;
  }
  CHECK_INT(wrong, 0);
  CHECK(rw_date_valid((rw_date){2000, 2, 29}) && !rw_date_valid((rw_date){1900, 2, 29}));
}

typedef struct dates {
  rw_date date, other;
  rw_rect r_date;
} dates;

static void dates_view(rw_ui *ui, void *user) {
  dates *m = user;
  rw_date_input(ui, "Date", &m->date, (rw_date_opts){.min = {2024, 1, 10}, .max = {2026, 12, 31}});
  m->r_date = rw_item_rect(ui);
  rw_calendar(ui, "other", &m->other, (rw_date_opts){0});
}

#define CHECK_DATE(d, y, m, day)                                                                   \
  CHECK_INT(rw_date_to_days(d), rw_date_to_days((rw_date){y, m, day}))

static void test_date(void) {
  dates m = {{2025, 1, 31}, {2025, 5, 1}, {0, 0, 0, 0}};
  driver d = drive(dates_view, &m);
  focus_first(&d);
  type(&d, "2024-2-29");
  CHECK_DATE(m.date, 2024, 2, 29);
  key(&d, 'a', RW_MOD_CTRL);
  type(&d, "2025-2-29"); /* "2025-2-2" on the way */
  CHECK_DATE(m.date, 2025, 2, 2);
  key(&d, RW_KEY_TAB, 0u); /* what is wrong does not stay */
  key(&d, RW_KEY_TAB, RW_MOD_SHIFT);

  key(&d, RW_KEY_DOWN, 0u); /* opens the calendar */
  key(&d, RW_KEY_DOWN, 0u);
  CHECK_DATE(m.date, 2025, 2, 9);
  key(&d, RW_KEY_PAGE_DOWN, 0u);
  key(&d, RW_KEY_ENTER, 0u);
  CHECK_DATE(m.date, 2025, 3, 9);
  type(&d, "2024/1/11");
  key(&d, RW_KEY_DOWN, 0u);
  key(&d, RW_KEY_UP, 0u); /* not before the first allowed one */
  CHECK_DATE(m.date, 2024, 1, 10);
  key(&d, RW_KEY_ESCAPE, 0u);
  key(&d, 'a', RW_MOD_CTRL);
  key(&d, RW_KEY_BACKSPACE, 0u);
  CHECK_INT(m.date.year, 0);

  key(&d, RW_KEY_TAB, 0u);
  key(&d, RW_KEY_LEFT, 0u);
  CHECK_DATE(m.other, 2025, 4, 30);

  /* The 8th in the first row of whole weeks, with the mouse. */
  m.date = (rw_date){2025, 9, 1}; /* a Monday */
  update(&d);
  click(&d, (rw_rect){m.r_date.x + m.r_date.w - 20, m.r_date.y + 18, 16, 24});
  settle(&d);
  click(&d, (rw_rect){m.r_date.x + 4, m.r_date.y + m.r_date.h + 7 + 22 + 2 + 18 + 2 + 24, 30, 22});
  CHECK_DATE(m.date, 2025, 9, 8);
  drive_end(&d);
}

/* ---- Colors ---- */

typedef struct colors {
  rw_color solid, clear;
  int changes;
} colors;

static void colors_view(rw_ui *ui, void *user) {
  colors *m = user;
  m->changes += rw_color_input(ui, "Solid", &m->solid, false);
  m->changes += rw_color_picker(ui, "Clear", &m->clear, true);
}

static void test_color(void) {
  colors m = {RW_RGB(1, 2, 3), RW_RGBA(200, 100, 50, 128), 0};
  driver d = drive(colors_view, &m);
  int wrong = 0;
  CHECK_INT(m.changes, 0);
  focus_first(&d);
  type(&d, "#ff8000");
  CHECK_INT(m.solid, RW_RGB(255, 128, 0));
  key(&d, 'a', RW_MOD_CTRL);
  type(&d, "12345");
  CHECK_INT(m.solid, RW_RGB(255, 128, 0));
  key(&d, RW_KEY_TAB, 0u);

  /* Down to black and up again: the hue is still there. */
  for (int i = 0; i < 60; ++i)
    key(&d, RW_KEY_DOWN, 0u);
  CHECK_INT(m.clear, RW_RGBA(0, 0, 0, 128));
  for (int i = 0; i < 60; ++i)
    key(&d, RW_KEY_UP, 0u);
  CHECK((m.clear >> 16 & 255u) == 255u && (m.clear & 255u) < 100u);
  key(&d, RW_KEY_TAB, 0u);
  key(&d, RW_KEY_TAB, 0u);
  key(&d, RW_KEY_RIGHT, 0u);
  CHECK_INT(m.clear >> 24, 131);

  /* A color that the app sets is left as it is. */
  m.changes = 0;
  srand(3u);
  for (int i = 0; i < 2000; ++i) {
    const rw_color color = (rw_color)rand() * 2u ^ (rw_color)rand();
    m.clear = color;
    rw_ui_invalidate(d.ui);
    update(&d);
    wrong += m.clear != color;
  }
  CHECK_INT(wrong + m.changes, 0);
  drive_end(&d);
}

/* ---- Pages ---- */

typedef struct book {
  int page, width;
} book;

static void book_view(rw_ui *ui, void *user) {
  book *m = user;
  rw_width(ui, m->width);
  RW_COL(ui) rw_pagination(ui, "pages", &m->page, 30);
}

static void test_pages(void) {
  book m = {0, 380};
  driver d = drive(book_view, &m);
  focus_first(&d);
  key(&d, RW_KEY_END, 0u); /* to the last button: the next page */
  key(&d, RW_KEY_ENTER, 0u);
  key(&d, RW_KEY_ENTER, 0u);
  CHECK_INT(m.page, 2);
  key(&d, RW_KEY_LEFT, 0u);
  key(&d, RW_KEY_ENTER, 0u);
  CHECK_INT(m.page, 29);
  m.width = 60; /* only a button between the arrows */
  rw_ui_invalidate(d.ui);
  update(&d);
  key(&d, RW_KEY_HOME, 0u);
  key(&d, RW_KEY_ENTER, 0u);
  CHECK_INT(m.page, 28);
  drive_end(&d);
}

/* ---- Tables ---- */

#define ROWS 500

typedef struct files {
  int order[ROWS], widths[3], current, sorted, opened, changed, built;
  bool selected[ROWS];
  rw_table_sort by;
  rw_rect r;
} files;

static int size_of(int item) { return item * 7919 % ROWS; }

static const files *sorting;
static int compare(const void *a, const void *b) {
  const int x = *(const int *)a, y = *(const int *)b;
  const int d = sorting->by.column == 1 ? size_of(x) - size_of(y) : x - y;
  return sorting->by.descending ? -d : d;
}

static void files_view(rw_ui *ui, void *user) {
  static const rw_column columns[] = {
      {"Name", 0}, {"Size", 80, true}, {"On", 60, .unsorted = true}};
  files *m = user;
  const rw_table_opts opts = {.rows = ROWS,
                              .height = 200,
                              .order = m->order,
                              .sort = &m->by,
                              .widths = m->widths,
                              .current = &m->current,
                              .selected = m->selected};
  rw_table t = rw_table_open(ui, "files", columns, 3, &opts);
  if (t.sorted) {
    ++m->sorted;
    sorting = m;
    qsort(m->order, ROWS, sizeof(int), compare);
  }
  m->built = 0;
  while (rw_table_next(ui, &t)) {
    rw_table_cellf(ui, &t, "file %d", t.index);
    rw_table_cellf(ui, &t, "%d", size_of(t.index));
    RW_TABLE_CELL(ui, &t) rw_dot(ui, RW_TONE_SUCCESS);
    ++m->built;
  }
  m->r = rw_item_rect(ui);
  m->changed += t.changed;
  if (t.opened >= 0)
    m->opened = t.opened;
}

static int count_selected(const files *m) {
  int n = 0;
  for (int i = 0; i < ROWS; ++i)
    n += m->selected[i];
  return n;
}

static rw_rect row_rect(const files *m, int row) {
  return (rw_rect){m->r.x + 10, m->r.y + 24 * (row + 1), 60, 24};
}

static void click_with(driver *d, rw_rect r, unsigned mods) {
  d->now += 1000u; /* not a double click */
  rw_ui_mods(d->ui, mods);
  click(d, r);
  rw_ui_mods(d->ui, 0u);
}

static void key_with(driver *d, int k, unsigned mods) {
  rw_ui_mods(d->ui, mods);
  key(d, k, mods);
  rw_ui_mods(d->ui, 0u);
}

static void test_table(void) {
  static files m = {.current = -1, .opened = -1, .by = {-1, false}};
  driver d;
  int w;
  for (int i = 0; i < ROWS; ++i)
    m.order[i] = i;
  d = drive(files_view, &m);
  CHECK(m.built > 5 && m.built < 12);

  click_with(&d, row_rect(&m, 2), 0u);
  CHECK_INT(m.current, 2);
  click_with(&d, row_rect(&m, 5), RW_MOD_SHIFT);
  CHECK_INT(count_selected(&m), 4);
  click_with(&d, row_rect(&m, 3), RW_MOD_CTRL);
  CHECK(!m.selected[3] && m.selected[4]);
  click_with(&d, row_rect(&m, 0), RW_MOD_CTRL);
  CHECK_INT(count_selected(&m), 4);
  click_with(&d, row_rect(&m, 1), 0u);
  CHECK_INT(count_selected(&m), 1);
  CHECK_INT(m.opened, -1);
  press(&d, m.r.x + 40, m.r.y + 24 * 2 + 12); /* so soon that it is a double click */
  release(&d, m.r.x + 40, m.r.y + 24 * 2 + 12);
  CHECK_INT(m.opened, 1);

  /* The arrow keys select, with Shift several. */
  key_with(&d, RW_KEY_DOWN, 0u);
  CHECK(m.selected[2] && m.current == 2 && count_selected(&m) == 1);
  key_with(&d, RW_KEY_DOWN, RW_MOD_SHIFT);
  key_with(&d, RW_KEY_DOWN, RW_MOD_SHIFT);
  CHECK(m.selected[2] && m.selected[4] && count_selected(&m) == 3);
  key_with(&d, RW_KEY_END, RW_MOD_SHIFT);
  CHECK_INT(count_selected(&m), ROWS - 2);
  key_with(&d, 'a', RW_MOD_CTRL);
  CHECK_INT(count_selected(&m), ROWS);
  key_with(&d, RW_KEY_HOME, 0u);
  key_with(&d, RW_KEY_DOWN, RW_MOD_CTRL); /* only the mark */
  CHECK_INT(m.current, 0);
  key_with(&d, RW_KEY_SPACE, RW_MOD_CTRL);
  CHECK(m.selected[0] && m.selected[1] && count_selected(&m) == 2);
  key(&d, RW_KEY_ENTER, 0u);
  CHECK_INT(m.opened, 1);

  /* Sorting: the selection belongs to the items, and the mark follows the current one. */
  key(&d, RW_KEY_TAB, RW_MOD_SHIFT);
  key(&d, RW_KEY_HOME, 0u);
  key(&d, RW_KEY_RIGHT, 0u); /* Size; the last title is not a button */
  key(&d, RW_KEY_RIGHT, 0u);
  key(&d, RW_KEY_ENTER, 0u);
  CHECK(m.by.column == 1 && !m.by.descending && m.order[0] == 0);
  key(&d, RW_KEY_ENTER, 0u);
  CHECK(m.by.descending && size_of(m.order[0]) == ROWS - 1);
  CHECK_INT(m.sorted, 2);
  CHECK(m.selected[0] && m.selected[1]);
  key(&d, RW_KEY_TAB, 0u);
  key(&d, RW_KEY_UP, 0u);
  CHECK_INT(size_of(m.current), size_of(1) + 1);

  /* The edge of a column. */
  w = m.r.w - 80 - 60;
  press(&d, m.r.x + w, m.r.y + 10);
  move_to(&d, m.r.x + w - 50, m.r.y + 10);
  release(&d, m.r.x + w - 50, m.r.y + 10);
  CHECK(m.widths[0] > w - 70 && m.widths[0] < w - 40);
  CHECK_INT(m.widths[1], 0);
  drive_end(&d);
}

void test_fields(void) {
  test_combo();
  test_number();
  test_date_numbers();
  test_date();
  test_color();
  test_pages();
  test_table();
}
