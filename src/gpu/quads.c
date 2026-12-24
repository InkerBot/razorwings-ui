#include "quads.h"

#include <stdlib.h>
#include <string.h>

enum { UNIT_IMAGE, UNIT_GLYPHS, UNIT_SHAPES, UNIT_PIXELS, UNITS };

/* ---- Shaders ---- */

static const char vertex_code[] =
    "#version 300 es\n"
    "precision highp float;\n"
    "precision highp int;\n"
    "layout(location = 0) in ivec4 a_rect;\n"
    "layout(location = 1) in ivec4 a_source;\n"
    "layout(location = 2) in ivec4 a_clip;\n"
    "layout(location = 3) in vec4 a_color;\n"
    "layout(location = 4) in vec4 a_border;\n"
    "layout(location = 5) in ivec4 a_kind;\n"
    "uniform ivec4 view;\n"
    "flat out ivec4 rect, source, kind;\n"
    "flat out vec4 color, border;\n"
    "void main() {\n"
    "  ivec2 a = max(a_rect.xy, a_clip.xy), b = min(a_rect.xy + a_rect.zw, a_clip.zw);\n"
    "  vec2 at = vec2((gl_VertexID & 1) == 0 ? a.x : b.x, gl_VertexID < 2 ? a.y : b.y);\n"
    "  gl_Position = vec4((at - vec2(view.xy)) / vec2(view.zw) * 2.0 - 1.0, 0.0, 1.0);\n"
    "  rect = a_rect;\n"
    "  source = a_source;\n"
    "  kind = a_kind;\n"
    "  color = a_color.bgra;\n"
    "  border = a_border.bgra;\n"
    "}\n";

/* The kinds are those of rwi_quad_kind. */
static const char fragment_code[] =
    "#version 300 es\n"
    "precision highp float;\n"
    "precision highp int;\n"
    "uniform highp sampler2D image, glyphs, shapes, pixels;\n"
    "uniform ivec4 view;\n"
    "uniform float scale;\n"
    "uniform vec4 gradient[32];\n"
    "flat in ivec4 rect, source, kind;\n"
    "flat in vec4 color, border;\n"
    "out vec4 result;\n"
    "vec4 mixed(vec4 c, float a) { return vec4(c.rgb * a, a); }\n"
    /* How much of a pixel is covered whose middle is so many quarters inside. */
    "float covered(int quarters) { return clamp(float(quarters) * 0.25, 0.0, 1.0); }\n"
    "vec4 panel(ivec2 p) {\n"
    "  ivec2 edge = min(p, rect.zw - 1 - p);\n"
    "  float outer = 1.0, inner = min(edge.x, edge.y) < source.y ? 0.0 : 1.0;\n"
    "  if (max(edge.x, edge.y) < source.x) {\n"
    "    vec2 d = vec2((source.x - 1) * 4 + 2 - edge * 4);\n"
    "    int inside = source.x * 4 + 2 - int(sqrt(dot(d, d) + 0.5));\n"
    "    outer = covered(inside);\n"
    "    inner = covered(inside - source.z);\n"
    "  }\n"
    "  outer = (color.a == 1.0 ? outer : outer - inner) * border.a;\n"
    "  inner *= color.a;\n"
    "  return vec4(border.rgb * outer * (1.0 - inner) + color.rgb * inner,\n"
    "              1.0 - (1.0 - outer) * (1.0 - inner));\n"
    "}\n"
    "float boosted(float a) { return a + a * (1.0 - a) * float(kind.y) * (255.0 / 65536.0); }\n"
    "vec4 shape(ivec2 p) {\n"
    "  float a = source.x < 0 ? 1.0 : boosted(texelFetch(shapes, source.xy + p, 0).r);\n"
    "  vec4 c = color;\n"
    "  if (source.w != 0) {\n"
    "    vec4 g = gradient[source.z];\n"
    "    vec2 at = (vec2(rect.xy + p) + 0.5) / scale - g.xy;\n"
    "    float t = source.w == 1 ? dot(at, g.zw) : sqrt(dot(at, at) * g.z);\n"
    "    c = mix(color, border, floor(clamp(t, 0.0, 1.0) * 256.0 + 0.5) / 256.0);\n"
    "  }\n"
    "  return mixed(c, c.a * a);\n"
    "}\n"
    "vec4 picture(ivec2 p) {\n"
    "  vec4 c;\n"
    "  if (source.zw != rect.zw)\n"
    "    p = ivec2(uvec2(p) * uvec2(source.zw) / uvec2(rect.zw));\n"
    "  p += source.xy;\n"
    "  if (any(lessThan(p, ivec2(0))) || any(greaterThanEqual(p, textureSize(image, 0))))\n"
    "    return vec4(0.0);\n"
    "  c = texelFetch(image, p, 0);\n"
    "  return kind.y == 1 ? mixed(c, color.a) : mixed(c * color, c.a * color.a);\n"
    "}\n"
    "void main() {\n"
    "  ivec2 p = ivec2(gl_FragCoord.xy) + view.xy - rect.xy;\n"
    "  if (kind.x == 0)\n"
    "    result = mixed(color, color.a);\n"
    "  else if (kind.x == 1)\n"
    "    result = panel(p);\n"
    "  else if (kind.x == 2)\n"
    "    result = mixed(color, color.a * boosted(texelFetch(glyphs, source.xy + p / source.z, "
    "0).r));\n"
    "  else if (kind.x == 3)\n"
    "    result = shape(p);\n"
    "  else if (kind.x == 4)\n"
    "    result = picture(p);\n"
    "  else\n"
    "    result = texelFetch(pixels, source.xy + p, 0);\n"
    "}\n";

