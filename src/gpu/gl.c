/* Runs the shaders of effects for a picture in memory. */
#include "gl.h"
#include "chain.h"
#include "gpu.h"

#include <stdlib.h>
#include <string.h>

#define ATTEMPTS 2 /* a context can get lost once; after that it is left to the CPU */

struct rwi_gpu {
  rwi_gl_context context;
  int failures;
  rwi_gl_api gl;
  rwi_chain chain;
  unsigned below;
  rwi_picture out;
};

static bool open_context(rwi_gpu *g) {
  const rwi_gl_api *gl = &g->gl;
  const char *env = getenv("RW_UI_GPU"); /* 0: never, 1: even if it is software */
  if ((env && env[0] == '0') || !rwi_gl_open(&g->context, NULL) || !rwi_gl_enter(&g->context) ||
      !rwi_gl_load(&g->gl) || (!env && rwi_gl_is_software(gl->GetString(GL_RENDERER))))
    return false;
  g->below = rwi_gl_texture(gl, GL_LINEAR);
  /* Our pixels have blue first, in textures as well. */
  gl->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_R, GL_BLUE);
  gl->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_B, GL_RED);
  return true;
}

static void close_context(rwi_gpu *g) {
  rwi_gl_close(&g->context); /* with everything in it */
  rwi_chain_close(&g->chain);
  g->out = (rwi_picture){0u, 0u, 0, 0};
}

static rw_rect part_of(const rw_canvas *cv) {
  return (rw_rect){cv->clip_x0, cv->clip_y0, cv->clip_x1 - cv->clip_x0, cv->clip_y1 - cv->clip_y0};
}

static uint32_t *first_pixel(const rw_canvas *cv) {
  int x0, x1;
  uint32_t *row = rw_canvas_row(cv, cv->clip_y0, &x0, &x1);
  return row + x0;
}

bool rwi_gpu_run(rwi_gpu **gpu, const rw_effect *effect, const rw_canvas *out,
                 const rw_canvas *below, rw_rect r, const void *data, size_t size) {
  rwi_gpu *g = *gpu ? *gpu : (*gpu = rwi_alloc(sizeof(*g)));
  const rwi_gl_api *gl = &g->gl;
  rwi_chain_run run = {.effect = effect,
                       .data = data,
                       .size = size,
                       .rect = r,
                       .scale = out->scale,
                       .below_rect = part_of(below),
                       .out = &g->out,
                       .out_rect = part_of(out),
                       .blue_first = true};
  if (g->failures >= ATTEMPTS)
    return false;
  if (!g->context.context && !open_context(g)) {
    close_context(g);
    g->failures = ATTEMPTS;
    return false;
  }
  if (rwi_gl_enter(&g->context)) {
    const rw_rect from = run.below_rect, to = run.out_rect;
    run.below = g->below;
    gl->ActiveTexture(GL_TEXTURE0);
    if (rwi_picture_resize(gl, &g->out, to.w, to.h)) {
      gl->BindTexture(GL_TEXTURE_2D, g->below);
      gl->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, from.w, from.h, 0, GL_RGBA, GL_UNSIGNED_BYTE,
                     first_pixel(below));
      if (!rwi_chain_draw(&g->chain, gl, &run))
        return false; /* only this effect */
      gl->ReadPixels(0, 0, to.w, to.h, GL_RGBA, GL_UNSIGNED_BYTE, first_pixel(out));
      if (rwi_gl_ok(gl))
        return true;
    }
  }
  close_context(g);
  ++g->failures;
  return false;
}

void rwi_gpu_close(rwi_gpu *gpu) {
  if (!gpu)
    return;
  close_context(gpu);
  free(gpu);
}
