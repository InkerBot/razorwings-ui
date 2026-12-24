/* TrueType and OpenType files: tables, characters, widths, names, and variable fonts. */
#include "shape.h"

#include <stdlib.h>
#include <string.h>

#define TAG(a, b, c, d)                                                                            \
  ((uint32_t)(a) << 24 | (uint32_t)(b) << 16 | (uint32_t)(c) << 8 | (uint32_t)(d))

/* ---- Tables ---- */

int rwi_font_count(rwi_bytes file) {
  uint32_t n;
  if (rwi_u32(file, 0u) != TAG('t', 't', 'c', 'f'))
    return 1;
  n = rwi_u32(file, 8u);
  return n < 1000u ? (int)n : 0;
}

/* Where the directory of a font begins, or an empty part. */
static rwi_bytes directory_of(rwi_bytes file, int index) {
  if (index < 0 || index >= rwi_font_count(file))
    return rwi_part(file, 0u, 0u);
  if (rwi_u32(file, 0u) == TAG('t', 't', 'c', 'f'))
    return rwi_from(file, rwi_u32(file, 12u + 4u * (uint32_t)index));
  return file;
}

static rwi_bytes table_of(rwi_bytes file, rwi_bytes directory, uint32_t tag) {
  uint32_t count = rwi_u16(directory, 4u);
  for (uint32_t i = 0u; i < count; ++i) {
    uint32_t at = 12u + 16u * i;
    if (rwi_u32(directory, at) == tag)
      return rwi_part(file, rwi_u32(directory, at + 8u), rwi_u32(directory, at + 12u));
  }
  return rwi_part(file, 0u, 0u);
}

/* ---- Characters ---- */

static bool knows_format(int format) {
  return format == 0 || format == 4 || format == 6 || format == 10 || format == 12 || format == 13;
}

static void choose_cmap(rwi_face *f, rwi_bytes cmap) {
  uint32_t count = rwi_u16(cmap, 2u);
  int best = 0;
  for (uint32_t i = 0u; i < count; ++i) {
    uint32_t platform = rwi_u16(cmap, 4u + 8u * i), encoding = rwi_u16(cmap, 6u + 8u * i);
    rwi_bytes sub = rwi_at32(cmap, 8u + 8u * i);
    int format = (int)rwi_u16(sub, 0u), score = 0;
    if (!sub.size || !knows_format(format))
      continue;
    if (platform == 3u && encoding == 10u)
      score = 6;
    else if (platform == 0u && encoding != 5u)
      score = format >= 10 ? 5 : 3;
    else if (platform == 3u && encoding == 1u)
      score = 4;
    else if (platform == 3u && encoding == 0u)
      score = 2;
    else if (platform == 1u && encoding == 0u)
      score = 1;
    if (score > best) {
      best = score;
      f->cmap = sub;
      f->cmap_format = format;
      f->symbol = score == 2;
    }
  }
}

static uint32_t find_in_segments(rwi_bytes t, uint32_t cp) {
  uint32_t twice = rwi_u16(t, 6u) & ~1u, lo = 0u, hi = twice / 2u;
  uint32_t end = 14u, start = end + twice + 2u, delta = start + twice, range = delta + twice;
  uint32_t first, offset, glyph;
  if (cp > 0xffffu)
    return 0u;
  while (lo < hi) { /* the first segment that ends at or after it */
    uint32_t mid = (lo + hi) / 2u;
    if (rwi_u16(t, end + 2u * mid) < cp)
      lo = mid + 1u;
    else
      hi = mid;
  }
  if (lo >= twice / 2u)
    return 0u;
  first = rwi_u16(t, start + 2u * lo);
  if (cp < first)
    return 0u;
  offset = rwi_u16(t, range + 2u * lo);
  if (offset == 0u || offset == 0xffffu)
    return (cp + rwi_u16(t, delta + 2u * lo)) & 0xffffu;
  glyph = rwi_u16(t, range + 2u * lo + offset + 2u * (cp - first));
  return glyph ? (glyph + rwi_u16(t, delta + 2u * lo)) & 0xffffu : 0u;
}

