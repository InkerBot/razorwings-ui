/* RazorWings-UI: fonts.
 *
 * Without one of your own, text has the look of Minecraft: proportional 7-pixel letters drawn at
 * double size with a drop shadow. Any other font can take its place:
 *
 *   static const rw_app app = {.title = "...", .view = view, .font = {.family = "sans-serif"}};
 *
 * There are bitmap fonts (.hex, .bdf) and vector fonts (.ttf, .otf, .ttc, also variable ones). They
 * come from the program itself, from a file, or from the system. Characters that a font lacks are
 * looked for in others, and in the end in those of the system.
 *
 * To make sure that they are there, put them into the program. Only what appears in its string
 * literals takes up space:
 *
 *   CMake:  rw_embed_font(my_app NAME app_font FONT Inter.ttf NotoSansSC.otf)
 *   C:      RW_FONT(app_font, "");
 *           static const rw_app app = {.title = "...", .view = view, .font = {.data = &app_font}};
 *
 * Text is shaped: letters join and form ligatures, marks find their place, and Arabic and Hebrew
 * run from right to left. */
#ifndef RAZORWINGS_FONT_H
#define RAZORWINGS_FONT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The bytes of a font file. They must stay valid as long as fonts made from them. */
typedef struct rw_font_data {
  const void *bytes;
  size_t size;
  const struct rw_font_data *next; /* searched for characters that this one lacks, and for bold and
                                      italic versions of the same family */
} rw_font_data;

/* Declares a font made by rw_embed_font(). `extra` lists characters to include although they appear
 * in no string literal, for example those of texts loaded at run time. */
#ifdef __cplusplus
#define RWI_EXTERN_C extern "C"
#else
#define RWI_EXTERN_C extern
#endif
#define RW_FONT(name, extra)                                                                       \
  RWI_EXTERN_C const rw_font_data name;                                                            \
  typedef char name##_extra_characters[sizeof(extra) > 0 ? 1 : -1]

/* What font to use. The first of `data`, `path` and `family` that is set counts; with none of them
 * it is the built-in one. That one also provides the Latin letters for bitmap fonts. */
typedef struct rw_font_desc {
  const rw_font_data *data;
  const char *path;
  /* An installed one: "Noto Sans", or in general "sans-serif", "serif", "monospace" or "system-ui".
   * Of several, "Inter, sans-serif", the first one that is there. */
  const char *family;
  float size; /* of an em, in logical pixels; 0 = 14. Bitmap fonts: multiples of 16 */
  int weight; /* 100 to 900; 0 = 400, 700 is bold */
  bool italic;
  const rw_font_data *fallback; /* more fonts to look for characters in */
  const char *language; /* "zh-CN" or "ja": Chinese characters look different in each; NULL = that
                           of the system */
  bool no_system_fonts; /* what none of the above has is shown as a box: the same on every system */
} rw_font_desc;

typedef struct rw_font rw_font;

/* A font remembers what it has drawn, so make one and keep it. Only one thread may use it. NULL
 * instead of a description means all defaults. Returns NULL if what is asked for is not there. */
rw_font *rw_font_create(const rw_font_desc *desc);
void rw_font_free(rw_font *font);

/* The same font `scale` times as large and in another weight (0 = its own). It belongs to `font`,
 * and asking again returns the same one. Where no such version exists, letters are made bolder or
 * slanted. */
const rw_font *rw_font_variant(const rw_font *font, float scale, int weight, bool italic);

/* The height of a line of text, and the distance between two lines. NULL = the built-in font. */
int rw_font_text_height(const rw_font *font);
int rw_font_line_height(const rw_font *font);
/* Whether there is a glyph for a character, no matter from where. */
bool rw_font_has(const rw_font *font, uint32_t codepoint);

#ifdef __cplusplus
}
#endif

#endif /* RAZORWINGS_FONT_H */
