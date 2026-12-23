/* Windows that the GPU shows. That is worth it when there are OpenGL scenes, which then never have
 * to leave the GPU.
 *
 * The CPU paints everything else as always, but leaves holes where the scenes are. The GPU puts
 * the scenes below that picture. So what covers a scene, fades or is cut off, needs no attention.
 *
 * Shells only get here through rwi_display_functions_of: an app without scenes has none of this. */
#ifndef RWI_DISPLAY_H
#define RWI_DISPLAY_H

#include "gl.h"

#include <razorwings/gl.h>

/* The window of the system, if OpenGL can draw into it: that of X11 or Android. Otherwise the shell
 * takes the pictures as dmabufs or IOSurfaces. */
typedef struct rwi_native {
  void *x11_display;
  unsigned long window, visual; /* Android: ANativeWindow and its format */
  uint64_t device; /* for dmabufs: number of the file of the GPU that will read them, 0 = any */
} rwi_native;

#define RWI_TARGETS 3 /* pictures to draw into, if it is not the window */

typedef struct rwi_display rwi_display;
typedef struct rwi_display_functions {
  /* NULL if there is no GPU, or it cannot do this. From then on the picture has holes. */
  rwi_display *(*open)(rw_ui *ui, const rwi_native *native);
  void (*close)(rwi_display *d);
  /* Gives a target its size, and access to it. */
  bool (*export)(rwi_display *d, int target, int w, int h, rwi_dmabuf *out);
  /* Shows the picture, of which only the dirty parts have changed since the last time, together
   * with the scenes; or puts it into a target. After false, close it and do without. */
  bool (*draw)(rwi_display *d, int target, const uint32_t *pixels, int w, int h,
               const rw_rect *dirty, int count);
} rwi_display_functions;

/* NULL as long as there has been no scene. */
const rwi_display_functions *rwi_display_functions_of(const rw_ui *ui);
extern const rwi_display_functions rwi_display_gpu;

/* ---- scene.c ---- */

/* What a scene shows now, for the context of the display. */
typedef struct rwi_scene_picture {
  void *image, *fence; /* the fence has to be waited for, which frees it */
  uint64_t serial;     /* of the image, never used again */
} rwi_scene_picture;
/* Draws the scene if that is necessary. Enters its context then. */
bool rwi_scene_draw(rw_gl *gl, const rw_ui *ui, int w, int h, rwi_scene_picture *out);
/* Before a display goes away. What the application shows after that starts again. */
void rwi_scenes_close(const void *display);

#endif /* RWI_DISPLAY_H */
