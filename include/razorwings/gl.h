/* RazorWings-UI: OpenGL ES 3.0 inside of a view.
 *
 *   static void draw(const rw_gl_frame *frame, void *user) {
 *     if (frame->fresh) ... create shaders, buffers and textures ...
 *     glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
 *     ...
 *   }
 *   static rw_gl scene = {.draw = draw, .samples = 4};
 *
 *   rw_interaction it = rw_gl_show(ui, "scene", &scene, RW_FILL, 300, RW_DRAGGABLE);
 *   if (it.held) { turn(it.mouse_x); rw_gl_changed(&scene); }
 *
 * It can be clipped, covered and faded like everything else. With app.h the GPU shows the window as
 * soon as there is a picture in it, about 5 ms for 4K. The picture is copied to memory instead,
 * which takes two to three times as long, if that is not possible, with host.h, while it is
 * translucent, and when an effect looks at it.
 *
 * macOS has OpenGL 4.1 instead. Shaders that begin with "#version 300 es" work there as well, if
 * glShaderSource and glBindVertexArray come from rw_gl_frame.function.
 *
 * Every rw_gl has a context of its own. Showing one changes the current context of the thread. */
#ifndef RAZORWINGS_GL_H
#define RAZORWINGS_GL_H

#include <razorwings/surface.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct rw_gl_frame {
  int w, h;             /* pixels; the viewport is set to them */
  int scale;            /* pixels in a logical one */
  bool fresh;           /* nothing has been created in the context yet; can happen again, on
                         * Android whenever the app comes back to the screen */
  unsigned framebuffer; /* is bound; return to it after drawing into another one */
  void *(*function)(const char *name); /* finds OpenGL functions, such as "glClear" */
} rw_gl_frame;

typedef struct rw_gl {
  /* Called while the window is painted, after the view: do not use the UI in it. The colors, the
   * depth and the stencil buffer hold what they held before. Transparency is ignored. */
  void (*draw)(const rw_gl_frame *frame, void *user);
  void *user;
  int samples; /* smooth edges: 4, for example; 0 = off */
  /* private, starts as 0 */
  uint64_t version;
  bool failed;
  struct rwi_gl_scene *scene;
} rw_gl;

/* Draws again when it is shown the next time; also happens by itself when the size changes. To
 * animate, call it in every run of the view, together with rw_next_frame. */
void rw_gl_changed(rw_gl *gl);
/* Shows the picture, or a message if there is no OpenGL (always the case on Windows for now). See
 * rw_surface_show. */
rw_interaction rw_gl_show(rw_ui *ui, const char *id, rw_gl *gl, int w, int h, unsigned flags);
/* When it is no longer shown, for example in rw_app.on_stop. Deletes the context with everything
 * in it. */
void rw_gl_free(rw_gl *gl);

#ifdef __cplusplus
}
#endif

#endif /* RAZORWINGS_GL_H */
