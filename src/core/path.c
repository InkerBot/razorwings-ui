/* Paths: building them from lines and curves, and the outline of a stroke. fill.c fills them. */
#include "internal.h"

#include <razorwings/path.h>

#include <stdlib.h>
#include <string.h>

/* How far a curve may be from the lines it is made of, in logical pixels. */
#define TOLERANCE 0.02f

/* ---- Arithmetic, without the math library ---- */

static float fmin2(float a, float b) { return a < b ? a : b; }
static float fmax2(float a, float b) { return a > b ? a : b; }

static float root(float v) {
  float x;
  uint32_t bits;
  if (!(v > 0.0f))
    return 0.0f;
  memcpy(&bits, &v, sizeof(bits));
  bits = (bits >> 1) + 0x1fbd1df5u;
  memcpy(&x, &bits, sizeof(x));
  for (int i = 0; i < 3; ++i)
    x = 0.5f * (x + v / x);
  return x;
}

static float sine(float degrees) {
  float turns = degrees / 360.0f, x, x2;
  if (!(turns > -1e6f && turns < 1e6f)) /* no precision left, or not a number */
    return 0.0f;
  turns -= (float)(int64_t)turns;
  turns += turns < 0.0f ? 1.0f : 0.0f;
  x = turns > 0.75f ? turns - 1.0f : turns > 0.25f ? 0.5f - turns : turns; /* -1/4 to 1/4 */
  x *= 6.28318531f;
  x2 = x * x;
  return x * (1.0f - x2 / 6.0f * (1.0f - x2 / 20.0f * (1.0f - x2 / 42.0f * (1.0f - x2 / 72.0f))));
}

static float cosine(float degrees) { return sine(degrees + 90.0f); }

/* ---- Building ---- */

/* Room for one more element. Without memory the shape stays incomplete. */
static bool reserve(void **at, int count, int *room, size_t size) {
  if (count == *room) {
    int more = *room ? *room * 2 : 16;
    void *grown = realloc(*at, (size_t)more * size);
    if (!grown)
      return false;
    *at = grown;
    *room = more;
  }
  return true;
}

static void add_point(rw_path *p, float x, float y) {
  void *at = p->points;
  if (reserve(&at, p->point_count, &p->point_room, sizeof(*p->points))) {
    p->points = at;
    p->points[p->point_count++] = (rw_point){x, y};
  }
}

void rw_path_clear(rw_path *p) { p->point_count = p->part_count = 0; }

void rw_path_free(rw_path *p) {
  free(p->points);
  free(p->parts);
  memset(p, 0, sizeof(*p));
}

void rw_path_move(rw_path *p, float x, float y) {
  void *at = p->parts;
  if (!reserve(&at, p->part_count, &p->part_room, sizeof(*p->parts)))
    return;
  p->parts = at;
  p->parts[p->part_count++] = p->point_count * 2;
  add_point(p, x, y);
}

/* After a part has been closed, the next one begins where it did. */
static bool is_open(const rw_path *p) {
  return p->part_count > 0 && !(p->parts[p->part_count - 1] & 1);
}

static rw_point here(rw_path *p, float x, float y) {
  if (!is_open(p) || p->point_count == 0) {
    if (p->part_count > 0 && p->point_count > 0) {
      rw_point first = p->points[p->parts[p->part_count - 1] / 2];
      x = first.x;
      y = first.y;
    }
    rw_path_move(p, x, y);
  }
  return p->point_count > 0 ? p->points[p->point_count - 1] : (rw_point){x, y};
}

void rw_path_line(rw_path *p, float x, float y) {
  here(p, x, y);
  add_point(p, x, y);
}

/* Number of lines for a curve whose second derivative is up to `bend`: over 1/n of the curve, a
 * line is off by bend / (8 n^2). */
