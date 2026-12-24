#include "painter.h"

#include "chain.h"
#include "display.h"
#include "quads.h"

#include <stdlib.h>
#include <string.h>

#define IMAGE_BYTES                                                                                \
  (64u << 20)             /* images that are not in the picture any more are kept up to that */
#define IMAGE_FRAMES 300u /* and for so many pictures */
#define BELOW 3

typedef struct glyph {
  uint64_t key; /* 0 = free */
  int16_t x, y, w, h, left;
} glyph;

typedef struct kept_image { /* or a surface */
  const void *of;
  int w, h;
  uint32_t version;
  uint64_t print; /* of the pixels */
  uint64_t *versions;
  unsigned texture;
  unsigned used, checked; /* in which picture */
} kept_image;

typedef struct result { /* of an effect */
  uint64_t key;
  rw_rect rect;
  rwi_picture picture;
} result;

typedef struct shown { /* a scene as a texture of our context */
  uint64_t serial;
  unsigned texture, used;
} shown;

struct rwi_painter {
  rw_ui *ui;
  const rwi_gl_context *context;
  const rwi_gl_api *gl;
  rwi_quads quads;
  rwi_chain chain;
  rwi_picture window;
  rwi_picture below[BELOW]; /* what effects get */
  int last_below;
  unsigned number; /* of the picture */
  int most;        /* pixels along a side of a texture */
  bool failed;

  glyph *glyphs;
  int glyph_count, glyph_room;
  RWI_ARRAY(uint8_t) scratch;
  RWI_ARRAY(kept_image) images;
  int last_image;
  RWI_ARRAY(result) results;
  RWI_ARRAY(shown) scenes;
  unsigned scene_program;
  int scene_corners, scene_opacity;
};

/* ---- Opening ---- */

/* Places in a GL_TEXTURE_RECTANGLE are counted in pixels. */
#if RWI_GL_DESKTOP
#define SAMPLER "sampler2DRect"
#define SIZE "vec2(textureSize(picture))"
#else
#define SAMPLER "sampler2D"
#define SIZE "1.0"
#endif

/* corners: where the first and the last pixel of the texture go. */
static const char scene_vertex[] = "#version 300 es\n"
                                   "uniform vec4 corners;\n"
                                   "out highp vec2 at;\n"
                                   "void main() {\n"
                                   "  at = vec2(gl_VertexID & 1, gl_VertexID >> 1);\n"
                                   "  gl_Position = vec4(mix(corners.xy, corners.zw, at), 0, 1);\n"
                                   "}\n";
static const char scene_fragment[] =
    "#version 300 es\n"
    "precision mediump float;\n"
    "uniform " SAMPLER " picture;\n"
    "uniform float opacity;\n"
    "in highp vec2 at;\n"
    "out vec4 color;\n"
    "void main() { color = vec4(texture(picture, at * " SIZE ").rgb * opacity, opacity); }\n";

rwi_painter *rwi_painter_open(rw_ui *ui, const rwi_gl_context *context, const rwi_gl_api *gl) {
  rwi_painter *p = rwi_alloc(sizeof(*p));
  p->ui = ui;
  p->context = context;
  p->gl = gl;
  gl->GetIntegerv(GL_MAX_TEXTURE_SIZE, &p->most);
  if (rwi_quads_open(&p->quads, gl))
    return p;
  rwi_painter_close(p);
  return NULL;
}

rw_ui *rwi_painter_use(rwi_painter *p, rw_ui *ui) {
  rw_ui *last = p->ui;
  p->ui = ui;
  return last;
}

void rwi_painter_close(rwi_painter *p) {
  if (!p)
    return;
  rwi_quads_close(&p->quads);
  rwi_chain_close(&p->chain);
  for (int i = 0; i < p->images.count; ++i)
    free(p->images.at[i].versions);
  free(p->images.at);
  free(p->results.at);
  free(p->scenes.at);
  free(p->scratch.at);
  free(p->glyphs);
  free(p);
}

/* ---- Pieces ---- */

static rw_rect physical(const rw_ui *ui, rw_rect r) {
  const int s = ui->scale;
  return (rw_rect){r.x * s, r.y * s, r.w * s, r.h * s};
}

static rwi_quad quad_of(rwi_quad_kind kind, rw_rect r, rw_rect clip, rw_color color) {
  rwi_quad q = {.r = r, .color = color, .kind = (uint8_t)kind};
  q.clip[0] = (int16_t)clip.x;
  q.clip[1] = (int16_t)clip.y;
  q.clip[2] = (int16_t)(clip.x + clip.w);
  q.clip[3] = (int16_t)(clip.y + clip.h);
  return q;
}

/* Room in a sheet that only lasts until the next flush. */
static uint8_t *place(rwi_painter *p, rwi_sheet *s, int w, int h, rwi_quad *q) {
  int x, y;
  uint8_t *at = rwi_sheet_place(s, w, h, &x, &y);
  if (!at) {
    rwi_quads_flush(&p->quads);
    at = rwi_sheet_place(s, w, h, &x, &y);
  }
  q->source[0] = x;
  q->source[1] = y;
  return at;
}

