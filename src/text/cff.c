/* Outlines of OpenType fonts that have them in the format of PostScript: CFF, and CFF2 for variable
 * fonts. */
#include "face.h"

#include <string.h>

#define MAX_STACK 513
#define MAX_CALLS 10
#define MAX_REGIONS 64
#define MAX_STEPS 200000 /* against files that never come to an end */

/* ---- Lists ---- */

typedef struct list {
  rwi_bytes data;
  uint32_t count, size; /* of an offset */
  uint32_t offsets, items;
} list;

/* What follows it begins at `*end`. */
static list read_list(rwi_bytes b, bool wide, uint32_t *end) {
  list l = {b, wide ? rwi_u32(b, 0u) : rwi_u16(b, 0u), 0u, wide ? 5u : 3u, 0u};
  uint32_t head = wide ? 4u : 2u, last = 0u;
  if (l.count == 0u || l.count > b.size) {
    l.count = 0u;
    *end = head;
    return l;
  }
  l.size = rwi_u8(b, head);
  l.items = l.offsets + (l.count + 1u) * l.size - 1u;
  for (uint32_t k = 0u; k < l.size; ++k)
    last = last << 8 | rwi_u8(b, l.offsets + l.count * l.size + k);
  *end = l.items + last;
  return l;
}

static rwi_bytes item(const list *l, uint32_t i) {
  uint32_t from = 0u, to = 0u;
  if (i >= l->count)
    return rwi_part(l->data, 0u, 0u);
  for (uint32_t k = 0u; k < l->size; ++k) {
    from = from << 8 | rwi_u8(l->data, l->offsets + i * l->size + k);
    to = to << 8 | rwi_u8(l->data, l->offsets + (i + 1u) * l->size + k);
  }
  return rwi_part(l->data, l->items + from, to > from ? to - from : 0u);
}

static list list_at(rwi_bytes b, bool wide) {
  uint32_t end;
  return read_list(b, wide, &end);
}

/* ---- Dictionaries ---- */

static float real(rwi_bytes b, uint32_t *at) {
  float value = 0.0f, place = 0.0f, sign = 1.0f;
  int exponent = 0, direction = 0;
  for (bool done = false; !done && *at < b.size; ++*at) {
    uint32_t two = rwi_u8(b, *at);
    for (int k = 4; k >= 0 && !done; k -= 4) {
      uint32_t c = (two >> k) & 15u;
      if (c <= 9u && direction) {
        exponent = exponent < 100 ? exponent * 10 + (int)c : exponent;
      } else if (c <= 9u && place != 0.0f) {
        value += (float)c * place;
        place *= 0.1f;
      } else if (c <= 9u) {
        value = value * 10.0f + (float)c;
      } else if (c == 10u) {
        place = 0.1f;
      } else if (c == 11u || c == 12u) {
        direction = c == 11u ? 1 : -1;
      } else if (c == 14u) {
        sign = -1.0f;
      } else {
        done = true;
      }
    }
  }
  for (; exponent > 0; --exponent)
    value *= direction > 0 ? 10.0f : 0.1f;
  return sign * value;
}

/* Reads the numbers before an operator, as many as fit. False if there is no such operator. */
static bool lookup(rwi_bytes dict, uint32_t op, float *values, int count) {
  float stack[48];
  int n = 0;
  for (uint32_t at = 0u; at < dict.size;) {
    uint32_t c = rwi_u8(dict, at++);
    float v = 0.0f;
    if (c <= 21u || c == 24u) { /* 22 and 23 only occur with variable fonts */
      if (c == 12u)
        c = 0x0c00u | rwi_u8(dict, at++);
      if (c == op) {
        for (int i = 0; i < count; ++i)
          values[i] = i < n ? stack[i] : 0.0f;
        return n > 0;
      }
      n = 0;
      continue;
    }
    if (c == 22u || c == 23u) {
      if (c == op && n > 0) {
        values[0] = stack[0];
        return true;
      }
      n = 0;
      continue;
    }
    if (c == 28u) {
      v = (float)rwi_i16(dict, at);
      at += 2u;
    } else if (c == 29u) {
      v = (float)(int)rwi_u32(dict, at);
      at += 4u;
    } else if (c == 30u) {
      v = real(dict, &at);
    } else if (c >= 32u && c <= 246u) {
      v = (float)((int)c - 139);
    } else if (c >= 247u && c <= 250u) {
      v = (float)(((int)c - 247) * 256 + (int)rwi_u8(dict, at++) + 108);
    } else if (c >= 251u && c <= 254u) {
      v = (float)(-((int)c - 251) * 256 - (int)rwi_u8(dict, at++) - 108);
    }
    if (n < 48)
      stack[n++] = v;
  }
  return false;
}

