/* RazorWings-UI: pixel fonts.
 *
 * rw_font_block is built in and used by default. It has the look of Minecraft: proportional 7-pixel
 * letters drawn at double size with a drop shadow; ASCII and Western European.
 *
 * Other characters, such as Chinese, are taken from a bitmap font at build time. Only those that
 * appear in string literals of the application end up in the binary:
 *
 *   CMake:  rw_embed_font(my_app NAME app_font)
 *   C:      RW_FONT(app_font, "");
 *           static const rw_app app = {.title = "...", .view = view, .font = &app_font};  */
#ifndef RAZORWINGS_FONT_H
#define RAZORWINGS_FONT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Bitmaps are stored row by row, each row starting at a new byte, leftmost pixel first. Sizes are
 * in font pixels; `x` and `y` lead from the pen position on the baseline to the top left corner. */
typedef struct rw_font_glyph {
  uint32_t codepoint : 24, advance : 8;
  uint32_t offset : 24, w : 8;
  int8_t x, y;
  uint8_t h, reserved;
} rw_font_glyph;

typedef struct rw_font {
  const rw_font_glyph *glyphs; /* sorted by code point */
  const uint8_t *bits;
  int count;
  int pixel; /* size of a font pixel in logical pixels */

  /* How text is set. Only the first font of a chain decides on these. */
  int ascent;  /* logical pixels from the top of a line to the baseline */
  int spacing; /* logical pixels added after each character */
  bool shadow; /* draw a shadow behind light text */
  bool bold;   /* a copy of a font with this set is its bold version, one font pixel wider */

  const struct rw_font *fallback; /* searched for characters this font lacks */
} rw_font;

extern const rw_font rw_font_block;

#ifdef __cplusplus
#define RWI_EXTERN_C extern "C"
#else
#define RWI_EXTERN_C extern
#endif
/* Declares a font made by rw_embed_font(). `extra` lists characters to include although they appear
 * in no string literal, for example those of texts loaded at run time. */
#define RW_FONT(name, extra)                                                                       \
  RWI_EXTERN_C const rw_font name;                                                                 \
  typedef char name##_extra_characters[sizeof(extra) > 0 ? 1 : -1]

/* Reads a font at run time instead, with all its glyphs: .hex (GNU Unifont) or .bdf, not
 * compressed. `base` provides the metrics and the Latin letters, NULL means rw_font_block. Returns
 * NULL if there is nothing usable. The font must outlive every rw_ui that uses it. */
rw_font *rw_font_load(const char *path, const rw_font *base);
rw_font *rw_font_parse(const char *data, size_t len, const rw_font *base);
void rw_font_free(rw_font *font);

/* ---- For renderers ---- */

typedef struct rw_glyph { /* sizes in logical pixels, except for the bitmap */
  const uint8_t *bits;    /* NULL if no font of the chain has the character */
  int w, h;               /* bitmap */
  int x, y;               /* from the top left corner of the line */
  int pixel, advance;
} rw_glyph;
rw_glyph rw_font_find(const rw_font *font, uint32_t codepoint);
/* Only the advance, which is all that measuring needs. */
int rw_font_advance(const rw_font *font, uint32_t codepoint);

#ifdef __cplusplus
}
#endif

#endif /* RAZORWINGS_FONT_H */
