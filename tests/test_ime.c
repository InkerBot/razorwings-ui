/* Input methods: composing in text fields, sessions, and the text they are told about. */
#include "test.h"

#include "widgets/edit.h"

#include <stdlib.h>

#define NI "\xe4\xbd\xa0"
#define HAO "\xe5\xa5\xbd"
#define COMMA "\xef\xbc\x8c"

typedef struct model {
  char name[64], notes[256], secret[16];
  bool read_only;
  rw_rect r_name, r_notes, r_secret;
} model;

static void view(rw_ui *ui, void *user) {
  model *m = user;
  rw_input_ex(ui, "Name", m->name, sizeof(m->name), (rw_input_opts){.read_only = m->read_only});
  m->r_name = rw_last_rect(ui);
  rw_input_ex(ui, "Notes", m->notes, sizeof(m->notes), (rw_input_opts){.lines = 3});
  m->r_notes = rw_last_rect(ui);
  rw_input_ex(ui, "Secret", m->secret, sizeof(m->secret), (rw_input_opts){.password = true});
  m->r_secret = rw_last_rect(ui);
}

static const char *around(driver *d, int *caret, int *anchor) {
  return rw_ui_get_surrounding(d->ui, caret, anchor);
}

static void test_compose(void) {
  model m = {"ab", "", "", false, {0}, {0}, {0}};
  driver d = drive(view, &m);
  int caret, anchor, x;

  /* Without a text field nothing happens. */
  CHECK_INT(rw_ui_text_session(d.ui), 0);
  rw_ui_compose(d.ui, "ni", 2);
  update(&d);
  CHECK_STR(rw_get_composition(d.ui, NULL), "");

  click(&d, m.r_name);
  key(&d, RW_KEY_END, 0u);
  key(&d, RW_KEY_LEFT, 0u);
  CHECK(rw_ui_text_session(d.ui) != 0u);
  CHECK_INT(rw_ui_text_flags(d.ui), RW_TEXT_INPUT);
  x = rw_ui_get_caret(d.ui).x;
  rw_ui_compose(d.ui, "ni'hao", 2);
  CHECK(update(&d)); /* visible, but not in the text */
  CHECK_STR(m.name, "ab");
  CHECK_INT(rw_ui_get_caret(d.ui).x, x + rw_text_width(NULL, "ni", 2u));
  CHECK_STR(around(&d, &caret, &anchor), "ab");
  CHECK_INT(caret, 1);
  rw_ui_compose(d.ui, "ni'hao", 6);
  CHECK(update(&d));
  CHECK_INT(rw_ui_get_caret(d.ui).x, x + rw_text_width(NULL, "ni'hao", 6u));
  CHECK(!update(&d));
  rw_ui_text(d.ui, NI HAO); /* the result replaces it */
  update(&d);
  CHECK_STR(m.name, "a" NI HAO "b");
  CHECK_STR(rw_get_composition(d.ui, NULL), "");
  CHECK_STR(around(&d, &caret, &anchor), "a" NI HAO "b");
  CHECK_INT(caret, 7);

  /* Given up: everything as before. */
  rw_ui_compose(d.ui, "x", 1);
  update(&d);
  rw_ui_compose(d.ui, "", 0);
  CHECK(update(&d));
  CHECK_STR(m.name, "a" NI HAO "b");

  /* A composition replaces the selection. */
  key(&d, 'A', RW_MOD_CTRL);
  rw_ui_compose(d.ui, "w", 9); /* cursor out of range */
  update(&d);
  CHECK_STR(m.name, "");
  rw_ui_text(d.ui, "\xe6\x88\x91");
  rw_ui_compose(d.ui, "m", 1); /* both in one update */
  update(&d);
  CHECK_STR(m.name, "\xe6\x88\x91");
  CHECK_STR(rw_get_composition(d.ui, &caret), "m");
  CHECK_INT(caret, 1);
  drive_end(&d);
}

