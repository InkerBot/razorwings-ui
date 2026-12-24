/* Fonts: metrics, fallback, shadows, embedding, and the run-time readers. */
#include "font_strings.h"
#include "test.h"
#include "text/fonts.h"

#include <stdlib.h>

/* rw_embed_font must find these characters, and not the one in this comment: "注". */
RW_FONT(unit_font, "宏");
static const char *const texts[] = {"字", "\u8f6c", "\xe5\xad\x97\xe8\x8a\x82", TEXT_FROM_HEADER};

/* The glyph that a character has in a bitmap font, and the size of its pixels. */
static rwi_bitmap_glyph glyph_of(const rw_font *font, const char *text, int *pixel) {
  rw_font *f = rwi_font(font);
  const rwi_word *w = rwi_word_of(f, text, (int)strlen(text), false);
  const rwi_glyph *g = &w->glyphs[0];
  const rwi_face *face = g->face == RWI_NO_FACE ? NULL : f->family->sources[g->face].face;
  *pixel = face ? face->pixel : 0;
  return face ? rwi_bitmap_glyph_at(face, g->glyph) : (rwi_bitmap_glyph){0};
}

static void test_embedded(void) {
  rw_font *f = rw_font_create(&(rw_font_desc){.data = &unit_font, .no_system_fonts = true});
  int pixel;
  CHECK(strlen(texts[3]) == 3u);
  CHECK(rw_font_has(f, 0x5b57)); /* literal */
  CHECK(rw_font_has(f, 0x8f6c)); /* \u escape */
  CHECK(rw_font_has(f, 0x8282)); /* \x escapes */
  CHECK(rw_font_has(f, 0x5934)); /* header */
  CHECK(rw_font_has(f, 0x5b8f)); /* RW_FONT */
  CHECK(!rw_font_has(f, 0x6ce8));
  CHECK(rw_font_has(f, 'A')); /* from the built-in font */
  CHECK_INT(rw_text_width(f, "\xe5\xad\x97", 3u), 18);
  (void)glyph_of(f, "\xc3\xa9", &pixel);
  CHECK_INT(pixel, 2); /* so is this, although Unifont has it too */
  (void)glyph_of(f, "\xe5\xad\x97", &pixel);
  CHECK_INT(pixel, 1);
  rw_font_free(f);
}

static void test_metrics(void) {
  const rw_font *large = rw_font_variant(NULL, 2.0f, 0, false);
  int pixel;
  /* Block letters: ink width plus one font pixel, each two logical pixels wide. */
  CHECK_INT(rw_text_width(NULL, "A", 1u), 12);
  CHECK_INT(rw_text_width(NULL, "i", 1u), 4);
  CHECK_INT(rw_text_width(NULL, " ", 1u), 8);
  CHECK_INT(rw_text_width(NULL, "Ai ", 3u), 12 + 4 + 8);
  CHECK_INT(rw_text_width(large, "Ai ", 3u), 2 * (12 + 4 + 8));
  CHECK_INT(rw_font_text_height(NULL), RW_TEXT_H);
  CHECK_INT(rw_font_line_height(NULL), RW_LINE_H);
  CHECK_INT(rw_font_text_height(large), 2 * RW_TEXT_H);
  for (char c = 33; c < 127; ++c) {
    rwi_bitmap_glyph g = glyph_of(NULL, (const char[]){c, '\0'}, &pixel);
    CHECK(pixel == 2 && g.h > 0 && g.y >= -7 && g.y + g.h <= 1);
  }
  /* No glyph: still takes space. An en dash becomes a hyphen. */
  CHECK(!rw_font_has(NULL, 0x4e2d));
  CHECK_INT(rw_text_width(NULL, "\xe4\xb8\xad", 3u), 18);
  CHECK(glyph_of(NULL, "\xe2\x80\x93", &pixel).bits == glyph_of(NULL, "-", &pixel).bits);
  /* Marks go over their letter: here as one character, and there as two. */
  CHECK_INT(rw_text_width(NULL, "e\xcc\x81", 3u), rw_text_width(NULL, "\xc3\xa9", 2u));
}

static void test_shadow(void) {
  enum { W = 24, H = 20 };
  static uint32_t px[W * H];
  rw_canvas cv = rw_canvas_make(px, W, H, W, 1, RW_PIXEL_BGRX);
  rw_canvas_text(&cv, 0, 0, "|", 1u, RW_RGB(255, 255, 255)); /* default font */
  CHECK_INT(px[0] & 0xffffffu, 0xffffff);
  CHECK_INT(px[2] & 0xffffffu, 0); /* the shadow starts one font pixel lower */
  CHECK_INT(px[2 * W + 2] & 0xffffffu, 0x3f3f3f);
  CHECK_INT(px[2 * W + 4] & 0xffffffu, 0);

  memset(px, 255, sizeof(px));
  rw_canvas_text(&cv, 0, 0, "|", 1u, RW_RGB(20, 20, 20)); /* dark text has none */
  CHECK_INT(px[2 * W + 2] & 0xffffffu, 0xffffff);
}

