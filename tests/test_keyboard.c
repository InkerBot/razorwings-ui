/* Everything can be done without a mouse. */
#include "test.h"

#include <stdio.h>
#include <stdlib.h>

/* ---- Menus ---- */

typedef struct menus {
  char log[64]; /* a letter for each item that was chosen */
  bool off;
  rw_rect r_menu, r_text;
} menus;

static void chose(menus *m, const char *what) {
  strncat(m->log, what, sizeof(m->log) - strlen(m->log) - 1u);
}

static void items(rw_ui *ui, menus *m) {
  if (rw_menu_item(ui, "New"))
    chose(m, "n");
  if (rw_menu_item_ex(ui, "Open", (rw_menu_item_opts){.shortcut = "Ctrl+O", .disabled = m->off}))
    chose(m, "o");
  RW_SUBMENU(ui, "Recent") {
    if (rw_menu_item(ui, "First"))
      chose(m, "1");
    if (rw_menu_item(ui, "Second"))
      chose(m, "2");
  }
  if (rw_menu_item(ui, "Quit"))
    chose(m, "q");
}

static void menu_view(rw_ui *ui, void *user) {
  menus *m = user;
  rw_menu_begin(ui, "File") ? items(ui, m), rw_menu_end(ui) : (void)0;
  m->r_menu = rw_last_rect(ui);
  rw_button(ui, "Right click me");
  m->r_text = rw_last_rect(ui);
  RW_CONTEXT_MENU(ui, "context") items(ui, m);
  if (rw_shortcut(ui, 0u, RW_KEY_DOWN)) /* not while a menu is open */
    chose(m, "!");
}

static void keys(driver *d, const int *list) {
  for (; *list; ++list)
    key(d, *list, 0u);
}
#define KEYS(...) keys(&d, (const int[]){__VA_ARGS__, 0})

static void test_menu(void) {
  menus m = {0};
  driver d = drive(menu_view, &m);
  KEYS(RW_KEY_TAB, RW_KEY_ENTER, RW_KEY_ENTER); /* the first one is marked */
  CHECK_STR(m.log, "n");
  KEYS(RW_KEY_DOWN, RW_KEY_DOWN, RW_KEY_SPACE); /* opens it as well */
  CHECK_STR(m.log, "no");
  m.off = true;
  KEYS(RW_KEY_ENTER, RW_KEY_DOWN, RW_KEY_ENTER); /* skips it and opens the submenu */
  CHECK_STR(m.log, "no");
  KEYS(RW_KEY_DOWN, RW_KEY_ENTER);
  CHECK_STR(m.log, "no2");
  KEYS(RW_KEY_ENTER, RW_KEY_UP, RW_KEY_ENTER); /* around the end */
  CHECK_STR(m.log, "no2q");
  KEYS(RW_KEY_ENTER, RW_KEY_END, RW_KEY_UP, RW_KEY_RIGHT, RW_KEY_ENTER);
  CHECK_STR(m.log, "no2q1");
  KEYS(RW_KEY_ENTER, RW_KEY_DOWN, RW_KEY_RIGHT, RW_KEY_LEFT, RW_KEY_DOWN, RW_KEY_ENTER);
  CHECK_STR(m.log, "no2q1q");
  KEYS(RW_KEY_ENTER, RW_KEY_ESCAPE);
  key(&d, RW_KEY_TAB, 0u);
  KEYS(RW_KEY_DOWN); /* all are closed */
  CHECK_STR(m.log, "no2q1q!");

  /* Opened with the mouse: nothing is marked until a key is pressed. */
  m.log[0] = '\0';
  rw_ui_context_click(d.ui, m.r_text.x + 20, m.r_text.y + 5);
  update(&d);
  KEYS(RW_KEY_ENTER);
  CHECK_STR(m.log, "");
  KEYS(RW_KEY_DOWN, RW_KEY_ENTER);
  CHECK_STR(m.log, "n");
  drive_end(&d);
}

/* The pointer and the keys take turns, and there is only one mark. */
static void test_menu_with_both(void) {
  menus m = {0};
  driver d = drive(menu_view, &m);
  int x, y;
  click(&d, m.r_menu);
  settle(&d);
  x = m.r_menu.x + 30;
  y = m.r_menu.y + m.r_menu.h + 3 + 4 + 11; /* the first line, then every 24 pixels */
  move_to(&d, x, y + 24);
  KEYS(RW_KEY_ENTER);
  CHECK_STR(m.log, "o");

  click(&d, m.r_menu);
  move_to(&d, x, y + 48);
  KEYS(RW_KEY_DOWN);
  wait_ms(&d, 300); /* the pointer rests on the submenu, but that is history */
  KEYS(RW_KEY_ENTER);
  CHECK_STR(m.log, "oq");
  drive_end(&d);
}