/* Coverage from memory, `stride` bytes per row. */
static void put_cover(rwi_painter *p, const rwi_quad *like, const uint8_t *cover, int stride) {
  const int step_w = RWI_SHEET_W, step_h = 256;
  const rw_rect r = like->r;
  for (int y = 0; y < r.h; y += step_h) {
    for (int x = 0; x < r.w; x += step_w) {
      rwi_quad q = *like;
      uint8_t *to;
      q.r = (rw_rect){r.x + x, r.y + y, rwi_min(step_w, r.w - x), rwi_min(step_h, r.h - y)};
      to = place(p, &p->quads.shapes, q.r.w, q.r.h, &q);
      for (int i = 0; i < q.r.h; ++i)
        memcpy(to + i * RWI_SHEET_W, cover + (size_t)(y + i) * (size_t)stride + x, (size_t)q.r.w);
      rwi_quads_add(&p->quads, &q);
    }
  }
}

/* Anything, painted by the CPU onto nothing and then put on top. */
static void paint_in_memory(rwi_painter *p, const rwi_cmd *c, rw_rect clip) {
  const int step = RWI_SHEET_W;
  rw_ui *ui = p->ui;
  for (int y = clip.y; y < clip.y + clip.h; y += step) {
    for (int x = clip.x; x < clip.x + clip.w; x += step) {
      const rw_rect r = rw_intersect(clip, (rw_rect){x, y, step, step});
      rwi_quad q = quad_of(RWI_QUAD_PIXELS, r, r, 0u);
      uint32_t *to = (uint32_t *)(void *)place(p, &p->quads.pixels, r.w, r.h, &q);
      /* With the coordinates of the window. */
      const uintptr_t before = ((size_t)r.y * RWI_SHEET_W + (size_t)r.x) * sizeof(*to);
      rw_canvas cv = rw_canvas_make((uint32_t *)((uintptr_t)to - before), ui->px_w, ui->px_h,
                                    RWI_SHEET_W, ui->scale, RW_PIXEL_BGRX);
      cv.font = ui->font;
      cv.clip_x0 = r.x;
      cv.clip_y0 = r.y;
      cv.clip_x1 = r.x + r.w;
      cv.clip_y1 = r.y + r.h;
      rwi_paint_command(ui, cv, c);
      rwi_quads_add(&p->quads, &q);
    }
  }
  if (!rwi_gl_enter(p->context)) /* it may have used OpenGL itself */
    p->failed = true;
}

/* ---- Glyphs ---- */

static glyph *slot_of(rwi_painter *p, uint64_t key) {
  int i = (int)((key * 0x9e3779b97f4a7c15u) >> 40) & (p->glyph_room - 1);
  while (p->glyphs[i].key && p->glyphs[i].key != key)
    i = (i + 1) & (p->glyph_room - 1);
  return &p->glyphs[i];
}

static const glyph *find_glyph(rwi_painter *p, uint64_t key) {
  const glyph *g = p->glyph_room ? slot_of(p, key) : NULL;
  return g && g->key ? g : NULL;
}

/* A new one, with room for its pixels. */
static uint8_t *add_glyph(rwi_painter *p, uint64_t key, int w, int h, glyph **out) {
  int x, y;
  uint8_t *at = rwi_sheet_place(&p->quads.glyphs, w, h, &x, &y);
  if (!at) { /* full: start again */
    rwi_quads_flush(&p->quads);
    rwi_sheet_clear(&p->quads.glyphs);
    memset(p->glyphs, 0, (size_t)p->glyph_room * sizeof(*p->glyphs));
    p->glyph_count = 0;
    at = rwi_sheet_place(&p->quads.glyphs, w, h, &x, &y);
  }
  if (p->glyph_count * 2 >= p->glyph_room) {
    glyph *old = p->glyphs;
    const int room = p->glyph_room;
    p->glyph_room = room ? room * 2 : 256;
    p->glyphs = rwi_alloc((size_t)p->glyph_room * sizeof(*p->glyphs));
    for (int i = 0; i < room; ++i) {
      if (old[i].key)
        *slot_of(p, old[i].key) = old[i];
    }
    free(old);
  }
  ++p->glyph_count;
  *out = slot_of(p, key);
  **out = (glyph){key, (int16_t)x, (int16_t)y, (int16_t)w, (int16_t)h, 0};
  return at;
}

static uint8_t *scratch(rwi_painter *p, int size) {
  p->scratch.count = 0;
  RWI_RESERVE(p->scratch, size);
  return p->scratch.at;
}

static rw_rect clip_of(const rw_canvas *cv) {
  return (rw_rect){cv->clip_x0, cv->clip_y0, cv->clip_x1 - cv->clip_x0, cv->clip_y1 - cv->clip_y0};
}

static bool outside(rw_rect r, rw_rect clip) {
  const rw_rect both = rw_intersect(r, clip);
  return both.w <= 0 || both.h <= 0;
}

static void put_glyph(rwi_painter *p, const glyph *g, int x, int y, int zoom, uint32_t boost,
                      rw_rect clip, rw_color color) {
  rwi_quad q = quad_of(RWI_QUAD_GLYPH, (rw_rect){x, y, g->w * zoom, g->h * zoom}, clip, color);
  q.source[0] = g->x;
  q.source[1] = g->y;
  q.source[2] = zoom;
  q.extra = (uint8_t)boost;
  rwi_quads_add(&p->quads, &q);
}

