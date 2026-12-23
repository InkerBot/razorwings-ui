/* Fills paths.
 *
 * Every row of pixels is cut at several heights. The outline crosses each cut at a few places, and
 * what is inside between them is added up to how much of each pixel is covered. Nothing depends on
 * the clip, so that painting a part gives the same pixels as painting everything. */
#include <razorwings/path.h>

#include <stdlib.h>
#include <string.h>

/* Positions along a cut per pixel, and across it. Coverage counts them in an area. */
#define UNIT 256
#define FULL (UNIT * 16)
/* Slopes have this many bits after the point. */
#define SLOPE_BITS 20
/* Coordinates are limited to this many pixels, so that nothing overflows. */
#define FAR 4000000.0f

typedef struct edge {
  int64_t slope;  /* x per y */
  int x0, y0, y1; /* in units; y0 < y1 */
  int winding;    /* the direction it had */
  int x;          /* where the last cut crosses it */
} edge;

typedef struct filler {
  rw_canvas *cv;
  rw_brush brush;
  uint32_t *ramp;     /* colors of a gradient in RAMP steps, with alpha */
  float dir_x, dir_y; /* LINEAR: progress per logical pixel; RADIAL: dir_x is that per distance^2 */
  bool crisp, even_odd;
  edge *edges;
  int edge_count;
  edge **active, **sorted; /* those that the current row may touch, from left to right */
  int32_t *change;         /* of the coverage, from pixel to pixel of the clip */
  int first, last;         /* what is in use of `change` */
} filler;

static int imin(int a, int b) { return a < b ? a : b; }
static int imax(int a, int b) { return a > b ? a : b; }

/* ---- Edges ---- */

static int to_units(float v, int scale) {
  v *= (float)scale;
  v = v > -FAR ? (v < FAR ? v : FAR) : -FAR; /* also if it is not a number */
  v = v * (float)UNIT;
  return (int)(v < 0.0f ? v - 0.5f : v + 0.5f);
}

static int by_top(const void *a, const void *b) {
  int ya = ((const edge *)a)->y0, yb = ((const edge *)b)->y0;
  return (ya > yb) - (ya < yb);
}

static edge make_edge(int x0, int y0, int x1, int y1, int winding) {
  edge e = {0};
  e.slope = (((int64_t)x1 - x0) * ((int64_t)1 << SLOPE_BITS)) / ((int64_t)y1 - y0);
  e.x0 = x0;
  e.y0 = y0;
  e.y1 = y1;
  e.winding = winding;
  return e;
}

static void add_edges(filler *f, const rw_path *p) {
  int s = f->cv->scale;
  for (int i = 0; i < p->part_count; ++i) {
    int first = p->parts[i] / 2;
    int n = (i + 1 < p->part_count ? p->parts[i + 1] / 2 : p->point_count) - first;
    const rw_point *at = p->points + first;
    for (int k = 0; k < n; ++k) {
      rw_point a = at[k], b = at[k + 1 < n ? k + 1 : 0];
      int ax = to_units(a.x, s), ay = to_units(a.y, s);
      int bx = to_units(b.x, s), by = to_units(b.y, s);
      if (ay < by)
        f->edges[f->edge_count++] = make_edge(ax, ay, bx, by, 1);
      else if (ay > by)
        f->edges[f->edge_count++] = make_edge(bx, by, ax, ay, -1);
    }
  }
  qsort(f->edges, (size_t)f->edge_count, sizeof(*f->edges), by_top);
}

/* ---- Gradients ---- */

#define RAMP 256

static uint32_t mix(rw_color a, rw_color b, uint32_t part) {
  uint32_t rest = RAMP - part;
  uint32_t ag = ((a >> 8) & 0xff00ffu) * rest + ((b >> 8) & 0xff00ffu) * part + 0x800080u;
  uint32_t rb = (a & 0xff00ffu) * rest + (b & 0xff00ffu) * part + 0x800080u;
  return (ag & 0xff00ff00u) | ((rb >> 8) & 0xff00ffu);
}

