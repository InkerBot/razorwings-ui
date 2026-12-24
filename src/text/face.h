/* Font files: finding glyphs, how wide they are, and their outlines. Everything that is read is
 * checked, so that damaged files give wrong glyphs at worst. */
#ifndef RWI_FACE_H
#define RWI_FACE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* ---- Bytes of a file; what lies outside reads as 0 ---- */

typedef struct rwi_bytes {
  const uint8_t *at;
  uint32_t size;
} rwi_bytes;

static inline uint32_t rwi_u8(rwi_bytes b, uint32_t i) { return i < b.size ? b.at[i] : 0u; }
static inline uint32_t rwi_u16(rwi_bytes b, uint32_t i) {
  return b.size >= 2u && i <= b.size - 2u ? (uint32_t)b.at[i] << 8 | b.at[i + 1u] : 0u;
}
static inline int rwi_i16(rwi_bytes b, uint32_t i) { return (int16_t)rwi_u16(b, i); }
static inline uint32_t rwi_u32(rwi_bytes b, uint32_t i) {
  return b.size >= 4u && i <= b.size - 4u ? rwi_u16(b, i) << 16 | rwi_u16(b, i + 2u) : 0u;
}
/* From `i` on; empty if that is outside. */
static inline rwi_bytes rwi_from(rwi_bytes b, uint32_t i) {
  rwi_bytes none = {b.at, 0u};
  rwi_bytes rest = {b.at + i, b.size - i};
  return i < b.size ? rest : none;
}
static inline rwi_bytes rwi_part(rwi_bytes b, uint32_t i, uint32_t size) {
  rwi_bytes p = rwi_from(b, i);
  p.size = size < p.size ? size : p.size;
  return p;
}
/* The table that a 16-bit offset at `i` leads to. An offset of 0 means that there is none. */
static inline rwi_bytes rwi_at16(rwi_bytes b, uint32_t i) {
  uint32_t offset = rwi_u16(b, i);
  return offset ? rwi_from(b, offset) : rwi_part(b, 0u, 0u);
}
static inline rwi_bytes rwi_at32(rwi_bytes b, uint32_t i) {
  uint32_t offset = rwi_u32(b, i);
  return offset ? rwi_from(b, offset) : rwi_part(b, 0u, 0u);
}

/* ---- Outlines ---- */

/* Lines and curves in the units of the font, upwards. */
typedef enum rwi_verb { RWI_MOVE, RWI_LINE, RWI_QUAD, RWI_CUBIC } rwi_verb;

typedef struct rwi_outline {
  uint8_t *verbs;
  float *points; /* pairs: 1 for a move or a line, 2 for a quad, 3 for a cubic */
  int verb_count, verb_room, point_count, point_room;
  bool failed; /* no memory */
} rwi_outline;

void rwi_outline_add(rwi_outline *o, rwi_verb verb, const float *points);
void rwi_outline_free(rwi_outline *o);

/* ---- Faces ---- */

typedef enum rwi_face_kind { RWI_FACE_BITMAP, RWI_FACE_TRUETYPE, RWI_FACE_CFF } rwi_face_kind;

#define RWI_AXES 16

typedef struct rwi_cff { /* see cff.c */
  rwi_bytes data, glyphs, subrs, fd_select, fd_array, variations;
  float matrix[4]; /* to the units of the font */
  uint32_t private_offset, private_size;
  bool version2, cid;
} rwi_cff;

typedef struct rwi_bitmap_glyph { /* see bitmap.c */
  uint32_t codepoint;
  const uint8_t *bits;
  int w, h, x, y, advance;
} rwi_bitmap_glyph;

