/* Painting, and finding out what has to be painted again.
 *
 * The window is divided into cells. Each cell gets a hash over all commands that touch it, in
 * order; where the hash differs from that of the painted picture, the cell is repainted. This needs
 * neither the previous commands nor any help from widgets, and it covers everything: moving,
 * removing and reordering as well as changes that cancel each other out. */
#include "internal.h"

#include <stddef.h>
#include <stdlib.h>
#include <string.h>

/* Text is wide and low, and so are the cells. */
#define CELL_W 64
#define CELL_H 16
/* With more rectangles than this, one around all of them is painted instead. */
#define MAX_DIRTY 32

/* ---- Tracking ---- */

static void resize_cells(rw_ui *ui) {
  int cols = (ui->w + CELL_W - 1) / CELL_W, rows = (ui->h + CELL_H - 1) / CELL_H;
  if (cols == ui->cell_cols && rows == ui->cell_rows)
    return;
  free(ui->cells);
  free(ui->shown);
  ui->cells = rwi_alloc((size_t)cols * (size_t)rows * sizeof(*ui->cells));
  ui->shown = rwi_alloc((size_t)cols * (size_t)rows * sizeof(*ui->shown));
  ui->cell_cols = cols;
  ui->cell_rows = rows;
  ui->shown_valid = false;
}

static void sort_by_layer(rw_ui *ui) {
  int start[RWI_LAYERS + 1] = {0};
  ui->order.count = 0;
  RWI_RESERVE(ui->order, ui->cmds.count);
  for (int i = 0; i < ui->cmds.count; ++i)
    ++start[ui->cmds.at[i].layer + 1];
  for (int i = 0; i < RWI_LAYERS; ++i)
    start[i + 1] += start[i];
  for (int i = 0; i < ui->cmds.count; ++i)
    ui->order.at[start[ui->cmds.at[i].layer]++] = i;
  ui->order.count = ui->cmds.count;
}

static uint64_t hash_cmd(const rw_ui *ui, const rwi_cmd *c) {
  uint64_t h = rwi_hash64(1u, c, offsetof(rwi_cmd, data));
  return c->data_len ? rwi_hash64(h, ui->data.at + c->data, c->data_len) : h;
}

/* The cells that a part of the window touches, counted in cells. */
static rw_rect cells_of(const rw_ui *ui, rw_rect r) {
  int x0 = r.x / CELL_W, y0 = r.y / CELL_H;
  int x1 = rwi_min((r.x + r.w - 1) / CELL_W, ui->cell_cols - 1);
  int y1 = rwi_min((r.y + r.h - 1) / CELL_H, ui->cell_rows - 1);
  return (rw_rect){x0, y0, x1 - x0 + 1, y1 - y0 + 1};
}

/* An effect also depends on what is below and around it: that is what its cells have so far, and
 * scenes that the GPU shows, which are not in there. */
static uint64_t hash_effect(const rw_ui *ui, int index, uint64_t h) {
  const rwi_cmd *c = &ui->cmds.at[ui->order.at[index]];
  const int size[3] = {ui->px_w, ui->px_h, ui->scale};
  rwi_custom custom;
  rw_rect r;
  memcpy(&custom, ui->data.at + c->data, sizeof(custom));
  r = rw_inset(c->clip, -custom.what.effect->reach, -custom.what.effect->reach);
  r = cells_of(ui, rw_intersect(r, (rw_rect){0, 0, ui->w, ui->h}));
  h = rwi_hash64(h, size, sizeof(size));
  for (int y = r.y; y < r.y + r.h; ++y)
    h = rwi_hash64(h, ui->cells + y * ui->cell_cols + r.x, (size_t)r.w * sizeof(*ui->cells));
  for (int i = 0; i < index && ui->holes; ++i) {
    const rwi_cmd *below = &ui->cmds.at[ui->order.at[i]];
    rw_rect both = rw_intersect(cells_of(ui, below->clip), r);
    if (rwi_is_hole(ui, below) && both.w > 0 && both.h > 0)
      h = rwi_hash64(h, &below->key, sizeof(below->key));
  }
  return h;
}

bool rwi_picture_changed(rw_ui *ui) {
  uint64_t before = ui->picture, scenes = 0u, base;
  int n;

  resize_cells(ui);
  n = ui->cell_cols * ui->cell_rows;
  base = rwi_hash64((uint64_t)(uintptr_t)ui->font, &ui->theme.background,
                    sizeof(ui->theme.background));
  for (int i = 0; i < n; ++i)
    ui->cells[i] = base;
  sort_by_layer(ui);
  for (int i = 0; i < ui->order.count; ++i) {
    rwi_cmd *c = &ui->cmds.at[ui->order.at[i]];
    rw_rect r = cells_of(ui, c->clip);
    uint64_t h = hash_cmd(ui, c);
    if (c->type == RWI_CMD_EFFECT)
      h = c->key = hash_effect(ui, i, h);
    else if (c->type == RWI_CMD_SCENE)
      scenes = rwi_hash64(scenes, &c->key, sizeof(c->key));
    for (int y = r.y; y < r.y + r.h; ++y) {
      uint64_t *row = ui->cells + y * ui->cell_cols;
      for (int x = r.x; x < r.x + r.w; ++x)
        row[x] = (((row[x] << 5) | (row[x] >> 59)) ^ h) * 0x9e3779b97f4a7c15u;
    }
  }
  ui->picture = rwi_hash64(0u, ui->cells, (size_t)n * sizeof(*ui->cells));
  if (ui->picture == before && ui->scenes == scenes)
    return false;
  ui->scenes = scenes;
  if (ui->effects)
    ui->effects->sweep(ui);
  return true;
}