static void test_sessions(void) {
  model m = {"", "", "", false, {0}, {0}, {0}};
  driver d = drive(view, &m);
  uint32_t first, second;
  int caret, anchor;

  click(&d, m.r_name);
  first = rw_ui_text_session(d.ui);
  click(&d, m.r_name);
  CHECK_INT(rw_ui_text_session(d.ui), first); /* nothing was being composed */
  rw_ui_compose(d.ui, "zhong", 5);
  update(&d);
  click(&d, m.r_name); /* moves the cursor */
  second = rw_ui_text_session(d.ui);
  CHECK(second != first && second != 0u);
  CHECK_STR(rw_get_composition(d.ui, NULL), "");
  CHECK_STR(m.name, "");

  rw_ui_compose(d.ui, "zhong", 5);
  update(&d);
  click(&d, m.r_notes);
  CHECK(rw_ui_text_session(d.ui) != second);
  CHECK_STR(rw_get_composition(d.ui, NULL), "");
  CHECK_INT(rw_ui_text_flags(d.ui), RW_TEXT_INPUT | RW_TEXT_LINES);
  CHECK(rw_ui_wants_text(d.ui));

  click(&d, m.r_secret);
  type(&d, "key");
  CHECK_INT(rw_ui_text_flags(d.ui), RW_TEXT_INPUT | RW_TEXT_SECRET);
  CHECK_STR(around(&d, &caret, &anchor), ""); /* not told */

  click(&d, m.r_name);
  m.read_only = true;
  rw_ui_invalidate(d.ui);
  update(&d);
  CHECK_INT(rw_ui_text_session(d.ui), 0);
  m.read_only = false;
  rw_ui_invalidate(d.ui);
  update(&d);
  CHECK(rw_ui_wants_text(d.ui));
  /* Events that are still waiting are freed with the UI. */
  rw_ui_compose(d.ui, "never shown", 1);
  drive_end(&d);
}

static void test_surrounding(void) {
  model m = {"", "", "", false, {0}, {0}, {0}};
  driver d = drive(view, &m);
  int caret, anchor;

  strcpy(m.name, NI HAO COMMA "abc");
  click(&d, m.r_name);
  key(&d, RW_KEY_END, 0u);
  key(&d, RW_KEY_LEFT, RW_MOD_SHIFT);
  key(&d, RW_KEY_LEFT, RW_MOD_SHIFT);
  CHECK_STR(around(&d, &caret, &anchor), NI HAO COMMA "abc");
  CHECK_INT(caret, 10);
  CHECK_INT(anchor, 12);
  rw_ui_erase(d.ui, 5, 0); /* a character and a half: characters stay whole */
  update(&d);
  CHECK_STR(m.name, NI "bc");
  CHECK_STR(around(&d, &caret, &anchor), NI "bc");
  CHECK_INT(caret, 3);
  CHECK_INT(anchor, 5);
  rw_ui_erase(d.ui, 1000, 0);
  update(&d);
  CHECK_STR(m.name, "bc");

  strcpy(m.name, NI HAO "abc");
  key(&d, RW_KEY_END, 0u);
  rw_ui_select(d.ui, -7, -3); /* from within the first character */
  CHECK(update(&d));
  around(&d, &caret, &anchor);
  CHECK_INT(caret, 6);
  CHECK_INT(anchor, 0);
  rw_ui_select(d.ui, 1000, 1000);
  update(&d);
  around(&d, &caret, &anchor);
  CHECK_INT(caret, 9);
  CHECK_INT(anchor, 9);
  drive_end(&d);
}

/* A long composition makes the field grow while it is shown. */
static void test_multiline(void) {
  model m = {"", "", "", false, {0}, {0}, {0}};
  driver d = drive(view, &m);
  char many[241] = "";
  int y;
  for (int i = 0; i < 80; ++i)
    strcat(many, i % 2 ? HAO : NI);
  click(&d, m.r_notes);
  y = rw_ui_get_caret(d.ui).y;
  rw_ui_compose(d.ui, many, -1);
  update(&d);
  CHECK(rw_ui_get_caret(d.ui).y > y);
  CHECK_STR(m.notes, "");
  rw_ui_text(d.ui, many);
  update(&d);
  CHECK_STR(m.notes, many);
  drive_end(&d);
}