static void bar_view(rw_ui *ui, void *user) {
  menus *m = user;
  RW_MENU_BAR(ui) {
    RW_MENU(ui, "File") items(ui, m);
    RW_MENU(ui, "Edit") {
      if (rw_menu_item(ui, "Undo"))
        chose(m, "u");
    }
    rw_menu_begin(ui, "Help") ? (rw_menu_item(ui, "About") ? chose(m, "a") : (void)0),
        rw_menu_end(ui)       : (void)0;
    m->r_text = rw_last_rect(ui);
  }
}

static void test_menu_bar(void) {
  menus m = {0};
  driver d = drive(bar_view, &m);
  KEYS(RW_KEY_F1 + 9, RW_KEY_RIGHT, RW_KEY_ENTER);
  CHECK_STR(m.log, "u");
  KEYS(RW_KEY_F1 + 9, RW_KEY_LEFT, RW_KEY_ENTER);
  CHECK_STR(m.log, "ua");
  KEYS(RW_KEY_F1 + 9, RW_KEY_END, RW_KEY_UP, RW_KEY_RIGHT, RW_KEY_LEFT, RW_KEY_RIGHT, RW_KEY_DOWN,
       RW_KEY_ENTER); /* into a submenu and out of it again */
  CHECK_STR(m.log, "ua2");

  /* Once one is open, pointing at another one opens that. */
  click(&d, (rw_rect){m.r_text.x - 80, m.r_text.y, 10, m.r_text.h});
  move_to(&d, m.r_text.x + 5, m.r_text.y + 5);
  KEYS(RW_KEY_DOWN, RW_KEY_ENTER);
  CHECK_STR(m.log, "ua2a");
  drive_end(&d);
}

/* ---- Tabs, tables and sliders ---- */

typedef struct lists {
  int tab, row, big, clicks, level, first, last;
  float volume;
} lists;

static void lists_view(rw_ui *ui, void *user) {
  static const char *const tabs[] = {"A", "B", "C"};
  static const rw_column columns[] = {{"Name", 0, false}, {"Size", 80, true}};
  lists *m = user;
  rw_table t;
  rw_list l;
  rw_tabs(ui, tabs, 3, &m->tab);
  t = rw_table_begin(ui, columns, 2);
  for (int i = 0; i < 4; ++i) {
    if (rw_table_row(ui, &t, m->row == i)) {
      m->row = i;
      ++m->clicks;
    }
  }
  rw_table_end(ui);
  rw_scroll_begin(ui, "big", 100);
  t = rw_table_begin(ui, columns, 2);
  l = rw_list_begin(ui, 1000, rw_table_row_h(ui));
  m->first = l.index + 1;
  while (rw_list_next(ui, &l)) {
    m->last = l.index;
    if (rw_table_row(ui, &t, m->big == l.index))
      m->big = l.index;
    rw_table_cellf(ui, &t, "%d", l.index);
  }
  rw_table_end(ui);
  rw_scroll_end(ui);
  rw_slider_int(ui, "Level", &m->level, 0, 50);
  rw_slider(ui, "Volume", &m->volume, 0.0f, 1.0f);
}

