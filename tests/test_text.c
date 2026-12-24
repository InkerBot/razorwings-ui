/* Text layout: what is kept has to be the same as what would be laid out from scratch, places and
 * positions have to fit together, and text with several looks. */
#include "shape_font.h"
#include "test.h"

#include <razorwings/component.h>

#include <stdlib.h>

/* ---- Changes ---- */

#define CAPACITY 4000

typedef struct changing {
  char text[CAPACITY + 1];
  int len, w;
  rw_text_span spans[8];
  int span_count;
  bool plain; /* the spans only have colors */
  bool latin; /* and Chinese: one direction */
  const rw_font *font;
  int differences, places, lines;
} changing;

static bool equal(const rw_text_layout *a, const rw_text_layout *b) {
  bool same = a->row_count == b->row_count && a->w == b->w && a->h == b->h && a->len == b->len &&
              memcmp(a->text, b->text, (size_t)a->len + 1u) == 0;
  for (int i = 0; same && i < a->row_count; ++i)
    same = a->rows[i].start == b->rows[i].start && a->rows[i].end == b->rows[i].end &&
           a->rows[i].w == b->rows[i].w;
  return same;
}

static bool near(int a, int b) { return abs(a - b) <= 1; } /* places are rounded */

/* Whether a side of the character from `from` to `to` is at `x`. */
static bool has_side(const rw_text_layout *t, int row, int from, int to, int x) {
  const rw_rect r = rw_text_range(t, row, from, to);
  return r.w > 0 && (near(r.x, x) || near(r.x + r.w, x));
}

/* Each position is at its place, unless two of them share one. That is so where the direction
 * changes: then the one that is found is next to a character with a side there. */
static bool fits_together(const rw_text_layout *t) {
  int pos = rand() % (t->len + 1), row = rw_text_row_of(t, pos), at, x;
  const rw_text_row *r = &t->rows[row];
  rw_rect caret, range = rw_text_range(t, row, r->start, r->end);
  if (!near(range.w, r->w) || (range.x != 0 && !r->rtl))
    return false;
  if (rw_text_hit(t, range.x + range.w + 1, row * t->line_h) != -1)
    return false;
  if (r->w > 1) {
    at = rw_text_hit(t, range.x + range.w - 2, row * t->line_h);
    if (at < r->start || at >= r->end)
      return false;
  }
  pos = pos > 0 ? rw_char_prev(t->text, t->len, rw_char_next(t->text, t->len, pos - 1)) : 0;
  row = rw_text_row_of(t, pos);
  caret = rw_text_caret(t, pos);
  if (caret.y != row * t->line_h)
    return false;
  at = rw_text_at(t, caret.x, caret.y);
  x = rw_text_caret(t, at).x;
  return near(x, caret.x) || at == t->rows[row].end ||
         has_side(t, row, at, rw_char_next(t->text, t->len, at), caret.x) ||
         (at > 0 && has_side(t, row, rw_char_prev(t->text, t->len, at), at, caret.x));
}

static void changing_view(rw_ui *ui, void *user) {
  changing *m = user;
  static int fresh; /* ids that have never been used */
  rw_text_opts o = {m->w, m->spans, m->span_count};
  const rw_text_layout *kept = rw_layout_text(ui, 1u, m->text, (size_t)m->len, o);
  const rw_text_layout *again = rw_layout_text(ui, 1u, m->text, (size_t)m->len, o);
  const rw_text_layout *anew =
      rw_layout_text(ui, 1000u + (rw_id)++fresh, m->text, (size_t)m->len, o);
  m->differences += !equal(kept, anew) || again != kept;
  m->lines = kept->row_count;
  if (m->span_count == 0 && m->w > 0) { /* the same as everywhere else */
    rw_wrap w = rw_wrap_make(rw_get_font(ui), m->text, (size_t)m->len, m->w);
    int i = 0;
    for (; rw_wrap_next(&w); ++i)
      m->differences += i >= kept->row_count || w.line - m->text != kept->rows[i].start ||
                        (int)w.len != kept->rows[i].end - kept->rows[i].start;
    m->differences += i != kept->row_count;
  }
  for (int i = 0; i < 4; ++i)
    m->places += !fits_together(kept);
  rw_draw_text_layout(ui, 10, 10 - rand() % 300, 0xffffffffu, kept);
}

