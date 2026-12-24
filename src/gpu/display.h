/* Windows that the GPU paints and shows. The picture never has to leave the GPU, and neither do
 * OpenGL scenes and effects.
 *
 * Shells use it if they can. If there is no GPU, or as soon as something goes wrong, they paint
 * with the CPU instead, which gives the same picture. */
#ifndef RWI_DISPLAY_H
#define RWI_DISPLAY_H

#include "gl.h"

#include <razorwings/gl.h>

/* The window of the system, if OpenGL can draw into it: that of X11, Android or Windows. Otherwise
 * the shell takes the pictures as dmabufs or IOSurfaces. */
typedef struct rwi_native {
  void *x11_display;
  uintptr_t window, visual; /* Android: ANativeWindow and its format; Windows: HWND and nothing */
  uint64_t device; /* for dmabufs: number of the file of the GPU that will read them, 0 = any */
} rwi_native;

#define RWI_TARGETS 3 /* pictures to draw into, if it is not the window */

typedef struct rwi_display rwi_display;
/* Neither the application nor RW_UI_GPU=0 is against it. */
bool rwi_display_wanted(const rw_ui *ui);
/* NULL if there is no GPU, it does not paint what it should, or it is not wanted. */
rwi_display *rwi_display_open(rw_ui *ui, const rwi_native *native);
void rwi_display_close(rwi_display *d);
/* Gives a target its size, and access to it. */
bool rwi_display_export(rwi_display *d, int target, int w, int h, rwi_dmabuf *out);
/* Paints what has changed and shows it, or puts it into a target. `dirty` tells what that was.
 * After false, close it and do without. */
bool rwi_display_draw(rwi_display *d, int target, const rw_rect **dirty, int *count);
/* The window of the system has lost what was in it. */
void rwi_display_expose(rwi_display *d);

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