static void test_lists(void) {
  lists m = {.row = 2, .big = -1, .level = 20};
  driver d = drive(lists_view, &m);
  KEYS(RW_KEY_TAB, RW_KEY_RIGHT);
  CHECK_INT(m.tab, 1);
  KEYS(RW_KEY_RIGHT, RW_KEY_RIGHT);
  CHECK_INT(m.tab, 2);
  KEYS(RW_KEY_HOME);
  CHECK_INT(m.tab, 0);

  KEYS(RW_KEY_TAB, RW_KEY_DOWN); /* all tabs are one stop; starts at the selected row */
  CHECK_INT(m.row, 2);           /* the mark moves, and only Enter clicks */
  KEYS(RW_KEY_ENTER);
  CHECK_INT(m.row, 3);
  KEYS(RW_KEY_DOWN, RW_KEY_UP, RW_KEY_UP, RW_KEY_SPACE);
  CHECK_INT(m.row, 1);
  CHECK_INT(m.clicks, 2);

  KEYS(RW_KEY_TAB, RW_KEY_ENTER);
  CHECK_INT(m.big, 0);
  for (int i = 0; i < 20; ++i)
    key(&d, RW_KEY_DOWN, 0u);
  KEYS(RW_KEY_ENTER); /* rows that had not been built before */
  CHECK_INT(m.big, 20);
  CHECK(m.first > 10 && m.last >= 20);
  KEYS(RW_KEY_END, RW_KEY_ENTER);
  CHECK_INT(m.big, 999);
  KEYS(RW_KEY_PAGE_UP, RW_KEY_ENTER);
  CHECK(m.big >= 994 && m.big < 998);
  KEYS(RW_KEY_HOME, RW_KEY_ENTER);
  CHECK_INT(m.big, 0);
  /* Scrolled away with the wheel: the first key only brings it back. */
  move_to(&d, 100, 190);
  rw_ui_wheel(d.ui, -20.0f);
  update(&d);
  CHECK(m.first > 5);
  m.big = -1;
  KEYS(RW_KEY_ENTER);
  CHECK_INT(m.big, -1);
  KEYS(RW_KEY_ENTER);
  CHECK_INT(m.big, 0);

  KEYS(RW_KEY_TAB, RW_KEY_PAGE_UP);
  CHECK_INT(m.level, 25);
  KEYS(RW_KEY_RIGHT, RW_KEY_PAGE_DOWN);
  CHECK_INT(m.level, 21);
  KEYS(RW_KEY_END);
  CHECK_INT(m.level, 50);
  KEYS(RW_KEY_HOME);
  CHECK_INT(m.level, 0);
  KEYS(RW_KEY_TAB, RW_KEY_END);
  CHECK(m.volume == 1.0f);
  drive_end(&d);
}

/* ---- Taking back changes ---- */

typedef struct texts {
  char line[24], lines[200], secret[16];
} texts;

static void texts_view(rw_ui *ui, void *user) {
  texts *m = user;
  rw_input(ui, "Line", m->line, sizeof(m->line));
  rw_input_ex(ui, "Lines", m->lines, sizeof(m->lines), (rw_input_opts){.lines = 3});
  rw_input_ex(ui, "Secret", m->secret, sizeof(m->secret), (rw_input_opts){.password = true});
}

#define UNDO(d) key(d, 'z', RW_MOD_CTRL)
#define REDO(d) key(d, 'z', RW_MOD_CTRL | RW_MOD_SHIFT)

static void test_undo(void) {
  texts m = {0};
  driver d = drive(texts_view, &m);
  key(&d, RW_KEY_TAB, 0u);
  type(&d, "one two");
  UNDO(&d); /* words at a time */
  CHECK_STR(m.line, "one");
  UNDO(&d);
  CHECK_STR(m.line, "");
  UNDO(&d);
  REDO(&d);
  key(&d, 'y', RW_MOD_CTRL);
  CHECK_STR(m.line, "one two");
  REDO(&d);
  CHECK_STR(m.line, "one two");

  /* Replacing the selection is one change, and the selection comes back. */
  key(&d, 'a', RW_MOD_CTRL);
  type(&d, "x");
  CHECK_STR(m.line, "x");
  UNDO(&d);
  CHECK_STR(m.line, "one two");
  type(&d, "y");
  CHECK_STR(m.line, "y");
  REDO(&d); /* there is nothing to make again after a new change */
  CHECK_STR(m.line, "y");
  UNDO(&d);
  key(&d, RW_KEY_END, 0u);
  key(&d, RW_KEY_BACKSPACE, 0u);
  key(&d, RW_KEY_BACKSPACE, 0u);
  key(&d, RW_KEY_HOME, 0u);
  key(&d, RW_KEY_DELETE, 0u);
  CHECK_STR(m.line, "ne t");
  UNDO(&d);
  CHECK_STR(m.line, "one t");
  UNDO(&d);
  CHECK_STR(m.line, "one two");

  strcpy(m.line, "new text"); /* the app has changed it */
  UNDO(&d);
  CHECK_STR(m.line, "new text");

  key(&d, RW_KEY_TAB, 0u);
  type(&d, "a");
  key(&d, RW_KEY_ENTER, 0u);
  type(&d, "\xe4\xb8\xad");
  type(&d, "\xe6\x96\x87");
  UNDO(&d);
  CHECK_STR(m.lines, "a\n\xe4\xb8\xad");
  UNDO(&d);
  UNDO(&d);
  CHECK_STR(m.lines, "a");

  key(&d, RW_KEY_TAB, 0u);
  type(&d, "pw");
  UNDO(&d);
  CHECK_STR(m.secret, "pw");
  drive_end(&d);
}