/* Limits of what is copied, on a text that is much longer. */
static void test_long_context(void) {
  driver d = drive(view, &(model){0});
  char *text = malloc(30001u);
  int caret, anchor;
  const char *s;
  for (int i = 0; i < 10000; ++i)
    memcpy(text + 3 * i, NI, 3u);
  text[30000] = '\0';
  rw_set_surrounding(d.ui, text, 30000u, 15000, 15000);
  s = around(&d, &caret, &anchor);
  CHECK(strlen(s) >= 1900u && strlen(s) <= 2100u && strlen(s) % 3u == 0u && caret % 3 == 0);
  rw_set_surrounding(d.ui, text, 30000u, 30000, 0); /* everything is selected */
  s = around(&d, &caret, &anchor);
  CHECK(strlen(s) < 4000u && (size_t)caret == strlen(s) && anchor == 0);
  rw_set_surrounding(d.ui, text, 30000u, 0, 30000);
  s = around(&d, &caret, &anchor);
  CHECK(strlen(s) < 4000u && caret == 0 && (size_t)anchor == strlen(s));
  free(text);
  drive_end(&d);
}

static void test_chinese_words(void) {
  /* 你好，world 你好。 with a variation selector after the last 好 */
  char buf[64] = NI HAO COMMA "world " NI HAO "\xf3\xa0\x84\x80\xe3\x80\x82";
  rwi_edit e = rwi_edit_make(buf, sizeof(buf), 0, 0);
  CHECK_INT(rwi_edit_next(&e, 0, true), 6);
  CHECK_INT(rwi_edit_next(&e, 6, true), 14);
  CHECK_INT(rwi_edit_prev(&e, 14, true), 9);
  CHECK_INT(rwi_edit_prev(&e, 9, true), 0);
  CHECK_INT(rwi_edit_next(&e, 18, false), 25); /* the selector belongs to its character */
  CHECK_INT(rwi_edit_prev(&e, 25, false), 18);
  CHECK_INT(rwi_edit_prev(&e, e.len, true), 15);
  rwi_edit_select_word(&e, 3);
  CHECK(e.anchor == 0 && e.caret == 6);
  rwi_edit_select_word(&e, 6); /* between a word and a comma */
  CHECK(e.anchor == 0 && e.caret == 6);
  rwi_edit_select_word(&e, 10);
  CHECK(e.anchor == 9 && e.caret == 14);
}

static int lines(const char *text, int max_w, const char *expected[]) {
  rw_wrap w = rw_wrap_make(NULL, text, strlen(text), max_w);
  int n = 0;
  while (rw_wrap_next(&w)) {
    char line[128] = "";
    memcpy(line, w.line, w.len);
    CHECK_STR(line, expected[n]);
    ++n;
  }
  return n;
}

/* Every character here is 18 pixels wide, letters are less. */
static void test_line_breaks(void) {
  CHECK_INT(lines(NI NI NI HAO COMMA NI, 18 * 4, (const char *[]){NI NI NI, HAO COMMA NI}), 2);
  CHECK_INT(lines(NI NI NI "(" NI ")", 18 * 3 + 8, (const char *[]){NI NI NI, "(" NI ")"}), 2);
  CHECK_INT(lines(NI NI NI HAO "." NI, 18 * 4, (const char *[]){NI NI NI, HAO "." NI}), 2);
  CHECK_INT(rw_text_width(NULL, NI "\xef\xb8\x8f\xe2\x80\x8b", 9u), rw_text_width(NULL, NI, 3u));
}

void test_ime(void) {
  test_compose();
  test_sessions();
  test_surrounding();
  test_multiline();
  test_long_context();
  test_chinese_words();
  test_line_breaks();
}
