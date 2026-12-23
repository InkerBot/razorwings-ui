/* Runs the shaders of effects with OpenGL ES 3.0. */
#include "gl.h"
#include "gpu.h"

#include "../core/internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ATTEMPTS 2 /* a context can get lost once; after that it is left to the CPU */
#define DATA_FLOATS 64

enum {
  GL_TRIANGLES = 4,
  GL_TEXTURE_2D = 0x0de1,
  GL_UNSIGNED_BYTE = 0x1401,
  GL_RED = 0x1903,
  GL_BLUE = 0x1905,
  GL_RGBA = 0x1908,
  GL_RENDERER = 0x1f01,
  GL_LINEAR = 0x2601,
  GL_TEXTURE_MAG_FILTER = 0x2800,
  GL_TEXTURE_MIN_FILTER = 0x2801,
  GL_TEXTURE_WRAP_S = 0x2802,
  GL_TEXTURE_WRAP_T = 0x2803,
  GL_RGBA8 = 0x8058,
  GL_CLAMP_TO_EDGE = 0x812f,
  GL_TEXTURE0 = 0x84c0,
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
  F(const unsigned char *, GetString, (unsigned))                                                  \
  F(unsigned, GetError, (void))                                                                    \
  F(unsigned, CreateShader, (unsigned))                                                            \
  F(void, ShaderSource, (unsigned, int, const char *const *, const int *))                         \
  F(void, CompileShader, (unsigned))                                                               \
  F(void, GetShaderInfoLog, (unsigned, int, int *, char *))                                        \
  F(void, DeleteShader, (unsigned))                                                                \
  F(unsigned, CreateProgram, (void))                                                               \
  F(void, AttachShader, (unsigned, unsigned))                                                      \
  F(void, LinkProgram, (unsigned))                                                                 \
  F(void, GetProgramiv, (unsigned, unsigned, int *))                                               \
  F(void, UseProgram, (unsigned))                                                                  \
  F(int, GetUniformLocation, (unsigned, const char *))                                             \
  F(void, Uniform1i, (int, int))                                                                   \
  F(void, Uniform1f, (int, float))                                                                 \
  F(void, Uniform2f, (int, float, float))                                                          \
  F(void, Uniform3f, (int, float, float, float))                                                   \
  F(void, Uniform4f, (int, float, float, float, float))                                            \
  F(void, Uniform4fv, (int, int, const float *))                                                   \
  F(void, GenTextures, (int, unsigned *))                                                          \
  F(void, ActiveTexture, (unsigned))                                                               \
  F(void, BindTexture, (unsigned, unsigned))                                                       \
  F(void, TexParameteri, (unsigned, unsigned, int))                                                \
  F(void, TexImage2D, (unsigned, int, int, int, int, int, unsigned, unsigned, const void *))       \
  F(void, GenFramebuffers, (int, unsigned *))                                                      \
  F(void, BindFramebuffer, (unsigned, unsigned))                                                   \
  F(void, FramebufferTexture2D, (unsigned, unsigned, unsigned, unsigned, int))                     \
  F(void, Viewport, (int, int, int, int))                                                          \
  F(void, DrawArrays, (unsigned, int, int))                                                        \
  F(void, ReadPixels, (int, int, int, int, unsigned, unsigned, void *))

typedef struct program {
  const char *code;
  unsigned id; /* 0 = does not compile */
} program;

typedef struct target {
  unsigned texture, frame;
} target;

struct rwi_gpu {
  rwi_gl_context context;
  int failures;
#define F(type, name, args) type(*name) args;
  GL_FUNCTIONS(F)
#undef F
  RWI_ARRAY(program) programs;
  target targets[RW_EFFECT_SHADERS + 1]; /* the picture below, and what the shaders make of it */
};

/* ---- Shaders ---- */

static const char vertex_code[] = "#version 300 es\n"
                                  "void main() { gl_Position = vec4(gl_VertexID == 1 ? 3 : -1, "
                                  "gl_VertexID == 2 ? 3 : -1, 0, 1); }";

/* rw_from: corner and size of the picture below; rw_size: that of the previous result, in pixels of
 * the window; rw_to: corner of what is painted, and how large its pixels are. */
static const char before_code[] =
    "#version 300 es\n"
    "precision highp float;\n"
    "uniform sampler2D rw_below, rw_previous;\n"
    "uniform vec4 rw_from, rect, data[16];\n"
    "uniform vec3 rw_to;\n"
    "uniform vec2 rw_size;\n"
    "uniform float scale;\n"
    "out vec4 rw_color;\n"
    "vec4 below(vec2 at) { return texture(rw_below, (at - rw_from.xy) / rw_from.zw); }\n"
    "vec4 previous(vec2 at) { return texture(rw_previous, (at - rw_from.xy) / rw_size); }\n"
    "#line 1\n";
static const char after_code[] =
    "\nvoid main() { rw_color = effect(rw_to.xy + gl_FragCoord.xy * rw_to.z).bgra; }\n";

static unsigned link(rwi_gpu *g, const char *code) {
  const char *fragment[3] = {before_code, code, after_code}, *vertex = vertex_code;
  unsigned id = g->CreateProgram(), vs = g->CreateShader(GL_VERTEX_SHADER);
  unsigned fs = g->CreateShader(GL_FRAGMENT_SHADER);
  char log[1024] = "";
  int ok = 0;
  g->ShaderSource(vs, 1, &vertex, NULL);
  g->CompileShader(vs);
  g->ShaderSource(fs, 3, fragment, NULL);
  g->CompileShader(fs);
  g->AttachShader(id, vs);
  g->AttachShader(id, fs);
  g->LinkProgram(id);
  g->GetProgramiv(id, GL_LINK_STATUS, &ok);
  if (!ok) {
    g->GetShaderInfoLog(fs, sizeof(log), NULL, log);
    fprintf(stderr, "RazorWings-UI: shader of an effect: %s\n", log);
    id = 0u;
  }
  g->DeleteShader(vs);
  g->DeleteShader(fs);
  return id;
}

static unsigned program_of(rwi_gpu *g, const char *code) {
  program p = {code, 0u};
  for (int i = 0; i < g->programs.count; ++i) {
    if (g->programs.at[i].code == code)
      return g->programs.at[i].id;
  }
  p.id = link(g, code);
  *RWI_PUSH(g->programs) = p;
  return p.id;
}

/* ---- Context ---- */

bool rwi_gl_is_software(const char *renderer) {
  return !renderer || strstr(renderer, "llvmpipe") || strstr(renderer, "softpipe") ||
         strstr(renderer, "SwiftShader") || strstr(renderer, "Apple Software");
}

static bool open_context(rwi_gpu *g) {
  const char *env = getenv("RW_UI_GPU"); /* 0: never, 1: even if it is software */
  if ((env && env[0] == '0') || !rwi_gl_open(&g->context, NULL) || !rwi_gl_enter(&g->context))
    return false;
#define F(type, name, args)                                                                        \
  *(void **)&g->name = rwi_gl_function("gl" #name);                                                \
  if (!g->name)                                                                                    \
    return false;
  GL_FUNCTIONS(F)
#undef F
  if (!env && rwi_gl_is_software((const char *)g->GetString(GL_RENDERER)))
    return false;
  for (int i = 0; i <= RW_EFFECT_SHADERS; ++i) {
    target *t = &g->targets[i];
    g->GenTextures(1, &t->texture);
    g->BindTexture(GL_TEXTURE_2D, t->texture);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    /* Our pixels have blue first, in textures as well. */
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_R, GL_BLUE);
    g->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_B, GL_RED);
    g->GenFramebuffers(1, &t->frame);
    g->BindFramebuffer(GL_FRAMEBUFFER, t->frame);
    g->FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t->texture, 0);
  }
  return true;
}

