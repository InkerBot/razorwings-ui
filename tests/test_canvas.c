/* Rasterizer, UTF-8 and word wrapping. */
#include "test.h"

#include <stdlib.h>

enum { W = 40, H = 30, STRIDE = 44, GUARD = 0x12345678 };
static uint32_t pixels[STRIDE * H];

static rw_canvas canvas(int scale, rw_pixel_format format) {
  rw_canvas cv = rw_canvas_make(pixels, W, H, STRIDE, scale, format);
  for (int i = 0; i < STRIDE * H; ++i)
    pixels[i] = GUARD;
  rw_canvas_rect(&cv, (rw_rect){0, 0, W, H}, RW_RGB(0, 0, 0));
  return cv;
}

static uint32_t at(int x, int y) { return pixels[y * STRIDE + x] & 0xffffffu; }

static bool guards_intact(void) {
  for (int y = 0; y < H; ++y) {
    for (int x = W; x < STRIDE; ++x) {
      if (pixels[y * STRIDE + x] != GUARD)
        return false;
    }
  }
  return true;
}

static void test_rects(void) {
  rw_canvas cv = canvas(2, RW_PIXEL_BGRX);
  rw_canvas_rect(&cv, (rw_rect){1, 1, 2, 2}, RW_RGB(255, 0, 0));
  CHECK_INT(at(1, 1), 0);
  CHECK_INT(at(2, 2), 0xff0000);
  CHECK_INT(at(5, 5), 0xff0000);
  CHECK_INT(at(6, 5), 0);

  cv = canvas(1, RW_PIXEL_RGBA);
  rw_canvas_rect(&cv, (rw_rect){0, 0, 1, 1}, RW_RGB(1, 2, 3));
  CHECK_INT(at(0, 0), 0x030201);
  rw_canvas_rect(&cv, (rw_rect){0, 0, 1, 1}, RW_RGBA(255, 255, 255, 128));
  CHECK((at(0, 0) & 255u) >= 127u && (at(0, 0) & 255u) <= 130u);

  /* Far outside, negative and huge sizes are clipped. */
  cv = canvas(3, RW_PIXEL_BGRX);
  rw_canvas_rect(&cv, (rw_rect){-100, -100, 1000, 1000}, RW_RGB(9, 9, 9));
  rw_canvas_rrect(&cv, (rw_rect){-5, -5, 500, 500}, 8, RW_RGB(1, 1, 1), RW_RGB(2, 2, 2));
  rw_canvas_rrect(&cv, (rw_rect){5, 5, 1, 1}, 90, RW_RGB(1, 1, 1), RW_RGB(2, 2, 2));
  rw_canvas_rrect(&cv, (rw_rect){5, 5, 0, -4}, 3, RW_RGB(1, 1, 1), RW_RGB(2, 2, 2));
  CHECK_INT(at(W - 1, H - 1), 0x010101);
  cv.font = rw_font_variant(NULL, 3.0f, 0, false);
  CHECK_INT(rw_text_width(cv.font, "ab", 2u), 3 * rw_text_width(NULL, "ab", 2u));
  rw_canvas_text(&cv, -20, -3, "clipped text that is long", 25u, RW_RGB(255, 255, 255));
  CHECK(guards_intact());

  cv = canvas(1, RW_PIXEL_BGRX);
  rw_canvas_set_clip(&cv, (rw_rect){10, 10, 5, 5});
  rw_canvas_rect(&cv, (rw_rect){0, 0, W, H}, RW_RGB(255, 255, 255));
  CHECK_INT(at(9, 10), 0);
  CHECK_INT(at(10, 10), 0xffffff);
  CHECK_INT(at(14, 14), 0xffffff);
  CHECK_INT(at(15, 14), 0);
}

