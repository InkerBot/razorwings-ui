/* Paints the window with the GPU: the same commands as paint.c, with the same result.
 *
 * The picture is kept in a texture, in which only what has changed is painted again. What the GPU
 * cannot make by itself comes from memory in small pieces: glyphs, the edges of shapes, and what
 * the functions of rw_draw_custom paint. */
#ifndef RWI_PAINTER_H
#define RWI_PAINTER_H

#include "api.h"
#include "gl.h"

#include "../core/internal.h"

typedef struct rwi_painter rwi_painter;

/* For the context that is current now. NULL if that is not possible. */
rwi_painter *rwi_painter_open(rw_ui *ui, const rwi_gl_context *context, const rwi_gl_api *gl);
/* Only what is in memory; the context goes away as a whole. */
void rwi_painter_close(rwi_painter *p);
/* Brings the picture up to date and returns it, and what has changed: `dirty` belongs to the UI.
 * NULL if something went wrong. */
const rwi_picture *rwi_painter_paint(rwi_painter *p, const rw_rect **dirty, int *count);

/* Another window from now on. Returns the last one. */
rw_ui *rwi_painter_use(rwi_painter *p, rw_ui *ui);

/* check.c: whether a small picture with all kinds of things in it looks as if painted by the CPU.
 * That is not to be taken for granted: drivers have bugs. */
bool rwi_painter_works(rwi_painter *p, const rwi_gl_api *gl);

#endif /* RWI_PAINTER_H */
