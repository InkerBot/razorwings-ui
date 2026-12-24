/* Outlines of TrueType fonts, also of variable ones. Hints are not executed: at the resolution of
 * today's screens and with smoothing they are of little use. */
#include "face.h"

#include <stdlib.h>
#include <string.h>

#define MAX_NESTING 8
#define MAX_POINTS 60000
#define PHANTOMS 4 /* points after those of a glyph that stand for its margins */

typedef struct point {
  float x, y;
  bool on;  /* the outline goes through it */
  bool end; /* the last one of a contour */
} point;

typedef struct loader {
  const rwi_face *face;
  point *at;
  int count, room;
  int parts; /* glyphs that have been loaded, against files that are made to explode */
} loader;

static bool reserve(loader *l, int extra) {
  int room = l->room ? l->room : 256;
  void *grown;
  if (l->count + extra <= l->room)
    return true;
  if (l->count + extra > MAX_POINTS)
    return false;
  while (room < l->count + extra)
    room *= 2;
  grown = realloc(l->at, (size_t)room * sizeof(*l->at));
  if (!grown)
    return false;
  l->at = grown;
  l->room = room;
  return true;
}

static rwi_bytes data_of(const rwi_face *f, uint32_t glyph) {
  uint32_t from = f->long_loca ? rwi_u32(f->loca, 4u * glyph) : 2u * rwi_u16(f->loca, 2u * glyph);
  uint32_t to =
      f->long_loca ? rwi_u32(f->loca, 4u * glyph + 4u) : 2u * rwi_u16(f->loca, 2u * glyph + 2u);
  return rwi_part(f->glyf, from, to > from ? to - from : 0u);
}

/* ---- Variations ---- */

/* The numbers of the points that are moved; NULL if that is all of them. False if out of memory. */
static bool read_points(rwi_bytes b, uint32_t *at, int **points, int *count) {
  uint32_t n = rwi_u8(b, (*at)++);
  int value = 0, done = 0;
  *points = NULL;
  if (n & 0x80u)
    n = (n & 0x7fu) << 8 | rwi_u8(b, (*at)++);
  *count = (int)n;
  if (n == 0u)
    return true;
  *points = malloc(n * sizeof(**points));
  if (!*points)
    return false;
  while (done < (int)n) {
    uint32_t control = rwi_u8(b, (*at)++);
    for (int k = (int)(control & 0x7fu) + 1; k > 0 && done < (int)n; --k) {
      if (control & 0x80u) {
        value += (int)rwi_u16(b, *at);
        *at += 2u;
      } else {
        value += (int)rwi_u8(b, (*at)++);
      }
      (*points)[done++] = value;
    }
    if (*at > b.size)
      break;
  }
  for (; done < (int)n; ++done)
    (*points)[done] = -1;
  return true;
}

static void read_deltas(rwi_bytes b, uint32_t *at, float *deltas, int count) {
  for (int done = 0; done < count;) {
    uint32_t control = rwi_u8(b, (*at)++);
    for (int k = (int)(control & 0x3fu) + 1; k > 0 && done < count; --k) {
      int v = 0;
      if (!(control & 0x80u)) {
        v = control & 0x40u ? rwi_i16(b, *at) : (int8_t)rwi_u8(b, *at);
        *at += control & 0x40u ? 2u : 1u;
      }
      deltas[done++] = (float)v;
    }
    if (*at > b.size)
      break;
  }
}

/* How much a set of changes counts at the position of the face. */
static float strength(const rwi_face *f, rwi_bytes data, uint32_t header, uint32_t flags,
                      uint32_t *size) {
  uint32_t axes = (uint32_t)f->axis_count, at = header + 4u, peak = at, between = 0u;
  rwi_bytes peaks = data;
  float scalar = 1.0f;
  if (flags & 0x8000u) {
    at += 2u * axes;
  } else {
    peaks = rwi_at32(f->gvar, 8u);
    peak = (flags & 0xfffu) * 2u * axes;
  }
  if (flags & 0x4000u) {
    between = at;
    at += 4u * axes;
  }
  *size = at - header;
  for (uint32_t i = 0u; i < axes; ++i) {
    float p = (float)rwi_i16(peaks, peak + 2u * i) / 16384.0f, v = f->position[i];
    float start = p < 0.0f ? p : 0.0f, end = p > 0.0f ? p : 0.0f;
    if (between) {
      start = (float)rwi_i16(data, between + 2u * i) / 16384.0f;
      end = (float)rwi_i16(data, between + 2u * (axes + i)) / 16384.0f;
    }
    if (p == 0.0f || v == p)
      continue;
    if (v <= start || v >= end)
      return 0.0f;
    scalar *= v < p ? (v - start) / (p - start) : (end - v) / (end - p);
  }
  return scalar;
}