/* An offset; floats are exact up to 16 million, and larger ones are read again as a whole number.
 */
static uint32_t offset_of(rwi_bytes dict, uint32_t op, int which) {
  uint32_t numbers[4] = {0u};
  int n = 0;
  for (uint32_t at = 0u; at < dict.size;) {
    uint32_t c = rwi_u8(dict, at++), v = 0u;
    if (c <= 24u) {
      if (c == 12u)
        c = 0x0c00u | rwi_u8(dict, at++);
      if (c == op)
        return which < n ? numbers[which] : 0u;
      n = 0;
      continue;
    }
    if (c == 28u) {
      v = (uint32_t)rwi_i16(dict, at);
      at += 2u;
    } else if (c == 29u) {
      v = rwi_u32(dict, at);
      at += 4u;
    } else if (c == 30u) {
      (void)real(dict, &at);
    } else if (c >= 32u && c <= 246u) {
      v = c - 139u;
    } else if (c >= 247u && c <= 250u) {
      v = (c - 247u) * 256u + rwi_u8(dict, at++) + 108u;
    } else if (c >= 251u && c <= 254u) {
      ++at;
    }
    if (n < 4)
      numbers[n++] = v;
  }
  return 0u;
}

bool rwi_cff_open(rwi_face *f, rwi_bytes b, bool version2) {
  rwi_cff *c = &f->cff;
  uint32_t head = rwi_u8(b, 2u), next = head, end;
  float m[6];
  rwi_bytes top;
  memset(c, 0, sizeof(*c));
  c->data = b;
  c->version2 = version2;
  if (version2) {
    top = rwi_part(b, head, rwi_u16(b, 3u));
    next = head + rwi_u16(b, 3u);
    c->variations = rwi_from(b, offset_of(top, 24u, 0) + 2u);
    if (!offset_of(top, 24u, 0))
      c->variations.size = 0u;
  } else {
    list tops;
    (void)read_list(rwi_from(b, next), false, &end); /* names */
    next += end;
    tops = read_list(rwi_from(b, next), false, &end);
    top = item(&tops, 0u);
    next += end;
    (void)read_list(rwi_from(b, next), false, &end); /* strings */
    next += end;
  }
  c->subrs = rwi_from(b, next);
  c->glyphs = rwi_from(b, offset_of(top, 17u, 0));
  if (offset_of(top, 0x0c24u, 0)) {
    c->cid = true;
    c->fd_array = rwi_from(b, offset_of(top, 0x0c24u, 0));
    if (offset_of(top, 0x0c25u, 0))
      c->fd_select = rwi_from(b, offset_of(top, 0x0c25u, 0));
  } else {
    c->private_size = offset_of(top, 18u, 0);
    c->private_offset = offset_of(top, 18u, 1);
  }
  c->matrix[0] = c->matrix[3] = 1.0f;
  if (lookup(top, 0x0c07u, m, 6) && m[0] > 0.0f) {
    for (int i = 0; i < 4; ++i)
      c->matrix[i] = m[i] * (float)f->units;
  }
  return offset_of(top, 17u, 0) != 0u && list_at(c->glyphs, version2).count > 0u;
}

/* The dictionary that a glyph belongs to. */
static uint32_t select_fd(const rwi_cff *c, uint32_t glyph) {
  rwi_bytes s = c->fd_select;
  uint32_t format = rwi_u8(s, 0u), lo = 0u, hi;
  bool wide = format == 4u;
  if (!s.size)
    return 0u;
  if (format == 0u)
    return rwi_u8(s, 1u + glyph);
  hi = wide ? rwi_u32(s, 1u) : rwi_u16(s, 1u);
  hi = hi < s.size ? hi : 0u;
  while (hi - lo > 1u && hi > lo) {
    uint32_t mid = (lo + hi) / 2u;
    uint32_t first = wide ? rwi_u32(s, 5u + 6u * mid) : rwi_u16(s, 3u + 3u * mid);
    if (first <= glyph)
      lo = mid;
    else
      hi = mid;
  }
  return wide ? rwi_u16(s, 9u + 6u * lo) : rwi_u8(s, 5u + 3u * lo);
}