static uint32_t find_in_groups(rwi_bytes t, uint32_t cp, bool many_to_one) {
  uint32_t lo = 0u, hi = rwi_u32(t, 12u);
  hi = hi < t.size / 12u ? hi : t.size / 12u;
  while (lo < hi) {
    uint32_t mid = (lo + hi) / 2u, at = 16u + 12u * mid, first = rwi_u32(t, at);
    if (cp < first)
      hi = mid;
    else if (cp > rwi_u32(t, at + 4u))
      lo = mid + 1u;
    else
      return rwi_u32(t, at + 8u) + (many_to_one ? 0u : cp - first);
  }
  return 0u;
}

static uint32_t find_glyph(const rwi_face *f, uint32_t cp) {
  const rwi_bytes t = f->cmap;
  uint32_t first;
  switch (f->cmap_format) {
  case 0:
    return cp < 256u ? rwi_u8(t, 6u + cp) : 0u;
  case 4:
    return find_in_segments(t, cp);
  case 6:
    first = rwi_u16(t, 6u);
    return cp >= first && cp - first < rwi_u16(t, 8u) ? rwi_u16(t, 10u + 2u * (cp - first)) : 0u;
  case 10:
    first = rwi_u32(t, 12u);
    return cp >= first && cp - first < rwi_u32(t, 16u) ? rwi_u16(t, 20u + 2u * (cp - first)) : 0u;
  case 12:
  case 13:
    return find_in_groups(t, cp, f->cmap_format == 13);
  default:
    return 0u;
  }
}

uint32_t rwi_face_glyph(const rwi_face *f, uint32_t cp) {
  uint32_t glyph;
  if (f->kind == RWI_FACE_BITMAP)
    return rwi_bitmap_find(f, cp);
  glyph = find_glyph(f, cp);
  if (!glyph && f->symbol && cp < 256u)
    glyph = find_glyph(f, 0xf000u + cp);
  return glyph < (uint32_t)f->glyph_count ? glyph : 0u;
}

/* ---- Variable fonts ---- */

static float f2dot14(rwi_bytes b, uint32_t at) { return (float)rwi_i16(b, at) / 16384.0f; }

float rwi_variation_scalar(const rwi_face *f, rwi_bytes store, uint32_t region) {
  rwi_bytes list = rwi_at32(store, 2u);
  uint32_t axes = rwi_u16(list, 0u);
  float scalar = 1.0f;
  if (region >= rwi_u16(list, 2u))
    return 0.0f;
  for (uint32_t a = 0u; a < axes; ++a) {
    uint32_t at = 4u + (region * axes + a) * 6u;
    float start = f2dot14(list, at), peak = f2dot14(list, at + 2u), end = f2dot14(list, at + 4u);
    float v = a < RWI_AXES ? f->position[a] : 0.0f;
    if (peak == 0.0f || start > peak || peak > end || (start < 0.0f && end > 0.0f) || v == peak)
      continue;
    if (v <= start || v >= end)
      return 0.0f;
    scalar *= v < peak ? (v - start) / (peak - start) : (end - v) / (end - peak);
  }
  return scalar;
}

float rwi_variation_delta(const rwi_face *f, rwi_bytes store, uint32_t outer, uint32_t inner) {
  rwi_bytes data;
  uint32_t words, regions, row, at;
  bool wide;
  float sum = 0.0f;
  if (outer >= rwi_u16(store, 6u))
    return 0.0f;
  data = rwi_at32(store, 8u + 4u * outer);
  if (inner >= rwi_u16(data, 0u))
    return 0.0f;
  words = rwi_u16(data, 2u);
  wide = (words & 0x8000u) != 0u;
  words &= 0x7fffu;
  regions = rwi_u16(data, 4u);
  words = words < regions ? words : regions;
  row = (words * 2u + (regions - words)) * (wide ? 2u : 1u);
  at = 6u + 2u * regions + inner * row;
  for (uint32_t i = 0u; i < regions; ++i) {
    float scalar = rwi_variation_scalar(f, store, rwi_u16(data, 6u + 2u * i));
    int delta;
    if (i < words) {
      delta = wide ? (int)rwi_u32(data, at) : rwi_i16(data, at);
      at += wide ? 4u : 2u;
    } else {
      delta = wide ? rwi_i16(data, at) : (int8_t)rwi_u8(data, at);
      at += wide ? 2u : 1u;
    }
    sum += scalar * (float)delta;
  }
  return sum;
}

