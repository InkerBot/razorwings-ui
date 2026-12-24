/* The text engine: directions, characters of several code points, shaping, outlines and pixels. The
 * fonts are those of make_font.py, where every glyph is a box of a known size. */
#include "shape_font.h"
#include "test.h"
#include "text/fonts.h"

#include <stdio.h>
#include <stdlib.h>

/* The order in make_font.py. */
enum {
  G_NOTDEF,
  G_SPACE,
  G_A,
  G_V,
  G_F,
  G_I,
  G_F_I,
  G_E,
  G_ACUTE,
  G_EACUTE,
  G_X,
  G_ROUND,
  G_ALEF,
  G_BET,
  G_BEH,
  G_BEH_INIT,
  G_BEH_MEDI,
  G_BEH_FINA,
  G_LAM,
  G_LAM_INIT,
  G_ALIF,
  G_ALIF_FINA,
  G_LAM_ALIF,
  G_FATHA,
  G_KA,
  G_SSA,
  G_VIRAMA,
  G_K_SSA,
  G_ISIGN
};

static const rw_font_data boxes_data = {boxes, sizeof(boxes), NULL};
static const rw_font_data cff_data = {boxes_cff, sizeof(boxes_cff), NULL};

/* ---- Directions ---- */

/* What the levels do to a text where capital letters stand for Hebrew: the order from left to
 * right. */
static const char *visual(const char *text, int base) {
  static char out[64];
  uint32_t codepoints[64];
  uint8_t levels[64];
  const int n = (int)strlen(text);
  int highest = 0;
  for (int i = 0; i < n; ++i)
    codepoints[i] =
        text[i] >= 'A' && text[i] <= 'Z' ? 0x5d0u + (uint32_t)(text[i] - 'A') : (uint8_t)text[i];
  (void)rwi_bidi_levels(codepoints, n, base, levels);
  memcpy(out, text, (size_t)n + 1u);
  for (int i = 0; i < n; ++i) {
    highest = levels[i] > highest ? levels[i] : highest;
    if (levels[i] % 2 && codepoints[i] < 128u)
      out[i] = (char)rwi_mirror(codepoints[i]);
  }
  for (int level = highest; level > 0; --level) { /* rule L2 */
    for (int i = 0; i < n; ++i) {
      int end = i;
      while (end < n && levels[end] >= level)
        ++end;
      for (int a = i, b = end - 1; a < b; ++a, --b) {
        const char c = out[a];
        const uint8_t l = levels[a];
        out[a] = out[b];
        out[b] = c;
        levels[a] = levels[b];
        levels[b] = l;
      }
      i = end;
    }
  }
  return out;
}

static void test_bidi(void) {
  CHECK_STR(visual("abc", -1), "abc");
  CHECK_STR(visual("ABC", -1), "CBA");
  CHECK_STR(visual("abc ABC def", -1), "abc CBA def");
  CHECK_STR(visual("ABC abc DEF", -1), "FED abc CBA");
  CHECK_STR(visual("ABC 123", -1), "123 CBA");
  CHECK_STR(visual("abc (ABC) d", -1), "abc (CBA) d");
  CHECK_STR(visual("ABC (abc)", -1), "(abc) CBA");
  CHECK_STR(visual("abc.", 1), ".abc");
  CHECK_STR(visual("ABC.", 0), "CBA.");
  CHECK_INT(rwi_bidi_base("12 \xd7\x90", 5u), 1);
  CHECK_INT(rwi_bidi_base("a \xd7\x90", 4u), 0);
  CHECK(rwi_has_rtl("a \xd7\x90", 4u) && !rwi_has_rtl("a \xe5\xad\x97", 5u));
  CHECK(rwi_mirror('(') == ')' && rwi_mirror('a') == 'a');
}

/* ---- Characters ---- */

/* How many bytes each character has. Backwards it has to be the same. */
static const char *clusters(const char *text) {
  static char out[64];
  const int len = (int)strlen(text);
  int n = 0, starts[32], count = 0;
  for (int at = 0; at < len;) {
    const int next = rwi_cluster_next(text, len, at);
    CHECK_INT(rwi_cluster_prev(text, len, next), at);
    CHECK(next > at && count < 32);
    starts[count++] = at;
    n += snprintf(out + n, sizeof(out) - (size_t)n, "%d ", next - at);
    at = next;
  }
  return out;
}