static void test_readers(void) {
  static const char hex[] = "4E2D:01000100010001003FF8210821082108210821083FF82108010001000100"
                            "0100\n0021:00000000080808080808080008080000\nbroken\n12:zz\n";
  static const char bdf[] = "STARTFONT 2.1\r\nFONTBOUNDINGBOX 12 12 0 -2\r\n"
                            "STARTCHAR zhong\nENCODING 20013\nDWIDTH 12 0\nBBX 12 2 0 8\nBITMAP\n"
                            "8010\nFFF0\nENDCHAR\n"
                            "STARTCHAR e\nENCODING 1078\nDWIDTH 6 0\nBBX 5 1 0 0\nBITMAP\nF8\n"
                            "ENDCHAR\nENDFONT\n";
  static const char zhong[] = "\xe4\xb8\xad";
  char copy[sizeof(bdf)];
  rw_font *f = font_from(hex, sizeof(hex) - 1u);
  rwi_bitmap_glyph g;
  int pixel;
  CHECK(f != NULL);
  if (!f)
    return;
  g = glyph_of(f, zhong, &pixel);
  CHECK(g.bits && g.w == 11 && g.h == 16 && g.x == 2 && g.y == -14 && g.advance == 16);
  CHECK(g.bits[0] == 0x04 && g.bits[8] == 0xff && g.bits[9] == 0xe0);
  CHECK_INT(rw_text_width(f, zhong, 3u), 18);
  CHECK(rw_font_has(f, 'A'));
  (void)glyph_of(f, "!", &pixel);
  CHECK_INT(pixel, 2); /* the built-in letters come first */
  rw_font_free(f);

  f = font_from(bdf, sizeof(bdf) - 1u);
  CHECK(f != NULL);
  if (!f)
    return;
  g = glyph_of(f, zhong, &pixel);
  CHECK(g.bits && g.w == 12 && g.h == 2 && g.y == -10 && g.bits[2] == 0xff);
  CHECK_INT(rw_text_width(f, "\xd0\xb6", 2u), 5 + 2); /* as wide as the ink */
  rw_font_free(f);

  CHECK(font_from("", 0u) == NULL);
  CHECK(rw_font_create(&(rw_font_desc){.path = "/nonexistent"}) == NULL);
  CHECK(rw_font_create(&(rw_font_desc){.family = "No such font, nor this"}) == NULL);
  rw_font_free(NULL);

  srand(3); /* damaged files must not crash */
  for (int i = 0; i < 4000; ++i) {
    const char *source = i % 2 ? bdf : hex;
    size_t size = i % 2 ? sizeof(bdf) : sizeof(hex), len = (size_t)rand() % size;
    memcpy(copy, source, size < sizeof(copy) ? size : sizeof(copy));
    len = len < sizeof(copy) ? len : sizeof(copy) - 1u;
    for (int k = 0; k < 4; ++k)
      copy[rand() % (int)sizeof(copy)] = "0-9 \nF:"[rand() % 7];
    f = font_from(copy, len);
    if (f)
      (void)rw_text_width(f, zhong, 3u);
    rw_font_free(f);
  }
}

static const char *wrapped(const rw_font *font, const char *text, int max_w) {
  static char out[256];
  size_t n = 0u;
  rw_wrap w = rw_wrap_make(font, text, strlen(text), max_w);
  while (rw_wrap_next(&w)) {
    if (n)
      out[n++] = '|';
    memcpy(out + n, w.line, w.len);
    n += w.len;
  }
  out[n] = '\0';
  return out;
}

static void test_chinese_wrapping(void) {
  /* U+5B57 x4, comma: the comma must not start a line. */
#define ZI "\xe5\xad\x97"
#define COMMA "\xef\xbc\x8c"
  CHECK_STR(wrapped(NULL, ZI ZI ZI ZI, 40), ZI ZI "|" ZI ZI);
  CHECK_STR(wrapped(NULL, ZI ZI ZI COMMA ZI, 56), ZI ZI "|" ZI COMMA ZI);
  CHECK_STR(wrapped(NULL, "ab" ZI "word", 48), "ab" ZI "|word");
  CHECK_STR(wrapped(NULL, ZI ZI "word" ZI, 68), ZI ZI "|word" ZI);
}

void test_font(void) {
  test_embedded();
  test_metrics();
  test_shadow();
  test_readers();
  test_chinese_wrapping();
}