static int boundary(const changing *m, int pos) {
  return pos <= 0 ? 0 : rw_char_next(m->text, m->len, pos - 1);
}

static void change(changing *m) {
  static const char *const parts[] = {
      "a", " ", "  ", "\n", "word ", "averyveryverylongword", "\xe4\xb8\xad\xe6\x96\x87",
      "\xe3\x80\x82", "path/to,x", "\xef\xbc\x88", "e\xcc\x81", "\xe2\x80\x8d", "\n\n", "x\n y ",
      /* Hebrew, Arabic and Devanagari */
      "\xd7\x90\xd7\x91 ", "\xd8\xa8\xd9\x84\xd8\xa7", "1.5) \xd8\xa8", "Affix (",
      "\xe0\xa4\x95\xe0\xa5\x8d\xe0\xa4\xb7\xe0\xa4\xbf"};
  int from = boundary(m, rand() % (m->len + 1)), to = from, room;
  if (rand() % 3 == 0)
    to = boundary(m, from + rand() % (rand() % 6 ? 6 : 900));
  to = to > m->len ? m->len : to;
  memmove(m->text + from, m->text + to, (size_t)(m->len - to) + 1u);
  m->len -= to - from;
  for (int n = rand() % (rand() % 8 ? 3 : 90); n > 0; --n) {
    const char *part =
        parts[rand() % ((int)(sizeof(parts) / sizeof(parts[0])) - (m->latin ? 5 : 0))];
    room = (int)strlen(part);
    if (m->len + room > CAPACITY)
      break;
    memmove(m->text + from + room, m->text + from, (size_t)(m->len - from) + 1u);
    memcpy(m->text + from, part, (size_t)room);
    m->len += room;
    from += room;
  }
  if (rand() % 12 == 0)
    m->w = rand() % 4 ? 1 + rand() % 400 : rand() % 2 ? 0 : RW_ONE_LINE;
  if (rand() % 12 == 0)
    m->plain = rand() % 2;
  if (rand() % 4 == 0) {
    m->span_count = rand() % 2 ? rand() % 9 : 0;
    for (int i = 0; i < m->span_count; ++i) {
      m->spans[i] = (rw_text_span){.len = rand() % 5 ? rand() % 40 : rand() % 3 - 1};
      m->spans[i].color = rand() % 2 ? 0xff112233u : 0u;
      m->spans[i].underline = rand() % 4 == 0;
      m->spans[i].bold = !m->plain && rand() % 3 == 0;
      m->spans[i].font = !m->plain && rand() % 4 == 0 ? m->font : NULL;
    }
  }
}

static void test_changes_with(rw_font *font, rw_font *other, bool latin) {
  static changing m;
  driver d;
  int most = 0;
  memset(&m, 0, sizeof(m));
  m.w = 200;
  m.font = other;
  m.latin = latin;
  d = drive(changing_view, &m);
  rw_set_font(d.ui, font);
  srand(5u);
  for (int i = 0; i < 4000; ++i) {
    change(&m);
    rw_ui_invalidate(d.ui);
    update(&d);
    most = m.lines > most ? m.lines : most;
    if (m.len > CAPACITY - 200)
      m.text[m.len = 100] = '\0';
  }
  CHECK_INT(m.differences, 0);
  CHECK_INT(m.places, 0);
  CHECK(most > 100);
  drive_end(&d);
}

static void test_changes(void) {
  static const char hex[] =
      "0061:00003C42023E4242\n4E2D:"
      "0100010001003FF821082108210821083FF821080100010001000100010001000100\n";
  const rw_font_data data = {boxes, sizeof(boxes), NULL};
  rw_font *bitmap = font_from(hex, sizeof(hex) - 1u);
  rw_font *vector =
      rw_font_create(&(rw_font_desc){.data = &data, .size = 17, .no_system_fonts = true});
  test_changes_with(NULL, bitmap, true);
  test_changes_with(vector, bitmap, false);
  rw_font_free(bitmap);
  rw_font_free(vector);
}

/* ---- Places ---- */