static void test_clusters(void) {
  CHECK_STR(clusters("ab"), "1 1 ");
  CHECK_STR(clusters("e\xcc\x81x"), "3 1 ");
  CHECK_STR(clusters("\r\n\n"), "2 1 ");
  /* A family, two flags, and a hand with a color of skin */
  CHECK_STR(clusters("\xf0\x9f\x91\xa8\xe2\x80\x8d\xf0\x9f\x91\xa9\xe2\x80\x8d\xf0\x9f\x91\xa7"),
            "18 ");
  CHECK_STR(clusters("\xf0\x9f\x87\xa9\xf0\x9f\x87\xaa\xf0\x9f\x87\xab\xf0\x9f\x87\xb7"), "8 8 ");
  CHECK_STR(clusters("\xf0\x9f\x91\x8b\xf0\x9f\x8f\xbd"), "8 ");
  CHECK_STR(clusters("\xe1\x84\x92\xe1\x85\xa1\xe1\x86\xab"), "9 "); /* a Korean syllable */
  CHECK_STR(clusters("\xe0\xa4\x95\xe0\xa5\x8d\xe0\xa4\xb7\xe0\xa4\xbf"), "12 "); /* Devanagari */
  CHECK_STR(clusters("\xff\xffz"), "1 1 1 ");
}

/* ---- Shaping ---- */

/* "glyph@x,y" for every glyph that can be seen, in the order of the text, and the whole width. */
static const char *shaped(rwi_face *f, rwi_script script, bool rtl, const char *utf8) {
  static char out[256];
  rwi_glyphs b;
  uint32_t text[32];
  int places[32], count = 0, x = 0, n = 0;
  memset(&b, 0, sizeof(b));
  out[0] = '\0';
  for (const char *c = utf8; *c && count < 32; ++count) {
    const uint8_t first = (uint8_t)*c++;
    text[count] = first < 0x80 ? first : first < 0xe0 ? first & 0x1fu : first & 0xfu;
    for (; ((uint8_t)*c & 0xc0u) == 0x80u; ++c)
      text[count] = text[count] << 6 | ((uint8_t)*c & 0x3fu);
    places[count] = count;
  }
  rwi_shape(f, script, rtl, text, places, count, 0u, 0u, &b);
  CHECK(!b.failed);
  for (int k = 0; k < b.count; ++k) {
    const rwi_item *g = &b.items[rtl ? b.count - 1 - k : k];
    if (g->glyph != RWI_NO_GLYPH)
      n += snprintf(out + n, sizeof(out) - (size_t)n, "%u@%d,%d ", g->glyph, x + g->x, g->y);
    x += g->glyph != RWI_NO_GLYPH ? g->advance : 0;
  }
  snprintf(out + n, sizeof(out) - (size_t)n, "= %d", x);
  rwi_glyphs_free(&b);
  return out;
}

#define BEH "\xd8\xa8"
#define LAM "\xd9\x84"
#define ALIF "\xd8\xa7"
#define FATHA "\xd9\x8e"
#define KA "\xe0\xa4\x95"
#define SSA "\xe0\xa4\xb7"
#define VIRAMA "\xe0\xa5\x8d"
#define ISIGN "\xe0\xa4\xbf"