static int pieces(float bend) {
  float n = root(bend / (8.0f * TOLERANCE));
  if (!(n < 500.0f)) /* also if it is not a number */
    return 500;
  return n < 1.0f ? 1 : (int)n + 1;
}

void rw_path_quad(rw_path *p, float cx, float cy, float x, float y) {
  rw_point a = here(p, cx, cy);
  float dx = a.x - 2.0f * cx + x, dy = a.y - 2.0f * cy + y;
  int n = pieces(2.0f * root(dx * dx + dy * dy));
  for (int i = 1; i <= n; ++i) {
    float t = (float)i / (float)n, s = 1.0f - t;
    add_point(p, s * s * a.x + 2.0f * s * t * cx + t * t * x,
              s * s * a.y + 2.0f * s * t * cy + t * t * y);
  }
}

void rw_path_cubic(rw_path *p, float ax, float ay, float bx, float by, float x, float y) {
  rw_point o = here(p, ax, ay);
  float ux = o.x - 2.0f * ax + bx, uy = o.y - 2.0f * ay + by;
  float vx = ax - 2.0f * bx + x, vy = ay - 2.0f * by + y;
  int n = pieces(6.0f * root(fmax2(ux * ux + uy * uy, vx * vx + vy * vy)));
  for (int i = 1; i <= n; ++i) {
    float t = (float)i / (float)n, s = 1.0f - t;
    float k0 = s * s * s, k1 = 3.0f * s * s * t, k2 = 3.0f * s * t * t, k3 = t * t * t;
    add_point(p, k0 * o.x + k1 * ax + k2 * bx + k3 * x, k0 * o.y + k1 * ay + k2 * by + k3 * y);
  }
}

/* `with_first`: also the point at which it begins. */
static void arc(rw_path *p, float cx, float cy, float rx, float ry, float from, float to,
                bool with_first) {
  float turn = (to - from) / 57.2957795f;
  int n = pieces(fmax2(rx, ry) * turn * turn);
  for (int i = with_first ? 0 : 1; i <= n; ++i) {
    float angle = from + (to - from) * (float)i / (float)n;
    add_point(p, cx + rx * cosine(angle), cy + ry * sine(angle));
  }
}

void rw_path_arc(rw_path *p, float cx, float cy, float radius, float from, float to) {
  bool joins = is_open(p);
  if (!joins)
    rw_path_move(p, cx + radius * cosine(from), cy + radius * sine(from));
  arc(p, cx, cy, radius, radius, from, to, joins);
}

void rw_path_close(rw_path *p) {
  if (p->part_count > 0)
    p->parts[p->part_count - 1] |= 1;
}

void rw_path_rect(rw_path *p, float x, float y, float w, float h) {
  rw_path_move(p, x, y);
  add_point(p, x + w, y);
  add_point(p, x + w, y + h);
  add_point(p, x, y + h);
  rw_path_close(p);
}

void rw_path_rrect(rw_path *p, float x, float y, float w, float h, float radius) {
  float r = fmin2(radius, fmin2(w, h) / 2.0f);
  if (!(r > 0.0f)) {
    rw_path_rect(p, x, y, w, h);
    return;
  }
  rw_path_move(p, x + r, y);
  arc(p, x + w - r, y + r, r, r, -90.0f, 0.0f, true);
  arc(p, x + w - r, y + h - r, r, r, 0.0f, 90.0f, true);
  arc(p, x + r, y + h - r, r, r, 90.0f, 180.0f, true);
  arc(p, x + r, y + r, r, r, 180.0f, 270.0f, true);
  rw_path_close(p);
}

void rw_path_ellipse(rw_path *p, float cx, float cy, float rx, float ry) {
  rw_path_move(p, cx + rx, cy);
  arc(p, cx, cy, rx, ry, 0.0f, 360.0f, false);
  rw_path_close(p);
}

/* ---- Questions ---- */