static float width_change(const rwi_face *f, uint32_t glyph) {
  rwi_bytes map = rwi_at32(f->hvar, 8u);
  uint32_t outer = 0u, inner = glyph;
  if (map.size) {
    uint32_t wide = rwi_u8(map, 0u), format = rwi_u8(map, 1u);
    uint32_t count = wide ? rwi_u32(map, 2u) : rwi_u16(map, 2u), entry = 0u;
    uint32_t size = ((format >> 4) & 3u) + 1u, bits = (format & 15u) + 1u;
    uint32_t i = glyph < count ? glyph : count - 1u;
    if (count == 0u)
      return 0.0f;
    for (uint32_t k = 0u; k < size; ++k)
      entry = entry << 8 | rwi_u8(map, (wide ? 6u : 4u) + i * size + k);
    outer = entry >> bits;
    inner = entry & ((1u << bits) - 1u);
  }
  return rwi_variation_delta(f, rwi_at32(f->hvar, 4u), outer, inner);
}

/* Puts the weight on its axis. `avar` bends the axes. */
static void set_position(rwi_face *f, rwi_bytes fvar, rwi_bytes avar, int weight) {
  rwi_bytes axes = rwi_at16(fvar, 4u);
  uint32_t count = rwi_u16(fvar, 8u), size = rwi_u16(fvar, 10u), at = 8u;
  if (count == 0u || count > RWI_AXES || size < 20u)
    return;
  f->axis_count = (int)count;
  for (uint32_t i = 0u; i < count; ++i) {
    uint32_t axis = i * size, pairs = rwi_u16(avar, at);
    float low = (float)(int)rwi_u32(axes, axis + 4u) / 65536.0f;
    float normal = (float)(int)rwi_u32(axes, axis + 8u) / 65536.0f;
    float high = (float)(int)rwi_u32(axes, axis + 12u) / 65536.0f, v = normal;
    if (rwi_u32(axes, axis) == TAG('w', 'g', 'h', 't')) {
      if (weight > 0)
        v = (float)weight < low ? low : (float)weight > high ? high : (float)weight;
      f->weight = (int)v;
    }
    v = v < normal && normal > low    ? (v - normal) / (normal - low)
        : v > normal && high > normal ? (v - normal) / (high - normal)
                                      : 0.0f;
    for (uint32_t k = 1u; k < pairs && avar.size; ++k) {
      float x0 = f2dot14(avar, at + 4u * k - 2u), y0 = f2dot14(avar, at + 4u * k);
      float x1 = f2dot14(avar, at + 4u * k + 2u), y1 = f2dot14(avar, at + 4u * k + 4u);
      if (v >= x0 && v <= x1) {
        v = x1 > x0 ? y0 + (y1 - y0) * (v - x0) / (x1 - x0) : y0;
        break;
      }
    }
    at += 2u + 4u * pairs;
    f->position[i] = v;
    f->varied = f->varied || v != 0.0f;
  }
}

/* ---- Widths ---- */

float rwi_face_advance(const rwi_face *f, uint32_t glyph) {
  uint32_t last = f->metric_count > 0 ? (uint32_t)f->metric_count - 1u : 0u;
  float advance = (float)rwi_u16(f->hmtx, 4u * (glyph < last ? glyph : last));
  if (f->varied && f->hvar.size) {
    advance += width_change(f, glyph);
  } else if (f->varied && f->gvar.size) {
    float change = 0.0f;
    (void)rwi_truetype_outline(f, glyph, NULL, &change);
    advance += change;
  }
  return advance;
}

/* ---- Outlines ---- */

void rwi_outline_add(rwi_outline *o, rwi_verb verb, const float *points) {
  static const int counts[] = {1, 1, 2, 3};
  int n = counts[verb];
  if (o->failed)
    return;
  if (o->verb_count == o->verb_room) {
    int room = o->verb_room ? o->verb_room * 2 : 64;
    void *grown = realloc(o->verbs, (size_t)room);
    if (!grown) {
      o->failed = true;
      return;
    }
    o->verbs = grown;
    o->verb_room = room;
  }
  if (o->point_count + n > o->point_room) {
    int room = o->point_room ? o->point_room * 2 : 128;
    void *grown = realloc(o->points, (size_t)room * 2u * sizeof(float));
    if (!grown) {
      o->failed = true;
      return;
    }
    o->points = grown;
    o->point_room = room;
  }
  o->verbs[o->verb_count++] = (uint8_t)verb;
  memcpy(o->points + 2 * o->point_count, points, (size_t)n * 2u * sizeof(float));
  o->point_count += n;
}

void rwi_outline_free(rwi_outline *o) {
  free(o->verbs);
  free(o->points);
  memset(o, 0, sizeof(*o));
}