static void put_pixels(const rwi_pen *pen, int x, int y, int source, const rwi_bitmap_glyph *g,
                       int zoom) {
  rwi_painter *p = pen->ctx;
  const rw_font *f = pen->font;
  const struct {
    uint64_t family;
    const uint8_t *bits;
    uint64_t style;
  } name = {f->family->serial, g->bits,
            (uint64_t)source << 2 | (uint64_t)(f->weight >= 600) << 1 | (uint64_t)f->italic};
  const uint64_t key = rwi_hash64(2u, &name, sizeof(name)) | 1u;
  const int reach = (g->w + g->h) * zoom; /* bold and slanted ones are wider */
  const glyph *found;
  if (outside((rw_rect){x - reach, y, 3 * reach, g->h * zoom}, clip_of(pen->cv)))
    return;
  found = find_glyph(p, key);
  if (!found) {
    const int room = (g->w + 2 + g->h / 2) * g->h;
    uint8_t *bytes = scratch(p, room), *to;
    int w, left;
    glyph *made;
    if (!rwi_pixel_glyph(f, g, bytes, room, &w, &left) || w > RWI_SHEET_W || g->h > 1024)
      return;
    to = add_glyph(p, key, w, g->h, &made);
    made->left = (int16_t)left;
    for (int i = 0; i < g->h; ++i)
      memcpy(to + i * RWI_SHEET_W, bytes + i * w, (size_t)w);
    found = made;
  }
  put_glyph(p, found, x + found->left * zoom, y, zoom, 0u, clip_of(pen->cv), pen->color);
}

static void put_coverage(const rwi_pen *pen, int x, int y, const rwi_coverage *c) {
  rwi_painter *p = pen->ctx;
  const rw_rect clip = clip_of(pen->cv), r = {x, y, c->w, c->h};
  const glyph *found;
  if (outside(r, clip))
    return;
  if (c->w > 256 || c->h > 256) { /* would soon fill the sheet */
    rwi_quad q = quad_of(RWI_QUAD_SHAPE, r, clip, pen->color);
    q.extra = (uint8_t)pen->boost;
    put_cover(p, &q, c->pixels, c->w);
    return;
  }
  found = find_glyph(p, c->serial << 1); /* the others are odd */
  if (!found) {
    glyph *made;
    uint8_t *to = add_glyph(p, c->serial << 1, c->w, c->h, &made);
    for (int i = 0; i < c->h; ++i)
      memcpy(to + i * RWI_SHEET_W, c->pixels + (size_t)i * (size_t)c->w, (size_t)c->w);
    found = made;
  }
  put_glyph(p, found, x, y, 1, pen->boost, clip, pen->color);
}

static void put_panel(rwi_painter *p, rw_rect r, int radius, int scale, rw_rect clip, rw_color fill,
                      rw_color border) {
  rwi_quad q = quad_of(RWI_QUAD_PANEL, r, clip, fill);
  const bool has_border = border >> 24 != 0u;
  q.border = border;
  q.source[0] = rwi_max(rwi_min(radius * scale, rwi_min(r.w, r.h) / 2), 0);
  q.source[1] = has_border ? (scale + 1) / 2 : 0; /* as in rw_canvas_rrect */
  q.source[2] = has_border ? (scale == 1 ? 4 : 6) : 0;
  rwi_quads_add(&p->quads, &q);
}

static void put_box(const rwi_pen *pen, rw_rect r) {
  put_panel(pen->ctx, r, 0, 1, clip_of(pen->cv), 0u, pen->color);
}

static const rwi_pen_functions pen_functions = {put_pixels, put_coverage, put_box};

static void paint_text(rwi_painter *p, const rwi_cmd *c, rw_rect clip) {
  const char *data = p->ui->data.at + c->data;
  rw_canvas cv = {.scale = p->ui->scale,
                  .clip_x0 = clip.x,
                  .clip_y0 = clip.y,
                  .clip_x1 = clip.x + clip.w,
                  .clip_y1 = clip.y + clip.h};
  rwi_text_cmd t;
  memcpy(&t, data, sizeof(t));
  rwi_put_text(&pen_functions, p, &cv, t.font, c->rect.x * RWI_ONE + t.x, c->rect.y,
               data + sizeof(t), c->data_len - sizeof(t), (rwi_direction)t.direction, t.from, t.to,
               c->color);
}

static void paint_icon(rwi_painter *p, const rwi_cmd *c, rw_rect clip) {
  const int s = p->ui->scale;
  const glyph *found;
  uint64_t key;
  rw_icon icon;
  memcpy(&icon, p->ui->data.at + c->data, sizeof(icon));
  key = rwi_hash64((uint64_t)s, p->ui->data.at + c->data, sizeof(icon)) | 1u;
  found = find_glyph(p, key);
  if (!found) {
    const int w = rwi_min(icon.w, 16) * s, h = rwi_min(icon.h, 16) * s;
    uint32_t *pixels;
    uint8_t *to;
    glyph *made;
    rw_canvas cv;
    if (w <= 0 || h <= 0)
      return;
    pixels = rwi_alloc((size_t)w * (size_t)h * sizeof(*pixels));
    cv = rw_canvas_make(pixels, w, h, w, s, RW_PIXEL_BGRX);
    rw_canvas_icon(&cv, 0, 0, &icon, RW_RGB(255, 255, 255));
    to = add_glyph(p, key, w, h, &made);
    for (int i = 0; i < w * h; ++i)
      to[i / w * RWI_SHEET_W + i % w] = (uint8_t)(pixels[i] >> 24);
    free(pixels);
    found = made;
  }
  put_glyph(p, found, c->rect.x * s, c->rect.y * s, 1, 0u, clip, c->color);
}