/* Every point of a line, in any direction, exactly once. */
static void test_lines(void) {
  static const int ends[][4] = {{2, 2, 30, 2},   {2, 2, 2, 20},  {5, 20, 30, 3}, {30, 20, 5, 3},
                                {20, 2, 14, 25}, {3, 3, 20, 20}, {7, 7, 7, 7}};
  for (size_t i = 0u; i < sizeof(ends) / sizeof(ends[0]); ++i) {
    const int *e = ends[i];
    int dx = abs(e[2] - e[0]), dy = abs(e[3] - e[1]), painted = 0;
    rw_canvas cv = canvas(1, RW_PIXEL_BGRX);
    rw_canvas_line(&cv, e[0], e[1], e[2], e[3], 1, RW_RGBA(255, 255, 255, 128));
    CHECK(at(e[0], e[1]) != 0u && at(e[2], e[3]) == at(e[0], e[1]));
    for (int k = 0; k < W * H; ++k) {
      uint32_t p = at(k % W, k / W);
      painted += p != 0u;
      CHECK(p == 0u || p == at(e[0], e[1])); /* no point is blended twice */
    }
    CHECK_INT(painted, (dx > dy ? dx : dy) + 1);
  }
}

static void test_images(void) {
  static const uint32_t quad[4] = {0xffff0000u, 0xff00ff00u, 0xff0000ffu, 0x00ffffffu};
  rw_image image = {quad, 2, 2, 0u};
  rw_canvas cv = canvas(1, RW_PIXEL_BGRX);
  rw_canvas_image(&cv, (rw_rect){0, 0, 8, 8}, &image);
  CHECK_INT(at(3, 3), 0xff0000);
  CHECK_INT(at(4, 3), 0x00ff00);
  CHECK_INT(at(3, 4), 0x0000ff);
  CHECK_INT(at(4, 4), 0); /* transparent */
  rw_canvas_image(&cv, (rw_rect){-4, -4, 100, 100}, &image);
  CHECK(guards_intact());
}

static void test_utf8(void) {
  const char *s = "a\xc3\xa9\xe4\xb8\xad\xf0\x9f\x98\x80", *p = s, *end = s + strlen(s);
  CHECK_INT(rw_utf8_next(&p, end), 'a');
  CHECK_INT(rw_utf8_next(&p, end), 0xe9);
  CHECK_INT(rw_utf8_next(&p, end), 0x4e2d);
  CHECK_INT(rw_utf8_next(&p, end), 0x1f600);
  CHECK(p == end);
  CHECK_INT(rw_text_width(NULL, s, strlen(s)), 12 + 12 + 18 + 18);

  /* Overlong, surrogate, truncated, stray continuation: one replacement per byte. */
  static const char *const bad[] = {"\xc0\xaf", "\xed\xa0\x80", "\xe4\xb8", "\x80"};
  for (int i = 0; i < 4; ++i) {
    p = bad[i];
    CHECK_INT(rw_utf8_next(&p, bad[i] + strlen(bad[i])), 0xfffd);
    CHECK(p == bad[i] + 1);
  }
}

/* Joins the lines with '|'. */
static const char *wrapped(const char *text, int max_w) {
  static char out[256];
  size_t n = 0u;
  rw_wrap w = rw_wrap_make(NULL, text, strlen(text), max_w);
  while (rw_wrap_next(&w)) {
    if (n)
      out[n++] = '|';
    CHECK_INT(w.width, rw_text_width(NULL, w.line, w.len));
    memcpy(out + n, w.line, w.len);
    n += w.len;
  }
  out[n] = '\0';
  return out;
}

static void test_wrap(void) {
  CHECK_STR(wrapped("the quick brown fox", 104), "the quick|brown fox");
  CHECK_STR(wrapped("one\n\ntwo", 80), "one||two");
  CHECK_STR(wrapped("one\n", 80), "one|");
  CHECK_STR(wrapped("", 80), "");
  CHECK_STR(wrapped("abcdefghijkl", 60), "abcde|fghijk|l");
  CHECK_STR(wrapped("/usr/lib/share", 100), "/usr/lib/|share");
  CHECK_STR(wrapped("12345 ", 60), "12345");
  CHECK_STR(wrapped("12345 \nx", 60), "12345|x");
  CHECK_STR(wrapped("\xe4\xb8\xad\xe6\x96\x87\xe4\xb8\xad", 36),
            "\xe4\xb8\xad\xe6\x96\x87|\xe4\xb8\xad");
  CHECK_INT(rw_text_height(NULL, "a", 1u, 100), RW_TEXT_H);
  CHECK_INT(rw_text_height(NULL, "a\nb", 3u, 100), RW_TEXT_H + RW_LINE_H);
}

void test_canvas(void) {
  test_rects();
  test_lines();
  test_images();
  test_utf8();
  test_wrap();
}
