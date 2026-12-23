/* The OpenGL component: draws into a texture, which the GPU shows (see display.h) or which is
 * copied to memory. */
#include "display.h"

#include "../core/internal.h"

#include <stdlib.h>
#include <string.h>

enum {
  GL_COLOR_BUFFER_BIT = 0x4000,
  GL_SCISSOR_TEST = 0x0c11,
  GL_UNSIGNED_BYTE = 0x1401,
  GL_RGBA = 0x1908,
  GL_EXTENSIONS = 0x1f03,
  GL_NEAREST = 0x2600,
  GL_RGB8 = 0x8051,
  GL_RGBA8 = 0x8058,
  GL_BGRA = 0x80e1,
  GL_DEPTH_STENCIL_ATTACHMENT = 0x821a,
  GL_PIXEL_PACK_BUFFER = 0x88eb,
  GL_DEPTH24_STENCIL8 = 0x88f0,
  GL_READ_FRAMEBUFFER = 0x8ca8,
  GL_DRAW_FRAMEBUFFER = 0x8ca9,
  GL_COLOR_ATTACHMENT0 = 0x8ce0,
  GL_FRAMEBUFFER = 0x8d40,
  GL_RENDERBUFFER = 0x8d41,
  GL_MAX_SAMPLES = 0x8d57
};

/* Functions used, without their gl prefix. */
#define GL_FUNCTIONS(F)                                                                            \
  F(const char *, GetString, (unsigned))                                                           \
  F(void, GetIntegerv, (unsigned, int *))                                                          \
  F(void, GenRenderbuffers, (int, unsigned *))                                                     \
  F(void, BindRenderbuffer, (unsigned, unsigned))                                                  \
  F(void, RenderbufferStorageMultisample, (unsigned, int, unsigned, int, int))                     \
  F(void, GenTextures, (int, unsigned *))                                                          \
  F(void, DeleteTextures, (int, const unsigned *))                                                 \
  F(void, BindTexture, (unsigned, unsigned))                                                       \
  F(void, FramebufferTexture2D, (unsigned, unsigned, unsigned, unsigned, int))                     \
  F(void, GenFramebuffers, (int, unsigned *))                                                      \
  F(void, BindFramebuffer, (unsigned, unsigned))                                                   \
  F(void, FramebufferRenderbuffer, (unsigned, unsigned, unsigned, unsigned))                       \
  F(void, BlitFramebuffer, (int, int, int, int, int, int, int, int, unsigned, unsigned))           \
  F(void, Viewport, (int, int, int, int))                                                          \
  F(unsigned char, IsEnabled, (unsigned))                                                          \
  F(void, Enable, (unsigned))                                                                      \
  F(void, Disable, (unsigned))                                                                     \
  F(void, BindBuffer, (unsigned, unsigned))                                                        \
  F(void, ReadPixels, (int, int, int, int, unsigned, unsigned, void *))

typedef struct rwi_gl_scene {
  struct rwi_gl_scene *next; /* of all that are open */
  rwi_gl_context context;
#define F(type, name, args) type(*name) args;
  GL_FUNCTIONS(F)
#undef F
  int w, h, samples, max_samples;
  bool used;       /* its owner has drawn into it before */
  bool blue_first; /* can read pixels in the order that we need */

  /* What is drawn into: the texture, or if there are several samples, `color` first. */
  unsigned texture, texture_frame, color, color_frame, depth;
  uint64_t drawn; /* version + 1; 0 = nothing yet */
  void *image, *fence;
  uint64_t serial;

  /* The same in memory, if it is needed there */
  unsigned upright, upright_frame; /* with the first row at the top, and opaque */
  uint32_t *pixels;                /* NULL until then */
  uint64_t read;
} rwi_gl_scene;

static rwi_gl_scene *scenes;

/* ---- Context ---- */