/* ---- Programs ---- */

typedef struct machine {
  const rwi_face *face;
  rwi_outline *out;
  list global, local;
  float stack[MAX_STACK];
  int count;
  int hints;
  float x, y;
  bool open, done;
  bool any; /* the width in front has been seen */
  int steps;
  float scalars[MAX_REGIONS];
  int regions;
} machine;

static void place(const machine *m, float *out, float x, float y) {
  const float *a = m->face->cff.matrix;
  out[0] = x * a[0] + y * a[2];
  out[1] = x * a[1] + y * a[3];
}

static void move(machine *m, float dx, float dy) {
  float p[2];
  m->x += dx;
  m->y += dy;
  place(m, p, m->x, m->y);
  rwi_outline_add(m->out, RWI_MOVE, p);
  m->open = true;
}

static void line(machine *m, float dx, float dy) {
  float p[2];
  if (!m->open)
    move(m, 0.0f, 0.0f);
  m->x += dx;
  m->y += dy;
  place(m, p, m->x, m->y);
  rwi_outline_add(m->out, RWI_LINE, p);
}

static void curve(machine *m, float ax, float ay, float bx, float by, float cx, float cy) {
  float p[6];
  if (!m->open)
    move(m, 0.0f, 0.0f);
  ax += m->x;
  ay += m->y;
  bx += ax;
  by += ay;
  m->x = bx + cx;
  m->y = by + cy;
  place(m, p, ax, ay);
  place(m, p + 2, bx, by);
  place(m, p + 4, m->x, m->y);
  rwi_outline_add(m->out, RWI_CUBIC, p);
}

/* Which regions of the font count here, and how much. */
static void choose_regions(machine *m, uint32_t outer) {
  rwi_bytes store = m->face->cff.variations;
  rwi_bytes data =
      outer < rwi_u16(store, 6u) ? rwi_at32(store, 8u + 4u * outer) : rwi_part(store, 0u, 0u);
  m->regions = (int)rwi_u16(data, 4u);
  m->regions = m->regions < MAX_REGIONS ? m->regions : MAX_REGIONS;
  for (int i = 0; i < m->regions; ++i)
    m->scalars[i] = rwi_variation_scalar(m->face, store, rwi_u16(data, 6u + 2u * (uint32_t)i));
}

/* A number on the stack that ought to be one of a list; what cannot be becomes 0. */
static uint32_t to_index(float v) { return v > 0.0f && v < 65536.0f ? (uint32_t)v : 0u; }

static void blend(machine *m) {
  int n = m->count > 0 ? (int)to_index(m->stack[m->count - 1]) : 0;
  int first = m->count - 1 - n * (m->regions + 1);
  if (n <= 0 || first < 0) {
    m->count = 0;
    return;
  }
  for (int i = 0; i < n; ++i) {
    for (int k = 0; k < m->regions; ++k)
      m->stack[first + i] += m->scalars[k] * m->stack[first + n + i * m->regions + k];
  }
  m->count = first + n;
}

/* Curves that begin along one axis and end along the other, in turn. */
static void turning_curves(machine *m, bool horizontal) {
  const float *s = m->stack;
  for (int i = 0; i + 4 <= m->count; i += 4, horizontal = !horizontal) {
    float last = m->count - i == 5 ? s[i + 4] : 0.0f;
    if (horizontal)
      curve(m, s[i], 0.0f, s[i + 1], s[i + 2], last, s[i + 3]);
    else
      curve(m, 0.0f, s[i], s[i + 1], s[i + 2], s[i + 3], last);
  }
}

