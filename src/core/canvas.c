/* Software rasterizer. Integer arithmetic only. */
#include <razorwings/canvas.h>

#include <string.h>

static int imin(int a, int b) { return a < b ? a : b; }
static int imax(int a, int b) { return a > b ? a : b; }

/* Blending treats all channels alike, so the byte order matters only here. */
static inline uint32_t to_native(const rw_canvas *cv, rw_color c) {
  if (cv->format == RW_PIXEL_RGBA)
    return (c & 0xff00ff00u) | ((c >> 16) & 0xffu) | ((c & 0xffu) << 16);
  return c;
}

uint32_t rw_canvas_native(const rw_canvas *cv, rw_color color) {
  return to_native(cv, color) | 0xff000000u;
}

/* 0..255 to 0..256, so that opaque is exact. */
static uint32_t alpha_of(rw_color c) {
  uint32_t a = c >> 24;
  return a + (a >> 7);
}

/* On something translucent the result is premultiplied, as that has to be. */
static inline void blend(uint32_t *dst, uint32_t src, uint32_t alpha) {
  uint32_t inv = 256u - alpha;
  uint32_t d = *dst;
  uint32_t rb = (((src & 0xff00ffu) * alpha + (d & 0xff00ffu) * inv) >> 8) & 0xff00ffu;
  uint32_t ag = (((src >> 8) & 0xffu) | 0xff0000u) * alpha + ((d >> 8) & 0xff00ffu) * inv;
  *dst = rb | (ag & 0xff00ff00u);
}

static uint32_t *row_at(const rw_canvas *cv, int y) {
  return cv->pixels + (size_t)y * (size_t)cv->stride;
}

/* Horizontal run [x0, x1) in physical pixels; y must be inside the clip. */
static void span(const rw_canvas *cv, uint32_t *row, int x0, int x1, uint32_t px, uint32_t alpha) {
  x0 = imax(x0, cv->clip_x0);
  x1 = imin(x1, cv->clip_x1);
  if (alpha == 0u)
    return;
  if (alpha >= 256u) {
    px |= 0xff000000u;
    for (int x = x0; x < x1; ++x)
      row[x] = px;
  } else {
    for (int x = x0; x < x1; ++x)
      blend(&row[x], px, alpha);
  }
}

rw_canvas rw_canvas_make(uint32_t *pixels, int width, int height, int stride, int scale,
                         rw_pixel_format format) {
  rw_canvas cv = {0};
  cv.pixels = pixels;
  cv.width = width;
  cv.height = height;
  cv.stride = stride;
  cv.scale = scale > 0 ? scale : 1;
  cv.format = format;
  cv.clip_x1 = cv.limit_x1 = width;
  cv.clip_y1 = cv.limit_y1 = height;
  return cv;
}

rw_canvas rw_canvas_physical(const rw_canvas *cv) {
  rw_canvas physical = *cv;
  physical.scale = 1;
  return physical;
}

uint32_t *rw_canvas_row(const rw_canvas *cv, int y, int *x0, int *x1) {
  *x0 = cv->clip_x0;
  *x1 = cv->clip_x1;
  return y >= cv->clip_y0 && y < cv->clip_y1 && *x0 < *x1 ? row_at(cv, y) : NULL;
}

void rw_canvas_set_clip(rw_canvas *cv, rw_rect clip) {
  cv->clip_x0 = imax(clip.x * cv->scale, cv->limit_x0);
  cv->clip_y0 = imax(clip.y * cv->scale, cv->limit_y0);
  cv->clip_x1 = imin((clip.x + clip.w) * cv->scale, cv->limit_x1);
  cv->clip_y1 = imin((clip.y + clip.h) * cv->scale, cv->limit_y1);
}

void rw_canvas_rect(rw_canvas *cv, rw_rect r, rw_color color) {
  int s = cv->scale;
  int y0 = imax(r.y * s, cv->clip_y0);
  int y1 = imin((r.y + r.h) * s, cv->clip_y1);
  uint32_t px = to_native(cv, color), alpha = alpha_of(color);
  for (int y = y0; y < y1; ++y)
    span(cv, row_at(cv, y), r.x * s, (r.x + r.w) * s, px, alpha);
}

static int isqrt(int n) {
  int x = n, y = (n + 1) / 2;
  if (n <= 0)
    return 0;
  while (y < x) {
    x = y;
    y = (x + n / x) / 2;
  }
  return x;
}

static uint32_t coverage(int quarter_px) {
  return quarter_px <= 0 ? 0u : quarter_px >= 4 ? 256u : (uint32_t)quarter_px * 64u;
}