/* ---- Lines and shapes ---- */

static void paint_line(rwi_painter *p, const rwi_cmd *c, rw_rect clip) {
  rwi_line_walk w = rwi_line_begin(c->rect.x, c->rect.y, c->rect.w, c->rect.h, c->radius);
  rw_rect piece;
  while (rwi_line_next(&w, &piece)) {
    const rwi_quad q = quad_of(RWI_QUAD_PLAIN, physical(p->ui, piece), clip, c->color);
    rwi_quads_add(&p->quads, &q);
  }
}

typedef struct shape_paint {
  rwi_painter *p;
  rwi_quad like;
  float gradient[4];
  unsigned flushes; /* the gradient has its number since then */
} shape_paint;

static void put_shape(shape_paint *s, rw_rect r, const uint8_t *cover, int stride) {
  rwi_painter *p = s->p;
  rwi_quad q = s->like;
  q.r = r;
  if (cover) {
    uint8_t *to = place(p, &p->quads.shapes, r.w, r.h, &q);
    for (int i = 0; i < r.h; ++i)
      memcpy(to + i * RWI_SHEET_W, cover + (size_t)i * (size_t)stride, (size_t)r.w);
  } else {
    q.source[0] = -1;
  }
  if (q.source[3] != 0) {
    if (s->flushes != p->quads.flushes) {
      const float *g = s->gradient;
      if (p->quads.gradient_count == RWI_GRADIENTS) {
        rwi_quads_flush(&p->quads);
        put_shape(s, r, cover, stride); /* its place is gone as well */
        return;
      }
      s->like.source[2] = rwi_quads_gradient(&p->quads, g[0], g[1], g[2], g[3]);
      s->flushes = p->quads.flushes;
    }
    q.source[2] = s->like.source[2];
  }
  rwi_quads_add(&p->quads, &q);
}

/* 0: nothing of these pixels is covered, 255: all of them are, 1: something else. */
static int cover_of(const uint8_t *cover, int stride, int w, int rows) {
  uint64_t all = ~(uint64_t)0u, any = 0u, word;
  for (int y = 0; y < rows; ++y) {
    if (w == 8) {
      memcpy(&word, cover + (size_t)y * (size_t)stride, sizeof(word));
      all &= word;
      any |= word;
    }
    for (int x = 0; x < w && w != 8; ++x) {
      word = cover[(size_t)y * (size_t)stride + (size_t)x] * 0x0101010101010101u;
      all &= word;
      any |= word;
    }
  }
  return any == 0u ? 0 : all == ~(uint64_t)0u ? 255 : 1;
}

/* Only the edges need their coverage. What is between them is one quad. */
static void put_band(void *ctx, int y, int rows, const uint8_t *cover) {
  enum { STEP = 8, WORTH_IT = 4 * STEP };
  shape_paint *s = ctx;
  const int left = s->like.clip[0], w = s->like.clip[2] - left;
  int start = 0; /* of what is not yet put, all of it edges */
  for (int x = 0; x < w;) {
    const int from = x, kind = cover_of(cover + x, w, rwi_min(STEP, w - x), rows);
    do
      x += STEP;
    while (x < w && cover_of(cover + x, w, rwi_min(STEP, w - x), rows) == kind);
    x = rwi_min(x, w);
    if (kind == 1 || (x - from < WORTH_IT && x < w && from > start))
      continue;
    for (int at = start; at < from; at += RWI_SHEET_W) {
      const int part = rwi_min(from - at, RWI_SHEET_W);
      put_shape(s, (rw_rect){left + at, y, part, rows}, cover + at, w);
    }
    if (kind == 255)
      put_shape(s, (rw_rect){left + from, y, x - from, rows}, NULL, 0);
    start = x;
  }
  for (int at = start; at < w; at += RWI_SHEET_W) {
    const int part = rwi_min(w - at, RWI_SHEET_W);
    put_shape(s, (rw_rect){left + at, y, part, rows}, cover + at, w);
  }
}

static void paint_shape(rwi_painter *p, const rwi_cmd *c, rw_rect clip) {
  const rwi_drawn_path *s = (const void *)(p->ui->data.at + c->data + sizeof(rwi_custom));
  const rw_brush b = s->brush;
  const float dx = b.b.x - b.a.x, dy = b.b.y - b.a.y, length2 = dx * dx + dy * dy;
  shape_paint to = {.p = p, .like = quad_of(RWI_QUAD_SHAPE, clip, clip, b.color)};
  rw_path path = rwi_shape_path(s), outline = {0};
  to.like.border = b.end;
  to.flushes = p->quads.flushes - 1u;
  if (b.kind != RW_BRUSH_SOLID && length2 > 0.0f) {
    const bool linear = b.kind == RW_BRUSH_LINEAR;
    to.like.source[3] = linear ? 1 : 2;
    to.gradient[0] = b.a.x;
    to.gradient[1] = b.a.y;
    to.gradient[2] = (linear ? dx : 1.0f) / length2;
    to.gradient[3] = (linear ? dy : 0.0f) / length2;
  }
  if (s->pen.width > 0.0f) {
    rwi_stroke_outline(&path, s->pen, &outline);
    path = outline;
  }
  rwi_path_cover(&path, p->ui->scale, clip, put_band, &to);
  rw_path_free(&outline);
}

/* ---- Images ---- */

