/* Drawing functions of component.h: they record commands, paint.c executes them. */
#include "internal.h"

#include <string.h>

/* ---- Rectangles ---- */

rw_rect rw_inset(rw_rect r, int dx, int dy) {
  return (rw_rect){r.x + dx, r.y + dy, r.w - 2 * dx, r.h - 2 * dy};
}

rw_rect rw_intersect(rw_rect a, rw_rect b) {
  int x0 = rwi_max(a.x, b.x), y0 = rwi_max(a.y, b.y);
  int x1 = rwi_min(a.x + a.w, b.x + b.w), y1 = rwi_min(a.y + a.h, b.y + b.h);
  return (rw_rect){x0, y0, rwi_max(x1 - x0, 0), rwi_max(y1 - y0, 0)};
}

bool rw_contains(rw_rect r, int x, int y) {
  return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

/* ---- Clipping ---- */

void rw_clip_push(rw_ui *ui, rw_rect r) {
  *RWI_PUSH(ui->clips) = ui->clip;
  ui->clip = rw_intersect(ui->clip, r);
}

void rw_clip_pop(rw_ui *ui) {
  if (ui->clips.count > 0)
    ui->clip = ui->clips.at[--ui->clips.count];
  else
    rwi_misuse("rw_clip_pop without rw_clip_push");
}

bool rw_visible(const rw_ui *ui, rw_rect r) {
  r = rw_intersect(r, ui->clip);
  return r.w > 0 && r.h > 0;
}

/* ---- Opacity ---- */

void rw_opacity_begin(rw_ui *ui, float opacity) {
  *RWI_PUSH(ui->opacities) = ui->opacity;
  opacity = opacity > 0.0f ? (opacity < 1.0f ? opacity : 1.0f) : 0.0f;
  ui->opacity = (int)((float)ui->opacity * opacity + 0.5f);
}

void rw_opacity_end(rw_ui *ui) {
  if (ui->opacities.count > 0)
    ui->opacity = ui->opacities.at[--ui->opacities.count];
  else
    rwi_misuse("rw_opacity_end without rw_opacity_begin");
}

float rw_get_opacity(const rw_ui *ui) { return (float)ui->opacity / (float)RWI_OPAQUE; }

/* ---- Recording ---- */

static rw_color faded(const rw_ui *ui, rw_color c) {
  return (c & 0xffffffu) | (((c >> 24) * (uint32_t)ui->opacity) >> 8) << 24;
}

/* Disabled content fades into the background. */
static rw_color effective(const rw_ui *ui, rw_color c) {
  rw_color bg = ui->theme.background, out;
  if (ui->opacity < RWI_OPAQUE)
    c = faded(ui, c);
  if (!ui->disabled)
    return c;
  out = c & 0xff000000u;
  for (int shift = 0; shift < 24; shift += 8)
    out |= ((((c >> shift) & 0xffu) * 2u + ((bg >> shift) & 0xffu) * 3u) / 5u) << shift;
  return out;
}

/* `extent` is everything the command can touch. Returns NULL if nothing of it is visible. */
static rwi_cmd *record(rw_ui *ui, rwi_cmd_type type, rw_rect r, rw_rect extent, rw_color color) {
  rw_rect clip = rw_intersect(extent, ui->clip);
  rwi_cmd *c;
  if (clip.w <= 0 || clip.h <= 0 || ui->opacity <= 0)
    return NULL;
  c = RWI_PUSH(ui->cmds);
  memset(c, 0, sizeof(*c)); /* including padding: commands are hashed as bytes */
  c->type = (uint8_t)type;
  c->layer = (uint8_t)ui->layer;
  c->rect = r;
  c->clip = clip;
  c->color = effective(ui, color);
  return c;
}

static void attach(rw_ui *ui, rwi_cmd *c, const void *bytes, size_t len) {
  if (!c)
    return;
  RWI_RESERVE(ui->data, (int)len);
  memcpy(ui->data.at + ui->data.count, bytes, len);
  c->data = (uint32_t)ui->data.count;
  c->data_len = (uint32_t)len;
  ui->data.count += (int)len;
}

void rw_draw_rect(rw_ui *ui, rw_rect r, rw_color color) { record(ui, RWI_CMD_RECT, r, r, color); }

void rw_draw_panel(rw_ui *ui, rw_rect r, int radius, rw_color fill, rw_color border) {
  rwi_cmd *c = record(ui, RWI_CMD_PANEL, r, r, fill);
  if (c) {
    c->border = effective(ui, border);
    c->radius = radius;
  }
}

void rw_draw_line(rw_ui *ui, int x0, int y0, int x1, int y1, int thickness, rw_color color) {
  int t = rwi_max(thickness, 1);
  rw_rect ends = {x0, y0, x1, y1};
  rw_rect extent = {rwi_min(x0, x1) - t / 2, rwi_min(y0, y1) - t / 2,
                    rwi_max(x0, x1) - rwi_min(x0, x1) + t, rwi_max(y0, y1) - rwi_min(y0, y1) + t};
  rwi_cmd *c = record(ui, RWI_CMD_LINE, ends, extent, color);
  if (c)
    c->radius = t;
}

void rw_draw_icon(rw_ui *ui, int x, int y, const rw_icon *icon, rw_color color) {
  rw_rect r = {x, y, icon->w, icon->h};
  attach(ui, record(ui, RWI_CMD_ICON, r, r, color), icon, sizeof(*icon));
}

void rw_draw_image(rw_ui *ui, rw_rect r, const rw_image *image) {
  rw_image copy; /* without undefined padding */
  if (ui->opacity < RWI_OPAQUE) {
    rw_draw_image_part(ui, r, image, (rw_rect){0, 0, image->w, image->h}, RW_RGB(255, 255, 255));
    return;
  }
  memset(&copy, 0, sizeof(copy));
  copy.pixels = image->pixels;
  copy.w = image->w;
  copy.h = image->h;
  copy.version = image->version;
  attach(ui, record(ui, RWI_CMD_IMAGE, r, r, RW_RGB(0, 0, 0)), &copy, sizeof(copy));
}

/* ---- Anything ---- */

/* Room for the data of a command with `custom` in front, or NULL if it is not visible. */
static void *record_data(rw_ui *ui, rwi_cmd_type type, rw_rect r, rwi_custom custom) {
  rwi_cmd *c = record(ui, type, r, r, RW_RGB(255, 255, 255));
  int start = (ui->data.count + RWI_DATA_ALIGN - 1) & ~(RWI_DATA_ALIGN - 1);
  if (!c)
    return NULL;
  RWI_RESERVE(ui->data, start - ui->data.count + (int)(sizeof(custom) + custom.size));
  memcpy(ui->data.at + start, &custom, sizeof(custom));
  c->data = (uint32_t)start;
  c->data_len = (uint32_t)(sizeof(custom) + custom.size);
  ui->data.count = start + (int)c->data_len;
  return ui->data.at + start + sizeof(custom);
}

static void *record_custom(rw_ui *ui, rw_rect r, rw_paint_fn paint, size_t size) {
  rwi_custom custom = {{paint}, size};
  return record_data(ui, RWI_CMD_CUSTOM, r, custom);
}

void rw_draw_custom(rw_ui *ui, rw_rect r, rw_paint_fn paint, const void *data, size_t size) {
  void *copy = record_custom(ui, r, paint, size);
  if (copy && size > 0u)
    memcpy(copy, data, size);
}

void rw_draw_effect(rw_ui *ui, rw_rect r, const rw_effect *effect, const void *data, size_t size) {
  rwi_custom custom = {.what.effect = effect, .size = size};
  void *copy = record_data(ui, RWI_CMD_EFFECT, r, custom);
  ui->effects = &rwi_effect_functions;
  if (copy && size > 0u)
    memcpy(copy, data, size);
}

void rwi_draw_scene(rw_ui *ui, rw_rect r, rw_paint_fn paint, struct rw_gl *gl, uint64_t version) {
  rwi_custom custom = {{paint}, sizeof(rwi_scene)};
  /* Where the GPU shows it, nothing has to be painted again when it changes. */
  rwi_scene s = {gl, ui, ui->holes && ui->opacity == RWI_OPAQUE ? 0u : version,
                 faded(ui, 0xffffffffu)};
  void *copy = record_data(ui, RWI_CMD_SCENE, r, custom);
  if (copy) {
    memcpy(copy, &s, sizeof(s));
    ui->cmds.at[ui->cmds.count - 1].key = version;
  }
}

typedef struct image_part {
  rw_image image;
  rw_rect src;
  rw_color tint;
} image_part;

static void paint_image_part(rw_canvas *cv, rw_rect r, const void *data) {
  const image_part *p = data;
  rw_canvas_image_part(cv, r, &p->image, p->src, p->tint);
}

void rw_draw_image_part(rw_ui *ui, rw_rect r, const rw_image *image, rw_rect src, rw_color tint) {
  image_part p;
  memset(&p, 0, sizeof(p)); /* the padding is compared as well */
  p.image.pixels = image->pixels;
  p.image.w = image->w;
  p.image.h = image->h;
  p.image.version = image->version;
  p.src = src;
  p.tint = effective(ui, tint);
  rw_draw_custom(ui, r, paint_image_part, &p, sizeof(p));
}

/* ---- Shapes ---- */

/* Followed by the points and the parts of the path. */
typedef struct shape {
  rw_brush brush;
  rw_pen pen; /* no width: filled */
  int point_count, part_count;
  bool crisp, even_odd;
} shape;

static void paint_shape(rw_canvas *cv, rw_rect r, const void *data) {
  const shape *s = data;
  const char *points = (const char *)(s + 1),
             *parts = points + (size_t)s->point_count * sizeof(rw_point);
  rw_path p = {0};
  (void)r;
  p.crisp = s->crisp;
  p.even_odd = s->even_odd;
  p.points = (rw_point *)(uintptr_t)points; /* only read */
  p.parts = (int *)(uintptr_t)parts;
  p.point_count = s->point_count;
  p.part_count = s->part_count;
  if (s->pen.width > 0.0f)
    rw_canvas_stroke(cv, &p, s->pen, s->brush);
  else
    rw_canvas_fill(cv, &p, s->brush);
}

static void record_shape(rw_ui *ui, const rw_path *p, const rw_pen *pen, const rw_brush *brush) {
  size_t points = (size_t)p->point_count * sizeof(*p->points);
  size_t parts = (size_t)p->part_count * sizeof(*p->parts);
  shape *s = p->point_count > 0
                 ? record_custom(ui, rw_path_bounds(p, pen ? pen->width / 2.0f : 0.0f), paint_shape,
                                 sizeof(*s) + points + parts)
                 : NULL;
  if (!s)
    return;
  memset(s, 0, sizeof(*s));
  s->brush.kind = brush->kind;
  s->brush.color = effective(ui, brush->color);
  s->brush.end = effective(ui, brush->end);
  s->brush.a = brush->a;
  s->brush.b = brush->b;
  if (pen) {
    s->pen.width = pen->width;
    s->pen.dash = pen->dash;
    s->pen.gap = pen->gap;
    s->pen.round = pen->round;
  }
  s->crisp = p->crisp;
  s->even_odd = p->even_odd;
  s->point_count = p->point_count;
  s->part_count = p->part_count;
  memcpy(s + 1, p->points, points);
  memcpy((char *)(s + 1) + points, p->parts, parts);
}

void rw_draw_fill(rw_ui *ui, const rw_path *path, rw_brush brush) {
  record_shape(ui, path, NULL, &brush);
}

void rw_draw_stroke(rw_ui *ui, const rw_path *path, rw_pen pen, rw_brush brush) {
  if (pen.width > 0.0f)
    record_shape(ui, path, &pen, &brush);
}

/* ---- Text ---- */

/* Accents reach above the line and shadows below it. */
static bool line_visible(const rw_ui *ui, int y, int size) {
  return y - 8 * size < ui->clip.y + ui->clip.h && y + (RW_LINE_H + 2) * size > ui->clip.y;
}

/* `w` is the width of the text. */
static void draw_line(rw_ui *ui, int x, int y, int w, int size, rw_color color, const char *text,
                      size_t len) {
  rw_rect r = {x, y, w, RW_LINE_H * size};
  rw_rect extent = {x - 4 * size, y - 8 * size, w + 8 * size, (RW_LINE_H + 10) * size};
  rwi_cmd *c = len > 0u ? record(ui, RWI_CMD_TEXT, r, extent, color) : NULL;
  if (c) {
    c->size = (uint8_t)size;
    attach(ui, c, text, len);
  }
}

void rwi_draw_text(rw_ui *ui, int x, int y, int w, rw_color color, const char *text, size_t len) {
  draw_line(ui, x, y, w, 1, color, text, len);
}

/* Text with a font of its own, followed by its characters. */
typedef struct styled {
  const rw_font *font;
  int x, y;
  size_t len;
  rw_color color;
  bool bold;
} styled;

static void paint_styled(rw_canvas *cv, rw_rect r, const void *data) {
  const styled *s = data;
  rw_font font = *s->font;
  rw_canvas own = *cv;
  (void)r;
  font.bold = font.bold || s->bold;
  own.font = &font;
  rw_canvas_text(&own, s->x, s->y, (const char *)(s + 1), s->len, 1, s->color);
}

void rwi_draw_text_styled(rw_ui *ui, int x, int y, int w, rw_color color, const rw_font *font,
                          bool bold, const char *text, size_t len) {
  rw_rect extent = {x - 4, y - 8, w + 8, RW_LINE_H + 10};
  styled *s = len > 0u ? record_custom(ui, extent, paint_styled, sizeof(*s) + len) : NULL;
  if (!s)
    return;
  memset(s, 0, sizeof(*s));
  s->font = font;
  s->x = x;
  s->y = y;
  s->len = len;
  s->color = effective(ui, color);
  s->bold = bold;
  memcpy(s + 1, text, len);
}

void rw_draw_text(rw_ui *ui, int x, int y, rw_color color, const char *text, size_t len) {
  if (line_visible(ui, y, 1))
    draw_line(ui, x, y, rw_text_width(ui->font, text, len), 1, color, text, len);
}

int rw_draw_text_fit(rw_ui *ui, int x, int y, int max_w, rw_color color, const char *text,
                     size_t len) {
  static const char dots[] = "...";
  int w, dot, n;
  size_t fit = rw_text_fit(ui->font, text, len, max_w, &w);

  if (fit == len) {
    draw_line(ui, x, y, w, 1, color, text, len);
    return w;
  }
  dot = rw_text_width(ui->font, dots, 1u);
  n = rwi_clamp(max_w / dot, 0, 3);
  fit = rw_text_fit(ui->font, text, fit, max_w - 3 * dot, &w);
  draw_line(ui, x, y, w, 1, color, text, fit);
  draw_line(ui, x + w, y, n * dot, 1, color, dots, (size_t)n);
  return w + n * dot;
}

int rw_draw_text_wrapped(rw_ui *ui, int x, int y, int max_w, int size, rw_color color,
                         const char *text, size_t len) {
  rw_wrap w = rw_wrap_make(ui->font, text, len, max_w / size);
  int top = y;
  while (rw_wrap_next(&w)) {
    if (line_visible(ui, y, size))
      draw_line(ui, x, y, w.width * size, size, color, w.line, w.len);
    y += RW_LINE_H * size;
  }
  return y - top - (RW_LINE_H - RW_TEXT_H) * size;
}

/* Width of the longest line, without wrapping. */
static int natural_width(const rw_font *font, const char *text, size_t len) {
  int w = 0;
  for (const char *p = text, *end = text + len; p <= end;) {
    const char *nl = memchr(p, '\n', (size_t)(end - p)), *stop = nl ? nl : end;
    w = rwi_max(w, rw_text_width(font, p, (size_t)(stop - p)));
    p = stop + 1;
  }
  return w;
}

rw_size rw_measure_text(rw_ui *ui, const char *text, size_t len, int max_w) {
  const uint64_t seed = (uint64_t)(uintptr_t)ui->font ^ ((uint64_t)(uint32_t)max_w << 32);
  rwi_measured *m = NULL;
  uint64_t key = 0u;
  rw_size size;

  if (len >= 48u) { /* below that, looking it up is not faster */
    key = rwi_hash64(seed, text, len) | 1u;
    m = &ui->measured[(key >> 8) % RWI_MEASURED];
    if (m->key == key)
      return m->size;
  }
  if (max_w > 0) {
    size.w = max_w;
    size.h = rw_text_height(ui->font, text, len, max_w);
  } else {
    size.w = natural_width(ui->font, text, len);
    size.h = RW_TEXT_H;
    for (size_t i = 0u; i < len; ++i)
      size.h += text[i] == '\n' ? RW_LINE_H : 0;
  }
  if (m) {
    m->key = key;
    m->size = size;
  }
  return size;
}