void rw_canvas_rrect(rw_canvas *cv, rw_rect r, int radius, rw_color fill, rw_color border) {
  int s = cv->scale;
  int x = r.x * s, y = r.y * s, w = r.w * s, h = r.h * s;
  int rad = imax(imin(radius * s, imin(w, h) / 2), 0);
  uint32_t fill_px = to_native(cv, fill), fill_a = alpha_of(fill);
  uint32_t border_px = to_native(cv, border), border_a = alpha_of(border);
  /* Borders stay thinner than the scale: 1, 1, 2, 2 pixels at 1x..4x, slightly more on curves. */
  int bw = border_a ? (s + 1) / 2 : 0;
  int bw4 = border_a ? (s == 1 ? 4 : 6) : 0;
  int y0 = imax(y, cv->clip_y0), y1 = imin(y + h, cv->clip_y1);

  if (w <= 0 || h <= 0 || x >= cv->clip_x1 || x + w <= cv->clip_x0)
    return;
  for (int py = y0; py < y1; ++py) {
    uint32_t *row = row_at(cv, py);
    int edge = imin(py - y, y + h - 1 - py); /* distance to the nearest horizontal edge */
    int side = edge < rad ? rad : bw;        /* pixels handled separately on the left and right */
    int cx, cy, dist;

    if (edge < bw)
      span(cv, row, x + side, x + w - side, border_px, border_a);
    else
      span(cv, row, x + side, x + w - side, fill_px, fill_a);

    if (edge >= rad) {
      span(cv, row, x, x + side, border_px, border_a);
      span(cv, row, x + w - side, x + w, border_px, border_a);
      continue;
    }
    /* Corners: distance to the arc center in quarter pixels. It shrinks towards the middle, so the
     * root is only corrected from one pixel to the next. */
    cx = cy = (rad - 1) * 4 + 2;
    cy -= edge * 4;
    dist = isqrt(cx * cx + cy * cy);
    for (int i = 0; i < rad; ++i, cx -= 4) {
      uint32_t outer, inner;
      int inside, xs[2] = {x + i, x + w - 1 - i};
      while (dist * dist > cx * cx + cy * cy)
        --dist;
      inside = rad * 4 + 2 - dist;
      outer = coverage(inside);
      inner = coverage(inside - bw4);
      if (outer == 0u)
        continue;
      if (inner == 256u) { /* only fill from here on */
        span(cv, row, xs[0], x + rad, fill_px, fill_a);
        span(cv, row, x + w - rad, xs[1] + 1, fill_px, fill_a);
        break;
      }
      /* An opaque fill goes on top of the border, so that nothing shines through between them. */
      outer = ((fill_a == 256u ? outer : outer - inner) * border_a) >> 8;
      inner = (inner * fill_a) >> 8;
      for (int k = 0; k < 2; ++k) {
        if (xs[k] < cv->clip_x0 || xs[k] >= cv->clip_x1)
          continue;
        if (outer)
          blend(&row[xs[k]], border_px, outer);
        if (inner)
          blend(&row[xs[k]], fill_px, inner);
      }
    }
  }
}

static int iabs(int v) { return v < 0 ? -v : v; }

void rw_canvas_line(rw_canvas *cv, int x0, int y0, int x1, int y1, int thickness, rw_color color) {
  bool steep = iabs(y1 - y0) > iabs(x1 - x0);
  int from = steep ? y0 : x0, to = steep ? y1 : x1;  /* along the longer axis */
  int side = steep ? x0 : y0, end = steep ? x1 : y1; /* across it */
  int n = iabs(to - from), d = iabs(end - side), t = imax(thickness, 1);
  int along = to < from ? -1 : 1, across = end < side ? -1 : 1;
  /* As many straight pieces as there are steps across. */
  for (int i = 0, first = 0, at = 0; i <= n; ++i) {
    int next = i < n ? (int)(((int64_t)2 * d * (i + 1) + n) / (2 * (int64_t)n)) : -1;
    if (next == at)
      continue;
    {
      int a = imin(from + first * along, from + i * along), len = i - first + 1;
      int c = side + at * across - t / 2;
      rw_canvas_rect(cv, steep ? (rw_rect){c, a, t, len} : (rw_rect){a, c, len, t}, color);
    }
    first = i + 1;
    at = next;
  }
}

/* ---- Bitmaps ---- */

typedef struct bitmap {
  const uint8_t *bytes;
  int w, h, stride;
} bitmap;

#define BOLD_BYTES (5 * 32) /* glyphs of up to 32 pixels, and one more */

