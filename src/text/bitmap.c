/* Fonts made of pixels. All of them are kept in one format, which is also that of tools/rw_font.py:
 *
 *   "RWB1"  u32 number of glyphs  u8 size of a font pixel  u8 height of capitals  u8 of small
 * letters u8 1 = light text has a shadow  u32 0 for each glyph, by code point: u24 code point  u8
 * advance  u24 offset of its bits  u8 width i8 x  i8 y  u8 height  u8 0 bits: row by row, each row
 * beginning with a new byte, the leftmost pixel first
 *
 * Numbers have their high byte first. Sizes are in font pixels; x and y lead from the pen on the
 * baseline to the top left corner. */
#include "face.h"

#include <stdlib.h>
#include <string.h>

#define HEAD 16u
#define RECORD 12u

/* ---- Lookup ---- */

static uint32_t code_at(const rwi_face *f, int i) {
  return rwi_u32(f->records, RECORD * (uint32_t)i) >> 8;
}

rwi_bitmap_glyph rwi_bitmap_glyph_at(const rwi_face *f, uint32_t glyph) {
  rwi_bitmap_glyph g = {0};
  rwi_bytes r = rwi_part(f->records, RECORD * (glyph - 1u), RECORD), bits;
  uint32_t place = rwi_u32(r, 4u);
  if (glyph == 0u || r.size < RECORD)
    return g;
  g.codepoint = rwi_u32(r, 0u) >> 8;
  g.advance = (int)r.at[3];
  g.w = (int)(place & 0xffu);
  g.x = (int8_t)r.at[8];
  g.y = (int8_t)r.at[9];
  g.h = (int)r.at[10];
  bits = rwi_part(f->bits, place >> 8, (uint32_t)((g.w + 7) / 8 * g.h));
  if (bits.size < (uint32_t)((g.w + 7) / 8 * g.h))
    g.w = g.h = 0;
  g.bits = bits.at;
  return g;
}

uint32_t rwi_bitmap_find(const rwi_face *f, uint32_t cp) {
  int lo = 0, hi = f->glyph_count - 2; /* glyph 0 is the one that is missing */
  if (hi < 0)
    return 0u;
  /* Characters come in long blocks with few gaps: guessing the position from the distance to both
   * ends finds most of them at once. Every other step halves the range, for the sparse rest. */
  for (bool guess = true; lo <= hi; guess = !guess) {
    uint32_t first = code_at(f, lo), last = code_at(f, hi), at;
    int mid = lo + (hi - lo) / 2;
    if (cp < first || cp > last)
      return 0u;
    if (guess && last > first)
      mid = lo + (int)((uint64_t)(uint32_t)(hi - lo) * (cp - first) / (last - first));
    at = code_at(f, mid);
    if (at == cp)
      return (uint32_t)mid + 1u;
    if (at < cp)
      lo = mid + 1;
    else
      hi = mid - 1;
  }
  return 0u;
}

bool rwi_bitmap_open(rwi_face *f, rwi_bytes file) {
  uint32_t count = rwi_u32(file, 4u);
  if (file.size < HEAD || memcmp(file.at, "RWB1", 4u) != 0 || count > (file.size - HEAD) / RECORD)
    return false;
  f->kind = RWI_FACE_BITMAP;
  f->glyph_count = (int)count + 1;
  f->pixel = (int)rwi_u8(file, 8u);
  f->cap_height = (int)rwi_u8(file, 9u);
  f->x_height = (int)rwi_u8(file, 10u);
  f->shadow = rwi_u8(file, 11u) != 0u;
  f->records = rwi_part(file, HEAD, count * RECORD);
  f->bits = rwi_from(file, HEAD + count * RECORD);
  f->units = 16;
  f->weight = 400;
  for (int i = 1; i < (int)count; ++i) { /* the search relies on it */
    if (code_at(f, i) <= code_at(f, i - 1))
      return false;
  }
  return count > 0u && f->pixel > 0 && f->pixel <= 16;
}

/* ---- Reading .hex and .bdf ---- */

#define MAX_SIZE 32 /* larger glyphs are cropped */

typedef struct bitmap {
  uint32_t rows[MAX_SIZE]; /* leftmost pixel in the most significant bit */
  int h;
} bitmap;

typedef struct reader {
  const char *p, *end;
  char line[256]; /* current line, cut off if longer */
} reader;