/* ---- Damage ---- */

static rw_rect whole(const rw_ui *ui) { return (rw_rect){0, 0, ui->px_w, ui->px_h}; }

rw_rect rwi_physical(const rw_ui *ui, rw_rect r) {
  int s = ui->scale;
  return rw_intersect((rw_rect){r.x * s, r.y * s, r.w * s, r.h * s}, whole(ui));
}

static rw_rect bounds(const rw_rect *r, int count) {
  rw_rect b = count > 0 ? r[0] : (rw_rect){0, 0, 0, 0};
  for (int i = 1; i < count; ++i) {
    int x1 = rwi_max(b.x + b.w, r[i].x + r[i].w), y1 = rwi_max(b.y + b.h, r[i].y + r[i].h);
    b.x = rwi_min(b.x, r[i].x);
    b.y = rwi_min(b.y, r[i].y);
    b.w = x1 - b.x;
    b.h = y1 - b.y;
  }
  return b;
}

/* Collects runs of changed cells, and joins equal runs of neighbouring rows. */
static void find_dirty(rw_ui *ui) {
  int above = 0; /* first rectangle that can end in the previous row */
  ui->dirty.count = 0;
  if (!ui->shown_valid) {
    *RWI_PUSH(ui->dirty) = whole(ui);
    return;
  }
  for (int y = 0; y < ui->cell_rows; ++y) {
    const uint64_t *now = ui->cells + y * ui->cell_cols, *shown = ui->shown + y * ui->cell_cols;
    int row_start = ui->dirty.count;
    for (int x = 0; x < ui->cell_cols; ++x) {
      int first = x, i;
      if (now[x] == shown[x])
        continue;
      while (x < ui->cell_cols && now[x] != shown[x])
        ++x;
      for (i = above; i < row_start; ++i) {
        rw_rect *r = &ui->dirty.at[i];
        if (r->x == first && r->w == x - first && r->y + r->h == y) {
          ++r->h;
          break;
        }
      }
      if (i == row_start)
        *RWI_PUSH(ui->dirty) = (rw_rect){first, y, x - first, 1};
    }
    while (above < row_start && ui->dirty.at[above].y + ui->dirty.at[above].h <= y)
      ++above;
  }
  if (ui->dirty.count > MAX_DIRTY) {
    ui->dirty.at[0] = bounds(ui->dirty.at, ui->dirty.count);
    ui->dirty.count = 1;
  }
  for (int i = 0; i < ui->dirty.count; ++i) {
    rw_rect r = ui->dirty.at[i];
    ui->dirty.at[i] =
        rwi_physical(ui, (rw_rect){r.x * CELL_W, r.y * CELL_H, r.w * CELL_W, r.h * CELL_H});
  }
}

int rw_ui_damage_rects(rw_ui *ui, const rw_rect **dirty) {
  find_dirty(ui);
  *dirty = ui->dirty.at;
  return ui->dirty.count;
}

rw_rect rw_ui_damage(rw_ui *ui) {
  find_dirty(ui);
  return bounds(ui->dirty.at, ui->dirty.count);
}

/* Cells that lie completely inside `r` show the current picture now. */
static void mark_shown(rw_ui *ui, rw_rect r) {
  int cw = CELL_W * ui->scale, ch = CELL_H * ui->scale;
  int x0 = (r.x + cw - 1) / cw, y0 = (r.y + ch - 1) / ch;
  int x1 = r.x + r.w >= ui->px_w ? ui->cell_cols : (r.x + r.w) / cw;
  int y1 = r.y + r.h >= ui->px_h ? ui->cell_rows : (r.y + r.h) / ch;
  bool all = r.x <= 0 && r.y <= 0 && r.w >= ui->px_w && r.h >= ui->px_h;

  if (ui->resized || !ui->built) /* the cells belong to another window size */
    return;
  if (all)
    ui->shown_valid = true;
  for (int y = y0; ui->shown_valid && y < y1; ++y) {
    if (x0 < x1)
      memcpy(ui->shown + y * ui->cell_cols + x0, ui->cells + y * ui->cell_cols + x0,
             (size_t)(x1 - x0) * sizeof(*ui->shown));
  }
}

/* ---- Painting ---- */