/* So that a new image is not taken for an old one that was at the same address. Of a large one,
 * looking at a part has to be enough. */
static uint64_t print_of(const uint32_t *pixels, size_t count) {
  enum { ALL = 128 * 128, PARTS = 1024, PART = 16 };
  uint64_t h = 0u;
  if (count <= ALL)
    return rwi_hash64(0u, pixels, count * sizeof(*pixels));
  for (size_t i = 0u; i < PARTS; ++i)
    h = rwi_hash64(h, pixels + (count - PART) / (PARTS - 1u) * i, PART * sizeof(*pixels));
  return h;
}

static kept_image *image_of(rwi_painter *p, const void *of, int w, int h, uint32_t version) {
  const int n = p->images.count;
  kept_image made = {.of = of, .w = w, .h = h, .version = version};
  for (int i = 0; i < n; ++i) { /* mostly the one after the last one */
    const int at = (p->last_image + 1 + i) % n;
    const kept_image *m = &p->images.at[at];
    if (m->of == of && m->w == w && m->h == h && m->version == version) {
      p->last_image = at;
      return &p->images.at[at];
    }
  }
  made.texture = rwi_gl_texture(p->gl, GL_NEAREST);
  /* Our pixels have blue first, in textures as well. */
  p->gl->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_R, GL_BLUE);
  p->gl->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_B, GL_RED);
  p->last_image = n;
  *RWI_PUSH(p->images) = made;
  return &p->images.at[n];
}

static void upload(rwi_painter *p, const uint32_t *pixels, int w, int h) {
  p->gl->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
}

static unsigned texture_of(rwi_painter *p, const rw_image *of) {
  kept_image *m;
  p->gl->ActiveTexture(GL_TEXTURE0);
  m = image_of(p, of->pixels, of->w, of->h, of->version);
  m->used = p->number;
  if (m->checked != p->number) {
    const uint64_t print = print_of(of->pixels, (size_t)of->w * (size_t)of->h);
    if (print != m->print || m->checked == 0u) {
      rwi_quads_flush(&p->quads); /* what is waiting needs the old one */
      p->gl->ActiveTexture(GL_TEXTURE0);
      p->gl->BindTexture(GL_TEXTURE_2D, m->texture);
      upload(p, of->pixels, of->w, of->h);
    }
    m->print = print;
    m->checked = p->number;
  }
  return m->texture;
}

/* Only the blocks that have changed. */
static void update_surface(rwi_painter *p, kept_image *m, const rw_surface *s) {
  const rwi_gl_api *gl = p->gl;
  const int cols = rwi_blocks(s->w), rows = rwi_blocks(s->h), n = cols * rows;
  gl->BindTexture(GL_TEXTURE_2D, m->texture);
  if (!m->versions) {
    m->versions = rwi_alloc((size_t)n * sizeof(*m->versions));
    upload(p, NULL, s->w, s->h);
  }
  gl->PixelStorei(GL_UNPACK_ROW_LENGTH, s->w);
  for (int y = 0; y < rows;) {
    const uint64_t *now = s->versions + y * cols, *old = m->versions + y * cols;
    const size_t row = (size_t)cols * sizeof(*now);
    int from = 0, to = cols, below = y + 1;
    while (from < cols && now[from] == old[from])
      ++from;
    while (to > from && now[to - 1] == old[to - 1])
      --to;
    /* Often all of it has changed. */
    while (from == 0 && to == cols && below < rows &&
           s->versions[below * cols] != m->versions[below * cols] &&
           s->versions[(below + 1) * cols - 1] != m->versions[(below + 1) * cols - 1])
      ++below;
    if (from < to) {
      const int x0 = from * RWI_BLOCK, y0 = y * RWI_BLOCK;
      gl->TexSubImage2D(GL_TEXTURE_2D, 0, x0, y0, rwi_min(to * RWI_BLOCK, s->w) - x0,
                        rwi_min(below * RWI_BLOCK, s->h) - y0, GL_RGBA, GL_UNSIGNED_BYTE,
                        s->pixels + (size_t)y0 * (size_t)s->w + x0);
      memcpy(m->versions + y * cols, now, row * (size_t)(below - y));
    }
    y = below;
  }
  gl->PixelStorei(GL_UNPACK_ROW_LENGTH, 0);
}

static unsigned texture_of_surface(rwi_painter *p, const rw_surface *s) {
  kept_image *m;
  p->gl->ActiveTexture(GL_TEXTURE0);
  m = image_of(p, s, s->w, s->h, 0u);
  m->used = p->number;
  if (m->checked != p->number) {
    rwi_quads_flush(&p->quads);
    p->gl->ActiveTexture(GL_TEXTURE0);
    update_surface(p, m, s);
    m->checked = p->number;
  }
  return m->texture;
}

/* Whether the GPU can take pixels of that size, and count them. */
static bool fits(const rwi_painter *p, int w, int h, rw_rect src, rw_rect to) {
  return w > 0 && h > 0 && w <= p->most && h <= p->most &&
         (int64_t)to.w * src.w < (int64_t)1 << 31 && (int64_t)to.h * src.h < (int64_t)1 << 31;
}

static void put_image(rwi_painter *p, unsigned texture, rw_rect r, rw_rect src, rw_rect clip,
                      rw_color tint, bool opaque) {
  rwi_quad q = quad_of(RWI_QUAD_IMAGE, r, clip, tint);
  q.source[0] = src.x;
  q.source[1] = src.y;
  q.source[2] = src.w;
  q.source[3] = src.h;
  q.extra = opaque;
  rwi_quads_image(&p->quads, texture);
  rwi_quads_add(&p->quads, &q);
}