typedef struct record {
  uint32_t codepoint, offset;
  uint8_t advance, w, h;
  int8_t x, y;
} record;

typedef struct builder {
  record *glyphs;
  uint8_t *bits;
  size_t count, room, size, bits_room;
  bool failed;
} builder;

static bool next_line(reader *r) {
  size_t n = 0u;
  if (r->p >= r->end)
    return false;
  while (r->p < r->end && *r->p != '\n') {
    if (n + 1u < sizeof(r->line) && *r->p != '\r')
      r->line[n++] = *r->p;
    ++r->p;
  }
  if (r->p < r->end)
    ++r->p;
  r->line[n] = '\0';
  return true;
}

static int hex_digit(char c) {
  return c >= '0' && c <= '9'   ? c - '0'
         : c >= 'a' && c <= 'f' ? c - 'a' + 10
         : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                : -1;
}

/* Up to `width` pixels from hex digits, of which at most `count` are read. */
static uint32_t hex_row(const char *digits, int count, int width) {
  uint32_t row = 0u;
  for (int i = 0; i < count && i < MAX_SIZE / 4; ++i) {
    int v = hex_digit(digits[i]);
    if (v < 0)
      break;
    row |= (uint32_t)v << (28 - 4 * i);
  }
  return width >= MAX_SIZE ? row : row & ~(0xffffffffu >> width);
}

static void *reserve(builder *b, void *at, size_t need, size_t *room, size_t elem) {
  void *grown;
  if (need <= *room)
    return at;
  *room = *room ? *room * 2u : 1024u;
  grown = realloc(at, *room * elem);
  if (!grown)
    b->failed = true;
  return grown ? grown : at;
}

static int8_t to_int8(int v) { return (int8_t)(v < -128 ? -128 : v > 127 ? 127 : v); }

/* Stores the inked part of the bitmap. */
static void add(builder *b, uint32_t cp, const bitmap *bm, int x, int y, int advance) {
  int top = 0, bottom = bm->h, left = 0, right = MAX_SIZE, stride;
  uint32_t ink = 0u;
  record *g;

  for (int i = 0; i < bm->h; ++i)
    ink |= bm->rows[i];
  while (top < bottom && !bm->rows[top])
    ++top;
  while (bottom > top && !bm->rows[bottom - 1])
    --bottom;
  while (ink && !(ink & (0x80000000u >> left)))
    ++left;
  while (right > left && !(ink & (0x80000000u >> (right - 1))))
    --right;
  if (!ink)
    left = right = 0;
  stride = (right - left + 7) / 8;

  b->glyphs = reserve(b, b->glyphs, b->count + 1u, &b->room, sizeof(*b->glyphs));
  b->bits = reserve(b, b->bits, b->size + MAX_SIZE * 4u, &b->bits_room, 1u);
  if (b->failed || b->size >= 1u << 24)
    return;
  g = &b->glyphs[b->count++];
  g->codepoint = cp;
  g->offset = (uint32_t)b->size;
  g->advance = (uint8_t)(advance < 0 ? 0 : advance > 255 ? 255 : advance);
  g->w = (uint8_t)(right - left);
  g->h = (uint8_t)(bottom - top);
  g->x = to_int8(x + left);
  g->y = to_int8(y + top);
  for (int i = top; i < bottom; ++i) {
    for (int k = 0; k < stride; ++k)
      b->bits[b->size++] = (uint8_t)((bm->rows[i] << left) >> (24 - 8 * k));
  }
}

/* "4E2D:0100...": 16 rows, baseline below the 14th. */
static void read_hex_line(builder *b, const char *line) {
  char *colon;
  unsigned long cp = strtoul(line, &colon, 16);
  bitmap bm = {{0u}, 16};
  int digits, per_row;
  if (*colon != ':' || cp > 0x10fffful)
    return;
  digits = (int)strlen(colon + 1);
  per_row = digits / 16;
  if (per_row == 0 || digits % 16)
    return;
  for (int i = 0; i < 16; ++i)
    bm.rows[i] = hex_row(colon + 1 + i * per_row, per_row, per_row * 4);
  add(b, (uint32_t)cp, &bm, 0, -14, per_row * 4);
}

