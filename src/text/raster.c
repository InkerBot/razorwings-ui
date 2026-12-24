/* From outlines to pixels. For every pixel, the area that is covered is computed exactly: each line
 * adds what it changes from its left to its right, and the sum along a row is the coverage. */
#include "face.h"

#include <stdlib.h>
#include <string.h>

#define MAX_SIDE 4096   /* pixels; larger glyphs are not drawn */
#define TOLERANCE 0.05f /* pixels between a curve and its lines */
#define MAX_SEGMENTS 64

typedef struct raster {
  float *sums; /* one more row and three more columns than there are pixels */
  int stride, w, h;
} raster;

static float clamp(float v, float most) { return v < 0.0f ? 0.0f : v > most ? most : v; }

static void add_line(raster *r, float x0, float y0, float x1, float y1) {
  float direction = 1.0f, slope, x;
  if (y0 == y1)
    return;
  if (y0 > y1) {
    float t = x0;
    x0 = x1;
    x1 = t;
    t = y0;
    y0 = y1;
    y1 = t;
    direction = -1.0f;
  }
  slope = (x1 - x0) / (y1 - y0);
  x = x0;
  for (int y = (int)y0; y < r->h && (float)y < y1; ++y) {
    float *row = r->sums + y * r->stride;
    float top = (float)y > y0 ? (float)y : y0, bottom = (float)(y + 1) < y1 ? (float)(y + 1) : y1;
    float dy = bottom - top, next = clamp(x + slope * dy, (float)r->w), d = dy * direction;
    float left = x < next ? x : next, right = x < next ? next : x;
    int first = (int)left, last = (int)right;
    last += (float)last < right; /* rounded up */
    if (last <= first + 1) {     /* all of it within one pixel */
      float middle = (left + right) * 0.5f - (float)first;
      row[first] += d * (1.0f - middle);
      row[first + 1] += d * middle;
    } else {
      float s = 1.0f / (right - left), into = 1.0f - (left - (float)first);
      float a = 0.5f * s * into * into, rest = right - (float)(last - 1);
      float end = 0.5f * s * rest * rest;
      row[first] += d * a;
      if (last == first + 2) {
        row[first + 1] += d * (1.0f - a - end);
      } else {
        float b = s * (into + 0.5f);
        row[first + 1] += d * (b - a);
        for (int i = first + 2; i < last - 1; ++i)
          row[i] += d * s;
        row[last - 1] += d * (1.0f - (b + (float)(last - first - 3) * s) - end);
      }
      row[last] += d * end;
    }
    x = next;
  }
}

/* The number of lines for a curve that is `bend` away from being straight. */
static int segments(float bend_x, float bend_y) {
  float bend = (bend_x < 0.0f ? -bend_x : bend_x) + (bend_y < 0.0f ? -bend_y : bend_y);
  int n = 1;
  while (n < MAX_SEGMENTS && (float)(n * n) * TOLERANCE * 4.0f < bend)
    ++n;
  return n;
}

static void add_quad(raster *r, const float *p) {
  int n = segments(p[0] - 2.0f * p[2] + p[4], p[1] - 2.0f * p[3] + p[5]);
  float x = p[0], y = p[1];
  for (int i = 1; i <= n; ++i) {
    float t = (float)i / (float)n, u = 1.0f - t;
    float nx = u * u * p[0] + 2.0f * u * t * p[2] + t * t * p[4];
    float ny = u * u * p[1] + 2.0f * u * t * p[3] + t * t * p[5];
    add_line(r, x, y, nx, ny);
    x = nx;
    y = ny;
  }
}

static void add_cubic(raster *r, const float *p) {
  float ax = p[0] - 2.0f * p[2] + p[4], ay = p[1] - 2.0f * p[3] + p[5];
  float bx = p[2] - 2.0f * p[4] + p[6], by = p[3] - 2.0f * p[5] + p[7];
  float x = p[0], y = p[1];
  int n, m = segments(3.0f * bx, 3.0f * by);
  n = segments(3.0f * ax, 3.0f * ay);
  n = n > m ? n : m;
  for (int i = 1; i <= n; ++i) {
    float t = (float)i / (float)n, u = 1.0f - t;
    float a = u * u * u, b = 3.0f * u * u * t, c = 3.0f * u * t * t, d = t * t * t;
    float nx = a * p[0] + b * p[2] + c * p[4] + d * p[6];
    float ny = a * p[1] + b * p[3] + c * p[5] + d * p[7];
    add_line(r, x, y, nx, ny);
    x = nx;
    y = ny;
  }
}

