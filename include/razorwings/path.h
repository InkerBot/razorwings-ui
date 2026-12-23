/* RazorWings-UI: shapes of any form.
 *
 *   rw_path p = {0};
 *   rw_path_move(&p, 10, 60);
 *   rw_path_cubic(&p, 40, 0, 80, 120, 110, 60);
 *   rw_canvas_stroke(cv, &p, (rw_pen){.width = 2}, rw_solid(RW_RGB(255, 200, 0)));
 *   rw_path_free(&p);
 *
 * Coordinates are logical pixels, and whole numbers are the lines between them: a pixel is filled
 * by going from 3 to 4, and a line of width 1 is sharp at 3.5. Edges are smooth, in the resolution
 * of the screen. Like canvas.h this can be used on its own; in a component, record shapes with
 * rw_draw_fill and rw_draw_stroke, or draw them in a function given to rw_draw_custom. */
#ifndef RAZORWINGS_PATH_H
#define RAZORWINGS_PATH_H

#include <razorwings/canvas.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct rw_point {
  float x, y;
} rw_point;

/* ---- Paths; start with {0} ---- */

typedef struct rw_path {
  bool crisp;    /* no smoothing: whole logical pixels, like the rest of the UI */
  bool even_odd; /* what is enclosed twice is a hole, whatever the directions are */
  /* private */
  rw_point *points;
  int *parts; /* first point * 2, + 1 if closed */
  int point_count, point_room, part_count, part_room;
} rw_path;

void rw_path_clear(rw_path *p); /* keeps the memory for the next shape */
void rw_path_free(rw_path *p);

/* A path has any number of parts. Each begins with rw_path_move, or with one of the shapes. */
void rw_path_move(rw_path *p, float x, float y);
void rw_path_line(rw_path *p, float x, float y);
void rw_path_quad(rw_path *p, float cx, float cy, float x, float y);
void rw_path_cubic(rw_path *p, float ax, float ay, float bx, float by, float x, float y);
/* Part of a circle, in degrees: 0 is to the right, 90 is below. Continues with a line from where
 * the path is, if it is anywhere. */
void rw_path_arc(rw_path *p, float cx, float cy, float radius, float from, float to);
void rw_path_close(rw_path *p);

void rw_path_rect(rw_path *p, float x, float y, float w, float h);
void rw_path_rrect(rw_path *p, float x, float y, float w, float h, float radius);
void rw_path_ellipse(rw_path *p, float cx, float cy, float rx, float ry);

/* Whether a point is inside, such as that of the mouse. */
bool rw_path_contains(const rw_path *p, float x, float y);
/* All pixels that the shape can touch, with `margin` more on each side. */
rw_rect rw_path_bounds(const rw_path *p, float margin);

/* ---- What to paint with ---- */

typedef enum rw_brush_kind { RW_BRUSH_SOLID = 0, RW_BRUSH_LINEAR, RW_BRUSH_RADIAL } rw_brush_kind;

typedef struct rw_brush {
  rw_brush_kind kind;
  rw_color color, end; /* a gradient goes from `color` at `a` to `end` at `b` */
  rw_point a, b;       /* RADIAL: the center, and any point at the end */
} rw_brush;

static inline rw_brush rw_solid(rw_color color) {
  rw_brush b = {RW_BRUSH_SOLID, color, color, {0.0f, 0.0f}, {0.0f, 0.0f}};
  return b;
}

static inline rw_brush rw_linear(float ax, float ay, rw_color color, float bx, float by,
                                 rw_color end) {
  rw_brush b = {RW_BRUSH_LINEAR, color, end, {ax, ay}, {bx, by}};
  return b;
}

static inline rw_brush rw_radial(float cx, float cy, float radius, rw_color color, rw_color end) {
  rw_brush b = {RW_BRUSH_RADIAL, color, end, {cx, cy}, {cx + radius, cy}};
  return b;
}

typedef struct rw_pen {
  float width;
  float dash, gap; /* lengths; 0 = one continuous line */
  bool round;      /* ends; corners always are */
} rw_pen;

/* ---- Drawing ---- */

/* Parts that are not closed are filled as if they were. */
void rw_canvas_fill(rw_canvas *cv, const rw_path *p, rw_brush brush);
/* Overlaps of the line with itself do not show, even if it is translucent. */
void rw_canvas_stroke(rw_canvas *cv, const rw_path *p, rw_pen pen, rw_brush brush);

#ifdef __cplusplus
}
#endif

#endif /* RAZORWINGS_PATH_H */
