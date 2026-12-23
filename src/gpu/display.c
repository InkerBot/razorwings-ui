/* Shows the window with the GPU: scenes, and above them the picture that the CPU has painted. */
#include "display.h"

#include "../core/internal.h"

#include <stdlib.h>
#include <string.h>

/* The screen sets the pace of an animation, with rwi_gl_swap or with what the system says. This is
 * only the limit for the case that nothing makes us wait. */
#define PACED_GAP_MS 4

enum {
  GL_ONE = 1,
  GL_TRIANGLE_STRIP = 5,
  GL_ONE_MINUS_SRC_ALPHA = 0x0303,
  GL_BLEND = 0x0be2,
  GL_SCISSOR_TEST = 0x0c11,
  GL_UNPACK_ROW_LENGTH = 0x0cf2,
  GL_UNSIGNED_BYTE = 0x1401,
  GL_RED = 0x1903,
  GL_BLUE = 0x1905,
  GL_RGBA = 0x1908,
  GL_VENDOR = 0x1f00,
  GL_RENDERER = 0x1f01,
  GL_NEAREST = 0x2600,
  GL_TEXTURE_MAG_FILTER = 0x2800,
  GL_TEXTURE_MIN_FILTER = 0x2801,
  GL_COLOR_BUFFER_BIT = 0x4000,
  GL_RGBA8 = 0x8058,
  GL_FRAGMENT_SHADER = 0x8b30,
  GL_VERTEX_SHADER = 0x8b31,
  GL_LINK_STATUS = 0x8b82,
  GL_COLOR_ATTACHMENT0 = 0x8ce0,
  GL_FRAMEBUFFER = 0x8d40,
  GL_TEXTURE_SWIZZLE_R = 0x8e42,
  GL_TEXTURE_SWIZZLE_B = 0x8e44
};

/* Functions used, without their gl prefix. */
#define GL_FUNCTIONS(F)                                                                            \
  F(const char *, GetString, (unsigned))                                                           \
  F(unsigned, GetError, (void))                                                                    \
  F(void, Flush, (void))                                                                           \
  F(void, Finish, (void))                                                                          \
  F(unsigned, CreateShader, (unsigned))                                                            \
  F(void, ShaderSource, (unsigned, int, const char *const *, const int *))                         \
  F(void, CompileShader, (unsigned))                                                               \
  F(unsigned, CreateProgram, (void))                                                               \
  F(void, AttachShader, (unsigned, unsigned))                                                      \
  F(void, LinkProgram, (unsigned))                                                                 \
  F(void, GetProgramiv, (unsigned, unsigned, int *))                                               \
  F(void, UseProgram, (unsigned))                                                                  \
  F(int, GetUniformLocation, (unsigned, const char *))                                             \
  F(void, Uniform1f, (int, float))                                                                 \
  F(void, Uniform4f, (int, float, float, float, float))                                            \
  F(void, GenTextures, (int, unsigned *))                                                          \
  F(void, DeleteTextures, (int, const unsigned *))                                                 \
  F(void, BindTexture, (unsigned, unsigned))                                                       \
  F(void, TexParameteri, (unsigned, unsigned, int))                                                \
  F(void, TexImage2D, (unsigned, int, int, int, int, int, unsigned, unsigned, const void *))       \
  F(void, TexSubImage2D, (unsigned, int, int, int, int, int, unsigned, unsigned, const void *))    \
  F(void, PixelStorei, (unsigned, int))                                                            \
  F(void, GenFramebuffers, (int, unsigned *))                                                      \
  F(void, BindFramebuffer, (unsigned, unsigned))                                                   \
  F(void, FramebufferTexture2D, (unsigned, unsigned, unsigned, unsigned, int))                     \
  F(void, Viewport, (int, int, int, int))                                                          \
  F(void, Scissor, (int, int, int, int))                                                           \
  F(void, Enable, (unsigned))                                                                      \
  F(void, Disable, (unsigned))                                                                     \
  F(void, BlendFunc, (unsigned, unsigned))                                                         \
  F(void, Clear, (unsigned))                                                                       \
  F(void, DrawArrays, (unsigned, int, int))