static void paint_image(rwi_painter *p, const rwi_cmd *c, rw_rect clip, const rw_image *image,
                        rw_rect src, rw_color tint) {
  const rw_rect r = physical(p->ui, c->rect);
  if (!image->pixels || src.w <= 0 || src.h <= 0)
    return;
  if (fits(p, image->w, image->h, src, r))
    put_image(p, texture_of(p, image), r, src, clip, tint, false);
  else
    paint_in_memory(p, c, clip);
}

static void paint_surface(rwi_painter *p, const rwi_cmd *c, rw_rect clip) {
  const rwi_tile *t = (const void *)(p->ui->data.at + c->data + sizeof(rwi_custom));
  const rw_surface *s = t->surface;
  const rw_rect r = physical(p->ui, c->rect), src = {0, 0, s->w, s->h};
  if (!s->pixels)
    return;
  if (fits(p, s->w, s->h, src, r))
    put_image(p, texture_of_surface(p, s), r, src, clip, (rw_color)t->opacity << 24 | 0xffffffu,
              false);
  else
    paint_in_memory(p, c, clip);
}

/* ---- Scenes ---- */

/* Binds the texture that shows the image of a scene. */
static bool bind_scene(rwi_painter *p, const rwi_scene_picture *of) {
  const rwi_gl_api *gl = p->gl;
  shown s = {of->serial, 0u, p->number};
  gl->ActiveTexture(GL_TEXTURE0);
  for (int i = 0; i < p->scenes.count; ++i) {
    if (p->scenes.at[i].serial == of->serial) {
      p->scenes.at[i].used = p->number;
      gl->BindTexture(RWI_GL_TEXTURE, p->scenes.at[i].texture);
      return !RWI_GL_SHARES || rwi_gl_use_image(of->image);
    }
  }
  gl->GenTextures(1, &s.texture);
  gl->BindTexture(RWI_GL_TEXTURE, s.texture);
  *RWI_PUSH(p->scenes) = s;
  if (!rwi_gl_use_image(of->image))
    return false;
  /* After it has got its memory: some drivers forget it when a texture becomes an image. */
  gl->TexParameteri(RWI_GL_TEXTURE, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
  gl->TexParameteri(RWI_GL_TEXTURE, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  return true;
}

static bool open_scenes(rwi_painter *p) {
  const char *fragment = scene_fragment;
  if (p->scene_program)
    return true;
  p->scene_program = rwi_gl_link(p->gl, scene_vertex, &fragment, 1, "OpenGL cannot be shown");
  p->scene_corners = p->gl->GetUniformLocation(p->scene_program, "corners");
  p->scene_opacity = p->gl->GetUniformLocation(p->scene_program, "opacity");
  return p->scene_program != 0u;
}

/* Draws a scene in its context, if it has changed, and puts it into the picture at once: if it is
 * shown in two sizes, it has the picture of the first one no longer when the second is there. */
static bool paint_scene(rwi_painter *p, const rwi_cmd *c, rw_rect clip) {
  const rwi_gl_api *gl = p->gl;
  const rwi_scene *s = (const void *)(p->ui->data.at + c->data + sizeof(rwi_custom));
  const rw_rect r = physical(p->ui, c->rect), v = p->quads.part;
  const float w = (float)v.w / 2.0f, h = (float)v.h / 2.0f;
  rwi_scene_picture picture;

  rwi_quads_flush(&p->quads);
  if (!rwi_scene_draw(s->gl, p->ui, r.w, r.h, &picture) || !rwi_gl_enter(p->context))
    return false;
  rwi_gl_wait(p->context, picture.fence);
  if (!open_scenes(p) || !bind_scene(p, &picture))
    return false;
  gl->BindFramebuffer(GL_FRAMEBUFFER, p->quads.frame);
  gl->Viewport(0, 0, v.w, v.h);
  gl->Scissor(clip.x - v.x, clip.y - v.y, clip.w, clip.h);
  gl->UseProgram(p->scene_program);
  /* Its first row is at the bottom. */
  gl->Uniform4f(p->scene_corners, (float)(r.x - v.x) / w - 1.0f,
                (float)(r.y + r.h - v.y) / h - 1.0f, (float)(r.x + r.w - v.x) / w - 1.0f,
                (float)(r.y - v.y) / h - 1.0f);
  gl->Uniform1f(p->scene_opacity, (float)s->opacity / 255.0f);
  gl->Enable(GL_SCISSOR_TEST);
  if (s->opacity < 255u)
    gl->Enable(GL_BLEND);
  gl->DrawArrays(GL_TRIANGLE_STRIP, 0, 4);
  gl->Disable(GL_BLEND);
  gl->Disable(GL_SCISSOR_TEST);
  return true;
}

/* ---- Painting ---- */

static const rwi_cmd *cmd_at(const rw_ui *ui, int index) {
  return &ui->cmds.at[ui->order.at[index]];
}

static bool contains(rw_rect a, rw_rect b) {
  return b.x >= a.x && b.y >= a.y && b.x + b.w <= a.x + a.w && b.y + b.h <= a.y + a.h;
}

/* Whether nothing below it can be seen in `part`. */
static bool covers(const rw_ui *ui, const rwi_cmd *c, rw_rect part) {
  if (c->color >> 24 != 255u || !contains(rwi_physical(ui, c->clip), part))
    return false;
  if (c->type == RWI_CMD_PANEL) {
    const int edge = rwi_max(c->radius, 1);
    return contains(physical(ui, rw_inset(c->rect, edge, edge)), part);
  }
  return c->type == RWI_CMD_RECT || c->type == RWI_CMD_SCENE || c->type == RWI_CMD_EFFECT;
}

/* The first command that matters there, or -1: the background does. */
static int first_of(const rw_ui *ui, rw_rect part, int count) {
  while (--count >= 0 && !covers(ui, cmd_at(ui, count), part)) {
  }
  return count;
}

static const result *result_of(rwi_painter *p, int index);

static void paint_part(rwi_painter *p, rw_rect part, int count) {
  const rw_ui *ui = p->ui;
  int first = first_of(ui, part, count);
  if (first < 0) {
    const rwi_quad q = quad_of(RWI_QUAD_PLAIN, part, part, ui->theme.background | 0xff000000u);
    rwi_quads_add(&p->quads, &q);
    first = 0;
  }
  for (int i = first; i < count && !p->failed; ++i) {
    const rwi_cmd *c = cmd_at(ui, i);
    const rw_rect clip = rw_intersect(rwi_physical(ui, c->clip), part);
    if (clip.w <= 0 || clip.h <= 0)
      continue;
    switch ((rwi_cmd_type)c->type) {
    case RWI_CMD_RECT: {
      const rwi_quad q = quad_of(RWI_QUAD_PLAIN, clip, clip, c->color);
      rwi_quads_add(&p->quads, &q);
      break;
    }
    case RWI_CMD_PANEL:
      put_panel(p, physical(ui, c->rect), c->radius, ui->scale, clip, c->color, c->border);
      break;
    case RWI_CMD_LINE:
      paint_line(p, c, clip);
      break;
    case RWI_CMD_TEXT:
      paint_text(p, c, clip);
      break;
    case RWI_CMD_ICON:
      paint_icon(p, c, clip);
      break;
    case RWI_CMD_IMAGE: {
      rw_image image;
      memcpy(&image, ui->data.at + c->data, sizeof(image));
      paint_image(p, c, clip, &image, (rw_rect){0, 0, image.w, image.h}, 0xffffffffu);
      break;
    }
    case RWI_CMD_IMAGE_PART: {
      const rwi_image_part *t = (const void *)(ui->data.at + c->data + sizeof(rwi_custom));
      paint_image(p, c, clip, &t->image, t->src, t->tint);
      break;
    }
    case RWI_CMD_SHAPE:
      paint_shape(p, c, clip);
      break;
    case RWI_CMD_SURFACE:
      paint_surface(p, c, clip);
      break;
    case RWI_CMD_SCENE:
      p->failed = p->failed || !paint_scene(p, c, clip);
      break;
    case RWI_CMD_EFFECT: {
      const result *r = result_of(p, i);
      if (r)
        put_image(p, r->picture.texture, r->rect, (rw_rect){0, 0, r->rect.w, r->rect.h}, clip,
                  c->color, true);
      break;
    }
    case RWI_CMD_CUSTOM:
      paint_in_memory(p, c, clip);
      break;
    }
  }
}

/* The effects among the first `count` commands that can be seen in some parts. They need pictures
 * of their own, so this has to be done before any of them is painted. */
static void prepare_effects(rwi_painter *p, const rw_rect *parts, int part_count, int count) {
  const rw_ui *ui = p->ui;
  for (int i = 0; i < part_count && ui->effects; ++i) {
    for (int k = rwi_max(first_of(ui, parts[i], count), 0); k < count && !p->failed; ++k) {
      const rwi_cmd *c = cmd_at(ui, k);
      if (c->type == RWI_CMD_EFFECT && !outside(rwi_physical(ui, c->clip), parts[i]))
        result_of(p, k);
    }
  }
}

/* Paints the first `count` commands into parts of a picture, which shows `whole` of the window. */
static void paint_parts(rwi_painter *p, const rwi_picture *to, rw_rect whole, const rw_rect *parts,
                        int part_count, int count) {
  rwi_quads_target(&p->quads, to, whole, p->ui->scale);
  for (int i = 0; i < part_count && !p->failed; ++i)
    paint_part(p, parts[i], count);
  rwi_quads_flush(&p->quads);
}

/* ---- Effects ---- */

static const rwi_picture *picture_below(rwi_painter *p, int w, int h) {
  for (int i = 0; i < BELOW; ++i) {
    if (p->below[i].w == w && p->below[i].h == h)
      return &p->below[i];
  }
  p->last_below = (p->last_below + 1) % BELOW;
  p->failed = p->failed || !rwi_picture_resize(p->gl, &p->below[p->last_below], w, h);
  return &p->below[p->last_below];
}

/* The effects have no picture of their own to change: what is below is painted once more, as in
 * effect.c. */
static bool run_shaders(rwi_painter *p, int index, result *r) {
  const rwi_cmd *c = cmd_at(p->ui, index);
  const rwi_picture *below;
  rwi_custom custom;
  rwi_chain_run run = {.rect = c->rect, .scale = p->ui->scale};
  int reach;
  memcpy(&custom, p->ui->data.at + c->data, sizeof(custom));
  reach = custom.what.effect->reach;
  if (!custom.what.effect->shaders[0].code)
    return false;
  run.effect = custom.what.effect;
  run.data = p->ui->data.at + c->data + sizeof(custom);
  run.size = custom.size;
  run.below_rect = rwi_physical(p->ui, rw_inset(c->clip, -reach, -reach));
  prepare_effects(p, &run.below_rect, 1, index); /* they use these pictures as well */
  below = picture_below(p, run.below_rect.w, run.below_rect.h);
  paint_parts(p, below, run.below_rect, &run.below_rect, 1, index);
  run.below = below->texture;
  run.out = &r->picture;
  run.out_rect = r->rect;
  return rwi_chain_draw(&p->chain, p->gl, &run);
}

static void copy_result(rwi_painter *p, int index, result *r) {
  const rwi_result *made = p->ui->effects->result(p->ui, index);
  const rwi_gl_api *gl = p->gl;
  if (!rwi_gl_enter(p->context)) {
    p->failed = true;
    return;
  }
  gl->ActiveTexture(GL_TEXTURE0);
  gl->BindTexture(GL_TEXTURE_2D, r->picture.texture);
  gl->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_R, GL_BLUE);
  gl->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_B, GL_RED);
  gl->TexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, r->rect.w, r->rect.h, GL_RGBA, GL_UNSIGNED_BYTE,
                    made->pixels);
}