/* A point that is not moved itself follows its neighbours that are. */
static float follow(float v, float a, float b, float da, float db) {
  if (a > b) {
    float t = a;
    a = b;
    b = t;
    t = da;
    da = db;
    db = t;
  }
  if (a == b)
    return da == db ? da : 0.0f;
  return v <= a ? da : v >= b ? db : da + (db - da) * (v - a) / (b - a);
}

static void fill_in(const point *p, const bool *moved, float *dx, float *dy, int first, int last) {
  int start = first, before;
  while (start <= last && !moved[start])
    ++start;
  if (start > last)
    return;
  before = start;
  for (int i = start;;) {
    int next = i;
    do
      next = next < last ? next + 1 : first;
    while (!moved[next] && next != start);
    for (int k = before < last ? before + 1 : first; k != next; k = k < last ? k + 1 : first) {
      if (moved[k])
        break;
      dx[k] = follow(p[k].x, p[before].x, p[next].x, dx[before], dx[next]);
      dy[k] = follow(p[k].y, p[before].y, p[next].y, dy[before], dy[next]);
    }
    before = i = next;
    if (next == start)
      break;
  }
}

/* Moves `count` points of a glyph, and the phantoms after them. */
static void vary(const rwi_face *f, uint32_t glyph, point *p, int count, bool contours) {
  const uint32_t n = (uint32_t)count + PHANTOMS;
  bool wide = rwi_u16(f->gvar, 14u) & 1u;
  uint32_t from =
      wide ? rwi_u32(f->gvar, 20u + 4u * glyph) : 2u * rwi_u16(f->gvar, 20u + 2u * glyph);
  uint32_t to = wide ? rwi_u32(f->gvar, 24u + 4u * glyph) : 2u * rwi_u16(f->gvar, 22u + 2u * glyph);
  rwi_bytes data = rwi_part(rwi_at32(f->gvar, 16u), from, to > from ? to - from : 0u);
  uint32_t tuples = rwi_u16(data, 0u), serial = rwi_u16(data, 2u), header = 4u;
  int *shared = NULL, shared_count = 0;
  float *memory;
  bool *moved;
  if (glyph >= rwi_u16(f->gvar, 12u) || data.size == 0u ||
      rwi_u16(f->gvar, 4u) != (uint32_t)f->axis_count)
    return;
  memory = malloc(n * (6u * sizeof(float) + sizeof(bool)));
  if (!memory)
    return;
  memset(memory, 0, 2u * n * sizeof(float)); /* the sums */
  moved = (bool *)(memory + 6u * n);
  if ((tuples & 0x8000u) && !read_points(data, &serial, &shared, &shared_count)) {
    free(memory);
    return;
  }
  for (uint32_t i = 0u; i < (tuples & 0xfffu); ++i) {
    uint32_t length = rwi_u16(data, header), flags = rwi_u16(data, header + 2u), size, at = serial;
    float scalar = strength(f, data, header, flags, &size);
    float *dx = memory + 2u * n, *dy = memory + 3u * n, *read = memory + 4u * n;
    int *own = NULL, *points = shared, listed = shared_count;
    header += size;
    serial += length;
    if (scalar == 0.0f)
      continue;
    if (flags & 0x2000u) {
      if (!read_points(data, &at, &own, &listed))
        break;
      points = own;
    }
    if (!points) {
      memset(dx, 0, 2u * n * sizeof(float));
      read_deltas(data, &at, dx, (int)n);
      read_deltas(data, &at, dy, (int)n);
    } else {
      int kept = listed < (int)n ? listed : (int)n; /* more than there are is a damaged file */
      memset(read, 0, 2u * n * sizeof(float));
      memset(dx, 0, 2u * n * sizeof(float));
      memset(moved, 0, n * sizeof(bool));
      read_deltas(data, &at, read, kept);
      read_deltas(data, &at, read + n, kept);
      for (int k = 0; k < kept; ++k) {
        if (points[k] >= 0 && points[k] < (int)n) {
          dx[points[k]] = read[k];
          dy[points[k]] = read[(int)n + k];
          moved[points[k]] = true;
        }
      }
      for (int first = 0, k = 0; contours && k < count; ++k) {
        if (p[k].end) {
          fill_in(p, moved, dx, dy, first, k);
          first = k + 1;
        }
      }
    }
    for (uint32_t k = 0u; k < n; ++k) {
      memory[k] += scalar * dx[k];
      memory[n + k] += scalar * dy[k];
    }
    free(own);
  }
  for (uint32_t k = 0u; k < n; ++k) {
    p[k].x += memory[k];
    p[k].y += memory[n + k];
  }
  free(shared);
  free(memory);
}

