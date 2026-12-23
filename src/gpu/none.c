/* For Windows, where we cannot create an OpenGL context yet: effects use the CPU, scenes show a
 * message, and nobody gets as far as calling the rest. */
#include "gl.h"

#include <stddef.h>

bool rwi_gl_open(rwi_gl_context *c, void *display) {
  (void)display;
  *c = (rwi_gl_context){NULL, NULL, NULL};
  return false;
}
void *rwi_gl_display_of(uint64_t device) { return (void)device, NULL; }
void rwi_gl_close(rwi_gl_context *c) { (void)c; }
bool rwi_gl_enter(const rwi_gl_context *c) { return (void)c, false; }
void *rwi_gl_function(const char *name) { return (void)name, NULL; }

bool rwi_gl_open_window(rwi_gl_context *c, void *x11_display, unsigned long window,
                        unsigned long visual) {
  return (void)c, (void)x11_display, (void)window, (void)visual, false;
}
void rwi_gl_close_window(rwi_gl_context *c) { (void)c; }
int rwi_gl_window_height(const rwi_gl_context *c) { return (void)c, 0; }
bool rwi_gl_swap(const rwi_gl_context *c) { return (void)c, false; }

void *rwi_gl_image(const rwi_gl_context *c, unsigned texture, int w, int h, bool share) {
  return (void)c, (void)texture, (void)w, (void)h, (void)share, NULL;
}
void rwi_gl_image_free(const rwi_gl_context *c, void *image) { (void)c, (void)image; }
bool rwi_gl_use_image(void *image) { return (void)image, false; }
void *rwi_gl_fence(const rwi_gl_context *c) { return (void)c, NULL; }
void rwi_gl_wait(const rwi_gl_context *c, void *fence) { (void)c, (void)fence; }
bool rwi_gl_export(const rwi_gl_context *c, void *image, rwi_dmabuf *out) {
  return (void)c, (void)image, (void)out, false;
}