/* ---- Running ---- */

static uint32_t *first_pixel(const rw_canvas *cv) {
  int x0, x1;
  uint32_t *row = rw_canvas_row(cv, cv->clip_y0, &x0, &x1);
  return row + x0;
}

static void set_texture(rwi_gpu *g, unsigned unit, unsigned texture) {
  g->ActiveTexture(GL_TEXTURE0 + unit);
  g->BindTexture(GL_TEXTURE_2D, texture);
}

/* Gives a texture its size, and pixels unless they are NULL. */
static void fill_texture(rwi_gpu *g, unsigned texture, int w, int h, const uint32_t *pixels) {
  set_texture(g, 0u, texture);
  g->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
}

static void run_shaders(rwi_gpu *g, const rw_effect *e, const unsigned *programs, int count,
                        const rw_canvas *out, const rw_canvas *below, rw_rect r,
                        const float *data) {
  const int x = below->clip_x0, y = below->clip_y0, w = below->clip_x1 - x, h = below->clip_y1 - y;
  const int out_w = out->clip_x1 - out->clip_x0, out_h = out->clip_y1 - out->clip_y0;
  int size_w = w, size_h = h; /* of the previous result, in pixels of the window */

  fill_texture(g, g->targets[0].texture, w, h, first_pixel(below));
  for (int i = 0; i < count; ++i) {
    const bool last = i == count - 1;
    const int shrink = last ? 1 : rwi_max(e->shaders[i].shrink, 1);
    const int to_w = last ? out_w : (w + shrink - 1) / shrink;
    const int to_h = last ? out_h : (h + shrink - 1) / shrink;
    const unsigned id = programs[i];
    const float s = (float)out->scale;
#define AT(name) g->GetUniformLocation(id, name)
    fill_texture(g, g->targets[i + 1].texture, to_w, to_h, NULL);
    set_texture(g, 0u, g->targets[0].texture);
    set_texture(g, 1u, g->targets[i].texture);
    g->UseProgram(id);
    g->Uniform1i(AT("rw_below"), 0);
    g->Uniform1i(AT("rw_previous"), 1);
    g->Uniform4f(AT("rw_from"), (float)x, (float)y, (float)w, (float)h);
    g->Uniform2f(AT("rw_size"), (float)size_w, (float)size_h);
    g->Uniform3f(AT("rw_to"), (float)(last ? out->clip_x0 : x), (float)(last ? out->clip_y0 : y),
                 (float)shrink);
    g->Uniform4f(AT("rect"), (float)r.x * s, (float)r.y * s, (float)r.w * s, (float)r.h * s);
    g->Uniform1f(AT("scale"), s);
    g->Uniform4fv(AT("data"), DATA_FLOATS / 4, data);
#undef AT
    g->BindFramebuffer(GL_FRAMEBUFFER, g->targets[i + 1].frame);
    g->Viewport(0, 0, to_w, to_h);
    g->DrawArrays(GL_TRIANGLES, 0, 3);
    size_w = to_w * shrink;
    size_h = to_h * shrink;
  }
  g->ReadPixels(0, 0, out_w, out_h, GL_RGBA, GL_UNSIGNED_BYTE, first_pixel(out));
}