/* The points of part `i`. */
static const rw_point *part_at(const rw_path *p, int i, int *count, bool *closed) {
  int first = p->parts[i] / 2;
  *count = (i + 1 < p->part_count ? p->parts[i + 1] / 2 : p->point_count) - first;
  *closed = p->parts[i] & 1;
  return p->points + first;
}

bool rw_path_contains(const rw_path *p, float x, float y) {
  int winding = 0, crossings = 0;
  for (int i = 0; i < p->part_count; ++i) {
    int n;
    bool closed;
    const rw_point *at = part_at(p, i, &n, &closed);
    for (int k = 0; k < n; ++k) {
      rw_point a = at[k], b = at[k + 1 < n ? k + 1 : 0];
      bool down = a.y <= y && b.y > y, up = b.y <= y && a.y > y;
      if ((down || up) && a.x + (y - a.y) / (b.y - a.y) * (b.x - a.x) > x) {
        winding += down ? 1 : -1;
        ++crossings;
      }
    }
  }
  return p->even_odd ? (crossings & 1) != 0 : winding != 0;
}

static int floor_to_int(float v) {
  int i;
  v = v > -1e6f ? fmin2(v, 1e6f) : -1e6f; /* also if it is not a number */
  i = (int)v;
  return (float)i > v ? i - 1 : i;
}

rw_rect rw_path_bounds(const rw_path *p, float margin) {
  float x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f;
  int left, top;
  if (p->point_count == 0)
    return (rw_rect){0, 0, 0, 0};
  for (int i = 0; i < p->point_count; ++i) {
    rw_point a = p->points[i];
    x0 = i ? fmin2(x0, a.x) : a.x;
    y0 = i ? fmin2(y0, a.y) : a.y;
    x1 = i ? fmax2(x1, a.x) : a.x;
    y1 = i ? fmax2(y1, a.y) : a.y;
  }
  left = floor_to_int(x0 - margin);
  top = floor_to_int(y0 - margin);
  return (rw_rect){left, top, floor_to_int(x1 + margin) + 1 - left,
                   floor_to_int(y1 + margin) + 1 - top};
}

/* ---- Strokes: a rectangle for each line, and something round at the corners ---- */

/* All pieces turn the same way, so that together they are one shape. */
static void add_disc(rw_path *out, rw_point c, float r) {
  rw_path_move(out, c.x + r, c.y);
  arc(out, c.x, c.y, r, r, 0.0f, 360.0f, false);
  rw_path_close(out);
}

static void add_piece(rw_path *out, rw_point a, rw_point b, rw_point across) {
  rw_path_move(out, a.x + across.x, a.y + across.y);
  add_point(out, b.x + across.x, b.y + across.y);
  add_point(out, b.x - across.x, b.y - across.y);
  add_point(out, a.x - across.x, a.y - across.y);
  rw_path_close(out);
}

/* Points of the arc between the ends of `u` and `v`, which are equally long and less than half a
 * turn apart. */
static void add_corner(rw_path *out, rw_point c, rw_point u, rw_point v, float r, int depth) {
  rw_point m = {u.x + v.x, u.y + v.y};
  float len = root(m.x * m.x + m.y * m.y); /* 2 r minus twice the error of a straight line */
  if (depth > 0 && 2.0f * r - len > 2.0f * TOLERANCE && len > 0.0f) {
    m.x *= r / len;
    m.y *= r / len;
    add_corner(out, c, u, m, r, depth - 1);
    add_point(out, c.x + m.x, c.y + m.y);
    add_corner(out, c, m, v, r, depth - 1);
  }
}

/* Fills the gap on the outside of a turn. `u` and `v` are across the lines at `c`. */
static void add_wedge(rw_path *out, rw_point c, rw_point u, rw_point v, float r) {
  if (u.x * v.y - u.y * v.x < 0.0f) { /* to the left, so the gap is on the right */
    rw_point swap = {-u.x, -u.y};
    u = (rw_point){-v.x, -v.y};
    v = swap;
  }
  rw_path_move(out, c.x, c.y);
  add_point(out, c.x + u.x, c.y + u.y);
  add_corner(out, c, u, v, r, 6);
  add_point(out, c.x + v.x, c.y + v.y);
  rw_path_close(out);
}