static bool open_scene(rwi_gl_scene *g, void *display) {
  if (!rwi_gl_open(&g->context, display) || !rwi_gl_enter(&g->context))
    return false;
#define F(type, name, args)                                                                        \
  *(void **)&g->name = rwi_gl_function("gl" #name);                                                \
  if (!g->name)                                                                                    \
    return false;
  GL_FUNCTIONS(F)
#undef F
  g->GetIntegerv(GL_MAX_SAMPLES, &g->max_samples);
  g->blue_first =
      RWI_GL_DESKTOP || strstr(g->GetString(GL_EXTENSIONS), "GL_EXT_read_format_bgra") != NULL;
  g->GenRenderbuffers(1, &g->color);
  g->GenRenderbuffers(1, &g->depth);
  g->GenRenderbuffers(1, &g->upright);
  g->GenFramebuffers(1, &g->texture_frame);
  g->GenFramebuffers(1, &g->color_frame);
  g->GenFramebuffers(1, &g->upright_frame);
  return true;
}

/* What does not go away with the context. */
static void drop_picture(rwi_gl_scene *g) {
  rwi_gl_wait(&g->context, g->fence);
  rwi_gl_image_free(&g->context, g->image);
  free(g->pixels);
  g->image = g->fence = NULL;
  g->pixels = NULL;
  g->drawn = g->read = 0u;
}

static void close_scene(rwi_gl_scene *g) {
  rwi_gl_scene *next = g->next;
  drop_picture(g);
  rwi_gl_close(&g->context);
  memset(g, 0, sizeof(*g));
  g->next = next;
}

void rwi_scenes_close(const void *display) {
  for (rwi_gl_scene *g = scenes; g; g = g->next) {
    if (g->context.display == display)
      close_scene(g);
  }
}

/* Makes the context current, and a new one if there is none yet, it was lost, or the window needs
 * one of another kind. */
static bool enter(rw_gl *gl, void *display) {
  rwi_gl_scene *g = gl->scene;
  if (gl->failed)
    return false;
  if (!g) {
    g = gl->scene = rwi_alloc(sizeof(*g));
    g->next = scenes;
    scenes = g;
  }
  if (g->context.context && (!display || g->context.display == display) &&
      rwi_gl_enter(&g->context))
    return true;
  close_scene(g);
  if (open_scene(g, display))
    return true;
  close_scene(g);
  gl->failed = !display; /* else it may work without the window */
  return false;
}

/* ---- Drawing ---- */

static void attach(rwi_gl_scene *g, unsigned point, unsigned buffer, unsigned format, int samples) {
  g->BindRenderbuffer(GL_RENDERBUFFER, buffer);
  g->RenderbufferStorageMultisample(GL_RENDERBUFFER, samples, format, g->w, g->h);
  g->FramebufferRenderbuffer(GL_FRAMEBUFFER, point, GL_RENDERBUFFER, buffer);
}

static unsigned drawn_into(const rwi_gl_scene *g) {
  return g->samples > 0 ? g->color_frame : g->texture_frame;
}

static void resize(rwi_gl_scene *g, int w, int h, int samples, bool share) {
  static uint64_t last;
  drop_picture(g);
  g->w = w;
  g->h = h;
  g->samples = samples;
  if (g->texture)
    g->DeleteTextures(1, &g->texture);
  g->GenTextures(1, &g->texture);
  g->BindTexture(RWI_GL_TEXTURE, g->texture);
  g->image = rwi_gl_image(&g->context, g->texture, w, h, share);
  g->serial = ++last;
  g->BindTexture(RWI_GL_TEXTURE, 0u);
  g->BindFramebuffer(GL_FRAMEBUFFER, g->texture_frame);
  g->FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, RWI_GL_TEXTURE, g->texture, 0);
  g->BindFramebuffer(GL_FRAMEBUFFER, drawn_into(g));
  if (samples > 0)
    attach(g, GL_COLOR_ATTACHMENT0, g->color, GL_RGBA8, samples);
  attach(g, GL_DEPTH_STENCIL_ATTACHMENT, g->depth, GL_DEPTH24_STENCIL8, samples);
}