static void test_shaping(bool cff) {
  rwi_face *f = cff ? rwi_face_open(boxes_cff, sizeof(boxes_cff), 0, 0, NULL)
                    : rwi_face_open(boxes, sizeof(boxes), 0, 0, NULL);
  char name[64];
  CHECK(f != NULL);
  if (!f)
    return;
  CHECK(f->kind == (cff ? RWI_FACE_CFF : RWI_FACE_TRUETYPE));
  CHECK(f->units == 1000 && f->cap_height == 700 && f->x_height == 500 && f->weight == 400);
  CHECK(rwi_face_name(f, 1, 0, name, sizeof(name)));
  CHECK_STR(name, cff ? "RazorWings Boxes CFF" : "RazorWings Boxes");
  CHECK(rwi_face_glyph(f, 'x') == G_X && rwi_face_glyph(f, 'y') == 0u);

  /* Ligatures and kerning */
  CHECK_STR(shaped(f, RWI_SCRIPT_LATIN, false, "fi"), "6@0,0 = 450");
  CHECK_STR(shaped(f, RWI_SCRIPT_LATIN, false, "if"), "5@0,0 4@200,0 = 500");
  CHECK_STR(shaped(f, RWI_SCRIPT_LATIN, false, "f\xe2\x80\x8ci"), "4@0,0 5@300,0 = 500");
  CHECK_STR(shaped(f, RWI_SCRIPT_LATIN, false, "AVA"), "2@0,0 3@520,0 2@1050,0 = 1650");
  /* A mark: as one character if the font has it, or placed above */
  CHECK_STR(shaped(f, RWI_SCRIPT_LATIN, false, "e\xcc\x81"), "9@0,0 = 500");
  CHECK_STR(shaped(f, RWI_SCRIPT_LATIN, false, "x\xcc\x81"), "10@0,0 8@250,20 = 500");

  /* Letters that join, from the right */
  CHECK_STR(shaped(f, RWI_SCRIPT_ARABIC, true, BEH), "14@0,0 = 700");
  CHECK_STR(shaped(f, RWI_SCRIPT_ARABIC, true, BEH BEH BEH), "17@0,0 16@650,0 15@1000,0 = 1300");
  CHECK_STR(shaped(f, RWI_SCRIPT_ARABIC, true, ALIF BEH), "14@0,0 20@700,0 = 900");
  CHECK_STR(shaped(f, RWI_SCRIPT_ARABIC, true, LAM ALIF), "22@0,0 = 400");
  /* A mark on the first part of a ligature */
  CHECK_STR(shaped(f, RWI_SCRIPT_ARABIC, true, LAM FATHA ALIF), "23@300,20 22@0,0 = 400");
  CHECK_STR(shaped(f, RWI_SCRIPT_ARABIC, true, BEH FATHA), "23@350,-380 14@0,0 = 700");

  CHECK_STR(shaped(f, RWI_SCRIPT_DEVANAGARI, false, KA VIRAMA SSA), "27@0,0 = 900");
  /* The vowel sign is written before the consonants that it follows. */
  CHECK_STR(shaped(f, RWI_SCRIPT_DEVANAGARI, false, KA VIRAMA SSA ISIGN), "28@0,0 27@260,0 = 1160");
  rwi_face_drop(f);
}

/* ---- Outlines and pixels ---- */

static rwi_coverage pixels_of(rwi_face *f, uint32_t glyph, rwi_placement at) {
  rwi_outline o;
  rwi_coverage c = {0};
  memset(&o, 0, sizeof(o));
  if (rwi_face_outline(f, glyph, &o))
    c = rwi_rasterize(&o, at);
  rwi_outline_free(&o);
  return c;
}

/* The covered area in pixels. */
static float area(const rwi_coverage *c) {
  float sum = 0.0f;
  for (int i = 0; i < c->w * c->h; ++i)
    sum += (float)c->pixels[i] / 255.0f;
  return sum;
}

static int at(const rwi_coverage *c, int x, int y) {
  x -= c->x;
  y -= c->y;
  return x >= 0 && y >= 0 && x < c->w && y < c->h ? c->pixels[y * c->w + x] : 0;
}

static bool near(float a, float b, float d) { return a - b < d && b - a < d; }