/* ---- Sheets ---- */

static void open_sheet(rwi_sheet *s, int bytes, int limit) {
  s->bytes = bytes;
  s->w = RWI_SHEET_W;
  s->limit = limit;
}

static size_t row_size(const rwi_sheet *s) { return (size_t)s->w * (size_t)s->bytes; }

/* The width stays, so that everything is where it was. */
static void grow(rwi_sheet *s, int h) {
  int room = s->h ? s->h : 128;
  uint8_t *memory;
  while (room < h)
    room *= 2;
  room = rwi_min(room, s->limit);
  memory = rwi_alloc(row_size(s) * (size_t)room);
  if (s->memory)
    memcpy(memory, s->memory, row_size(s) * (size_t)s->h);
  free(s->memory);
  s->memory = memory;
  s->h = room;
}

uint8_t *rwi_sheet_place(rwi_sheet *s, int w, int h, int *x, int *y) {
  const bool fits = s->x > 0 && s->x + w <= s->w && h <= s->row;
  /* What is much lower than the row wastes less in one of its own, as long as there is room. */
  if (!fits || (h * 2 + 8 < s->row && s->y + s->row + h <= s->limit)) {
    const int below = s->y + s->row;
    if (below + h > s->limit)
      return NULL;
    s->x = 0;
    s->y = below;
    s->row = rwi_min((h + 7) & ~7, s->limit - below);
  }
  if (s->y + s->row > s->h)
    grow(s, s->y + s->row);
  *x = s->x;
  *y = s->y;
  s->x += w;
  if (s->first == s->behind)
    s->first = s->behind = s->y;
  s->first = rwi_min(s->first, s->y);
  s->behind = rwi_max(s->behind, s->y + h);
  return s->memory + (size_t)*y * row_size(s) + (size_t)*x * (size_t)s->bytes;
}

void rwi_sheet_clear(rwi_sheet *s) {
  const int used = s->y + s->row;
  if (used > 0)
    memset(s->memory, 0, row_size(s) * (size_t)used);
  s->x = s->y = s->row = s->first = s->behind = 0;
}

/* Binds the texture, with everything in it. */
static void use_sheet(const rwi_gl_api *gl, rwi_sheet *s, unsigned unit) {
  const unsigned format = s->bytes == 1 ? GL_RED : GL_RGBA;
  gl->ActiveTexture(GL_TEXTURE0 + unit);
  if (!s->texture) {
    s->texture = rwi_gl_texture(gl, GL_NEAREST);
    if (s->bytes == 4) { /* our pixels have blue first */
      gl->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_R, GL_BLUE);
      gl->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_B, GL_RED);
    }
  }
  gl->BindTexture(GL_TEXTURE_2D, s->texture);
  if (s->texture_h != s->h) {
    gl->TexImage2D(GL_TEXTURE_2D, 0, s->bytes == 1 ? GL_R8 : GL_RGBA8, s->w, s->h, 0, format,
                   GL_UNSIGNED_BYTE, NULL);
    s->texture_h = s->h;
    s->first = 0;
    s->behind = s->y + s->row;
  }
  if (s->behind > s->first)
    gl->TexSubImage2D(GL_TEXTURE_2D, 0, 0, s->first, s->w, s->behind - s->first, format,
                      GL_UNSIGNED_BYTE, s->memory + (size_t)s->first * row_size(s));
  s->first = s->behind = 0;
}

/* ---- Quads ---- */