/* Reads up to `count` numbers after `keyword`; true if the line starts with it. */
static bool field(const char *line, const char *keyword, int *values, int count) {
  size_t n = strlen(keyword);
  char *next;
  if (strncmp(line, keyword, n) != 0 || line[n] != ' ')
    return false;
  line += n;
  for (int i = 0; i < count; ++i, line = next) {
    long v = strtol(line, &next, 10);
    if (next == line)
      break;
    values[i] = v < -10000000 ? -10000000 : v > 10000000 ? 10000000 : (int)v;
  }
  return true;
}

/* The lines after STARTCHAR. */
static void read_bdf_glyph(builder *b, reader *r) {
  int encoding = -1, advance = -1, box[4] = {0, 0, 0, 0};
  bitmap bm = {{0u}, 0};
  while (next_line(r) && strcmp(r->line, "BITMAP") != 0) {
    if (strcmp(r->line, "ENDCHAR") == 0)
      return;
    if (!field(r->line, "ENCODING", &encoding, 1) && !field(r->line, "DWIDTH", &advance, 1))
      field(r->line, "BBX", box, 4);
  }
  while (next_line(r) && strcmp(r->line, "ENDCHAR") != 0) {
    if (bm.h < MAX_SIZE && box[0] > 0)
      bm.rows[bm.h++] = hex_row(r->line, MAX_SIZE, box[0]);
  }
  if (encoding >= 0 && encoding <= 0x10ffff)
    add(b, (uint32_t)encoding, &bm, box[2], -(box[1] + box[3]), advance >= 0 ? advance : box[0]);
}

/* Of those for the same character, the first one in the file is kept. */
static int by_codepoint(const void *a, const void *b) {
  const record *x = a, *y = b;
  if (x->codepoint != y->codepoint)
    return x->codepoint > y->codepoint ? 1 : -1;
  return (x->offset > y->offset) - (x->offset < y->offset);
}

static void put32(uint8_t *at, uint32_t v) {
  for (int i = 0; i < 4; ++i)
    at[i] = (uint8_t)(v >> (24 - 8 * i));
}

/* How high a letter is above the baseline. */
static uint8_t height_of(const builder *b, size_t count, uint32_t cp, uint8_t otherwise) {
  for (size_t i = 0u; i < count; ++i) {
    if (b->glyphs[i].codepoint == cp && b->glyphs[i].h > 0u && b->glyphs[i].y < 0)
      return (uint8_t)-b->glyphs[i].y;
  }
  return otherwise;
}

uint8_t *rwi_bitmap_convert(const char *data, size_t len, size_t *size) {
  builder b = {0};
  reader r = {data, data + len, ""};
  bool bdf = len > 9u && memcmp(data, "STARTFONT", 9u) == 0;
  uint8_t *out = NULL;
  size_t count = 0u;
  while (!b.failed && next_line(&r)) {
    if (!bdf)
      read_hex_line(&b, r.line);
    else if (strncmp(r.line, "STARTCHAR", 9u) == 0)
      read_bdf_glyph(&b, &r);
  }
  if (!b.failed && b.count > 0u) {
    qsort(b.glyphs, b.count, sizeof(*b.glyphs), by_codepoint);
    for (size_t i = 0u; i < b.count; ++i) {
      if (count == 0u || b.glyphs[i].codepoint != b.glyphs[count - 1u].codepoint)
        b.glyphs[count++] = b.glyphs[i];
    }
    *size = HEAD + RECORD * count + b.size;
    out = calloc(*size, 1u);
  }
  if (out) {
    memcpy(out, "RWB1", 4u);
    put32(out + 4, (uint32_t)count);
    out[8] = 1u;
    out[9] = height_of(&b, count, 'H', 10u);
    out[10] = height_of(&b, count, 'x', 7u);
    out[11] = 1u;
    for (size_t i = 0u; i < count; ++i) {
      const record *g = &b.glyphs[i];
      uint8_t *at = out + HEAD + RECORD * i;
      put32(at, g->codepoint << 8 | g->advance);
      put32(at + 4, g->offset << 8 | g->w);
      at[8] = (uint8_t)g->x;
      at[9] = (uint8_t)g->y;
      at[10] = g->h;
    }
    memcpy(out + HEAD + RECORD * count, b.bits, b.size);
  }
  free(b.glyphs);
  free(b.bits);
  return out;
}
