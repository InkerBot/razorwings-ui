#include "api.h"

#include "gl.h"

#include <stdio.h>
#include <string.h>

/* To call it without support for it is an error, and so is asking a desktop context like this. */
static bool has_resets(const rwi_gl_api *gl) {
  const char *all = RWI_GL_DESKTOP ? NULL : gl->GetString(GL_EXTENSIONS);
  return all && strstr(all, "GL_EXT_robustness");
}

bool rwi_gl_load(rwi_gl_api *gl) {
#define F(type, name, args)                                                                        \
  *(void **)&gl->name = rwi_gl_function("gl" #name);                                               \
  if (!gl->name)                                                                                   \
    return false;
  RWI_GL_FUNCTIONS(F)
#undef F
  *(void **)&gl->GetGraphicsResetStatus =
      has_resets(gl) ? rwi_gl_function("glGetGraphicsResetStatusEXT") : NULL;
  return true;
}

bool rwi_gl_was_reset(const rwi_gl_api *gl) {
  return gl->GetGraphicsResetStatus && gl->GetGraphicsResetStatus() != 0u;
}

bool rwi_gl_ok(const rwi_gl_api *gl) {
  const unsigned error = gl->GetError();
  return !rwi_gl_was_reset(gl) && error == 0u;
}

bool rwi_gl_is_software(const char *renderer) {
  static const char *const names[] = {"llvmpipe",       "softpipe",    "SwiftShader",
                                      "Apple Software", "GDI Generic", "Microsoft Basic Render"};
  for (size_t i = 0u; renderer && i < sizeof(names) / sizeof(*names); ++i) {
    if (strstr(renderer, names[i]))
      return true;
  }
  return !renderer;
}

unsigned rwi_gl_link(const rwi_gl_api *gl, const char *vertex, const char *const *fragment,
                     int parts, const char *what) {
  unsigned id = gl->CreateProgram(), vs = gl->CreateShader(GL_VERTEX_SHADER);
  unsigned fs = gl->CreateShader(GL_FRAGMENT_SHADER);
  char log[1024] = "";
  int ok = 0;
  gl->ShaderSource(vs, 1, &vertex, NULL);
  gl->CompileShader(vs);
  gl->ShaderSource(fs, parts, fragment, NULL);
  gl->CompileShader(fs);
  gl->AttachShader(id, vs);
  gl->AttachShader(id, fs);
  gl->LinkProgram(id);
  gl->GetProgramiv(id, GL_LINK_STATUS, &ok);
  if (!ok) {
    gl->GetShaderInfoLog(fs, sizeof(log), NULL, log);
    if (!log[0])
      gl->GetShaderInfoLog(vs, sizeof(log), NULL, log);
    fprintf(stderr, "RazorWings-UI: %s: %s\n", what, log);
    id = 0u;
  }
  gl->DeleteShader(vs);
  gl->DeleteShader(fs);
  return id;
}

/* ---- Pictures ---- */

unsigned rwi_gl_texture(const rwi_gl_api *gl, unsigned filter) {
  unsigned id = 0u;
  gl->GenTextures(1, &id);
  gl->BindTexture(GL_TEXTURE_2D, id);
  gl->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, (int)filter);
  gl->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, (int)filter);
  gl->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  gl->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  return id;
}

bool rwi_picture_resize(const rwi_gl_api *gl, rwi_picture *p, int w, int h) {
  if (p->texture && p->w == w && p->h == h)
    return true;
  rwi_picture_free(gl, p);
  p->texture = rwi_gl_texture(gl, GL_LINEAR);
  gl->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
  gl->GenFramebuffers(1, &p->frame);
  gl->BindFramebuffer(GL_FRAMEBUFFER, p->frame);
  gl->FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, p->texture, 0);
  p->w = w;
  p->h = h;
  return gl->CheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
}

void rwi_picture_free(const rwi_gl_api *gl, rwi_picture *p) {
  if (p->frame)
    gl->DeleteFramebuffers(1, &p->frame);
  if (p->texture)
    gl->DeleteTextures(1, &p->texture);
  *p = (rwi_picture){0u, 0u, 0, 0};
}