static bool bit(const bitmap *b, int x, int y) {
  if (x < 0 || y < 0 || x >= b->w || y >= b->h)
    return false;
  return (b->bytes[y * b->stride + (x >> 3)] & (0x80u >> (x & 7))) != 0u;
}

/* Puts a translucent pixel into inner corners to soften diagonals. */
static void soften(rw_canvas *cv, int x, int y, const bitmap *b, int scale, uint32_t px,
                   uint32_t alpha) {
  for (int by = 0; by < b->h; ++by) {
    for (int bx = 0; bx < b->w; ++bx) {
      int cx = x + bx * scale, cy = y + by * scale;
      if (bit(b, bx, by))
        continue;
      for (int k = 0; k < 4; ++k) {
        int dx = (k & 1) ? 1 : -1, dy = (k & 2) ? 1 : -1;
        int px_x = dx > 0 ? cx + scale - 1 : cx, px_y = dy > 0 ? cy + scale - 1 : cy;
        if (bit(b, bx + dx, by) && bit(b, bx, by + dy) && !bit(b, bx + dx, by + dy) &&
            px_y >= cv->clip_y0 && px_y < cv->clip_y1)
          span(cv, row_at(cv, px_y), px_x, px_x + 1, px, (alpha * 96u) >> 8);
      }
    }
  }
}

/* Magnified bitmap, drawn as horizontal runs. */
static void draw_bitmap(rw_canvas *cv, int x, int y, const bitmap *b, int scale, bool smooth,
                        rw_color color) {
  uint32_t px = to_native(cv, color), alpha = alpha_of(color);
  int y0 = imax(y, cv->clip_y0), y1 = imin(y + b->h * scale, cv->clip_y1);
  if (y0 >= y1 || x >= cv->clip_x1 || x + b->w * scale <= cv->clip_x0)
    return;
  for (int by = (y0 - y) / scale; by * scale < y1 - y; ++by) {
    const uint8_t *bits = b->bytes + by * b->stride;
    int top = imax(y + by * scale, y0), bottom = imin(y + (by + 1) * scale, y1);
    for (int bx = 0; bx < b->w;) {
      int start = bx;
      if (!(bits[bx >> 3] & (0x80u >> (bx & 7)))) {
        ++bx;
        continue;
      }
      while (bx < b->w && (bits[bx >> 3] & (0x80u >> (bx & 7))))
        ++bx;
      for (int py = top; py < bottom; ++py)
        span(cv, row_at(cv, py), x + start * scale, x + bx * scale, px, alpha);
    }
  }
  if (smooth && scale >= 2)
    soften(cv, x, y, b, scale, px, alpha);
}

/* A quarter of the brightness, only behind text that is light itself. */
static rw_color shadow_of(rw_color c) {
  uint32_t light = ((c >> 16) & 255u) * 3u + ((c >> 8) & 255u) * 6u + (c & 255u);
  return light >= 960u ? (c & 0xff000000u) | ((c >> 2) & 0x3f3f3fu) : 0u;
}

/* One pixel wider, so that every stroke is. */
static void embolden(bitmap *b, uint8_t *bytes) {
  int stride = (b->w + 8) / 8;
  if (stride * b->h > BOLD_BYTES)
    return;
  for (int y = 0; y < b->h; ++y) {
    unsigned before = 0u;
    for (int i = 0; i < stride; ++i) {
      unsigned bits = i < b->stride ? b->bytes[y * b->stride + i] : 0u;
      bytes[y * stride + i] = (uint8_t)(bits | (before << 8 | bits) >> 1);
      before = bits & 1u;
    }
  }
  *b = (bitmap){bytes, b->w + 1, b->h, stride};
}

static void text_run(rw_canvas *cv, int px, int py, const char *text, size_t len, int s,
                     bool shadow, rw_color color) {
  const char *p = text, *end = text + len;
  while (p < end && px < cv->clip_x1) {
    uint32_t cp = rw_utf8_next(&p, end);
    rw_glyph g = rw_font_find(cv->font, cp);
    int offset = shadow ? g.pixel * s : 0; /* one font pixel */
    if (g.bits) {
      bitmap b = {g.bits, g.w, g.h, (g.w + 7) / 8};
      uint8_t bytes[BOLD_BYTES];
      if (cv->font && cv->font->bold)
        embolden(&b, bytes);
      draw_bitmap(cv, px + g.x * s + offset, py + g.y * s + offset, &b, g.pixel * s, false, color);
    } else { /* missing: hollow box */
      rw_canvas box = *cv;
      box.scale = 1;
      rw_canvas_rrect(&box,
                      (rw_rect){px + s + offset, py + 4 * s + offset, g.advance * s - 2 * s, 9 * s},
                      0, 0u, color);
    }
    px += g.advance * s;
  }
}