static void paint_cmd(rw_canvas canvas, const rwi_cmd *c, const char *data) {
  rw_canvas *cv = &canvas; /* a copy: what is changed for one command must not affect others */
  switch ((rwi_cmd_type)c->type) {
  case RWI_CMD_RECT:
    rw_canvas_rect(cv, c->rect, c->color);
    break;
  case RWI_CMD_PANEL:
    rw_canvas_rrect(cv, c->rect, c->radius, c->color, c->border);
    break;
  case RWI_CMD_LINE:
    rw_canvas_line(cv, c->rect.x, c->rect.y, c->rect.w, c->rect.h, c->radius, c->color);
    break;
  case RWI_CMD_TEXT:
    rw_canvas_text(cv, c->rect.x, c->rect.y, data + c->data, c->data_len, c->size, c->color);
    break;
  case RWI_CMD_ICON: {
    rw_icon icon;
    memcpy(&icon, data + c->data, sizeof(icon));
    rw_canvas_icon(cv, c->rect.x, c->rect.y, &icon, c->color);
    break;
  }
  case RWI_CMD_IMAGE: {
    rw_image image;
    memcpy(&image, data + c->data, sizeof(image));
    rw_canvas_image(cv, c->rect, &image);
    break;
  }
  case RWI_CMD_SCENE:
  case RWI_CMD_CUSTOM: {
    rwi_custom custom;
    memcpy(&custom, data + c->data, sizeof(custom));
    cv->limit_x0 = cv->clip_x0;
    cv->limit_y0 = cv->clip_y0;
    cv->limit_x1 = cv->clip_x1;
    cv->limit_y1 = cv->clip_y1;
    custom.what.paint(cv, c->rect, custom.size > 0u ? data + c->data + sizeof(custom) : NULL);
    break;
  }
  case RWI_CMD_EFFECT: /* see below */
    break;
  }
}

/* Something will be put below the picture here. What comes later still covers it. */
static void leave_hole(const rw_canvas *cv) {
  for (int y = cv->clip_y0, x0, x1; y < cv->clip_y1; ++y) {
    uint32_t *row = rw_canvas_row(cv, y, &x0, &x1);
    memset(row + x0, 0, (size_t)(x1 - x0) * sizeof(*row));
  }
}

void rwi_paint_commands(rw_ui *ui, rw_canvas cv, int count) {
  const int x0 = cv.clip_x0, y0 = cv.clip_y0, x1 = cv.clip_x1, y1 = cv.clip_y1, s = cv.scale;
  rw_canvas_rect(&cv, (rw_rect){0, 0, ui->w, ui->h}, ui->theme.background | 0xff000000u);
  for (int i = 0; i < count; ++i) {
    const rwi_cmd *c = &ui->cmds.at[ui->order.at[i]];
    cv.clip_x0 = rwi_max(c->clip.x * s, x0);
    cv.clip_y0 = rwi_max(c->clip.y * s, y0);
    cv.clip_x1 = rwi_min((c->clip.x + c->clip.w) * s, x1);
    cv.clip_y1 = rwi_min((c->clip.y + c->clip.h) * s, y1);
    if (cv.clip_x0 >= cv.clip_x1 || cv.clip_y0 >= cv.clip_y1)
      continue;
    if (c->type == RWI_CMD_EFFECT)
      ui->effects->paint(ui, &cv, i);
    else if (rwi_is_hole(ui, c))
      leave_hole(&cv);
    else
      paint_cmd(cv, c, ui->data.at);
  }
}

void rw_ui_paint_rect(rw_ui *ui, uint32_t *pixels, int stride, rw_pixel_format format,
                      rw_rect rect) {
  rw_canvas cv = rw_canvas_make(pixels, ui->px_w, ui->px_h, stride, ui->scale, format);
  rw_rect r = rw_intersect(rect, whole(ui));

  if (r.w <= 0 || r.h <= 0)
    return;
  cv.font = ui->font;
  cv.clip_x0 = r.x;
  cv.clip_y0 = r.y;
  cv.clip_x1 = r.x + r.w;
  cv.clip_y1 = r.y + r.h;
  rwi_paint_commands(ui, cv, ui->order.count);
  mark_shown(ui, r);
}

static void remember_target(rw_ui *ui, const uint32_t *pixels, int stride, rw_pixel_format format) {
  ui->target = pixels;
  ui->target_stride = stride;
  ui->target_format = format;
}

void rw_ui_paint(rw_ui *ui, uint32_t *pixels, int stride, rw_pixel_format format) {
  remember_target(ui, pixels, stride, format);
  rw_ui_paint_rect(ui, pixels, stride, format, whole(ui));
}

int rw_ui_repaint(rw_ui *ui, uint32_t *pixels, int stride, rw_pixel_format format,
                  const rw_rect **dirty) {
  if (pixels != ui->target || stride != ui->target_stride || format != ui->target_format)
    ui->shown_valid = false;
  remember_target(ui, pixels, stride, format);
  for (int i = 0, n = rw_ui_damage_rects(ui, dirty); i < n; ++i)
    rw_ui_paint_rect(ui, pixels, stride, format, (*dirty)[i]);
  return ui->dirty.count;
}
