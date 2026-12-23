/* Glyph lookup, and reading fonts at run time. */
#include <razorwings/canvas.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- Lookup ---- */

static const rw_font_glyph *lookup(const rw_font *f, uint32_t cp) {
  const rw_font_glyph *g = f->glyphs;
  int lo = 0, hi = f->count - 1;
  if (hi < 0 || cp < g[0].codepoint || cp > g[hi].codepoint)
    return NULL;
  /* ASCII comes first and without gaps. */
  if (cp - g[0].codepoint <= (uint32_t)hi && g[cp - g[0].codepoint].codepoint == cp)
    return &g[cp - g[0].codepoint];
  /* Characters come in long blocks with few gaps: guessing the position from the distance to both
   * ends finds most of them at once. Every other step halves the range, for the sparse rest. */
  for (bool guess = true; lo <= hi; guess = !guess) {
    uint32_t below = cp - g[lo].codepoint, range = g[hi].codepoint - g[lo].codepoint;
    int mid = lo + (hi - lo) / 2;
    if (cp < g[lo].codepoint || below > range)
      return NULL;
    if (guess && range > 0u)
      mid = lo + (int)((uint64_t)(uint32_t)(hi - lo) * below / range);
    if (g[mid].codepoint == cp)
      return &g[mid];
    if (g[mid].codepoint < cp)
      lo = mid + 1;
    else
      hi = mid - 1;
  }
  return NULL;
}

/* Typographic characters that have a good enough ASCII equivalent. */
static uint32_t ascii_equivalent(uint32_t cp) {
  switch (cp) {
  case 0x00a0:
    return ' ';
  case 0x2010:
  case 0x2011:
  case 0x2012:
  case 0x2013:
  case 0x2014:
  case 0x2212:
    return '-';
  case 0x2018:
  case 0x2019:
    return '\'';
  case 0x201c:
  case 0x201d:
    return '"';
  case 0x00b7:
  case 0x2022:
    return '*';
  case 0x00d7:
    return 'x';
  default:
    return 0u;
  }
}

/* First font of the chain that has the character. */
static const rw_font_glyph *find(const rw_font *font, uint32_t cp, const rw_font **owner) {
  for (const rw_font *f = font; f; f = f->fallback) {
    const rw_font_glyph *g = lookup(f, cp);
    if (g) {
      *owner = f;
      return g;
    }
  }
  cp = ascii_equivalent(cp);
  return cp ? find(font, cp, owner) : NULL;
}

/* Letters are as wide as their ink, East Asian characters as their cell. */
static bool is_proportional(const rw_font_glyph *g) {
  return g->w > 0 && !rw_is_wide(g->codepoint);
}

static int advance_of(const rw_font *font, const rw_font *owner, const rw_font_glyph *g,
                      uint32_t cp, bool bold) {
  if (!g)
    return (rw_is_wide(cp) ? 16 : 8) + font->spacing;
  return ((is_proportional(g) ? g->w : g->advance) + (bold ? 1 : 0)) * owner->pixel + font->spacing;
}

int rwi_font_advance(const rw_font *font, uint32_t cp, bool bold) {
  const rw_font *owner = NULL;
  const rw_font_glyph *g;
  if (rw_is_zero_width(cp))
    return 0;
  g = find(font, cp, &owner);
  return advance_of(font, owner, g, cp, bold);
}

int rw_font_advance(const rw_font *font, uint32_t cp) {
  if (!font)
    font = &rw_font_block;
  return rwi_font_advance(font, cp, font->bold);
}