static void places_view(rw_ui *ui, void *user) {
  static const char text[] = "ab cd\n\nef";
  rw_text_span bold = {.len = 2, .bold = true};
  const rw_font *font = rw_get_font(ui);
  int a = rw_text_width(font, "a", 1u), b = rw_text_width(font, "b", 1u), ab = a + b;
  const rw_text_layout *t = rw_layout_text(ui, 1u, text, 9u, (rw_text_opts){0});
  rw_rect r;
  (void)user;
  CHECK_INT(t->row_count, 3);
  CHECK_INT(t->h, 2 * RW_LINE_H + RW_TEXT_H);
  CHECK_INT(t->w, rw_text_width(font, "ab cd", 5u));
  CHECK_INT(rw_text_at(t, -5, 0), 0);
  CHECK_INT(rw_text_at(t, a / 2 - 1, 0), 0);
  CHECK_INT(rw_text_at(t, a / 2, 0), 1);
  CHECK_INT(rw_text_at(t, 9999, 0), 5);
  CHECK_INT(rw_text_at(t, 9999, RW_LINE_H), 6);
  CHECK_INT(rw_text_at(t, 0, -1), 0);
  CHECK_INT(rw_text_at(t, 0, 99999), 9);
  CHECK_INT(rw_text_hit(t, a - 1, 5), 0);
  CHECK_INT(rw_text_hit(t, a, 5), 1);
  CHECK_INT(rw_text_hit(t, -1, 5), -1);
  CHECK_INT(rw_text_hit(t, 5, RW_LINE_H), -1);
  CHECK_INT(rw_text_hit(t, 5, 3 * RW_LINE_H), -1);
  r = rw_text_range(t, 0, 1, 8);
  CHECK(r.x == a && r.w == t->w - a && r.y == 0 && r.h == RW_LINE_H);
  r = rw_text_range(t, 2, 1, 8);
  CHECK(r.x == 0 && r.w > 0 && r.y == 2 * RW_LINE_H);
  CHECK_INT(rw_text_range(t, 1, 0, 9).w, 0);
  r = rw_text_caret(t, 7);
  CHECK(r.x == 0 && r.y == 2 * RW_LINE_H && r.h == RW_TEXT_H);

  t = rw_layout_text(ui, 2u, text, 9u, (rw_text_opts){.w = RW_ONE_LINE});
  CHECK(t->row_count == 1 && t->rows[0].end == 9);
  t = rw_layout_text(ui, 3u, text, 9u, (rw_text_opts){0, &bold, 1});
  CHECK_INT(rw_text_caret(t, 2).x, ab + 2 * 2);
  CHECK_INT(rw_text_caret(t, 8).x, rw_text_width(font, "e", 1u));
  t = rw_layout_text(ui, 4u, "", 0u, (rw_text_opts){.w = 50});
  CHECK(t->row_count == 1 && t->h == RW_TEXT_H && rw_text_at(t, 9, 9) == 0);
}

/* ---- Bold ---- */

/* Every pixel once, also when it is translucent, and as wide as it is measured. */
static void test_bold(void) {
  static uint32_t pixels[2][40 * 120];
  const rw_font *bold = rw_font_variant(NULL, 1.0f, 700, false);
  int differences = 0, ink = 0, w = rw_text_width(bold, "Bold", 4u);
  CHECK(bold == rw_font_variant(NULL, 1.0f, 700, false));
  CHECK_INT(w, rw_text_width(NULL, "Bold", 4u) + 4 * 2);
  for (int i = 0; i < 2; ++i) {
    rw_canvas cv = rw_canvas_make(pixels[i], 120, 40, 120, 1, RW_PIXEL_BGRX);
    cv.font = bold;
    rw_canvas_rect(&cv, (rw_rect){0, 0, 120, 40}, 0xffffffffu);
    rw_canvas_text(&cv, 10, 10, "Bold", 4u, i ? 0x80000000u : 0xff000000u); /* no shadow */
  }
  for (int i = 0; i < 40 * 120; ++i) {
    int x = i % 120, opaque = 255 - (int)(pixels[0][i] & 0xffu);
    int half = 255 - (int)(pixels[1][i] & 0xffu);
    ink += opaque > 0;
    differences += opaque > 0 ? half < 0x7e || half > 0x82 || x < 10 || x >= 10 + w : half != 0;
  }
  CHECK(ink > 100);
  CHECK_INT(differences, 0);
}

/* ---- Links ---- */

typedef struct links {
  int clicked, w;
  rw_rect r;
} links;