static const result *result_of(rwi_painter *p, int index) {
  const rw_ui *ui = p->ui;
  const rwi_cmd *c = cmd_at(ui, index);
  result made = {c->key, rwi_physical(ui, c->clip), {0u, 0u, 0, 0}};
  for (int i = 0; i < p->results.count; ++i) {
    const result *r = &p->results.at[i];
    if (r->key == made.key && memcmp(&r->rect, &made.rect, sizeof(made.rect)) == 0)
      return r;
  }
  if (p->failed || !rwi_picture_resize(p->gl, &made.picture, made.rect.w, made.rect.h)) {
    p->failed = true;
    return NULL;
  }
  if (!run_shaders(p, index, &made)) /* can add those of effects below */
    copy_result(p, index, &made);
  *RWI_PUSH(p->results) = made;
  return &p->results.at[p->results.count - 1];
}

/* ---- Pictures ---- */

/* Forgets what is not needed any more. */
static void sweep(rwi_painter *p) {
  const rw_ui *ui = p->ui;
  const rwi_gl_api *gl = p->gl;
  size_t bytes = 0u;
  int kept = 0, effects = 0;
  rwi_quads_image(&p->quads, 0u); /* the last one may be about to go */
  for (int k = 0; k < ui->cmds.count && ui->effects; ++k)
    effects += ui->cmds.at[k].type == RWI_CMD_EFFECT;
  for (int i = 0; i < p->results.count; ++i) {
    bool used = false;
    for (int k = 0; k < ui->cmds.count && effects > 0 && !used; ++k)
      used = ui->cmds.at[k].type == RWI_CMD_EFFECT && ui->cmds.at[k].key == p->results.at[i].key;
    if (used)
      p->results.at[kept++] = p->results.at[i];
    else
      rwi_picture_free(gl, &p->results.at[i].picture);
  }
  p->results.count = kept;
  if (effects == 0) {
    rwi_chain_rest(&p->chain, gl);
    for (int i = 0; i < BELOW; ++i)
      rwi_picture_free(gl, &p->below[i]);
  }

  kept = 0;
  for (int i = p->images.count; i-- > 0;) /* the newest ones are at the end */
    bytes += (size_t)p->images.at[i].w * (size_t)p->images.at[i].h * 4u;
  for (int i = 0; i < p->images.count; ++i) {
    kept_image *m = &p->images.at[i];
    const unsigned age = p->number - m->used;
    if (age > IMAGE_FRAMES || (age > 1u && bytes > IMAGE_BYTES)) {
      bytes -= (size_t)m->w * (size_t)m->h * 4u;
      gl->DeleteTextures(1, &m->texture);
      free(m->versions);
    } else {
      p->images.at[kept++] = *m;
    }
  }
  p->images.count = kept;

  kept = 0;
  for (int i = 0; i < p->scenes.count; ++i) {
    if (p->number - p->scenes.at[i].used <= 1u)
      p->scenes.at[kept++] = p->scenes.at[i];
    else
      gl->DeleteTextures(1, &p->scenes.at[i].texture);
  }
  p->scenes.count = kept;
}

const rwi_picture *rwi_painter_paint(rwi_painter *p, const rw_rect **dirty, int *count) {
  rw_ui *ui = p->ui;
  p->failed = false;
  if (p->window.w != ui->px_w || p->window.h != ui->px_h)
    ui->shown_valid = false;
  if (!rwi_picture_resize(p->gl, &p->window, ui->px_w, ui->px_h))
    return NULL;
  *count = rwi_damage(ui, p, dirty);
  if (*count == 0)
    return &p->window;
  if (++p->number == 0u)
    ++p->number;
  prepare_effects(p, *dirty, *count, ui->order.count);
  paint_parts(p, &p->window, (rw_rect){0, 0, ui->px_w, ui->px_h}, *dirty, *count, ui->order.count);
  sweep(p);
  for (int i = 0; i < *count && !p->failed; ++i)
    rwi_painted(ui, (*dirty)[i]);
  return p->failed ? NULL : &p->window;
}
