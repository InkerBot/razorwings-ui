/* OpenGL ES 3.0 as far as it is used here. There are no headers of the system to rely on. */
#ifndef RWI_GL_API_H
#define RWI_GL_API_H

#include <stdbool.h>
#include <stddef.h>

#if defined(_WIN32) && !defined(_WIN64)
#define RWI_GL_CALL __stdcall
#else
#define RWI_GL_CALL
#endif

enum {
  GL_ONE = 1,
  GL_TRIANGLES = 4,
  GL_TRIANGLE_STRIP = 5,
  GL_ONE_MINUS_SRC_ALPHA = 0x0303,
  GL_BLEND = 0x0be2,
  GL_SCISSOR_TEST = 0x0c11,
  GL_UNPACK_ROW_LENGTH = 0x0cf2,
  GL_UNPACK_ALIGNMENT = 0x0cf5,
  GL_MAX_TEXTURE_SIZE = 0x0d33,
  GL_TEXTURE_2D = 0x0de1,
  GL_UNSIGNED_BYTE = 0x1401,
  GL_SHORT = 0x1402,
  GL_INT = 0x1404,
  GL_RED = 0x1903,
  GL_BLUE = 0x1905,
  GL_RGBA = 0x1908,
  GL_VENDOR = 0x1f00,
  GL_RENDERER = 0x1f01,
  GL_EXTENSIONS = 0x1f03,
  GL_NEAREST = 0x2600,
  GL_LINEAR = 0x2601,
  GL_TEXTURE_MAG_FILTER = 0x2800,
  GL_TEXTURE_MIN_FILTER = 0x2801,
  GL_TEXTURE_WRAP_S = 0x2802,
  GL_TEXTURE_WRAP_T = 0x2803,
  GL_COLOR_BUFFER_BIT = 0x4000,
  GL_RGB8 = 0x8051,
  GL_RGBA8 = 0x8058,
  GL_BGRA = 0x80e1,
  GL_CLAMP_TO_EDGE = 0x812f,
  GL_DEPTH_STENCIL_ATTACHMENT = 0x821a,
  GL_R8 = 0x8229,
  GL_TEXTURE0 = 0x84c0,
  GL_ARRAY_BUFFER = 0x8892,
  GL_STREAM_DRAW = 0x88e0,
  GL_PIXEL_PACK_BUFFER = 0x88eb,
  GL_DEPTH24_STENCIL8 = 0x88f0,
  GL_FRAGMENT_SHADER = 0x8b30,
  GL_VERTEX_SHADER = 0x8b31,
  GL_LINK_STATUS = 0x8b82,
  GL_READ_FRAMEBUFFER = 0x8ca8,
  GL_DRAW_FRAMEBUFFER = 0x8ca9,
  GL_FRAMEBUFFER_COMPLETE = 0x8cd5,
  GL_COLOR_ATTACHMENT0 = 0x8ce0,
  GL_FRAMEBUFFER = 0x8d40,
  GL_RENDERBUFFER = 0x8d41,
  GL_MAX_SAMPLES = 0x8d57,
  GL_TEXTURE_SWIZZLE_R = 0x8e42,
  GL_TEXTURE_SWIZZLE_B = 0x8e44
};