static void close_context(rwi_gpu *g) {
  rwi_gl_close(&g->context); /* with everything in it */
  g->programs.count = 0;
}

bool rwi_gpu_run(rwi_gpu **gpu, const rw_effect *effect, const rw_canvas *out,
                 const rw_canvas *below, rw_rect r, const void *data, size_t size) {
  rwi_gpu *g = *gpu ? *gpu : (*gpu = rwi_alloc(sizeof(*g)));
  unsigned programs[RW_EFFECT_SHADERS];
  float values[DATA_FLOATS] = {0};
  int count = 0;

  if (size > sizeof(values)) {
    rwi_misuse("the data of an effect with shaders is too large");
    return false;
  }
  memcpy(values, data, size);
  if (g->failures >= ATTEMPTS)
    return false;
  if (!g->context.context && !open_context(g)) {
    close_context(g);
    g->failures = ATTEMPTS;
    return false;
  }
  if (rwi_gl_enter(&g->context)) {
    for (; count < RW_EFFECT_SHADERS && effect->shaders[count].code; ++count) {
      programs[count] = program_of(g, effect->shaders[count].code);
      if (!programs[count])
        return false; /* only this effect */
    }
    run_shaders(g, effect, programs, count, out, below, r, values);
    if (g->GetError() == 0u)
      return true;
  }
  close_context(g);
  ++g->failures;
  return false;
}

void rwi_gpu_close(rwi_gpu *gpu) {
  if (!gpu)
    return;
  close_context(gpu);
  free(gpu->programs.at);
  free(gpu);
}
