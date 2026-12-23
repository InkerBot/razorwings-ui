/* Fonts: metrics, fallback, shadows, embedding, and the run-time readers. */
#include "font_strings.h"
#include "test.h"

#include <stdlib.h>

/* rw_embed_font must find these characters, and not the one in this comment: "注". */
RW_FONT(unit_font, "宏");
static const char *const texts[] = {"字", "\u8f6c", "\xe5\xad\x97\xe8\x8a\x82", TEXT_FROM_HEADER};

static bool has(const rw_font *f, uint32_t cp) { return rw_font_find(f, cp).bits != NULL; }

static void test_embedded(void) {
  CHECK(strlen(texts[3]) == 3u);
  CHECK(has(&unit_font, 0x5b57)); /* literal */
  CHECK(has(&unit_font, 0x8f6c)); /* \u escape */
  CHECK(has(&unit_font, 0x8282)); /* \x escapes */
  CHECK(has(&unit_font, 0x5934)); /* header */
  CHECK(has(&unit_font, 0x5b8f)); /* RW_FONT */
  CHECK(!has(&unit_font, 0x6ce8));
  CHECK(has(&unit_font, 'A')); /* from the built-in font */
  CHECK_INT(rw_font_find(&unit_font, 0xe9).pixel, 2); /* so is this, although Unifont has it too */
}

static void test_metrics(void) {
  /* Block letters: ink width plus one font pixel, each two logical pixels wide. */
  CHECK_INT(rw_text_width(&rw_font_block, "A", 1u), 12);
  CHECK_INT(rw_text_width(&rw_font_block, "i", 1u), 4);
  CHECK_INT(rw_text_width(&rw_font_block, " ", 1u), 8);
  CHECK_INT(rw_text_width(&unit_font, "\xe5\xad\x97", 3u), 18);
  CHECK_INT(rw_text_width(NULL, "Ai ", 3u), 12 + 4 + 8); /* the default */
  CHECK_INT(rw_font_find(&rw_font_block, 'H').y, 0);
  CHECK_INT(rw_font_find(&rw_font_block, 'H').h, 7);
  for (uint32_t c = 33u; c < 127u; ++c) {
    rw_glyph g = rw_font_find(&rw_font_block, c);
    CHECK(g.bits && g.h > 0 && g.y >= 0 && g.y + g.h * g.pixel <= RW_TEXT_H);
  }
  /* No glyph: still takes space. An en dash becomes a hyphen. */
  CHECK(!has(&rw_font_block, 0x4e2d));
  CHECK_INT(rw_font_find(&rw_font_block, 0x4e2d).advance, 18);
  CHECK(rw_font_find(NULL, 0x2013).bits == rw_font_find(NULL, '-').bits);
}

static void test_shadow(void) {
  enum { W = 24, H = 20 };
  static uint32_t px[W * H];
  rw_canvas cv = rw_canvas_make(px, W, H, W, 1, RW_PIXEL_BGRX);
  rw_canvas_text(&cv, 0, 0, "|", 1u, 1, RW_RGB(255, 255, 255)); /* default font */
  CHECK_INT(px[0] & 0xffffffu, 0xffffff);
  CHECK_INT(px[2] & 0xffffffu, 0); /* the shadow starts one font pixel lower */
  CHECK_INT(px[2 * W + 2] & 0xffffffu, 0x3f3f3f);
  CHECK_INT(px[2 * W + 4] & 0xffffffu, 0);

  memset(px, 255, sizeof(px));
  rw_canvas_text(&cv, 0, 0, "|", 1u, 1, RW_RGB(20, 20, 20)); /* dark text has none */
  CHECK_INT(px[2 * W + 2] & 0xffffffu, 0xffffff);
}

static void test_readers(void) {
  static const char hex[] = "4E2D:01000100010001003FF8210821082108210821083FF82108010001000100"
                            "0100\n0021:00000000080808080808080008080000\nbroken\n12:zz\n";
  static const char bdf[] = "STARTFONT 2.1\r\nFONTBOUNDINGBOX 12 12 0 -2\r\n"
                            "STARTCHAR zhong\nENCODING 20013\nDWIDTH 12 0\nBBX 12 2 0 8\nBITMAP\n"
                            "8010\nFFF0\nENDCHAR\n"
                            "STARTCHAR e\nENCODING 233\nDWIDTH 6 0\nBBX 5 1 0 0\nBITMAP\nF8\n"
                            "ENDCHAR\nENDFONT\n";
  char copy[sizeof(bdf)];
  rw_font *f = rw_font_parse(hex, sizeof(hex) - 1u, &rw_font_block);
  rw_glyph g;
  CHECK(f != NULL);
  if (!f)
    return;
  g = rw_font_find(f, 0x4e2d);
  CHECK(g.bits && g.w == 11 && g.h == 16 && g.x == 2 && g.y == 0 && g.advance == 18);
  CHECK(g.bits[0] == 0x04 && g.bits[8] == 0xff && g.bits[9] == 0xe0);
  CHECK(has(f, 'A'));
  CHECK_INT(rw_font_find(f, '!').advance, 1 + 2); /* as wide as the ink */
  rw_font_free(f);

  f = rw_font_parse(bdf, sizeof(bdf) - 1u, NULL);
  CHECK(f != NULL);
  if (!f)
    return;
  g = rw_font_find(f, 0x4e2d);
  CHECK(g.bits && g.w == 12 && g.h == 2 && g.y == 14 - 10 && g.bits[2] == 0xff);
  CHECK_INT(rw_font_find(f, 0xe9).advance, 5 + 2);
  rw_font_free(f);

  CHECK(rw_font_parse("", 0u, NULL) == NULL);
  CHECK(rw_font_load("/nonexistent", NULL) == NULL);
  rw_font_free(NULL);

  srand(3); /* damaged files must not crash */
  for (int i = 0; i < 4000; ++i) {
    const char *source = i % 2 ? bdf : hex;
    size_t size = i % 2 ? sizeof(bdf) : sizeof(hex), len = (size_t)rand() % size;
    memcpy(copy, source, size < sizeof(copy) ? size : sizeof(copy));
    len = len < sizeof(copy) ? len : sizeof(copy) - 1u;
    for (int k = 0; k < 4; ++k)
      copy[rand() % (int)sizeof(copy)] = "0-9 \nF:"[rand() % 7];
    f = rw_font_parse(copy, len, NULL);
    if (f)
      (void)rw_font_find(f, 0x4e2d);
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