/* From one framebuffer to another, upside down if `turn`. */
static void copy(rwi_gl_scene *g, unsigned from, unsigned to, bool turn) {
  const int w = g->w, h = g->h;
  unsigned char scissor = g->IsEnabled(GL_SCISSOR_TEST); /* would cut off the copy as well */
  g->Disable(GL_SCISSOR_TEST);
  g->BindFramebuffer(GL_READ_FRAMEBUFFER, from);
  g->BindFramebuffer(GL_DRAW_FRAMEBUFFER, to);
  g->BlitFramebuffer(0, 0, w, h, 0, turn ? h : 0, w, turn ? 0 : h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
  if (scissor)
    g->Enable(GL_SCISSOR_TEST);
}

/* Brings the texture up to date. The context is current after that only if there was something to
 * do. */
static bool draw(rw_gl *gl, const rw_ui *ui, int w, int h) {
  rwi_gl_scene *g = gl->scene;
  const bool share = ui->gl_display != NULL;
  rw_gl_frame frame = {w, h, ui->scale, false, 0u, rwi_gl_function};
  int samples;

  if (g && g->context.context &&
      (!share || (g->context.display == ui->gl_display && g->image != NULL)) && g->w == w &&
      g->h == h && g->drawn == gl->version + 1u)
    return true;
  if (!enter(gl, ui->gl_display))
    return false;
  g = gl->scene;
  samples = rwi_clamp(gl->samples, 0, g->max_samples);
  if (g->w != w || g->h != h || g->samples != samples || (share && !g->image))
    resize(g, w, h, samples, share);
  frame.fresh = !g->used;
  frame.framebuffer = drawn_into(g);
  g->used = true;
  g->BindFramebuffer(GL_FRAMEBUFFER, frame.framebuffer);
  g->Viewport(0, 0, w, h);
  gl->draw(&frame, gl->user);
  if (g->samples > 0)
    copy(g, g->color_frame, g->texture_frame, false);
  g->drawn = gl->version + 1u;
  if (share) {
    rwi_gl_wait(&g->context, g->fence); /* if nobody has shown the last one */
    g->fence = rwi_gl_fence(&g->context);
  }
  return true;
}

bool rwi_scene_draw(rw_gl *gl, const rw_ui *ui, int w, int h, rwi_scene_picture *out) {
  rwi_gl_scene *g;
  if (!draw(gl, ui, w, h) || !gl->scene->image)
    return false;
  g = gl->scene;
  *out = (rwi_scene_picture){g->image, g->fence, g->serial};
  g->fence = NULL;
  return true;
}

/* ---- In memory ---- */

static void swap_red_and_blue(uint32_t *pixels, size_t count) {
  for (size_t i = 0u; i < count; ++i) {
    uint32_t c = pixels[i];
    pixels[i] = (c & 0xff00ff00u) | (c & 0xffu) << 16 | (c >> 16 & 0xffu);
  }
}

/* The GPU does as much of it as it can: every step that touches all pixels here takes milliseconds
 * if there are many. */
static bool read_back(rwi_gl_scene *g) {
  size_t count = (size_t)g->w * (size_t)g->h;
  if (g->pixels && g->read == g->drawn)
    return true;
  if (!rwi_gl_enter(&g->context))
    return false;
  if (!g->pixels) {
    g->pixels = rwi_alloc(count * sizeof(*g->pixels));
    g->BindFramebuffer(GL_FRAMEBUFFER, g->upright_frame);
    attach(g, GL_COLOR_ATTACHMENT0, g->upright, GL_RGB8, 0);
  }
  copy(g, g->texture_frame, g->upright_frame, true);
  g->BindFramebuffer(GL_READ_FRAMEBUFFER, g->upright_frame);
  g->BindBuffer(GL_PIXEL_PACK_BUFFER, 0u);
  g->ReadPixels(0, 0, g->w, g->h, g->blue_first ? GL_BGRA : GL_RGBA, GL_UNSIGNED_BYTE, g->pixels);
  if (!g->blue_first)
    swap_red_and_blue(g->pixels, count);
  g->read = g->drawn;
  return true;
}

/* Drawing only now means once per picture, however often the view runs, and not at all while it is
 * out of sight. */
static void paint_scene(rw_canvas *cv, rw_rect r, const void *data) {
  static const char message[] = "OpenGL is not available";
  const rwi_scene *s = data;
  const rw_theme *t = &s->ui->theme;
  const uint32_t opacity = s->color >> 24;
  if (draw(s->gl, s->ui, r.w * cv->scale, r.h * cv->scale) && read_back(s->gl->scene)) {
    const rwi_gl_scene *g = s->gl->scene;
    rw_image image = {g->pixels, g->w, g->h, 0u};
    if (opacity == 255u)
      rw_canvas_image(cv, r, &image);
    else
      rw_canvas_image_part(cv, r, &image, (rw_rect){0, 0, g->w, g->h}, opacity << 24 | 0xffffffu);
  } else {
    rw_canvas_rrect(cv, r, 0, t->tone[RW_TONE_NEUTRAL].bg, t->line);
    rw_canvas_text(cv, r.x + 8, r.y + (r.h - RW_LINE_H) / 2, message, sizeof(message) - 1u, 1,
                   t->text_muted);
  }
}

/* ---- Component ---- */

void rw_gl_changed(rw_gl *gl) { ++gl->version; }

rw_interaction rw_gl_show(rw_ui *ui, const char *id, rw_gl *gl, int w, int h, unsigned flags) {
  rw_rect r = rw_layout(ui, w, h);
  rw_interaction it = rw_interact(ui, rw_make_id(ui, id), r, flags);
  ui->display_functions = &rwi_display_gpu;
  rwi_draw_scene(ui, r, paint_scene, gl, gl->version);
  if (it.focus_ring)
    rw_draw_panel(ui, r, 0, 0u, rw_get_theme(ui)->text);
  return it;
}

void rw_gl_free(rw_gl *gl) {
  if (gl->scene) {
    rwi_gl_scene **at = &scenes;
    while (*at != gl->scene)
      at = &(*at)->next;
    *at = gl->scene->next;
    close_scene(gl->scene);
  }
  free(gl->scene);
  gl->scene = NULL;
  gl->failed = false;
  ++gl->version;
}