/* False if there is no memory. */
static bool prepare_brush(filler *f) {
  float dx = f->brush.b.x - f->brush.a.x, dy = f->brush.b.y - f->brush.a.y;
  float length2 = dx * dx + dy * dy;
  if (f->brush.kind == RW_BRUSH_SOLID || !(length2 > 0.0f)) {
    f->brush.kind = RW_BRUSH_SOLID;
    return true;
  }
  f->ramp = malloc((RAMP + 1) * sizeof(*f->ramp));
  if (!f->ramp)
    return false;
  for (uint32_t i = 0u; i <= RAMP; ++i) {
    rw_color c = mix(f->brush.color, f->brush.end, i);
    f->ramp[i] = (rw_canvas_native(f->cv, c) & 0xffffffu) | (c & 0xff000000u);
  }
  f->dir_x = (f->brush.kind == RW_BRUSH_LINEAR ? dx : 1.0f) / length2;
  f->dir_y = (f->brush.kind == RW_BRUSH_LINEAR ? dy : 0.0f) / length2;
  return true;
}

/* The root of a number from 0 to 1. */
static inline float root(float v) {
  float x;
  uint32_t bits;
  if (!(v > 1e-9f))
    return 0.0f;
  memcpy(&bits, &v, sizeof(bits));
  bits = (bits >> 1) + 0x1fbd1df5u;
  memcpy(&x, &bits, sizeof(x));
  x = 0.5f * (x + v / x);
  return 0.5f * (x + v / x);
}

/* The alpha of a pixel that is only covered in part. */
static inline uint32_t share(uint32_t alpha, int covered) {
  return (alpha * (uint32_t)covered + FULL / 2u) / FULL;
}

/* Pixels `x0` up to `x1` of a row, all covered alike. `row` begins at the left of the canvas. */
static void paint_gradient(const filler *f, uint32_t *row, int x0, int x1, int py, int covered) {
  const bool radial = f->brush.kind == RW_BRUSH_RADIAL;
  float unit = 1.0f / (float)f->cv->scale;
  float y = ((float)py + 0.5f) * unit - f->brush.a.y;
  float left = 0.5f * unit - f->brush.a.x, down = radial ? y * y : y * f->dir_y;
  for (int px = x0; px < x1; ++px) {
    float x = (float)px * unit + left;
    float t = radial ? (x * x + down) * f->dir_x : x * f->dir_x + down;
    uint32_t c;
    t = t > 0.0f ? (t < 1.0f ? t : 1.0f) : 0.0f;
    c = f->ramp[(int)((radial ? root(t) : t) * (float)RAMP + 0.5f)];
    if (covered >= FULL && c >= 0xff000000u)
      row[px] = c;
    else
      rw_canvas_blend(&row[px], c, share(c >> 24, covered));
  }
}

/* ---- Rows ---- */

/* Adds what is right of `x`, `sign` times. */
static void add_step(filler *f, int x, int sign) {
  int low = f->cv->clip_x0 * UNIT, high = f->cv->clip_x1 * UNIT;
  int at, part;
  x = (x < low ? low : x > high ? high : x) - low;
  at = x / UNIT;
  part = x % UNIT;
  f->change[at] += sign * (UNIT - part);
  f->change[at + 1] += sign * part;
  f->first = imin(f->first, at);
  f->last = imax(f->last, at + 1);
}

/* To the edge of a logical pixel, so that those whose middle is inside are filled. */
static int snap(int x, int step) {
  int moved = x + step / 2 - 1, index = moved / step - (moved % step < 0);
  return index * step;
}

/* Adds the coverage of one cut at height `y`, `weight` times. */
static void cut(filler *f, int active_count, int y, int weight) {
  int n = 0, away = active_count, winding = 0, step = f->cv->scale * UNIT;
  edge **swap = f->active;
  for (int i = 0; i < active_count; ++i) {
    edge *e = f->active[i];
    int k = n;
    if (y < e->y0 || y >= e->y1) {
      f->sorted[--away] = e;
      continue;
    }
    e->x = e->x0 + (int)(((y - e->y0) * e->slope) >> SLOPE_BITS);
    if (f->crisp)
      e->x = snap(e->x, step);
    /* The order hardly changes from cut to cut. */
    for (; k > 0 && f->sorted[k - 1]->x > e->x; --k)
      f->sorted[k] = f->sorted[k - 1];
    f->sorted[k] = e;
    ++n;
  }
  for (int i = 0; i < n; ++i) {
    bool before = f->even_odd ? (i & 1) != 0 : winding != 0, after;
    winding += f->sorted[i]->winding;
    after = f->even_odd ? (i & 1) == 0 : winding != 0;
    if (before != after)
      add_step(f, f->sorted[i]->x, after ? weight : -weight);
  }
  f->active = f->sorted;
  f->sorted = swap;
}

