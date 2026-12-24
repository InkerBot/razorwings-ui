/* Fonts as the rest of the library sees them, and text in units.
 *
 * A unit is what is shaped at once: a word, a Chinese character, some spaces. Its glyphs depend on
 * nothing outside of it. So widths add up, everything that measures, breaks, draws and points at
 * text agrees, and units can be remembered.
 *
 * Positions along a line are counted in 1/64 logical pixels here. */
#ifndef RWI_FONTS_H
#define RWI_FONTS_H

#include "shape.h"

#include <razorwings/text.h>

#define RWI_ONE 64
#define RWI_MAX_UNIT 96 /* bytes */
#define RWI_NO_FACE 255u

typedef struct rwi_glyph {
  uint32_t glyph;
  int x, y; /* from the start of the word, on the baseline; y upwards */
  int advance;
  uint16_t cluster; /* bytes from the start of the word */
  uint8_t face;     /* RWI_NO_FACE: a box in place of a missing character */
  bool fit;         /* its heights are those of Latin letters, and can be fitted to pixels */
} rwi_glyph;

typedef struct rwi_word {
  int width, count, len;
  bool rtl;
  const rwi_glyph *glyphs; /* from left to right */
} rwi_word;

typedef struct rwi_source { /* a face, and where it is from */
  rwi_face *face;
  int version_of; /* the one that this is a bold, italic or lighter version of; or -1 */
  int weight;     /* what has been asked for */
  bool italic;
  uint64_t key; /* of the file */
  uint32_t family;
} rwi_source;

typedef struct rwi_cached_glyph {
  uint64_t key; /* 0 = free */
  rwi_coverage coverage;
} rwi_cached_glyph;

typedef struct rwi_cached_word {
  uint64_t key; /* 0 = free */
  rwi_word word;
} rwi_cached_word;

typedef struct rwi_unit {
  int start, end;
  int x, w;
  const rw_font *font;
  uint8_t level; /* odd: from right to left */
  bool rtl;
  bool spaces; /* all the same: spaces, tabs or line breaks */
  bool plain;  /* nothing but letters that the pixel font has a table for */
  bool breaks; /* a line may end after it */
} rwi_unit;

/* What all versions of a font share. */
typedef struct rwi_family {
  uint64_t serial; /* never used again */
  rwi_source sources[RWI_NO_FACE];
  int source_count, own_count; /* the first ones are those that were asked for */
  char *name, *language;       /* for the system */
  bool system;                 /* may look there */
  bool pixel;                  /* the built-in font comes first */
  float size;
  rw_font *versions;
  rwi_cached_glyph *glyphs;
  int glyph_count, glyph_room;
  size_t glyph_bytes;
  /* Room to work in */
  rwi_glyphs buffer;
  rwi_unit *units;
  int unit_room;
  uint32_t *codepoints;
  uint8_t *levels;
  int level_room;
} rwi_family;

struct rw_font {
  rwi_family *family;
  rw_font *next;
  float scale;
  int weight;
  bool italic;
  int text_h, line_h, baseline;
  float em;           /* of vector fonts, logical pixels */
  int zoom;           /* of bitmap fonts */
  int spacing;        /* after each letter of the pixel font */
  int space;          /* width of a space, 1/64 */
  uint16_t ascii[95]; /* widths, 1/64; for the pixel font */
  struct {
    uint32_t codepoint;
    uint8_t source;
  } found[256];
  rwi_cached_word *words;
  int word_count, word_room;
};

/* NULL is the built-in font. */
rw_font *rwi_font(const rw_font *font);

/* Shapes a unit that is not `spaces`. The result is valid until the next call. */
const rwi_word *rwi_word_of(rw_font *f, const char *text, int len, bool rtl);
/* The pixels of a glyph `scale` times as large, `phase` quarters of a pixel to the right. */
const rwi_coverage *rwi_glyph_pixels(rw_font *f, const rwi_glyph *g, int scale, int phase);

/* ---- line.c ---- */

/* Text in one or several fonts. Here, the lengths of the spans are where they end. */
typedef struct rwi_text {
  const char *text;
  int len;
  const rw_font *font;
  const rw_text_span *spans;
  int span_count;
} rwi_text;

typedef struct rwi_line {
  const rwi_unit *units; /* from left to right */
  int count, w;
} rwi_line;

/* The font of the text at `pos`, and in `*end` up to where at least: either another one begins
 * there, or it is more than any unit needs. */