rw_glyph rw_font_find(const rw_font *font, uint32_t cp) {
  const rw_font *f = NULL;
  const rw_font_glyph *found;
  rw_glyph g = {0};
  if (!font)
    font = &rw_font_block;
  if (rw_is_zero_width(cp)) {
    g.bits = font->bits; /* nothing to see, but not missing either */
    g.pixel = 1;
    return g;
  }
  found = find(font, cp, &f);
  g.advance = advance_of(font, f, found, cp, font->bold);
  g.pixel = 1;
  if (found) {
    g.bits = f->bits + found->offset;
    g.w = found->w;
    g.h = found->h;
    g.x = is_proportional(found) ? 0 : found->x * f->pixel;
    g.y = font->ascent + found->y * f->pixel;
    g.pixel = f->pixel;
  }
  return g;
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

typedef struct builder {
  rw_font_glyph *glyphs;
  uint8_t *bits;
  size_t count, cap, size, bits_cap;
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

static void *reserve(builder *b, void *at, size_t need, size_t *cap, size_t elem) {
  void *grown;
  if (need <= *cap)
    return at;
  *cap = *cap ? *cap * 2u : 1024u;
  grown = realloc(at, *cap * elem);
  if (!grown)
    b->failed = true;
  return grown ? grown : at;
}

static int8_t to_int8(int v) { return (int8_t)(v < -128 ? -128 : v > 127 ? 127 : v); }

/* Stores the inked part of the bitmap. */
static void add(builder *b, uint32_t cp, const bitmap *bm, int x, int y, int advance) {
  int top = 0, bottom = bm->h, left = 0, right = MAX_SIZE;
  uint32_t ink = 0u;
  rw_font_glyph *g;
  int stride;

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

  b->glyphs = reserve(b, b->glyphs, b->count + 1u, &b->cap, sizeof(*b->glyphs));
  b->bits = reserve(b, b->bits, b->size + MAX_SIZE * 4u, &b->bits_cap, 1u);
  if (b->failed || b->size >= 1u << 24)
    return;
  g = &b->glyphs[b->count++];
  memset(g, 0, sizeof(*g));
  g->codepoint = cp & 0xffffffu;
  g->advance = (uint32_t)(advance < 0 ? 0 : advance > 255 ? 255 : advance) & 0xffu;
  g->offset = (uint32_t)b->size & 0xffffffu;
  g->w = (uint32_t)(right - left) & 0xffu;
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

static int by_codepoint(const void *a, const void *b) {
  uint32_t x = ((const rw_font_glyph *)a)->codepoint, y = ((const rw_font_glyph *)b)->codepoint;
  return (x > y) - (x < y);
}

rw_font *rw_font_parse(const char *data, size_t len, const rw_font *base) {
  builder b = {0};
  reader r = {data, data + len, ""};
  bool bdf = len > 9u && memcmp(data, "STARTFONT", 9u) == 0;
  rw_font *f = calloc(1u, sizeof(*f));
  while (f && !b.failed && next_line(&r)) {
    if (!bdf)
      read_hex_line(&b, r.line);
    else if (strncmp(r.line, "STARTCHAR", 9u) == 0)
      read_bdf_glyph(&b, &r);
  }
  if (!f || b.failed || b.count == 0u) {
    free(b.glyphs);
    free(b.bits);
    free(f);
    return NULL;
  }
  qsort(b.glyphs, b.count, sizeof(*b.glyphs), by_codepoint);
  *f = base ? *base : rw_font_block;
  f->glyphs = b.glyphs;
  f->bits = b.bits;
  f->count = (int)b.count;
  f->pixel = 1;
  f->fallback = base ? base : &rw_font_block;
  return f;
}

rw_font *rw_font_load(const char *path, const rw_font *base) {
  FILE *file = fopen(path, "rb");
  char *data = NULL;
  size_t len = 0u, cap = 0u, n = 1u;
  rw_font *font = NULL;
  if (!file)
    return NULL;
  while (n > 0u) {
    if (len == cap) {
      char *grown = realloc(data, cap = cap ? cap * 2u : 1u << 16);
      if (!grown)
        break;
      data = grown;
    }
    n = fread(data + len, 1u, cap - len, file);
    len += n;
  }
  if (n == 0u && !ferror(file))
    font = rw_font_parse(data, len, base);
  free(data);
  fclose(file);
  return font;
}

void rw_font_free(rw_font *font) {
  if (!font)
    return;
  free((void *)(uintptr_t)font->glyphs);
  free((void *)(uintptr_t)font->bits);
  free(font);
}