static void paint_row(filler *f, int py) {
  rw_canvas *cv = f->cv;
  uint32_t *row = cv->pixels + (size_t)py * (size_t)cv->stride;
  uint32_t solid = rw_canvas_native(cv, f->brush.color);
  int covered = 0, end = imin(f->last + 1, cv->clip_x1 - cv->clip_x0);
  for (int i = f->first; i < end;) {
    int from = cv->clip_x0 + i, to;
    covered += f->change[i];
    do /* as long as the coverage stays the same */
      f->change[i++] = 0;
    while (i < end && f->change[i] == 0);
    to = cv->clip_x0 + i;
    if (covered <= 0)
      continue;
    if (f->brush.kind == RW_BRUSH_SOLID) {
      uint32_t alpha = share(f->brush.color >> 24, covered);
      if (alpha == 255u) {
        for (int x = from; x < to; ++x)
          row[x] = solid;
      } else {
        for (int x = from; x < to; ++x)
          rw_canvas_blend(&row[x], solid, alpha);
      }
    } else {
      paint_gradient(f, row, from, to, py, covered);
    }
  }
  if (f->last >= end)
    f->change[f->last] = f->change[end] = 0; /* what lies outside */
}

static void fill_rows(filler *f, int y0, int y1) {
  int active_count = 0, next = 0, s = f->cv->scale;
  for (int py = y0; py < y1; ++py) {
    int top = (f->crisp ? py / s * s : py) * UNIT, bottom = top + (f->crisp ? s : 1) * UNIT;
    int kept = 0, cuts;
    while (next < f->edge_count && f->edges[next].y0 < bottom)
      f->active[active_count++] = &f->edges[next++];
    for (int i = 0; i < active_count; ++i) {
      if (f->active[i]->y1 > top)
        f->active[kept++] = f->active[i];
    }
    active_count = kept;
    if (active_count == 0)
      continue;
    f->first = f->cv->clip_x1 - f->cv->clip_x0 + 1;
    f->last = 0;
    /* Where so many edges are close together, less precision is enough. */
    cuts = f->crisp ? 1 : active_count <= 64 ? 16 : active_count <= 256 ? 8 : 4;
    for (int i = 0; i < cuts; ++i)
      cut(f, active_count, top + (2 * i + 1) * (bottom - top) / (2 * cuts), FULL / UNIT / cuts);
    paint_row(f, py);
  }
}

void rw_canvas_fill(rw_canvas *cv, const rw_path *p, rw_brush brush) {
  rw_rect b = rw_path_bounds(p, 1.0f);
  int s = cv->scale;
  int y0 = imax(b.y * s, cv->clip_y0), y1 = imin((b.y + b.h) * s, cv->clip_y1);
  filler f = {0};
  size_t n = (size_t)p->point_count;

  if (n == 0u || y0 >= y1 || cv->clip_x0 >= cv->clip_x1 || b.x * s >= cv->clip_x1 ||
      (b.x + b.w) * s <= cv->clip_x0)
    return;
  f.cv = cv;
  f.brush = brush;
  f.crisp = p->crisp;
  f.even_odd = p->even_odd;
  f.edges = malloc(n * sizeof(*f.edges));
  f.active = malloc(n * sizeof(*f.active));
  f.sorted = malloc(n * sizeof(*f.sorted));
  f.change = calloc((size_t)(cv->clip_x1 - cv->clip_x0) + 2u, sizeof(*f.change));
  if (f.edges && f.active && f.sorted && f.change && prepare_brush(&f)) {
    add_edges(&f, p);
    fill_rows(&f, y0, y1);
  }
  free(f.edges);
  free(f.active);
  free(f.sorted);
  free(f.ramp);
  free(f.change);
}