const rw_font *rwi_font_at(const rwi_text *t, int pos, int *end);
/* A line of text without line breaks. `rtl` is the direction of the paragraph it is from. The
 * result is valid until the next call with the same font. */
rwi_line rwi_line_of(const rwi_text *t, int start, int end, bool rtl);
/* The same if all of it has one direction. */
rwi_line rwi_run_of(const rwi_text *t, int start, int end, bool rtl);
int rwi_line_width(const rwi_text *t, int start, int end, bool rtl);
/* Finds where the line that begins at `start` ends if it must not be wider than `max_w`, and where
 * the next one begins, which is -1 if there is none. */
int rwi_break_line(const rwi_text *t, int start, int max_w, bool rtl, int *next, int *w);
/* As much of the text as fits. */
int rwi_fit(const rwi_text *t, int max_w, int *w);

/* Where the character at `pos` begins: on its right if it is written from right to left. */
int rwi_line_x(const rwi_text *t, const rwi_line *l, int end, int pos);
/* The character at `x`, and its left and right. -1 if there is none. */
int rwi_line_at(const rwi_text *t, const rwi_line *l, int x, int *left, int *right, bool *rtl);
/* The part of a unit that belongs to a range, in `*x` and `*w`. False if none of it does. */
bool rwi_unit_range(const rwi_text *t, const rwi_unit *u, int from, int to, int *x, int *w);

static inline int rwi_round_up(int v) { return (v + RWI_ONE - 1) >> 6; }
static inline int rwi_round(int v) { return (v + RWI_ONE / 2) >> 6; }

/* ---- canvas.c ---- */

typedef enum rwi_direction { /* of a line that is drawn: of the paragraph, or of all of it */
                             RWI_LTR_PARAGRAPH,
                             RWI_RTL_PARAGRAPH,
                             RWI_ALL_LTR,
                             RWI_ALL_RTL
} rwi_direction;

/* What a text is drawn with: once for its shadow and once for itself. */
typedef struct rwi_pen {
  const struct rwi_pen_functions *to;
  void *ctx;
  rw_canvas *cv; /* only its scale and clip if somebody else than the canvas draws */
  rw_font *font;
  rw_color color;
  /* Edges are mixed as if brightness were what the numbers in a pixel say, which it is not: thin
   * light strokes on something dark would look too thin. This makes up for that: a coverage `a`
   * becomes a + a * (255 - a) * boost / 65536. */
  uint32_t boost;
  int baseline; /* physical, as everything below */
  bool shadow;
} rwi_pen;

typedef struct rwi_pen_functions {
  /* `source` is the place of the face in the family; bold and slanted as the font of the pen is. */
  void (*pixels)(const rwi_pen *p, int x, int y, int source, const rwi_bitmap_glyph *g, int zoom);
  void (*coverage)(const rwi_pen *p, int x, int y, const rwi_coverage *c);
  void (*box)(const rwi_pen *p, rw_rect r); /* a hollow one */
} rwi_pen_functions;

/* A bitmap glyph as a font draws it, bold or slanted: one byte for each of its pixels, 0 or 255, in
 * `h` rows of `*w`, which begin `*left` to the right of the glyph. False if that is more than
 * `room`. */
bool rwi_pixel_glyph(const rw_font *f, const rwi_bitmap_glyph *g, uint8_t *bytes, int room, int *w,
                     int *left);
/* Draws what belongs to the bytes from `from` to before `to`. `x` is in 1/64 logical pixels. */
void rwi_put_text(const rwi_pen_functions *functions, void *ctx, rw_canvas *cv, const rw_font *font,
                  int x, int y, const char *text, size_t len, rwi_direction direction, int from,
                  int to, rw_color color);
void rwi_canvas_text(rw_canvas *cv, const rw_font *font, int x, int y, const char *text, size_t len,
                     rwi_direction direction, int from, int to, rw_color color);

/* ---- The system: src/platform/fonts_*.c ---- */

typedef struct rwi_font_file {
  char path[1024];
  int index;  /* in a collection */
  int weight; /* of a variable font; 0 = as it is */
} rwi_font_file;

/* An installed font. */
bool rwi_system_font(const char *family, int weight, bool italic, const char *language,
                     rwi_font_file *out);
/* Fonts that could have a character, the best one first. False if there is no `nth` one. */
bool rwi_system_fallback(uint32_t codepoint, int nth, const char *family, int weight, bool italic,
                         const char *language, rwi_font_file *out);

#endif /* RWI_FONTS_H */