/* Something round where a line turns from `u` to `v`. */
static void add_joint(rw_path *out, rw_point c, rw_point u, rw_point v, float r) {
  float along = (u.x * v.x + u.y * v.y) / (r * r);
  if (along < -0.99f)
    add_disc(out, c, r); /* turns back */
  else if (along < 0.99999f)
    add_wedge(out, c, u, v, r);
}

/* One continuous line of `n` points. */
static void outline(rw_path *out, const rw_point *at, int n, bool closed, const rw_pen *pen) {
  float r = pen->width / 2.0f;
  rw_point before = {0.0f, 0.0f}, first = before; /* across the line, half its width long */
  bool any = false;
  for (int i = 0; i < (closed ? n + 1 : n); ++i) {
    rw_point a = at[i > 0 ? (i - 1) % n : 0], b = at[i % n], across;
    float dx = b.x - a.x, dy = b.y - a.y, len = root(dx * dx + dy * dy);
    if (!(len > 1e-4f))
      continue;
    across.x = dy / len * r;
    across.y = -dx / len * r;
    add_piece(out, a, b, across);
    if (any)
      add_joint(out, a, before, across, r);
    else
      first = across;
    before = across;
    any = true;
  }
  if (any && closed)
    add_joint(out, at[0], before, first, r);
  if ((!closed || !any) && pen->round) {
    add_disc(out, at[0], r);
    if (any)
      add_disc(out, at[n - 1], r);
  }
}

/* Cuts a line into dashes. */
static void outline_dashes(rw_path *out, const rw_point *at, int n, bool closed,
                           const rw_pen *pen) {
  rw_path dash = {0};
  float left = pen->dash; /* of this dash or gap */
  bool on = true;
  rw_path_move(&dash, at[0].x, at[0].y);
  for (int i = 1; i < (closed ? n + 1 : n); ++i) {
    rw_point a = at[i - 1], b = at[i % n];
    float dx = b.x - a.x, dy = b.y - a.y, len = root(dx * dx + dy * dy), done = 0.0f;
    if (!(len < 1e5f))
      continue; /* far too many dashes to be meant */
    while (len - done > left) {
      done += left;
      if (on) {
        add_point(&dash, a.x + dx * done / len, a.y + dy * done / len);
        outline(out, dash.points, dash.point_count, false, pen);
      }
      rw_path_clear(&dash);
      on = !on;
      if (on)
        rw_path_move(&dash, a.x + dx * done / len, a.y + dy * done / len);
      left = on ? pen->dash : pen->gap;
    }
    left -= len - done;
    if (on)
      add_point(&dash, b.x, b.y);
  }
  if (on && dash.point_count > 0)
    outline(out, dash.points, dash.point_count, false, pen);
  rw_path_free(&dash);
}

void rwi_stroke_outline(const rw_path *p, rw_pen pen, rw_path *out) {
  for (int i = 0; i < p->part_count && pen.width > 0.0f; ++i) {
    int n;
    bool closed;
    const rw_point *at = part_at(p, i, &n, &closed);
    if (n == 0)
      continue;
    if (pen.dash >= 0.25f && pen.gap >= 0.25f)
      outline_dashes(out, at, n, closed, &pen);
    else
      outline(out, at, n, closed, &pen);
  }
  out->crisp = p->crisp;
}

void rw_canvas_stroke(rw_canvas *cv, const rw_path *p, rw_pen pen, rw_brush brush) {
  rw_path out = {0};
  rwi_stroke_outline(p, pen, &out);
  rw_canvas_fill(cv, &out, brush);
  rw_path_free(&out);
}