static void test_pixels(void) {
  rwi_face *f = rwi_face_open(boxes, sizeof(boxes), 0, 0, NULL);
  rwi_face *cubic = rwi_face_open(boxes_cff, sizeof(boxes_cff), 0, 0, NULL);
  rwi_face *bold = rwi_face_open(boxes, sizeof(boxes), 0, 700, NULL);
  const float s = 0.01f; /* 10 pixels per em */
  rwi_coverage c;
  if (!f || !cubic || !bold) {
    CHECK(false);
    rwi_face_drop(f);
    rwi_face_drop(cubic);
    rwi_face_drop(bold);
    return;
  }
  c = pixels_of(f, G_A, (rwi_placement){s, s, 0.0f, 0.0f, 0.0f}); /* 6 x 7 pixels */
  CHECK(near(area(&c), 42.0f, 0.1f) && at(&c, 0, -1) == 255 && at(&c, 5, -7) == 255);
  CHECK(at(&c, 6, -1) == 0 && at(&c, 0, 0) == 0 && at(&c, 0, -8) == 0);
  free(c.pixels);
  c = pixels_of(f, G_A, (rwi_placement){s, s, 0.0f, 0.0f, 0.25f}); /* a quarter to the right */
  CHECK(near(area(&c), 42.0f, 0.2f) && at(&c, 0, -1) == 191 && at(&c, 6, -1) == 64);
  free(c.pixels);
  c = pixels_of(f, G_A, (rwi_placement){s, s, 0.0f, 1.0f, 0.0f}); /* bold: a pixel wider */
  CHECK(area(&c) > 48.0f);
  free(c.pixels);
  c = pixels_of(f, G_A, (rwi_placement){s, s, 0.2f * s, 0.0f, 0.0f}); /* slanted */
  CHECK(near(area(&c), 42.0f, 0.3f) && at(&c, 0, -7) == 0 && at(&c, 6, -7) > 0);
  free(c.pixels);
  /* Parabolas, and nearly a circle: 4/3 and pi times the square of the radius, or so */
  c = pixels_of(f, G_ROUND, (rwi_placement){s * 10.0f, s * 10.0f, 0.0f, 0.0f, 0.0f});
  CHECK(near(area(&c), 80.0f * 80.0f * 5.0f / 6.0f, 15.0f));
  free(c.pixels);
  c = pixels_of(cubic, G_ROUND, (rwi_placement){s * 10.0f, s * 10.0f, 0.0f, 0.0f, 0.0f});
  CHECK(near(area(&c), 3.1416f * 40.0f * 40.0f, 15.0f));
  free(c.pixels);
  CHECK(pixels_of(f, G_SPACE, (rwi_placement){s, s, 0.0f, 0.0f, 0.0f}).pixels == NULL);
  CHECK(pixels_of(f, 9999u, (rwi_placement){s, s, 0.0f, 0.0f, 0.0f}).pixels == NULL);

  /* A variable font */
  CHECK(bold->varied && bold->weight == 700 && !f->varied);
  CHECK(near(rwi_face_advance(bold, G_X), 700.0f, 0.5f));
  CHECK(near(rwi_face_advance(f, G_X), 500.0f, 0.5f));
  c = pixels_of(bold, G_X, (rwi_placement){s, s, 0.0f, 0.0f, 0.0f});
  CHECK(near(area(&c), 35.0f, 0.1f));
  free(c.pixels);
  rwi_face_drop(f);
  rwi_face_drop(cubic);
  rwi_face_drop(bold);
}

/* ---- Fonts as programs use them ---- */

static int width(const rw_font *f, const char *text) {
  return rw_text_width(f, text, strlen(text));
}

static void test_fonts(void) {
  const rw_font_data both = {boxes_cff, sizeof(boxes_cff), &boxes_data};
  rw_font *f =
      rw_font_create(&(rw_font_desc){.data = &boxes_data, .size = 20, .no_system_fonts = true});
  const rw_font *large, *bold;
  CHECK(f != NULL);
  if (!f)
    return;
  CHECK_INT(width(f, "A"), 12);
  CHECK_INT(width(f, "fi"), 9);
  CHECK_INT(width(f, BEH BEH BEH), 26);
  large = rw_font_variant(f, 2.0f, 0, false);
  bold = rw_font_variant(f, 1.0f, 700, false);
  CHECK_INT(width(large, "A"), 24);
  CHECK_INT(width(bold, "x"), 14); /* the font can do that itself */
  CHECK(rw_font_variant(f, 2.0f, 0, false) == large);
  CHECK(rw_font_text_height(large) > rw_font_text_height(f));
  CHECK(rw_font_line_height(f) >= rw_font_text_height(f));
  CHECK(rw_font_has(f, 'A') && !rw_font_has(f, 'B') && !rw_font_has(f, 0x4e00));
  CHECK(width(f, "B") > 0); /* a box */
  rw_font_free(f);

  f = rw_font_create(&(rw_font_desc){.data = &both, .size = 20, .no_system_fonts = true});
  CHECK(f && width(f, "A") == 12);
  rw_font_free(f);
  CHECK(rw_font_create(&(rw_font_desc){.data = &(rw_font_data){"nonsense", 8u, NULL}}) == NULL);
}

