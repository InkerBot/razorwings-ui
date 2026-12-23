/* Effects: they change the picture below them.
 *
 * What is below is painted once more, into a buffer of its own: the window has the effect in it
 * already, and only a part of it is being painted. The result is kept for as long as it is part of
 * the picture, so that changes on top of it cost nothing. */
#include "internal.h"

#include "../gpu/gpu.h"

#include <stdlib.h>
#include <string.h>

/* A canvas with memory for a part of the window only, but with the coordinates of the window. */
static uint32_t *open_canvas(const rw_ui *ui, rw_rect r, rw_canvas *cv) {
  uint32_t *pixels = rwi_alloc((size_t)r.w * (size_t)r.h * sizeof(*pixels));
  size_t before = ((size_t)r.y * (size_t)r.w + (size_t)r.x) * sizeof(*pixels);
  *cv = rw_canvas_make((uint32_t *)((uintptr_t)pixels - before), ui->px_w, ui->px_h, r.w, ui->scale,
                       RW_PIXEL_BGRX);
  cv->font = ui->font;
  cv->clip_x0 = cv->limit_x0 = r.x;
  cv->clip_y0 = cv->limit_y0 = r.y;
  cv->clip_x1 = cv->limit_x1 = r.x + r.w;
  cv->clip_y1 = cv->limit_y1 = r.y + r.h;
  return pixels;
}

static uint32_t *compute(rw_ui *ui, int index, rw_rect r) {
  const rwi_cmd *c = &ui->cmds.at[ui->order.at[index]];
  const void *data = ui->data.at + c->data + sizeof(rwi_custom);
  const rw_effect *e;
  rwi_custom custom;
  rw_canvas below, out;
  uint32_t *source, *result;
  const bool holes = ui->holes; /* scenes are needed as well */

  memcpy(&custom, ui->data.at + c->data, sizeof(custom));
  e = custom.what.effect;
  source = open_canvas(ui, rwi_physical(ui, rw_inset(c->clip, -e->reach, -e->reach)), &below);
  ui->holes = false;
  rwi_paint_commands(ui, below, index);
  ui->holes = holes;
  result = open_canvas(ui, r, &out);
  if (!ui->gpu_wanted || !e->shaders[0].code ||
      !rwi_gpu_run(&ui->gpu, e, &out, &below, c->rect, data, custom.size)) {
    for (int y = r.y, x0, x1; y < r.y + r.h; ++y)
      memcpy(result + (size_t)(y - r.y) * (size_t)r.w, rw_canvas_row(&below, y, &x0, &x1) + r.x,
             (size_t)r.w * sizeof(*result));
    e->cpu(&out, &below, c->rect, custom.size > 0u ? data : NULL);
  }
  free(source);
  return result;
}

static const rwi_result *result_of(rw_ui *ui, int index) {
  const rwi_cmd *c = &ui->cmds.at[ui->order.at[index]];
  rwi_result made = {c->key, rwi_physical(ui, c->clip), NULL};
  for (int i = 0; i < ui->results.count; ++i) {
    const rwi_result *r = &ui->results.at[i];
    if (r->key == made.key && memcmp(&r->rect, &made.rect, sizeof(made.rect)) == 0)
      return r;
  }
  made.pixels = compute(ui, index, made.rect); /* can add those of effects below */
  *RWI_PUSH(ui->results) = made;
  return &ui->results.at[ui->results.count - 1];
}

static void paint_effect(rw_ui *ui, const rw_canvas *cv, int index) {
  const rwi_result *result = result_of(ui, index);
  const rw_rect r = result->rect;
  uint32_t opacity = ui->cmds.at[ui->order.at[index]].color >> 24;
  for (int y = cv->clip_y0, x0, x1; y < cv->clip_y1; ++y) {
    const uint32_t *from = result->pixels + (size_t)(y - r.y) * (size_t)r.w;
    uint32_t *to = rw_canvas_row(cv, y, &x0, &x1);
    if (opacity == 255u && cv->format == RW_PIXEL_BGRX) {
      for (int x = x0; x < x1; ++x)
        to[x] = from[x - r.x] | 0xff000000u;
    } else {
      for (int x = x0; x < x1; ++x)
        rw_canvas_blend(&to[x], rw_canvas_native(cv, from[x - r.x]), opacity);
    }
  }
}

/* Forgets results that are no longer part of the picture. */
static void sweep(rw_ui *ui) {
  int kept = 0;
  for (int i = 0; i < ui->results.count; ++i) {
    const rwi_result r = ui->results.at[i];
    bool used = false;
    for (int k = 0; k < ui->cmds.count && !used; ++k)
      used = ui->cmds.at[k].type == RWI_CMD_EFFECT && ui->cmds.at[k].key == r.key;
    if (used)
      ui->results.at[kept++] = r;
    else
      free(r.pixels);
  }
  ui->results.count = kept;
}

static void free_effects(rw_ui *ui) {
  for (int i = 0; i < ui->results.count; ++i)
    free(ui->results.at[i].pixels);
  free(ui->results.at);
  rwi_gpu_close(ui->gpu);
}

const rwi_effects rwi_effect_functions = {paint_effect, sweep, free_effects};