/* ---- Glyphs ---- */

/* Adds the points of a glyph, and after them the phantoms, which are not counted. */
static bool load(loader *l, uint32_t glyph, int nesting);

static bool add_phantoms(loader *l) {
  if (!reserve(l, PHANTOMS))
    return false;
  memset(l->at + l->count, 0, PHANTOMS * sizeof(*l->at));
  return true;
}

static bool load_simple(loader *l, rwi_bytes g, uint32_t glyph, int contours) {
  uint32_t ends = 10u, at = ends + 2u * (uint32_t)contours;
  int n = (int)rwi_u16(g, at - 2u) + 1, first = l->count, x = 0, y = 0;
  point *p;
  at += 2u + rwi_u16(g, at);
  if (n > MAX_POINTS || (uint32_t)n > g.size * 256u || !reserve(l, n + PHANTOMS))
    return false;
  p = l->at + first;
  memset(p, 0, (size_t)(n + PHANTOMS) * sizeof(*p));
  for (int i = 0; i < n;) { /* the flags are kept in x for now */
    uint32_t flags = rwi_u8(g, at++);
    int times = flags & 8u ? (int)rwi_u8(g, at++) + 1 : 1;
    for (; times > 0 && i < n; --times)
      p[i++].x = (float)flags;
  }
  for (int i = 0; i < n; ++i) {
    uint32_t flags = (uint32_t)p[i].x;
    if (flags & 2u) {
      int d = (int)rwi_u8(g, at++);
      x += flags & 16u ? d : -d;
    } else if (!(flags & 16u)) {
      x += rwi_i16(g, at);
      at += 2u;
    }
    p[i].x = (float)x;
    p[i].on = flags & 1u;
    p[i].y = (float)flags;
  }
  for (int i = 0; i < n; ++i) {
    uint32_t flags = (uint32_t)p[i].y;
    if (flags & 4u) {
      int d = (int)rwi_u8(g, at++);
      y += flags & 32u ? d : -d;
    } else if (!(flags & 32u)) {
      y += rwi_i16(g, at);
      at += 2u;
    }
    p[i].y = (float)y;
  }
  for (int i = 0; i < contours; ++i) {
    int end = (int)rwi_u16(g, ends + 2u * (uint32_t)i);
    if (end < n)
      p[end].end = true;
  }
  p[n - 1].end = true;
  if (l->face->varied && l->face->gvar.size)
    vary(l->face, glyph, p, n, true);
  l->count += n;
  return true;
}

typedef struct component {
  uint32_t flags, glyph;
  int a, b; /* a distance, or two points that have to meet */
  float m[4];
} component;

static bool next_component(rwi_bytes g, uint32_t *at, component *c) {
  if (*at + 4u > g.size)
    return false;
  c->flags = rwi_u16(g, *at);
  c->glyph = rwi_u16(g, *at + 2u);
  *at += 4u;
  if (c->flags & 1u) {
    c->a = c->flags & 2u ? rwi_i16(g, *at) : (int)rwi_u16(g, *at);
    c->b = c->flags & 2u ? rwi_i16(g, *at + 2u) : (int)rwi_u16(g, *at + 2u);
    *at += 4u;
  } else {
    c->a = c->flags & 2u ? (int8_t)rwi_u8(g, *at) : (int)rwi_u8(g, *at);
    c->b = c->flags & 2u ? (int8_t)rwi_u8(g, *at + 1u) : (int)rwi_u8(g, *at + 1u);
    *at += 2u;
  }
  c->m[0] = c->m[3] = 1.0f;
  c->m[1] = c->m[2] = 0.0f;
  if (c->flags & 8u) {
    c->m[0] = c->m[3] = (float)rwi_i16(g, *at) / 16384.0f;
    *at += 2u;
  } else if (c->flags & 0x40u) {
    c->m[0] = (float)rwi_i16(g, *at) / 16384.0f;
    c->m[3] = (float)rwi_i16(g, *at + 2u) / 16384.0f;
    *at += 4u;
  } else if (c->flags & 0x80u) {
    for (uint32_t i = 0u; i < 4u; ++i)
      c->m[i] = (float)rwi_i16(g, *at + 2u * i) / 16384.0f;
    *at += 8u;
  }
  return true;
}