/* Damaged files may look wrong, but nothing else may happen. */
static void test_damage(void) {
  static uint8_t copy[sizeof(boxes)];
  static const char *const words[] = {"AVfi", "x\xcc\x81o", LAM FATHA ALIF BEH,
                                      KA VIRAMA SSA ISIGN};
  srand(11);
  for (int i = 0; i < 6000; ++i) {
    const bool cff = i % 2;
    const size_t size = cff ? sizeof(boxes_cff) : sizeof(boxes);
    rwi_face *f;
    memcpy(copy, cff ? boxes_cff : boxes, size);
    for (int k = rand() % 6; k >= 0; --k)
      copy[rand() % (int)size] = (uint8_t)(rand() % 3 ? rand() : 0xff);
    f = rwi_face_open(copy, i % 5 ? size : (size_t)rand() % size, 0, i % 3 ? 0 : 700, NULL);
    if (!f)
      continue;
    (void)shaped(f,
                 i % 4 == 2   ? RWI_SCRIPT_ARABIC
                 : i % 4 == 3 ? RWI_SCRIPT_DEVANAGARI
                              : RWI_SCRIPT_LATIN,
                 i % 4 == 2, words[i % 4]);
    for (uint32_t g = 0u; g < 30u; g += 1u + (uint32_t)rand() % 5u)
      free(pixels_of(f, g, (rwi_placement){0.02f, 0.02f, 0.0f, 0.3f, 0.0f}).pixels);
    rwi_face_drop(f);
  }
}

/* ---- Editing from right to left ---- */

typedef struct field {
  char text[64];
  rw_rect r;
} field;

static void field_view(rw_ui *ui, void *user) {
  field *m = user;
  rw_input(ui, "###f", m->text, sizeof(m->text));
  m->r = rw_item_rect(ui);
}

static void test_input(void) {
  field m = {"", {0, 0, 0, 0}};
  driver d = drive(field_view, &m);
  rw_font *f =
      rw_font_create(&(rw_font_desc){.data = &boxes_data, .size = 20, .no_system_fonts = true});
  rw_set_font(d.ui, f);
  update(&d);
  settle(&d);
  click(&d, m.r);
  type(&d, "\xd7\x90\xd7\x91"); /* alef, bet */
  CHECK_STR(m.text, "\xd7\x90\xd7\x91");
  key(&d, RW_KEY_LEFT, 0u); /* is at the left already, which is the end */
  type(&d, "\xd7\x90");
  CHECK_STR(m.text, "\xd7\x90\xd7\x91\xd7\x90");
  key(&d, RW_KEY_RIGHT, 0u);
  key(&d, RW_KEY_RIGHT, 0u);
  type(&d, "\xd7\x91");
  CHECK_STR(m.text, "\xd7\x90\xd7\x91\xd7\x91\xd7\x90");
  key(&d, RW_KEY_BACKSPACE, 0u);
  CHECK_STR(m.text, "\xd7\x90\xd7\x91\xd7\x90");
  key(&d, RW_KEY_HOME, 0u);
  key(&d, RW_KEY_DELETE, 0u);
  CHECK_STR(m.text, "\xd7\x91\xd7\x90");
  /* The first letter is at the right end of the field. */
  press(&d, m.r.x + m.r.w - 8, m.r.y + m.r.h / 2);
  release(&d, m.r.x + m.r.w - 8, m.r.y + m.r.h / 2);
  type(&d, "x");
  CHECK_STR(m.text, "x\xd7\x91\xd7\x90");
  key(&d, 'A', RW_MOD_CTRL);
  key(&d, RW_KEY_DELETE, 0u);
  CHECK_STR(m.text, "");
  /* A letter and its mark are one step for the arrow keys. */
  type(&d, "x\xcc\x81");
  key(&d, RW_KEY_LEFT, 0u);
  type(&d, "A");
  CHECK_STR(m.text, "Ax\xcc\x81");
  drive_end(&d);
  rw_font_free(f);
}

void test_shape(void) {
  test_bidi();
  test_clusters();
  test_shaping(false);
  test_shaping(true);
  test_pixels();
  test_fonts();
  test_damage();
  test_input();
}