typedef struct rwi_face {
  int references;
  rwi_face_kind kind;
  void (*release)(void *memory, size_t size); /* of the file, NULL if it is borrowed */
  void *memory;
  size_t memory_size;
  int units;       /* per em */
  int glyph_count; /* number of the last glyph + 1 */
  int cap_height, x_height;
  int weight; /* 100 to 900 */
  bool italic;
  bool monospaced;

  /* TrueType and OpenType */
  rwi_bytes cmap; /* the subtable in use */
  int cmap_format;
  bool symbol; /* its characters are at U+F000 */
  rwi_bytes hmtx, loca, glyf, gsub, gpos, gdef, kern, name;
  int metric_count;
  bool long_loca;
  rwi_cff cff;

  struct rwi_plan *plans; /* see shape.h */

  /* Variable fonts: where on its axes this one is, from -1 to 1 */
  rwi_bytes gvar, hvar;
  int axis_count;
  float position[RWI_AXES];
  bool varied;

  /* RWI_FACE_BITMAP */
  rwi_bytes records, bits;
  int pixel; /* size of a font pixel in logical pixels */
  bool shadow;
} rwi_face;

/* Takes over the memory if there is a `release`, also when it fails. `index` counts the fonts in a
 * collection. For a variable font, `weight` chooses one; 0 = as it is. NULL if it is not a font
 * that can be used. */
rwi_face *rwi_face_open(const void *memory, size_t size, int index, int weight,
                        void (*release)(void *memory, size_t size));
rwi_face *rwi_face_open_file(const char *path, int index, int weight);
rwi_face *rwi_face_keep(rwi_face *f);
void rwi_face_drop(rwi_face *f);
/* How many fonts there are in a file. */
int rwi_font_count(rwi_bytes file);
/* A name from the font, as UTF-8: 1 = family, 2 = style, 16 = family with all of its weights.
 * `nth` counts its languages. False if there is none. */
bool rwi_face_name(const rwi_face *f, int which, int nth, char *out, size_t size);

/* 0 if the font does not have the character. */
uint32_t rwi_face_glyph(const rwi_face *f, uint32_t codepoint);
/* In units of the font. */
float rwi_face_advance(const rwi_face *f, uint32_t glyph);
/* False if there is nothing to see. */
bool rwi_face_outline(const rwi_face *f, uint32_t glyph, rwi_outline *out);

/* ---- Parts of the above ---- */

/* sfnt.c. The change of a value at the position of the face. */
float rwi_variation_scalar(const rwi_face *f, rwi_bytes store, uint32_t region);
float rwi_variation_delta(const rwi_face *f, rwi_bytes store, uint32_t outer, uint32_t inner);
/* truetype.c. `advance_change` receives how much wider a variable font makes the glyph. */
bool rwi_truetype_outline(const rwi_face *f, uint32_t glyph, rwi_outline *out,
                          float *advance_change);
/* cff.c */
bool rwi_cff_open(rwi_face *f, rwi_bytes table, bool version2);
bool rwi_cff_outline(const rwi_face *f, uint32_t glyph, rwi_outline *out);
/* bitmap.c. The number of a glyph is its place in the font, counted from 1. */
bool rwi_bitmap_open(rwi_face *f, rwi_bytes file);
uint32_t rwi_bitmap_find(const rwi_face *f, uint32_t codepoint);
rwi_bitmap_glyph rwi_bitmap_glyph_at(const rwi_face *f, uint32_t glyph);
/* .hex and .bdf in the format of the others. The caller frees it; NULL if there is no glyph. */
uint8_t *rwi_bitmap_convert(const char *data, size_t len, size_t *size);

/* ---- raster.c ---- */

/* How much of each pixel is covered, 0 to 255, in rows from the top. */
typedef struct rwi_coverage {
  uint8_t *pixels;
  uint64_t serial; /* never used again; 0 without pixels */
  int w, h;
  int x, y; /* of the top left corner, from the origin; y grows downwards */
} rwi_coverage;

/* `xx` and `yy` scale to pixels, `slant` moves what is higher to the right, `bold` widens strokes
 * by that many pixels, `x` moves everything. Empty if there is nothing to see or no memory. */
typedef struct rwi_placement {
  float xx, yy, slant, bold, x;
} rwi_placement;
rwi_coverage rwi_rasterize(const rwi_outline *o, rwi_placement at);

#endif /* RWI_FACE_H */