void rw_canvas_text(rw_canvas *cv, int x, int y, const char *text, size_t len, int size,
                    rw_color color) {
  int s = cv->scale * (size > 0 ? size : 1);
  int px = x * cv->scale, py = y * cv->scale;
  const rw_font *font = cv->font ? cv->font : &rw_font_block;
  rw_color shadow = font->shadow ? shadow_of(color) : 0u;

  if (py - 8 * s >= cv->clip_y1 || /* accents reach above the line */
      py + (RW_LINE_H + 2) * s <= cv->clip_y0)
    return;
  if (shadow) /* all of it first, so that it never covers a neighbouring letter */
    text_run(cv, px, py, text, len, s, true, shadow);
  text_run(cv, px, py, text, len, s, false, color);
}

void rw_canvas_icon(rw_canvas *cv, int x, int y, const rw_icon *icon, rw_color color) {
  uint8_t bytes[32];
  bitmap b = {bytes, imin(icon->w, 16), imin(icon->h, 16), 2};
  for (int i = 0; i < b.h; ++i) {
    bytes[i * 2] = (uint8_t)(icon->rows[i] >> 8);
    bytes[i * 2 + 1] = (uint8_t)(icon->rows[i] & 0xffu);
  }
  draw_bitmap(cv, x * cv->scale, y * cv->scale, &b, cv->scale, true, color);
}

static rw_color multiply(rw_color a, rw_color b) {
  rw_color out = 0u;
  for (int shift = 0; shift < 32; shift += 8)
    out |= (((a >> shift) & 255u) * ((b >> shift) & 255u) + 127u) / 255u << shift;
  return out;
}

static bool is_opaque(const uint32_t *pixels, int count) {
  uint32_t all = 0xffffffffu;
  for (int i = 0; i < count; ++i)
    all &= pixels[i];
  return all >= 0xff000000u;
}

/* `plain`: the whole image in its own colors, which needs no checks. */
static inline void draw_image(rw_canvas *cv, rw_rect dst, const rw_image *image, rw_rect src,
                              rw_color tint, bool plain) {
  int s = cv->scale;
  int x = dst.x * s, y = dst.y * s, w = dst.w * s, h = dst.h * s;
  int x0 = imax(x, cv->clip_x0), x1 = imin(x + w, cv->clip_x1);
  int y0 = imax(y, cv->clip_y0), y1 = imin(y + h, cv->clip_y1);
  int whole, part, first, first_rest;

  if (!image->pixels || src.w <= 0 || src.h <= 0 || x0 >= x1)
    return;
  /* The source column is floor((px - x) * src.w / w), advanced without dividing. */
  whole = src.w / w;
  part = src.w % w;
  first = src.x + (int)((int64_t)(x0 - x) * src.w / w);
  first_rest = (int)((int64_t)(x0 - x) * src.w % w);
  for (int py = y0; py < y1; ++py) {
    int sy = src.y + (int)((int64_t)(py - y) * src.h / h), sx = first, rest = first_rest;
    const uint32_t *line;
    uint32_t *row = row_at(cv, py);
    if (!plain && (sy < 0 || sy >= image->h))
      continue;
    line = image->pixels + (size_t)sy * (size_t)image->w;
    if (plain && src.w == w && cv->format == RW_PIXEL_BGRX && is_opaque(line + first, x1 - x0)) {
      memcpy(row + x0, line + first, (size_t)(x1 - x0) * sizeof(*row));
      continue;
    }
    for (int px = x0; px < x1; ++px) {
      rw_color c = plain ? line[sx] : 0u;
      if (!plain && sx >= 0 && sx < image->w)
        c = multiply(line[sx], tint);
      if (c >= 0xff000000u)
        row[px] = to_native(cv, c);
      else if (c >> 24)
        blend(&row[px], to_native(cv, c), alpha_of(c));
      sx += whole;
      rest += part;
      if (rest >= w) {
        rest -= w;
        ++sx;
      }
    }
  }
}

void rw_canvas_image(rw_canvas *cv, rw_rect dst, const rw_image *image) {
  draw_image(cv, dst, image, (rw_rect){0, 0, image->w, image->h}, 0xffffffffu, true);
}

void rw_canvas_image_part(rw_canvas *cv, rw_rect dst, const rw_image *image, rw_rect src,
                          rw_color tint) {
  draw_image(cv, dst, image, src, tint, false);
}