bool rwi_face_outline(const rwi_face *f, uint32_t glyph, rwi_outline *out) {
  float ignored;
  out->verb_count = out->point_count = 0;
  out->failed = false;
  if (glyph >= (uint32_t)f->glyph_count)
    return false;
  if (f->kind == RWI_FACE_CFF)
    (void)rwi_cff_outline(f, glyph, out);
  else if (f->kind == RWI_FACE_TRUETYPE)
    (void)rwi_truetype_outline(f, glyph, out, &ignored);
  return out->verb_count > 0 && !out->failed;
}

/* ---- Names ---- */

static size_t put_utf8(char *out, size_t used, size_t size, uint32_t cp) {
  char c[4];
  size_t n = cp < 0x80u ? 1u : cp < 0x800u ? 2u : cp < 0x10000u ? 3u : 4u;
  static const unsigned char lead[] = {0u, 0u, 0xc0u, 0xe0u, 0xf0u};
  for (size_t i = n; i-- > 1u; cp >>= 6)
    c[i] = (char)(0x80u | (cp & 0x3fu));
  c[0] = (char)(lead[n] | cp);
  if (used + n >= size)
    return used;
  memcpy(out + used, c, n);
  return used + n;
}

bool rwi_face_name(const rwi_face *f, int which, int nth, char *out, size_t size) {
  uint32_t count = rwi_u16(f->name, 2u);
  rwi_bytes strings = rwi_at16(f->name, 4u);
  for (uint32_t i = 0u; i < count; ++i) {
    uint32_t at = 6u + 12u * i, platform = rwi_u16(f->name, at),
             encoding = rwi_u16(f->name, at + 2u);
    rwi_bytes s = rwi_part(strings, rwi_u16(f->name, at + 10u), rwi_u16(f->name, at + 8u));
    bool wide = platform == 0u || (platform == 3u && (encoding == 1u || encoding == 10u));
    bool roman = platform == 1u && encoding == 0u;
    size_t used = 0u;
    if (rwi_u16(f->name, at + 6u) != (uint32_t)which || (!wide && !roman) || nth-- > 0)
      continue;
    for (uint32_t k = 0u; k < s.size; k += wide ? 2u : 1u) {
      uint32_t cp = wide ? rwi_u16(s, k) : rwi_u8(s, k);
      if (cp >= 0xd800u && cp < 0xdc00u) {
        cp = 0x10000u + ((cp - 0xd800u) << 10) + ((rwi_u16(s, k + 2u) - 0xdc00u) & 0x3ffu);
        k += 2u;
      }
      used = put_utf8(out, used, size, cp);
    }
    out[used] = '\0';
    return used > 0u;
  }
  return false;
}

/* ---- Opening ---- */

/* How high a letter is, if the font does not say it. */
static int height_of(const rwi_face *f, uint32_t cp, int otherwise) {
  rwi_outline o = {0};
  float top = 0.0f;
  if (rwi_face_outline(f, rwi_face_glyph(f, cp), &o)) {
    for (int i = 0; i < o.point_count; ++i)
      top = o.points[2 * i + 1] > top ? o.points[2 * i + 1] : top;
  }
  rwi_outline_free(&o);
  return top > 0.0f ? (int)(top + 0.5f) : otherwise;
}

