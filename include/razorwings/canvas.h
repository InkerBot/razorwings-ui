/* RazorWings-UI: software rasterizer.
 *
 * Draws into any 32-bit framebuffer using integer arithmetic only. All coordinates are logical
 * pixels; the canvas multiplies them by an integer `scale`, which keeps the pixel look crisp on
 * HiDPI screens. This header is standalone: it can be used without the rest of the framework. */
#ifndef RAZORWINGS_CANVAS_H
#define RAZORWINGS_CANVAS_H

#include <razorwings/font.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Height of a line of text in any font, and the distance between two lines. */
#define RW_TEXT_H 16
#define RW_LINE_H 18

/* 0xAARRGGBB, not premultiplied. */
typedef uint32_t rw_color;
#define RW_RGBA(r, g, b, a)                                                                        \
  (((uint32_t)(a) << 24) | ((uint32_t)(r) << 16) | ((uint32_t)(g) << 8) | (uint32_t)(b))
#define RW_RGB(r, g, b) RW_RGBA(r, g, b, 255)

typedef struct rw_rect {
  int x, y, w, h;
} rw_rect;

/* Monochrome bitmap up to 16x16. The most significant bit of a row is its left pixel. */
typedef struct rw_icon {
  uint16_t w, h;
  uint16_t rows[16];
} rw_icon;

/* Borrowed 0xAARRGGBB pixels. They must stay valid until the frame has been painted. */
typedef struct rw_image {
  const uint32_t *pixels;
  int w, h;
  uint32_t version; /* bump after changing `pixels` in place, so the change gets repainted */
} rw_image;

typedef enum rw_pixel_format {
  RW_PIXEL_BGRX = 0, /* bytes B,G,R,X: Win32 DIB, X11 ZPixmap, CoreGraphics little-endian */
  RW_PIXEL_RGBA = 1  /* bytes R,G,B,A: Android WINDOW_FORMAT_RGBA_8888, OpenGL, SDL */
} rw_pixel_format;

typedef struct rw_canvas {
  uint32_t *pixels;
  int width, height; /* physical pixels */
  int stride;        /* physical pixels per row */
  int scale;
  rw_pixel_format format;
  const rw_font *font;                    /* NULL = rw_font_block */
  int clip_x0, clip_y0, clip_x1, clip_y1; /* physical pixels */
  /* private */
  int limit_x0, limit_y0, limit_x1, limit_y1; /* what the clip can be at most */
} rw_canvas;

rw_canvas rw_canvas_make(uint32_t *pixels, int width, int height, int stride, int scale,
                         rw_pixel_format format);
/* Replaces the clip. It never gets larger than what may be painted: all of the canvas that
 * rw_canvas_make returns, and what has to be painted again of one given to rw_draw_custom. */
void rw_canvas_set_clip(rw_canvas *cv, rw_rect clip);

void rw_canvas_rect(rw_canvas *cv, rw_rect r, rw_color color);
/* Anti-aliased rounded rectangle. A fully transparent `fill` or `border` is not drawn. */
void rw_canvas_rrect(rw_canvas *cv, rw_rect r, int radius, rw_color fill, rw_color border);
/* Line between two points, both included. The pen is a square: no smoothing, like everything else.
 */
void rw_canvas_line(rw_canvas *cv, int x0, int y0, int x1, int y1, int thickness, rw_color color);
/* One line of UTF-8 text, magnified `size` times. */
void rw_canvas_text(rw_canvas *cv, int x, int y, const char *text, size_t len, int size,
                    rw_color color);
void rw_canvas_icon(rw_canvas *cv, int x, int y, const rw_icon *icon, rw_color color);
/* Stretches the image over `dst` with nearest-neighbour sampling. */
void rw_canvas_image(rw_canvas *cv, rw_rect dst, const rw_image *image);
/* The same for a part of it, such as one sprite of many; `src` may reach beyond the image. Colors
 * are multiplied by `tint`: white leaves them alone, translucent white fades the image. */
void rw_canvas_image_part(rw_canvas *cv, rw_rect dst, const rw_image *image, rw_rect src,
                          rw_color tint);
/* For smooth shapes and gradients see path.h. */

/* ---- Pixels: when nothing above does it ---- */

/* The same canvas with a scale of 1: all functions take physical pixels then. */
rw_canvas rw_canvas_physical(const rw_canvas *cv);
/* Row `y` of the buffer, in physical pixels, with the columns from *x0 up to but not including *x1
 * that may be written. NULL if there are none. The highest byte of a pixel has to be 255; both
 * functions below see to that. */
uint32_t *rw_canvas_row(const rw_canvas *cv, int y, int *x0, int *x1);
/* A color as the buffer has it, opaque. */
uint32_t rw_canvas_native(const rw_canvas *cv, rw_color color);
/* Mixes a native color into a pixel; an alpha of 255 replaces it. */
static inline void rw_canvas_blend(uint32_t *pixel, uint32_t native, uint32_t alpha) {
  uint32_t a = alpha + (alpha >> 7), rest = 256u - a, old = *pixel; /* 0..256: 255 is exact */
  uint32_t rb = (((native & 0xff00ffu) * a + (old & 0xff00ffu) * rest) >> 8) & 0xff00ffu;
  uint32_t ag = (((native >> 8) & 0xffu) | 0xff0000u) * a + ((old >> 8) & 0xff00ffu) * rest;
  *pixel = rb | (ag & 0xff00ff00u);
}

/* ---- Text measurement (size 1). A NULL font means rw_font_block. ---- */

/* Decodes one code point and advances `*p`. Malformed input yields U+FFFD and advances one byte. */
uint32_t rw_utf8_next(const char **p, const char *end);
/* Chinese, Japanese and Korean characters, and emoji. */
bool rw_is_wide(uint32_t codepoint);
/* Characters that only affect their neighbours: variation selectors, joiners, text direction. */
bool rw_is_zero_width(uint32_t codepoint);
int rw_text_width(const rw_font *font, const char *text, size_t len);
/* Number of bytes that fit into `max_w`, and their width. */
size_t rw_text_fit(const rw_font *font, const char *text, size_t len, int max_w, int *width);

/* Word-wrapping iterator:
 *   rw_wrap w = rw_wrap_make(font, text, len, max_w);
 *   while (rw_wrap_next(&w)) draw(w.line, w.len);  */
typedef struct rw_wrap {
  const char *line; /* current line, not NUL-terminated */
  size_t len;
  int width;
  /* private */
  const char *next, *end;
  const rw_font *font;
  int max_w;
  bool done;
} rw_wrap;

rw_wrap rw_wrap_make(const rw_font *font, const char *text, size_t len, int max_w);
bool rw_wrap_next(rw_wrap *w);
/* Height of `text` wrapped to `max_w`. */
int rw_text_height(const rw_font *font, const char *text, size_t len, int max_w);

#ifdef __cplusplus
}
#endif

#endif /* RAZORWINGS_CANVAS_H */