static void flex(machine *m, uint32_t op) {
  const float *s = m->stack;
  if (op == 35u && m->count >= 12) {
    curve(m, s[0], s[1], s[2], s[3], s[4], s[5]);
    curve(m, s[6], s[7], s[8], s[9], s[10], s[11]);
  } else if (op == 34u && m->count >= 7) {
    curve(m, s[0], 0.0f, s[1], s[2], s[3], 0.0f);
    curve(m, s[4], 0.0f, s[5], -s[2], s[6], 0.0f);
  } else if (op == 36u && m->count >= 9) {
    curve(m, s[0], s[1], s[2], s[3], s[4], 0.0f);
    curve(m, s[5], 0.0f, s[6], s[7], s[8], -(s[1] + s[3] + s[7]));
  } else if (op == 37u && m->count >= 11) {
    float dx = s[0] + s[2] + s[4] + s[6] + s[8], dy = s[1] + s[3] + s[5] + s[7] + s[9];
    bool wide = (dx < 0.0f ? -dx : dx) > (dy < 0.0f ? -dy : dy);
    curve(m, s[0], s[1], s[2], s[3], s[4], s[5]);
    curve(m, s[6], s[7], s[8], s[9], wide ? s[10] : -dx, wide ? -dy : s[10]);
  }
}

static bool run(machine *m, rwi_bytes code, int calls);

static void call(machine *m, const list *subrs, int calls) {
  int bias = subrs->count < 1240u ? 107 : subrs->count < 33900u ? 1131 : 32768;
  float top = m->count > 0 ? m->stack[--m->count] : -40000.0f;
  int number = top > -33000.0f && top < 66000.0f ? (int)top + bias : -1;
  if (number >= 0 && calls < MAX_CALLS)
    (void)run(m, item(subrs, (uint32_t)number), calls + 1);
}

static void draw_glyph(machine *m, uint32_t glyph) {
  list glyphs = list_at(m->face->cff.glyphs, m->face->cff.version2);
  m->count = m->hints = 0;
  m->x = m->y = 0.0f;
  m->open = m->done = m->any = false;
  (void)run(m, item(&glyphs, glyph), 0);
}

/* The width of the glyph may come before the first operator: drops it if there is one more number
 * than that needs. */
static void skip_width(machine *m, bool present) {
  if (!m->any && present && m->count > 0 && !m->face->cff.version2) {
    memmove(m->stack, m->stack + 1, (size_t)(m->count - 1) * sizeof(m->stack[0]));
    --m->count;
  }
  m->any = true;
}

/* An operator that takes everything on the stack. */
static void draw(machine *m, uint32_t op) {
  const float *s = m->stack;
  int n = m->count, i = 0;
  switch (op) {
  case 21: /* rmoveto */
    skip_width(m, n > 2);
    move(m, m->count > 1 ? s[0] : 0.0f, m->count > 1 ? s[1] : 0.0f);
    break;
  case 22: /* hmoveto */
  case 4:  /* vmoveto */
    skip_width(m, n > 1);
    move(m, op == 22u && m->count ? s[0] : 0.0f, op == 4u && m->count ? s[0] : 0.0f);
    break;
  case 5: /* rlineto */
    for (; i + 2 <= n; i += 2)
      line(m, s[i], s[i + 1]);
    break;
  case 6: /* hlineto */
  case 7: /* vlineto */
    for (; i < n; ++i)
      line(m, (op == 6u) == (i % 2 == 0) ? s[i] : 0.0f, (op == 6u) == (i % 2 == 0) ? 0.0f : s[i]);
    break;
  case 8:  /* rrcurveto */
  case 24: /* rcurveline */
    for (; i + 6 <= n; i += 6)
      curve(m, s[i], s[i + 1], s[i + 2], s[i + 3], s[i + 4], s[i + 5]);
    if (op == 24u && i + 2 <= n)
      line(m, s[i], s[i + 1]);
    break;
  case 25: /* rlinecurve */
    for (; i + 8 <= n; i += 2)
      line(m, s[i], s[i + 1]);
    if (i + 6 <= n)
      curve(m, s[i], s[i + 1], s[i + 2], s[i + 3], s[i + 4], s[i + 5]);
    break;
  case 26: /* vvcurveto */
  case 27: /* hhcurveto */
    for (float across = n % 4 ? s[i++] : 0.0f; i + 4 <= n; i += 4, across = 0.0f) {
      if (op == 26u)
        curve(m, across, s[i], s[i + 1], s[i + 2], 0.0f, s[i + 3]);
      else
        curve(m, s[i], across, s[i + 1], s[i + 2], s[i + 3], 0.0f);
    }
    break;
  case 30: /* vhcurveto */
  case 31: /* hvcurveto */
    turning_curves(m, op == 31u);
    break;
  default:
    break;
  }
}

/* Letters with accents in old fonts: two glyphs, given by their place in the standard encoding,
 * which is that of ASCII for letters. */