static int floor_int(float v) {
  int i = (int)v;
  return (float)i > v ? i - 1 : i;
}

/* Strokes become wider to the right, by any part of a pixel. */
static void embolden(raster *r, float by) {
  for (int y = 0; y < r->h; ++y) {
    float *row = r->sums + y * r->stride;
    for (float left = by; left > 0.0f; left -= 1.0f) {
      float part = left < 1.0f ? left : 1.0f;
      for (int x = r->w - 1; x > 0; --x) {
        float moved = row[x] + (row[x - 1] - row[x]) * part;
        row[x] = moved > row[x] ? moved : row[x];
      }
    }
  }
}

rwi_coverage rwi_rasterize(const rwi_outline *o, rwi_placement at) {
  static const int counts[] = {1, 1, 2, 3};
  static uint64_t serials;
  rwi_coverage c = {0};
  float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f, p[8] = {0.0f}, start[2] = {0.0f, 0.0f};
  const float *q = o->points;
  raster r;
  if (o->failed || o->point_count == 0)
    return c;
  for (int i = 0; i < o->point_count; ++i) {
    float x = o->points[2 * i] * at.xx + o->points[2 * i + 1] * at.slant + at.x;
    float y = -o->points[2 * i + 1] * at.yy;
    if (!(x > -1e6f && x < 1e6f && y > -1e6f && y < 1e6f)) /* also if it is not a number */
      return c;
    x0 = x < x0 ? x : x0;
    x1 = x > x1 ? x : x1;
    y0 = y < y0 ? y : y0;
    y1 = y > y1 ? y : y1;
  }
  c.x = floor_int(x0);
  c.y = floor_int(y0);
  r.w = floor_int(x1 + at.bold) + 1 - c.x;
  r.h = floor_int(y1) + 1 - c.y;
  if (r.w > MAX_SIDE || r.h > MAX_SIDE)
    return c;
  r.stride = r.w + 3;
  r.sums = calloc((size_t)r.stride * (size_t)(r.h + 1), sizeof(float));
  c.pixels = r.sums ? malloc((size_t)r.w * (size_t)r.h) : NULL;
  if (!c.pixels) {
    free(r.sums);
    return c;
  }
  for (int i = 0; i < o->verb_count; ++i) {
    int n = counts[o->verbs[i]];
    if (o->verbs[i] == RWI_MOVE) /* outlines are closed */
      add_line(&r, p[0], p[1], start[0], start[1]);
    for (int k = 1; k <= n; ++k, q += 2) {
      p[2 * k] = clamp(q[0] * at.xx + q[1] * at.slant + at.x - (float)c.x, (float)r.w);
      p[2 * k + 1] = clamp(-q[1] * at.yy - (float)c.y, (float)r.h);
    }
    if (o->verbs[i] == RWI_MOVE) {
      start[0] = p[2];
      start[1] = p[3];
    } else if (o->verbs[i] == RWI_LINE) {
      add_line(&r, p[0], p[1], p[2], p[3]);
    } else if (o->verbs[i] == RWI_QUAD) {
      add_quad(&r, p);
    } else {
      add_cubic(&r, p);
    }
    p[0] = p[2 * n];
    p[1] = p[2 * n + 1];
  }
  add_line(&r, p[0], p[1], start[0], start[1]);
  c.serial = ++serials;
  c.w = r.w;
  c.h = r.h;
  for (int y = 0; y < r.h; ++y) {
    float sum = 0.0f, *row = r.sums + y * r.stride;
    for (int x = 0; x < r.w; ++x) {
      sum += row[x];
      row[x] = sum < 0.0f ? -sum : sum;
      row[x] = row[x] < 1.0f ? row[x] : 1.0f;
    }
  }
  if (at.bold > 0.0f)
    embolden(&r, at.bold);
  for (int y = 0; y < r.h; ++y) {
    const float *row = r.sums + y * r.stride;
    for (int x = 0; x < r.w; ++x)
      c.pixels[y * r.w + x] = (uint8_t)(row[x] * 255.0f + 0.5f);
  }
  free(r.sums);
  return c;
}
