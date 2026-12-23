/* Text editing without a UI, including a random walk against its invariants. */
#include "test.h"

#include "widgets/edit.h"

#include <stdlib.h>

static void test_basics(void) {
  char buf[16] = "hello world";
  rwi_edit e = rwi_edit_make(buf, sizeof(buf), 5, 5);
  CHECK_INT(rwi_edit_next(&e, 0, true), 5);
  CHECK_INT(rwi_edit_prev(&e, 11, true), 6);
  CHECK(rwi_edit_insert(&e, ",", false));
  CHECK_STR(buf, "hello, world");
  rwi_edit_select_word(&e, 9);
  CHECK(rwi_edit_insert(&e, "you", false));
  CHECK_STR(buf, "hello, you");
  CHECK_INT(e.caret, 10);
  CHECK(rwi_edit_erase(&e, 5, 10));
  CHECK_STR(buf, "hello");
  CHECK(!rwi_edit_erase_selection(&e));
  CHECK(!rwi_edit_insert(&e, "", false));
}

static void test_limits(void) {
  char buf[6] = "abc", full[4] = {'a', 'b', 'c', 'd'}, one[1] = {'x'};
  rwi_edit e = rwi_edit_make(buf, sizeof(buf), 99, -5);
  CHECK_INT(e.caret, 3);
  CHECK_INT(e.anchor, 0);
  rwi_edit_move(&e, 3, false);
  /* The second character does not fit and must not be cut in half. */
  CHECK(rwi_edit_insert(&e, "\xc3\xa9\xc3\xa9", false));
  CHECK_STR(buf, "abc\xc3\xa9");
  CHECK(!rwi_edit_insert(&e, "x", false));

  e = rwi_edit_make(full, sizeof(full), 0, 0);
  CHECK_STR(full, "abc");
  e = rwi_edit_make(one, sizeof(one), 0, 0);
  CHECK_INT(e.len, 0);
  CHECK(!rwi_edit_insert(&e, "x", false));
}

static void test_filter(void) {
  char buf[32] = "";
  rwi_edit e = rwi_edit_make(buf, sizeof(buf), 0, 0);
  rwi_edit_insert(&e, "a\r\nb\tc\x1b", true);
  CHECK_STR(buf, "a\nb c");
  rwi_edit_move(&e, 0, false);
  rwi_edit_move(&e, e.len, true);
  rwi_edit_insert(&e, "a\r\nb", false);
  CHECK_STR(buf, "a b");
}

static void test_random(void) {
  static const char *const pieces[] = {"a", "\xc3\xa9", "\xe4\xb8\xad", "\n", " ", "word", "\r\n"};
  char buf[24] = "";
  rwi_edit e = rwi_edit_make(buf, sizeof(buf), 0, 0);
  srand(1);
  for (int i = 0; i < 20000; ++i) {
    const char *p, *end;
    int from, to;
    switch (rand() % 6) {
    case 0:
      rwi_edit_move(&e, rand() % 30 - 3, rand() % 2);
      break;
    case 1:
      rwi_edit_move(&e, rwi_edit_prev(&e, e.caret, rand() % 2), rand() % 2);
      break;
    case 2:
      rwi_edit_erase(&e, rwi_edit_prev(&e, e.caret, false), e.caret);
      break;
    case 3:
      rwi_edit_erase_selection(&e);
      break;
    default:
      rwi_edit_insert(&e, pieces[rand() % 7], rand() % 2);
      break;
    }
    rwi_edit_range(&e, &from, &to);
    if ((int)strlen(buf) != e.len || from < 0 || to > e.len || (buf[from] & 0xc0) == 0x80 ||
        (buf[to] & 0xc0) == 0x80) {
      CHECK(!"invariant violated");
      return;
    }
    for (p = buf, end = buf + e.len; p < end;) {
      if (rw_utf8_next(&p, end) == 0xfffdu) {
        CHECK(!"broken UTF-8");
        return;
      }
    }
  }
  CHECK(true);
}

void test_edit(void) {
  test_basics();
  test_limits();
  test_filter();
  test_random();
}