/* Taking everything back goes through texts that have been there, in the end to an empty one. If
 * the log has become too small, it stops at an earlier text instead. */
static void test_undo_random(int steps, bool fits) {
  static const char *const pieces[] = {"a", "b", " ", "word", "\xe4\xb8\xad", "a longer piece "};
  char (*before)[200] = calloc((size_t)steps + 1u, sizeof(*before));
  texts m = {0};
  driver d = drive(texts_view, &m);
  int count = 1, wrong = 0;
  srand(5u);
  key(&d, RW_KEY_TAB, 0u);
  key(&d, RW_KEY_TAB, 0u);
  for (int i = 0; i < steps; ++i) {
    switch (rand() % 7) {
    case 0:
      key(&d, RW_KEY_BACKSPACE, rand() % 2 ? RW_MOD_CTRL : 0u);
      break;
    case 1:
      key(&d, RW_KEY_LEFT, rand() % 2 ? RW_MOD_SHIFT : RW_MOD_CTRL);
      break;
    case 2:
      key(&d, RW_KEY_DELETE, 0u);
      break;
    default:
      rw_ui_text(d.ui, pieces[rand() % 6]);
      update(&d);
      break;
    }
    if (strcmp(before[count - 1], m.lines) != 0) {
      strcpy(before[count++], m.lines);
      UNDO(&d);
      REDO(&d);
      wrong += strcmp(before[count - 1], m.lines) != 0;
    }
  }
  CHECK_INT(wrong, 0);
  for (int i = 0; i < steps; ++i) {
    UNDO(&d);
    while (count > 0 && strcmp(before[count - 1], m.lines) != 0)
      --count;
  }
  CHECK(count > 0);
  CHECK(!fits || !m.lines[0]);
  free(before);
  drive_end(&d);
}

/* ---- Forms ---- */

typedef struct account {
  char name[16], mail[32];
  int saved, name_h, mail_h;
} account;

static void account_view(rw_ui *ui, void *user) {
  account *m = user;
  RW_FORM(ui, "account") {
    rw_check(ui, m->name[0] != '\0', "Please enter a name");
    rw_check(ui, strlen(m->name) > 2u, "Too short");
    rw_input(ui, "Name", m->name, sizeof(m->name));
    m->name_h = rw_item_rect(ui).h;
    rw_check(ui, strchr(m->mail, '@') != NULL, "Not an address");
    rw_input(ui, "Mail", m->mail, sizeof(m->mail));
    m->mail_h = rw_item_rect(ui).h;
    if (rw_button(ui, "Save") && rw_form_valid(ui)) {
      ++m->saved;
      m->name[0] = m->mail[0] = '\0';
      rw_form_reset(ui);
    }
  }
}

static void test_form(void) {
  account m = {0};
  driver d = drive(account_view, &m);
  const int fine = m.name_h;
  key(&d, RW_KEY_TAB, 0u);
  type(&d, "ab");
  CHECK_INT(m.name_h, fine); /* still being filled in */
  key(&d, RW_KEY_TAB, 0u);
  CHECK(m.name_h > fine);
  CHECK_INT(m.mail_h, fine);
  key(&d, RW_KEY_TAB, 0u);
  key(&d, RW_KEY_ENTER, 0u); /* to the first one that is wrong */
  CHECK_INT(m.saved, 0);
  type(&d, "abc");
  CHECK_STR(m.name, "abc");
  CHECK_INT(m.name_h, fine);
  key(&d, RW_KEY_TAB, 0u);
  type(&d, "a@b");
  key(&d, RW_KEY_TAB, 0u);
  key(&d, RW_KEY_ENTER, 0u);
  CHECK_INT(m.saved, 1);
  drive_end(&d);
}

void test_keyboard(void) {
  test_menu();
  test_menu_with_both();
  test_menu_bar();
  test_lists();
  test_undo();
  test_undo_random(500, true);
  test_undo_random(4000, false);
  test_form();
}