static void accented(machine *m) {
  float dx = m->stack[m->count - 4], dy = m->stack[m->count - 3];
  uint32_t letter = rwi_face_glyph(m->face, to_index(m->stack[m->count - 2]));
  static const uint16_t accents[] = {0x60, 0xb4,  0x2c6, 0x2dc, 0xaf,  0x2d8, 0x2d9, 0xa8,
                                     0,    0x2da, 0xb8,  0,     0x2dd, 0x2db, 0x2c7};
  int code = (int)to_index(m->stack[m->count - 1]) - 193;
  uint32_t accent = code >= 0 && code < 15 ? rwi_face_glyph(m->face, accents[code]) : 0u;
  list glyphs = list_at(m->face->cff.glyphs, false);
  if (m->steps > MAX_STEPS / 2) /* one inside another one */
    return;
  m->steps += MAX_STEPS / 4;
  draw_glyph(m, letter);
  m->count = m->hints = 0;
  m->x = dx;
  m->y = dy;
  m->open = m->done = m->any = false;
  (void)run(m, item(&glyphs, accent), 0);
}

/* False once the glyph is finished. */
static bool run(machine *m, rwi_bytes code, int calls) {
  for (uint32_t at = 0u; at < code.size && !m->done;) {
    uint32_t op = rwi_u8(code, at++);
    float v;
    if (++m->steps > MAX_STEPS)
      m->done = true;
    if (op >= 32u || op == 28u) {
      if (op == 28u) {
        v = (float)rwi_i16(code, at);
        at += 2u;
      } else if (op <= 246u) {
        v = (float)((int)op - 139);
      } else if (op <= 250u) {
        v = (float)(((int)op - 247) * 256 + (int)rwi_u8(code, at++) + 108);
      } else if (op <= 254u) {
        v = (float)(-((int)op - 251) * 256 - (int)rwi_u8(code, at++) - 108);
      } else {
        v = (float)(int)rwi_u32(code, at) / 65536.0f;
        at += 4u;
      }
      if (m->count < MAX_STACK)
        m->stack[m->count++] = v;
      continue;
    }
    switch (op) {
    case 1: /* hstem, vstem, and the same with masks */
    case 3:
    case 18:
    case 23:
      skip_width(m, m->count % 2 != 0);
      m->hints += m->count / 2;
      break;
    case 19: /* hintmask */
    case 20: /* cntrmask */
      skip_width(m, m->count % 2 != 0);
      m->hints += m->count / 2;
      at += (uint32_t)(m->hints + 7) / 8u;
      break;
    case 10:
      call(m, &m->local, calls);
      continue;
    case 29:
      call(m, &m->global, calls);
      continue;
    case 11:
      return true;
    case 14:
      skip_width(m, m->count == 1 || m->count == 5);
      if (m->count >= 4 && !m->face->cff.version2)
        accented(m);
      m->done = true;
      return false;
    case 15:
      if (m->count > 0)
        choose_regions(m, to_index(m->stack[0]));
      break;
    case 16:
      blend(m);
      continue;
    case 12:
      flex(m, rwi_u8(code, at++));
      break;
    default:
      draw(m, op);
      break;
    }
    m->count = 0;
  }
  return !m->done;
}

bool rwi_cff_outline(const rwi_face *f, uint32_t glyph, rwi_outline *out) {
  const rwi_cff *c = &f->cff;
  machine m; /* large, and only partly read before it is written */
  uint32_t offset = c->private_offset, size = c->private_size;
  rwi_bytes privates;
  m.face = f;
  m.out = out;
  m.steps = 0;
  m.regions = 0;
  if (c->cid) {
    list fonts = list_at(c->fd_array, c->version2);
    rwi_bytes font = item(&fonts, select_fd(c, glyph));
    size = offset_of(font, 18u, 0);
    offset = offset_of(font, 18u, 1);
  }
  privates = rwi_part(c->data, offset, size);
  m.global = list_at(c->subrs, c->version2);
  m.local = list_at(rwi_part(c->data, 0u, 0u), c->version2);
  if (offset_of(privates, 19u, 0))
    m.local =
        list_at(rwi_from(rwi_from(c->data, offset), offset_of(privates, 19u, 0)), c->version2);
  if (c->version2)
    choose_regions(&m, offset_of(privates, 22u, 0));
  draw_glyph(&m, glyph);
  return !out->failed;
}
