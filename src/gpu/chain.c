#include "chain.h"

#include <stdlib.h>
#include <string.h>

#define DATA_FLOATS 64

static const char vertex_code[] = "#version 300 es\n"
                                  "void main() { gl_Position = vec4(gl_VertexID == 1 ? 3 : -1, "
                                  "gl_VertexID == 2 ? 3 : -1, 0, 1); }";

/* rw_from: corner and size of the picture below; rw_size: that of the previous result, in pixels of
 * the window; rw_to: corner of what is painted, and how large its pixels are; rw_swap: 1 if blue
 * comes first. */
static const char before_code[] =
    "#version 300 es\n"
    "precision highp float;\n"
    "uniform sampler2D rw_below, rw_previous;\n"
    "uniform vec4 rw_from, rect, data[16];\n"
    "uniform vec3 rw_to;\n"
    "uniform vec2 rw_size;\n"
    "uniform float scale, rw_swap;\n"
    "out vec4 rw_color;\n"
    "vec4 below(vec2 at) { return texture(rw_below, (at - rw_from.xy) / rw_from.zw); }\n"
    "vec4 previous(vec2 at) { return texture(rw_previous, (at - rw_from.xy) / rw_size); }\n"
    "#line 1\n";
static const char after_code[] = "\nvoid main() {\n"
                                 "  rw_color = effect(rw_to.xy + gl_FragCoord.xy * rw_to.z);\n"
                                 "  if (rw_swap > 0.0) rw_color = rw_color.bgra;\n"
                                 "}\n";

static unsigned program_of(rwi_chain *c, const rwi_gl_api *gl, const char *code) {
  const char *parts[3] = {before_code, code, after_code};
  rwi_shader s = {code, 0u};
  for (int i = 0; i < c->shaders.count; ++i) {
    if (c->shaders.at[i].code == code)
      return c->shaders.at[i].program;
  }
  s.program = rwi_gl_link(gl, vertex_code, parts, 3, "shader of an effect");
  *RWI_PUSH(c->shaders) = s;
  return s.program;
}

static void set_texture(const rwi_gl_api *gl, unsigned unit, unsigned texture) {
  gl->ActiveTexture(GL_TEXTURE0 + unit);
  gl->BindTexture(GL_TEXTURE_2D, texture);
}

bool rwi_chain_draw(rwi_chain *c, const rwi_gl_api *gl, const rwi_chain_run *run) {
  const rw_effect *e = run->effect;
  const rw_rect from = run->below_rect, to = run->out_rect, r = run->rect;
  const float s = (float)run->scale;
  float data[DATA_FLOATS] = {0};
  unsigned programs[RW_EFFECT_SHADERS];
  unsigned previous = run->below;
  int count = 0, size_w = from.w, size_h = from.h; /* of the previous result, in window pixels */

  for (; count < RW_EFFECT_SHADERS && e->shaders[count].code; ++count) {
    if (!(programs[count] = program_of(c, gl, e->shaders[count].code)))
      return false;
  }
  if (count > 0 && run->size > sizeof(data)) {
    rwi_misuse("the data of an effect with shaders is too large");
    return false;
  }
  if (count == 0)
    return false;
  if (run->size > 0u)
    memcpy(data, run->data, run->size);

  for (int i = 0; i < count; ++i) {
    const bool last = i == count - 1;
    const int shrink = last ? 1 : rwi_max(e->shaders[i].shrink, 1);
    const int w = last ? to.w : (from.w + shrink - 1) / shrink;
    const int h = last ? to.h : (from.h + shrink - 1) / shrink;
    const rwi_picture *into = last ? run->out : &c->between[i];
    const unsigned id = programs[i];
#define AT(name) gl->GetUniformLocation(id, name)
    if (!last && !rwi_picture_resize(gl, &c->between[i], w, h)) /* binds textures as well */
      return false;
    set_texture(gl, 0u, run->below);
    set_texture(gl, 1u, previous);
    gl->UseProgram(id);
    gl->Uniform1i(AT("rw_below"), 0);
    gl->Uniform1i(AT("rw_previous"), 1);
    gl->Uniform4f(AT("rw_from"), (float)from.x, (float)from.y, (float)from.w, (float)from.h);
    gl->Uniform2f(AT("rw_size"), (float)size_w, (float)size_h);
    gl->Uniform3f(AT("rw_to"), (float)(last ? to.x : from.x), (float)(last ? to.y : from.y),
                  (float)shrink);
    gl->Uniform1f(AT("rw_swap"), last && run->blue_first ? 1.0f : 0.0f);
    gl->Uniform4f(AT("rect"), (float)r.x * s, (float)r.y * s, (float)r.w * s, (float)r.h * s);
    gl->Uniform1f(AT("scale"), s);
    gl->Uniform4fv(AT("data"), DATA_FLOATS / 4, data);
#undef AT
    gl->BindFramebuffer(GL_FRAMEBUFFER, into->frame);
    gl->Viewport(0, 0, w, h);
    gl->DrawArrays(GL_TRIANGLES, 0, 3);
    previous = into->texture;
    size_w = w * shrink;
    size_h = h * shrink;
  }
  return true;
}

void rwi_chain_rest(rwi_chain *c, const rwi_gl_api *gl) {
  for (int i = 0; i < RW_EFFECT_SHADERS; ++i)
    rwi_picture_free(gl, &c->between[i]);
}

void rwi_chain_close(rwi_chain *c) {
  free(c->shaders.at);
  memset(c, 0, sizeof(*c));
}
