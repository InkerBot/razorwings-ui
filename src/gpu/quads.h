/* Rectangles for the GPU, collected and drawn many at a time. All that we draw is made of them.
 *
 * Each one knows its place, its colors and where its pixels come from. What decides about a pixel
 * is the same as in canvas.c and fill.c, down to the rounding of corners, so that it does not
 * matter who paints. */
#ifndef RWI_QUADS_H
#define RWI_QUADS_H

#include "../core/internal.h"
#include "api.h"

typedef enum rwi_quad_kind {
  RWI_QUAD_PLAIN,
  RWI_QUAD_PANEL, /* source: radius, thickness of the border, the same on curves in quarters */
  RWI_QUAD_GLYPH, /* source: place in `glyphs`, zoom; extra: boost, see rwi_pen */
  RWI_QUAD_SHAPE, /* source: place in `shapes` or -1 if all is covered, number of the gradient, its
                     kind; extra: boost */
  RWI_QUAD_IMAGE, /* source: part of the image; extra: 1 = only the opacity of `color` counts */
  RWI_QUAD_PIXELS /* source: place in `pixels`, which are multiplied by their alpha */
} rwi_quad_kind;

typedef struct rwi_quad {
  rw_rect r; /* pixels of the window */
  int32_t source[4];
  int16_t clip[4]; /* left, top, right, bottom */
  rw_color color, border;
  uint8_t kind, extra, unused[2];
} rwi_quad;

/* A texture that is filled piece by piece, from memory. */
typedef struct rwi_sheet {
  int bytes, w, h, limit; /* per pixel; size now, and the most that the height can be */
  uint8_t *memory;
  unsigned texture;
  int texture_h;
  int x, y, row;     /* where the next piece goes: they are put in rows */
  int first, behind; /* rows that the texture does not have yet */
} rwi_sheet;

#define RWI_GRADIENTS 32

typedef struct rwi_quads {
  const rwi_gl_api *gl;
  unsigned program, array, buffer;
  int view, scale, gradient; /* parameters of the shader */
  RWI_ARRAY(rwi_quad) list;
  rwi_sheet glyphs;         /* are kept */
  rwi_sheet shapes, pixels; /* only until the next flush */
  unsigned image;
  bool image_used;
  float gradients[RWI_GRADIENTS][4];
  int gradient_count;
  unsigned flushes; /* so far: each makes the places in `shapes` and `pixels` and the numbers of
                       gradients invalid */
  unsigned frame;   /* where to draw, and what part of the window that is */
  rw_rect part;
  float ui_scale;
} rwi_quads;

bool rwi_quads_open(rwi_quads *q, const rwi_gl_api *gl);
/* Only what is in memory; the context goes away as a whole. */
void rwi_quads_close(rwi_quads *q);

/* Draws what has been added so far. */
void rwi_quads_flush(rwi_quads *q);
void rwi_quads_target(rwi_quads *q, const rwi_picture *to, rw_rect part, int scale);
/* For the images that are added from now on. */
void rwi_quads_image(rwi_quads *q, unsigned texture);
/* The next number for a gradient. */
int rwi_quads_gradient(rwi_quads *q, float x, float y, float dx, float dy);
void rwi_quads_add(rwi_quads *q, const rwi_quad *quad);

/* Room for a piece, whose first pixel is returned: everything there is 0, and rows are `w` of the
 * sheet apart. NULL if the sheet is full. The width has to be at most RWI_SHEET_W. */
#define RWI_SHEET_W 1024
uint8_t *rwi_sheet_place(rwi_sheet *s, int w, int h, int *x, int *y);
void rwi_sheet_clear(rwi_sheet *s);

#endif /* RWI_QUADS_H */
