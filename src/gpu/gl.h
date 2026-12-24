/* OpenGL ES 3.0 contexts, for a window or without one. macOS has OpenGL 4.1 instead, which apple.m
 * makes look like it. */
#ifndef RWI_GL_H
#define RWI_GL_H

#include <stdbool.h>
#include <stdint.h>

#ifndef RWI_GL_DESKTOP
#ifdef __APPLE__
#include <TargetConditionals.h>
#define RWI_GL_DESKTOP TARGET_OS_OSX
#else
#define RWI_GL_DESKTOP 0
#endif
#endif
/* The kind of texture that can be an image: GL_TEXTURE_RECTANGLE or GL_TEXTURE_2D. */
#define RWI_GL_TEXTURE (RWI_GL_DESKTOP ? 0x84f5 : 0x0de1)

typedef struct rwi_gl_context {
  void *display, *surface, *context;
} rwi_gl_context;

/* Loads the library and creates a context without a window; everything is NULL if that fails.
 * `display` is that of a context to share pictures with, or NULL. */
bool rwi_gl_open(rwi_gl_context *c, void *display);
/* The one of a certain GPU: `device` is the number of its file. NULL if there is none. */
void *rwi_gl_display_of(uint64_t device);
void rwi_gl_close(rwi_gl_context *c);
/* Makes it the current one of the thread. */
bool rwi_gl_enter(const rwi_gl_context *c);
void *rwi_gl_function(const char *name);
/* Pretends to be a GPU, but is slower than what we do ourselves. */
bool rwi_gl_is_software(const char *renderer);

/* ---- Windows ---- */

/* The same for a window of X11, or of Android if x11_display is NULL; `visual` is its format there.
 * Closing the last one ends the display with all contexts in it. */
bool rwi_gl_open_window(rwi_gl_context *c, void *x11_display, uintptr_t window, uintptr_t visual);
void rwi_gl_close_window(rwi_gl_context *c);
int rwi_gl_window_height(const rwi_gl_context *c);
/* What there is to draw into now: the picture that was shown so many swaps ago. 0 = anything. */
unsigned rwi_gl_age(const rwi_gl_context *c);
/* Shows what was drawn, and may wait for the screen. `changed`: x, y, width and height of what is
 * different, from the bottom left, or NULL. If it has taken very long, it sets `*slow` and does not
 * wait any more: the system lets windows wait that cannot be seen, and the others with them. */
bool rwi_gl_swap(const rwi_gl_context *c, const int *changed, bool *slow);

/* ---- Pictures for other contexts and programs; `c` is the current context ---- */

/* Gives a texture that is bound memory for w * h pixels. The result gives access to it. NULL if
 * that is not wanted (`share`) or not possible; the texture is all right even so. */
void *rwi_gl_image(const rwi_gl_context *c, unsigned texture, int w, int h, bool share);
void rwi_gl_image_free(const rwi_gl_context *c, void *image);
/* For another texture that is bound: becomes the image. On Windows the texture with the image is
 * bound instead, because the contexts of a window share all textures. */
bool rwi_gl_use_image(void *image);
#ifdef _WIN32
#define RWI_GL_SHARES 1
#else
#define RWI_GL_SHARES 0
#endif

/* Makes another context wait (on the GPU) until everything that was drawn before is there. */
void *rwi_gl_fence(const rwi_gl_context *c);
void rwi_gl_wait(const rwi_gl_context *c, void *fence); /* frees it */

/* Memory of the GPU as other programs get it. */
#define RWI_PLANES 4
typedef struct rwi_dmabuf {
  void *surface; /* macOS and iOS: an IOSurfaceRef that belongs to the image, and nothing else */
  int w, h, planes;
  uint32_t format; /* DRM_FORMAT_* */
  uint64_t modifier;
  int fd[RWI_PLANES]; /* to be closed by the caller */
  int32_t offset[RWI_PLANES], stride[RWI_PLANES];
} rwi_dmabuf;
bool rwi_gl_export(const rwi_gl_context *c, void *image, rwi_dmabuf *out);

#endif /* RWI_GL_H */