bool rwi_quads_open(rwi_quads *q, const rwi_gl_api *gl) {
  static const struct {
    int count;
    unsigned type;
    size_t at;
  } parts[] = {
      {4, GL_INT, offsetof(rwi_quad, r)},      {4, GL_INT, offsetof(rwi_quad, source)},
      {4, GL_SHORT, offsetof(rwi_quad, clip)}, {4, 0u, offsetof(rwi_quad, color)},
      {4, 0u, offsetof(rwi_quad, border)},     {4, GL_UNSIGNED_BYTE, offsetof(rwi_quad, kind)}};
  static const char *const samplers[UNITS] = {"image", "glyphs", "shapes", "pixels"};
  const char *fragment = fragment_code;
  int most = 0;

  q->gl = gl;
  q->program = rwi_gl_link(gl, vertex_code, &fragment, 1, "the GPU cannot be used");
  if (!q->program)
    return false;
  gl->UseProgram(q->program);
  for (int i = 0; i < UNITS; ++i)
    gl->Uniform1i(gl->GetUniformLocation(q->program, samplers[i]), i);
  q->view = gl->GetUniformLocation(q->program, "view");
  q->scale = gl->GetUniformLocation(q->program, "scale");
  q->gradient = gl->GetUniformLocation(q->program, "gradient");

  gl->GenVertexArrays(1, &q->array);
  gl->GenBuffers(1, &q->buffer);
  gl->BindVertexArray(q->array);
  gl->BindBuffer(GL_ARRAY_BUFFER, q->buffer);
  for (unsigned i = 0u; i < sizeof(parts) / sizeof(*parts); ++i) {
    const void *at = (const void *)parts[i].at;
    gl->EnableVertexAttribArray(i);
    gl->VertexAttribDivisor(i, 1u);
    if (parts[i].type)
      gl->VertexAttribIPointer(i, parts[i].count, parts[i].type, sizeof(rwi_quad), at);
    else
      gl->VertexAttribPointer(i, parts[i].count, GL_UNSIGNED_BYTE, 1u, sizeof(rwi_quad), at);
  }
  gl->BindVertexArray(0u);
  gl->BlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
  gl->GetIntegerv(GL_MAX_TEXTURE_SIZE, &most);
  most = rwi_clamp(most, RWI_SHEET_W, 4096);
  open_sheet(&q->glyphs, 1, most);
  open_sheet(&q->shapes, 1, most);
  open_sheet(&q->pixels, 4, most);
  return true;
}

void rwi_quads_close(rwi_quads *q) {
  free(q->list.at);
  free(q->glyphs.memory);
  free(q->shapes.memory);
  free(q->pixels.memory);
  memset(q, 0, sizeof(*q));
}

void rwi_quads_flush(rwi_quads *q) {
  const rwi_gl_api *gl = q->gl;
  const rw_rect v = q->part;
  if (q->list.count > 0) {
    if (q->glyphs.h)
      use_sheet(gl, &q->glyphs, UNIT_GLYPHS);
    if (q->shapes.h)
      use_sheet(gl, &q->shapes, UNIT_SHAPES);
    if (q->pixels.h)
      use_sheet(gl, &q->pixels, UNIT_PIXELS);
    gl->ActiveTexture(GL_TEXTURE0 + UNIT_IMAGE);
    gl->BindTexture(GL_TEXTURE_2D, q->image);
    gl->BindFramebuffer(GL_FRAMEBUFFER, q->frame);
    gl->Viewport(0, 0, v.w, v.h);
    gl->UseProgram(q->program);
    gl->Uniform4i(q->view, v.x, v.y, v.w, v.h);
    gl->Uniform1f(q->scale, q->ui_scale);
    if (q->gradient_count > 0)
      gl->Uniform4fv(q->gradient, q->gradient_count, q->gradients[0]);
    gl->BindVertexArray(q->array);
    gl->BindBuffer(GL_ARRAY_BUFFER, q->buffer);
    gl->BufferData(GL_ARRAY_BUFFER, (ptrdiff_t)((size_t)q->list.count * sizeof(rwi_quad)),
                   q->list.at, GL_STREAM_DRAW);
    gl->Enable(GL_BLEND);
    gl->DrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, q->list.count);
    gl->Disable(GL_BLEND);
    gl->BindVertexArray(0u);
  }
  ++q->flushes;
  q->list.count = q->gradient_count = 0;
  q->image_used = false;
  rwi_sheet_clear(&q->shapes);
  rwi_sheet_clear(&q->pixels);
}

void rwi_quads_target(rwi_quads *q, const rwi_picture *to, rw_rect part, int scale) {
  rwi_quads_flush(q);
  q->frame = to->frame;
  q->part = part;
  q->ui_scale = (float)scale;
}

void rwi_quads_image(rwi_quads *q, unsigned texture) {
  if (q->image != texture && q->image_used)
    rwi_quads_flush(q);
  q->image = texture;
}

int rwi_quads_gradient(rwi_quads *q, float x, float y, float dx, float dy) {
  float *g;
  if (q->gradient_count == RWI_GRADIENTS)
    rwi_quads_flush(q);
  g = q->gradients[q->gradient_count];
  g[0] = x;
  g[1] = y;
  g[2] = dx;
  g[3] = dy;
  return q->gradient_count++;
}

void rwi_quads_add(rwi_quads *q, const rwi_quad *quad) {
  const rw_rect r = quad->r;
  if (r.x >= quad->clip[2] || r.y >= quad->clip[3] || r.x + r.w <= quad->clip[0] ||
      r.y + r.h <= quad->clip[1] || r.w <= 0 || r.h <= 0)
    return;
  q->image_used = q->image_used || quad->kind == RWI_QUAD_IMAGE;
  *RWI_PUSH(q->list) = *quad;
}