typedef struct target {
  unsigned texture, frame;
  void *image;
} target;

typedef struct shown { /* a scene as a texture of our context */
  uint64_t serial;
  unsigned texture;
  bool used;
} shown;

struct rwi_display {
  rw_ui *ui;
  rwi_gl_context context;
  bool on_window;
#define F(type, name, args) type(*name) args;
  GL_FUNCTIONS(F)
#undef F
  bool waits;                  /* until a target is finished */
  int corners, solid;          /* parameters of the shader */
  unsigned picture;            /* what the CPU has painted */
  int w, h;                    /* its size */
  target targets[RWI_TARGETS]; /* if there is no window */
  RWI_ARRAY(shown) shown;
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

/* corners: where the first and the last pixel of the texture go; solid: 1 if its opacity does not
 * count. */
static const char *const shaders[2] = {
    "#version 300 es\n"
    "uniform vec4 corners;\n"
    "out highp vec2 at;\n"
    "void main() {\n"
    "  at = vec2(gl_VertexID & 1, gl_VertexID >> 1);\n"
    "  gl_Position = vec4(mix(corners.xy, corners.zw, at), 0, 1);\n"
    "}\n",
    "#version 300 es\n"
    "precision mediump float;\n"
    "uniform " SAMPLER " picture;\n"
    "uniform float solid;\n"
    "in highp vec2 at;\n"
    "out vec4 color;\n"
    "void main() {\n"
    "  color = texture(picture, at * " SIZE ");\n"
    "  color.a = max(color.a, solid);\n"
    "}\n"};

static bool link(rwi_display *d) {
  unsigned id = d->CreateProgram();
  int ok = 0;
  for (int i = 0; i < 2; ++i) {
    unsigned shader = d->CreateShader(i == 0 ? GL_VERTEX_SHADER : GL_FRAGMENT_SHADER);
    d->ShaderSource(shader, 1, &shaders[i], NULL);
    d->CompileShader(shader);
    d->AttachShader(id, shader);
  }
  d->LinkProgram(id);
  d->GetProgramiv(id, GL_LINK_STATUS, &ok);
  d->UseProgram(id);
  d->corners = d->GetUniformLocation(id, "corners");
  d->solid = d->GetUniformLocation(id, "solid");
  return ok != 0;
}

static bool open_context(rwi_display *d, const rwi_native *native) {
  const char *env = getenv("RW_UI_GPU"); /* 0: never, 1: even if it is software */
  void *display = NULL;
  if (!d->ui->gpu_wanted || (env && env[0] == '0'))
    return false;
  if (native->device && !(display = rwi_gl_display_of(native->device)))
    return false;
  if (!(d->on_window
            ? rwi_gl_open_window(&d->context, native->x11_display, native->window, native->visual)
            : rwi_gl_open(&d->context, display)) ||
      !rwi_gl_enter(&d->context))
    return false;
#define F(type, name, args)                                                                        \
  *(void **)&d->name = rwi_gl_function("gl" #name);                                                \
  if (!d->name)                                                                                    \
    return false;
  GL_FUNCTIONS(F)
#undef F
  if ((!env && rwi_gl_is_software(d->GetString(GL_RENDERER))) || !link(d))
    return false;
  d->waits = strstr(d->GetString(GL_VENDOR), "NVIDIA") != NULL;
  d->BlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
  return true;
}

static void close_display(rwi_display *d) {
  if (d->context.display)
    rwi_scenes_close(d->context.display);
  for (int i = 0; i < RWI_TARGETS; ++i)
    rwi_gl_image_free(&d->context, d->targets[i].image);
  if (d->on_window)
    rwi_gl_close_window(&d->context);
  else
    rwi_gl_close(&d->context);
  d->ui->holes = false;
  d->ui->gl_display = NULL;
  d->ui->shown_valid = false; /* paint everything again */
  d->ui->frame_gap = RWI_FRAME_MS;
  free(d->shown.at);
  free(d);
}

static rwi_display *open_display(rw_ui *ui, const rwi_native *native) {
  rwi_display *d = rwi_alloc(sizeof(*d));
  d->ui = ui;
  d->on_window = native->window != 0u;
  if (!open_context(d, native)) {
    close_display(d);
    return NULL;
  }
  ui->holes = true;
  ui->gl_display = d->context.display;
  ui->shown_valid = false;
  ui->frame_gap = PACED_GAP_MS;
  return d;
}

/* ---- Textures ---- */

/* A new one, which is bound then. */
static unsigned new_texture(rwi_display *d) {
  unsigned id;
  d->GenTextures(1, &id);
  d->BindTexture(RWI_GL_TEXTURE, id);
  return id;
}

/* After it has got its memory: some drivers forget it when a texture becomes an image. */
static void set_filter(rwi_display *d) {
  d->TexParameteri(RWI_GL_TEXTURE, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
  d->TexParameteri(RWI_GL_TEXTURE, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
}

static bool export_target(rwi_display *d, int index, int w, int h, rwi_dmabuf *out) {
  target *t = &d->targets[index];
  if (!rwi_gl_enter(&d->context))
    return false;
  rwi_gl_image_free(&d->context, t->image);
  if (t->texture)
    d->DeleteTextures(1, &t->texture);
  else
    d->GenFramebuffers(1, &t->frame);
  t->texture = new_texture(d);
  t->image = rwi_gl_image(&d->context, t->texture, w, h, true);
  d->BindFramebuffer(GL_FRAMEBUFFER, t->frame);
  d->FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, RWI_GL_TEXTURE, t->texture, 0);
  out->w = w;
  out->h = h;
  return t->image && rwi_gl_export(&d->context, t->image, out);
}

/* Copies what has changed to the GPU. */
static void upload(rwi_display *d, const uint32_t *pixels, int w, int h, const rw_rect *dirty,
                   int count) {
  const rw_rect all = {0, 0, w, h};
  if (d->w != w || d->h != h) {
    if (d->picture)
      d->DeleteTextures(1, &d->picture);
    d->picture = new_texture(d);
    d->TexImage2D(RWI_GL_TEXTURE, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    set_filter(d);
    /* Our pixels have blue first, in textures as well. */
    d->TexParameteri(RWI_GL_TEXTURE, GL_TEXTURE_SWIZZLE_R, GL_BLUE);
    d->TexParameteri(RWI_GL_TEXTURE, GL_TEXTURE_SWIZZLE_B, GL_RED);
    d->w = w;
    d->h = h;
    dirty = &all;
    count = 1;
  }
  d->BindTexture(RWI_GL_TEXTURE, d->picture);
  d->PixelStorei(GL_UNPACK_ROW_LENGTH, w);
  for (int i = 0; i < count; ++i) {
    const rw_rect r = dirty[i];
    d->TexSubImage2D(RWI_GL_TEXTURE, 0, r.x, r.y, r.w, r.h, GL_RGBA, GL_UNSIGNED_BYTE,
                     pixels + (size_t)r.y * (size_t)w + r.x);
  }
}

/* Binds the texture that shows the image of a scene. */
static bool bind_scene(rwi_display *d, const rwi_scene_picture *p) {
  shown s = {p->serial, 0u, true};
  for (int i = 0; i < d->shown.count; ++i) {
    if (d->shown.at[i].serial == p->serial) {
      d->shown.at[i].used = true;
      d->BindTexture(RWI_GL_TEXTURE, d->shown.at[i].texture);
      return true;
    }
  }
  s.texture = new_texture(d);
  *RWI_PUSH(d->shown) = s;
  if (!rwi_gl_use_image(p->image))
    return false;
  set_filter(d);
  return true;
}

/* Forgets the scenes that are gone. */
static void sweep(rwi_display *d) {
  int kept = 0;
  for (int i = 0; i < d->shown.count; ++i) {
    if (d->shown.at[i].used) {
      d->shown.at[kept] = d->shown.at[i];
      d->shown.at[kept++].used = false;
    } else {
      d->DeleteTextures(1, &d->shown.at[i].texture);
    }
  }
  d->shown.count = kept;
}

/* ---- Drawing ---- */

/* `r` in pixels of the window. The first row of the texture is at the top or at the bottom. Windows
 * of OpenGL start at the bottom, our targets at the top. */
static void put(rwi_display *d, rw_rect r, bool top_first, bool solid) {
  const float up = d->on_window ? 1.0f : -1.0f, w = (float)d->w, h = (float)d->h;
  const float x0 = 2.0f * (float)r.x / w - 1.0f, x1 = 2.0f * (float)(r.x + r.w) / w - 1.0f;
  const float top = up * (1.0f - 2.0f * (float)r.y / h);
  const float bottom = up * (1.0f - 2.0f * (float)(r.y + r.h) / h);
  d->Uniform4f(d->corners, x0, top_first ? top : bottom, x1, top_first ? bottom : top);
  d->Uniform1f(d->solid, solid ? 1.0f : 0.0f);
  d->DrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

/* Draws a scene in its context, if it has changed, and puts it into the window. One after the
 * other: if a scene is shown in two sizes, it has the picture of the first one no longer when the
 * second is there. */
static bool show_scene(rwi_display *d, const rwi_cmd *c, int bottom) {
  const rw_ui *ui = d->ui;
  const rw_rect r = {c->rect.x * ui->scale, c->rect.y * ui->scale, c->rect.w * ui->scale,
                     c->rect.h * ui->scale};
  const rw_rect clip = rwi_physical(ui, c->clip);
  rwi_scene_picture p;
  rwi_scene s;
  memcpy(&s, ui->data.at + c->data + sizeof(rwi_custom), sizeof(s));
  if (!rwi_scene_draw(s.gl, ui, r.w, r.h, &p) || !rwi_gl_enter(&d->context))
    return false;
  rwi_gl_wait(&d->context, p.fence);
  if (!bind_scene(d, &p))
    return false;
  d->Scissor(clip.x, d->on_window ? bottom + d->h - clip.y - clip.h : clip.y, clip.w, clip.h);
  put(d, r, false, true);
  return true;
}

static bool draw(rwi_display *d, int index, const uint32_t *pixels, int w, int h,
                 const rw_rect *dirty, int dirty_count) {
  int bottom = 0;
  bool ok;

  if (!rwi_gl_enter(&d->context))
    return false;
  if (d->on_window) /* it may have another size already; then what we have is at its top */
    bottom = rwi_gl_window_height(&d->context) - h;
  upload(d, pixels, w, h, dirty, dirty_count);
  d->BindFramebuffer(GL_FRAMEBUFFER, d->on_window ? 0u : d->targets[index].frame);
  d->Viewport(0, bottom, w, h);
  d->Clear(GL_COLOR_BUFFER_BIT);
  d->Enable(GL_SCISSOR_TEST);
  for (int i = 0; i < d->ui->order.count; ++i) {
    const rwi_cmd *c = &d->ui->cmds.at[d->ui->order.at[i]];
    if (rwi_is_hole(d->ui, c) && !show_scene(d, c, bottom))
      return false;
  }
  d->Disable(GL_SCISSOR_TEST);
  d->Enable(GL_BLEND);
  d->BindTexture(RWI_GL_TEXTURE, d->picture);
  put(d, (rw_rect){0, 0, w, h}, true, false);
  d->Disable(GL_BLEND);
  sweep(d);
  ok = d->GetError() == 0u;
  if (d->on_window)
    return rwi_gl_swap(&d->context) && ok;
  if (d->waits) /* the driver does not let others wait by themselves */
    d->Finish();
  else
    d->Flush();
  return ok;
}

const rwi_display_functions rwi_display_gpu = {open_display, close_display, export_target, draw};
