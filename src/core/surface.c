/* Pictures made by something else. */
#include "internal.h"

#include <razorwings/surface.h>

#include <stdlib.h>
#include <string.h>

#define BLOCK 64 /* pixels of the surface that have a version of their own, in each direction */
#define TILE 64  /* logical pixels that are painted separately */

static int blocks(int pixels) { return (pixels + BLOCK - 1) / BLOCK; }

void rw_surface_free(rw_surface *s) {
  free(s->pixels);
  free(s->versions);
  memset(s, 0, sizeof(*s));
}

void rw_surface_changed(rw_surface *s, rw_rect changed) {
  static uint64_t last; /* for all: another surface may get the same address later */
  rw_rect r = rw_intersect(changed, (rw_rect){0, 0, s->w, s->h});
  if (r.w <= 0 || r.h <= 0)
    return;
  ++last;
  for (int y = r.y / BLOCK; y <= (r.y + r.h - 1) / BLOCK; ++y) {
    for (int x = r.x / BLOCK; x <= (r.x + r.w - 1) / BLOCK; ++x)
      s->versions[y * blocks(s->w) + x] = last;
  }
}

void rw_surface_resize(rw_surface *s, int w, int h) {
  if (w == s->w && h == s->h)
    return;
  rw_surface_free(s);
  if (w <= 0 || h <= 0)
    return;
  s->w = w;
  s->h = h;
  s->pixels = rwi_alloc((size_t)w * (size_t)h * sizeof(*s->pixels));
  s->versions = rwi_alloc((size_t)blocks(w) * (size_t)blocks(h) * sizeof(*s->versions));
  rw_surface_changed(s, (rw_rect){0, 0, w, h});
}

void rw_surface_copy(rw_surface *s, int w, int h, const uint32_t *pixels, int stride,
                     rw_rect changed) {
  rw_rect all = {0, 0, w, h}, r = w == s->w && h == s->h ? rw_intersect(changed, all) : all;
  rw_surface_resize(s, w, h);
  for (int y = r.y; y < r.y + r.h && r.w > 0; ++y)
    memcpy(s->pixels + (size_t)y * (size_t)w + r.x, pixels + (size_t)y * (size_t)stride + r.x,
           (size_t)r.w * sizeof(*pixels));
  rw_surface_changed(s, r);
}

/* ---- Showing ---- */

/* The surface and not its pixels, which can move until it is painted. */
typedef struct tile {
  const rw_surface *surface;
  uint64_t version, opacity; /* 0..255 */
} tile;

static void paint_tile(rw_canvas *cv, rw_rect r, const void *data) {
  const tile *t = data;
  rw_image image = {t->surface->pixels, t->surface->w, t->surface->h, 0u};
  if (t->opacity == 255u)
    rw_canvas_image(cv, r, &image);
  else
    rw_canvas_image_part(cv, r, &image, (rw_rect){0, 0, image.w, image.h},
                         (rw_color)t->opacity << 24 | 0xffffffu);
}

/* The newest one of all blocks that are seen in `part` of `r`. */
static uint64_t version_of(const rw_surface *s, rw_rect r, rw_rect part) {
  int x0 = (int)((int64_t)(part.x - r.x) * s->w / r.w) / BLOCK;
  int y0 = (int)((int64_t)(part.y - r.y) * s->h / r.h) / BLOCK;
  int x1 = (int)(((int64_t)(part.x + part.w - r.x) * s->w - 1) / r.w) / BLOCK;
  int y1 = (int)(((int64_t)(part.y + part.h - r.y) * s->h - 1) / r.h) / BLOCK;
  uint64_t newest = 0u;
  for (int y = y0; y <= y1; ++y) {
    for (int x = x0; x <= x1; ++x) {
      uint64_t v = s->versions[y * blocks(s->w) + x];
      newest = v > newest ? v : newest;
    }
  }
  return newest;
}

void rw_draw_surface(rw_ui *ui, rw_rect r, const rw_surface *s) {
  tile t = {s, 0u, (uint64_t)(rw_get_opacity(ui) * 255.0f + 0.5f)};
  if (!s->pixels)
    return;
  for (int y = r.y; y < r.y + r.h; y += TILE) {
    for (int x = r.x; x < r.x + r.w; x += TILE) {
      rw_rect part = rw_intersect(r, (rw_rect){x, y, TILE, TILE});
      if (!rw_visible(ui, part))
        continue;
      t.version = version_of(s, r, part);
      rw_clip_push(ui, part);
      rw_draw_custom(ui, r, paint_tile, &t, sizeof(t));
      rw_clip_pop(ui);
    }
  }
}

rw_interaction rw_surface_show(rw_ui *ui, const char *id, const rw_surface *s, int w, int h,
                               unsigned flags) {
  rw_rect r = rw_layout(ui, w, h);
  rw_interaction it = rw_interact(ui, rw_make_id(ui, id), r, flags);
  rw_draw_surface(ui, r, s);
  if (it.focus_ring)
    rw_draw_panel(ui, r, 0, 0u, rw_get_theme(ui)->text);
  return it;
}