static bool load_composite(loader *l, rwi_bytes g, uint32_t glyph, int nesting) {
  const int base = l->count;
  point moves[64 + PHANTOMS] = {{0.0f, 0.0f, false, false}};
  component c;
  uint32_t at = 10u;
  int n = 0;
  bool more = true;
  if (l->face->varied && l->face->gvar.size) {
    while (more && next_component(g, &at, &c)) {
      ++n;
      more = c.flags & 0x20u;
    }
    if (n <= 64)
      vary(l->face, glyph, moves, n, false);
    at = 10u;
    more = true;
  }
  for (int i = 0; more && next_component(g, &at, &c); ++i) {
    int first = l->count;
    float dx = (float)c.a, dy = (float)c.b;
    more = c.flags & 0x20u;
    if (!load(l, c.glyph, nesting + 1))
      continue;
    for (int k = first; k < l->count; ++k) {
      point *p = &l->at[k];
      float x = p->x, y = p->y;
      p->x = x * c.m[0] + y * c.m[2];
      p->y = x * c.m[1] + y * c.m[3];
    }
    if (!(c.flags & 2u)) {
      int to = base + c.a, from = first + c.b;
      bool known = c.a < first - base && c.b < l->count - first;
      dx = known ? l->at[to].x - l->at[from].x : 0.0f;
      dy = known ? l->at[to].y - l->at[from].y : 0.0f;
    } else if (n > 0 && n <= 64) {
      dx += moves[i].x;
      dy += moves[i].y;
    }
    for (int k = first; k < l->count; ++k) {
      l->at[k].x += dx;
      l->at[k].y += dy;
    }
  }
  if (!add_phantoms(l))
    return false;
  if (n > 0 && n <= 64)
    memcpy(l->at + l->count, moves + n, PHANTOMS * sizeof(*moves));
  return true;
}

static bool load(loader *l, uint32_t glyph, int nesting) {
  rwi_bytes g = data_of(l->face, glyph);
  int contours = rwi_i16(g, 0u);
  if (glyph >= (uint32_t)l->face->glyph_count || nesting > MAX_NESTING || ++l->parts > 256)
    return false;
  if (g.size < 10u || contours == 0) { /* white space; its width can change nevertheless */
    if (!add_phantoms(l))
      return false;
    if (l->face->varied && l->face->gvar.size)
      vary(l->face, glyph, l->at + l->count, 0, false);
    return true;
  }
  return contours > 0 ? load_simple(l, g, glyph, contours) : load_composite(l, g, glyph, nesting);
}

/* ---- From points to curves ---- */

static void add_contour(rwi_outline *o, const point *p, int n) {
  int first = 0;
  float start[2], quad[4];
  bool pending = false;
  while (first < n && !p[first].on)
    ++first;
  if (first < n) {
    start[0] = p[first].x;
    start[1] = p[first].y;
  } else { /* there is always a point halfway between two that the outline does not go through */
    first = 0;
    start[0] = (p[n - 1].x + p[0].x) / 2.0f;
    start[1] = (p[n - 1].y + p[0].y) / 2.0f;
    --first;
  }
  rwi_outline_add(o, RWI_MOVE, start);
  for (int i = 1; i <= n; ++i) {
    const point *at = &p[(first + i) % n];
    if (i == n && first >= 0)
      break; /* back at the start */
    if (at->on) {
      float line[2] = {at->x, at->y};
      quad[2] = at->x;
      quad[3] = at->y;
      rwi_outline_add(o, pending ? RWI_QUAD : RWI_LINE, pending ? quad : line);
      pending = false;
      continue;
    }
    if (pending) {
      quad[2] = (quad[0] + at->x) / 2.0f;
      quad[3] = (quad[1] + at->y) / 2.0f;
      rwi_outline_add(o, RWI_QUAD, quad);
    }
    quad[0] = at->x;
    quad[1] = at->y;
    pending = true;
  }
  if (pending) {
    quad[2] = start[0];
    quad[3] = start[1];
    rwi_outline_add(o, RWI_QUAD, quad);
  }
}

bool rwi_truetype_outline(const rwi_face *f, uint32_t glyph, rwi_outline *out,
                          float *advance_change) {
  loader l = {f, NULL, 0, 0, 0};
  bool ok = load(&l, glyph, 0);
  *advance_change = ok ? l.at[l.count + 1].x - l.at[l.count].x : 0.0f;
  for (int i = 0, first = 0; ok && out && i < l.count; ++i) {
    if (l.at[i].end) {
      if (i > first)
        add_contour(out, l.at + first, i + 1 - first);
      first = i + 1;
    }
  }
  free(l.at);
  return ok;
}