static const char prose[] = "Read the manual before use, or do not.";
static const rw_text_span looks[] = {{.len = 9},
                                     {.len = 17, .link = true},
                                     {.len = 2, .bold = true},
                                     {.len = 6, .color = 0xff00ff00u},
                                     {.len = 3, .link = true, .color = 0xffff0000u}};

static void links_view(rw_ui *ui, void *user) {
  links *m = user;
  int clicked;
  rw_width(ui, m->w);
  RW_COL(ui) {
    clicked = rw_rich_text(ui, prose, looks, 5);
    m->r = rw_item_rect(ui);
  }
  if (clicked >= 0)
    m->clicked = clicked;
}

static void test_links(void) {
  links m = {-1, 440, {0}};
  driver d = drive(links_view, &m);
  rw_ui_set_viewport(d.ui, 700, 400, 1.0f);
  update(&d);
  int before = rw_text_width(NULL, "Read the ", 9u);
  CHECK_INT(m.r.h, RW_TEXT_H);
  click(&d, (rw_rect){m.r.x + 10, m.r.y + 5, 2, 2});
  CHECK_INT(m.clicked, -1);
  click(&d, (rw_rect){m.r.x + before + 3, m.r.y + 5, 2, 2});
  CHECK_INT(m.clicked, 1);
  CHECK_INT(rw_ui_get_cursor(d.ui), RW_CURSOR_HAND);
  key(&d, RW_KEY_TAB, 0u);
  key(&d, RW_KEY_ENTER, 0u);
  CHECK_INT(m.clicked, 4);
  key(&d, RW_KEY_TAB, RW_MOD_SHIFT);
  key(&d, RW_KEY_ENTER, 0u);
  CHECK_INT(m.clicked, 1);

  m.w = 190; /* "Read the manual", "before use, or", "do not.": the first link needs two lines */
  rw_ui_invalidate(d.ui);
  update(&d);
  CHECK_INT(m.r.h, 2 * RW_LINE_H + RW_TEXT_H);
  m.clicked = -1;
  click(&d, (rw_rect){m.r.x + before + 3, m.r.y + 5, 2, 2});
  CHECK_INT(m.clicked, 1);
  m.clicked = -1;
  click(&d, (rw_rect){m.r.x + 3, m.r.y + RW_LINE_H + 5, 2, 2});
  CHECK_INT(m.clicked, 1);
  key(&d, RW_KEY_TAB, 0u);
  key(&d, RW_KEY_TAB, 0u);
  key(&d, RW_KEY_TAB, RW_MOD_SHIFT); /* one stop for each link */
  key(&d, RW_KEY_ENTER, 0u);
  CHECK(m.clicked == 4 || m.clicked == 1);
  drive_end(&d);
}

/* ---- All kinds, painted ---- */

typedef struct pages {
  int page;
  char notes[3000], name[64], secret[32];
  bool filled;
} pages;

static void pages_view(rw_ui *ui, void *user) {
  pages *m = user;
  static rw_text_span many[60];
  static char article[4000];
  if (!m->filled) {
    m->filled = true;
    for (int i = 0; i < 60; ++i) {
      many[i] = (rw_text_span){.len = 7 + i % 11, .bold = i % 3 == 1, .link = i % 5 == 2};
      many[i].color = i % 4 == 3 ? 0xffc08040u : 0u;
      many[i].underline = i % 7 == 3;
    }
    for (int i = 0; i + 40 < (int)sizeof(article); i += 37)
      memcpy(article + i, "All kinds of text \xe4\xb8\xad\xe6\x96\x87, in one place.\n", 37u);
  }
  RW_SCROLL(ui, "page") {
    if (m->page == 0) {
      rw_input_ex(ui, "Notes", m->notes, sizeof(m->notes), (rw_input_opts){.lines = 5});
      rw_input(ui, "Name", m->name, sizeof(m->name));
      rw_input_ex(ui, "Secret", m->secret, sizeof(m->secret), (rw_input_opts){.password = true});
    } else {
      rw_opacity_begin(ui, m->page == 2 ? 0.5f : 1.0f);
      rw_rich_text(ui, article, many, 60);
      rw_text(ui, article);
      rw_opacity_end(ui);
    }
  }
}

void test_text(void) {
  pages m = {0};
  driver d = drive(places_view, NULL);
  drive_end(&d);
  test_changes();
  test_bold();
  test_links();
  test_fuzz(pages_view, &m, 3, 31u, 2000);
}