static bool read_tables(rwi_face *f, rwi_bytes file, int index, int weight) {
  rwi_bytes dir = directory_of(file, index);
  rwi_bytes head = table_of(file, dir, TAG('h', 'e', 'a', 'd'));
  rwi_bytes os2 = table_of(file, dir, TAG('O', 'S', '/', '2'));
  rwi_bytes cff = table_of(file, dir, TAG('C', 'F', 'F', ' '));
  rwi_bytes cff2 = table_of(file, dir, TAG('C', 'F', 'F', '2'));
  rwi_bytes fvar = table_of(file, dir, TAG('f', 'v', 'a', 'r'));
  f->units = (int)rwi_u16(head, 18u);
  f->glyph_count = (int)rwi_u16(table_of(file, dir, TAG('m', 'a', 'x', 'p')), 4u);
  if (f->units < 16 || f->glyph_count == 0)
    return false;
  f->long_loca = rwi_u16(head, 50u) != 0u;
  f->metric_count = (int)rwi_u16(table_of(file, dir, TAG('h', 'h', 'e', 'a')), 34u);
  f->hmtx = table_of(file, dir, TAG('h', 'm', 't', 'x'));
  f->loca = table_of(file, dir, TAG('l', 'o', 'c', 'a'));
  f->glyf = table_of(file, dir, TAG('g', 'l', 'y', 'f'));
  f->gsub = table_of(file, dir, TAG('G', 'S', 'U', 'B'));
  f->gpos = table_of(file, dir, TAG('G', 'P', 'O', 'S'));
  f->gdef = table_of(file, dir, TAG('G', 'D', 'E', 'F'));
  f->kern = table_of(file, dir, TAG('k', 'e', 'r', 'n'));
  f->name = table_of(file, dir, TAG('n', 'a', 'm', 'e'));
  choose_cmap(f, table_of(file, dir, TAG('c', 'm', 'a', 'p')));
  f->weight = os2.size ? (int)rwi_u16(os2, 4u) : (rwi_u16(head, 44u) & 1u) ? 700 : 400;
  f->weight = f->weight < 10 ? f->weight * 100 : f->weight; /* some very old fonts */
  f->italic = (rwi_u16(head, 44u) & 2u) || (rwi_u16(os2, 62u) & 0x201u);
  f->monospaced = rwi_u32(table_of(file, dir, TAG('p', 'o', 's', 't')), 12u) != 0u;
  if (fvar.size) {
    f->gvar = table_of(file, dir, TAG('g', 'v', 'a', 'r'));
    f->hvar = table_of(file, dir, TAG('H', 'V', 'A', 'R'));
    set_position(f, fvar, table_of(file, dir, TAG('a', 'v', 'a', 'r')), weight);
  }
  if (cff2.size || cff.size) {
    f->kind = RWI_FACE_CFF;
    if (!rwi_cff_open(f, cff2.size ? cff2 : cff, cff2.size != 0u))
      return false;
  } else if (f->glyf.size && f->loca.size) {
    f->kind = RWI_FACE_TRUETYPE;
  } else {
    return false; /* only bitmaps, or nothing */
  }
  if (rwi_u16(os2, 0u) >= 2u) {
    f->x_height = rwi_i16(os2, 86u);
    f->cap_height = rwi_i16(os2, 88u);
  }
  if (f->x_height <= 0 || f->x_height > f->units)
    f->x_height = height_of(f, 'x', f->units / 2);
  if (f->cap_height <= 0 || f->cap_height > f->units)
    f->cap_height = height_of(f, 'H', f->units * 7 / 10);
  return f->cmap.size > 0u;
}

static void free_memory(void *memory, size_t size) {
  (void)size;
  free(memory);
}

rwi_face *rwi_face_open(const void *memory, size_t size, int index, int weight,
                        void (*release)(void *memory, size_t size)) {
  rwi_bytes file = {memory, size < 0xffffffffu ? (uint32_t)size : 0u};
  rwi_face *f = calloc(1u, sizeof(*f));
  uint32_t kind = rwi_u32(file, 0u);
  bool ok = false;
  if (f && (kind == 0x10000u || kind == TAG('O', 'T', 'T', 'O') ||
            kind == TAG('t', 'r', 'u', 'e') || kind == TAG('t', 't', 'c', 'f'))) {
    ok = read_tables(f, file, index, weight);
  } else if (f && index == 0) {
    if (kind != TAG('R', 'W', 'B', '1')) {
      uint8_t *converted = rwi_bitmap_convert(memory, size, &size);
      if (release)
        release((void *)(uintptr_t)memory, file.size);
      memory = converted;
      release = free_memory;
      file.at = converted;
      file.size = converted ? (uint32_t)size : 0u;
    }
    ok = rwi_bitmap_open(f, file);
  }
  if (!ok) {
    if (release && memory)
      release((void *)(uintptr_t)memory, size);
    free(f);
    return NULL;
  }
  f->references = 1;
  f->release = release;
  f->memory = (void *)(uintptr_t)memory;
  f->memory_size = size;
  return f;
}

rwi_face *rwi_face_keep(rwi_face *f) {
  if (f)
    ++f->references;
  return f;
}

void rwi_face_drop(rwi_face *f) {
  if (!f || --f->references > 0)
    return;
  while (f->plans) {
    rwi_plan *next = f->plans->next;
    rwi_plan_free(f->plans);
    f->plans = next;
  }
  if (f->release)
    f->release(f->memory, f->memory_size);
  free(f);
}