/* Without their gl prefix. */
#define RWI_GL_FUNCTIONS(F)                                                                        \
  F(const char *, GetString, (unsigned))                                                           \
  F(void, GetIntegerv, (unsigned, int *))                                                          \
  F(unsigned, GetError, (void))                                                                    \
  F(void, Flush, (void))                                                                           \
  F(void, Finish, (void))                                                                          \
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
  F(void, Uniform4i, (int, int, int, int, int))                                                    \
  F(void, Uniform4fv, (int, int, const float *))                                                   \
  F(void, GenVertexArrays, (int, unsigned *))                                                      \
  F(void, BindVertexArray, (unsigned))                                                             \
  F(void, GenBuffers, (int, unsigned *))                                                           \
  F(void, BindBuffer, (unsigned, unsigned))                                                        \
  F(void, BufferData, (unsigned, ptrdiff_t, const void *, unsigned))                               \
  F(void, EnableVertexAttribArray, (unsigned))                                                     \
  F(void, VertexAttribPointer, (unsigned, int, unsigned, unsigned char, int, const void *))        \
  F(void, VertexAttribIPointer, (unsigned, int, unsigned, int, const void *))                      \
  F(void, VertexAttribDivisor, (unsigned, unsigned))                                               \
  F(void, DrawArrays, (unsigned, int, int))                                                        \
  F(void, DrawArraysInstanced, (unsigned, int, int, int))                                          \
  F(void, GenTextures, (int, unsigned *))                                                          \
  F(void, DeleteTextures, (int, const unsigned *))                                                 \
  F(void, ActiveTexture, (unsigned))                                                               \
  F(void, BindTexture, (unsigned, unsigned))                                                       \
  F(void, TexParameteri, (unsigned, unsigned, int))                                                \
  F(void, TexImage2D, (unsigned, int, int, int, int, int, unsigned, unsigned, const void *))       \
  F(void, TexSubImage2D, (unsigned, int, int, int, int, int, unsigned, unsigned, const void *))    \
  F(void, PixelStorei, (unsigned, int))                                                            \
  F(void, GenRenderbuffers, (int, unsigned *))                                                     \
  F(void, DeleteRenderbuffers, (int, const unsigned *))                                            \
  F(void, BindRenderbuffer, (unsigned, unsigned))                                                  \
  F(void, RenderbufferStorageMultisample, (unsigned, int, unsigned, int, int))                     \
  F(void, GenFramebuffers, (int, unsigned *))                                                      \
  F(void, DeleteFramebuffers, (int, const unsigned *))                                             \
  F(void, BindFramebuffer, (unsigned, unsigned))                                                   \
  F(unsigned, CheckFramebufferStatus, (unsigned))                                                  \
  F(void, FramebufferTexture2D, (unsigned, unsigned, unsigned, unsigned, int))                     \
  F(void, FramebufferRenderbuffer, (unsigned, unsigned, unsigned, unsigned))                       \
  F(void, BlitFramebuffer, (int, int, int, int, int, int, int, int, unsigned, unsigned))           \
  F(void, Viewport, (int, int, int, int))                                                          \
  F(void, Scissor, (int, int, int, int))                                                           \
  F(unsigned char, IsEnabled, (unsigned))                                                          \
  F(void, Enable, (unsigned))                                                                      \
  F(void, Disable, (unsigned))                                                                     \
  F(void, BlendFunc, (unsigned, unsigned))                                                         \
  F(void, Clear, (unsigned))                                                                       \
  F(void, ReadPixels, (int, int, int, int, unsigned, unsigned, void *))

typedef struct rwi_gl_api {
#define F(type, name, args) type(RWI_GL_CALL *name) args;
  RWI_GL_FUNCTIONS(F)
#undef F
  /* May be missing: what has happened to the GPU since the context was made; 0 = nothing. */
  unsigned(RWI_GL_CALL *GetGraphicsResetStatus)(void);
} rwi_gl_api;

/* For the context that is current. False if anything is missing. */
bool rwi_gl_load(rwi_gl_api *gl);
/* What was in the context is lost. */
bool rwi_gl_was_reset(const rwi_gl_api *gl);
/* The context is usable, and nothing has gone wrong since the last time. */
bool rwi_gl_ok(const rwi_gl_api *gl);
/* A program from two shaders that consist of parts; 0 if they are wrong, which is printed. */
unsigned rwi_gl_link(const rwi_gl_api *gl, const char *vertex, const char *const *fragment,
                     int parts, const char *what);

/* ---- Pictures to draw into ---- */

/* Their first row is at the top. */
typedef struct rwi_picture {
  unsigned texture, frame;
  int w, h;
} rwi_picture;
/* A new texture, which is bound then. Between its pixels it is smooth or not. */
unsigned rwi_gl_texture(const rwi_gl_api *gl, unsigned filter);
/* What was in it is lost if the size changes. False if there is no memory. */
bool rwi_picture_resize(const rwi_gl_api *gl, rwi_picture *p, int w, int h);
void rwi_picture_free(const rwi_gl_api *gl, rwi_picture *p);

#endif /* RWI_GL_API_H */
