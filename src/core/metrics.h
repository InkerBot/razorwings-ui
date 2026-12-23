/* Widths of characters and breaking lines, shared by text.c and text_layout.c. */
#ifndef RWI_METRICS_H
#define RWI_METRICS_H

#include <razorwings/text.h>

/* For functions with a constant argument that is worth two versions of them. */
#if defined(__GNUC__)
#define RWI_INLINE static inline __attribute__((always_inline))
#else
#define RWI_INLINE static inline
#endif

/* Measuring is most of the work of running a view, and most text is ASCII: look its glyphs up once
 * instead of searching for each letter. */
typedef struct rwi_metrics {
  const rw_font *font;
  const rw_font_glyph *ascii; /* glyph of the space, followed by the others; or NULL */
  int pixel, spacing;
  bool bold;
} rwi_metrics;

rwi_metrics rwi_metrics_of(const rw_font *font, bool bold);
int rwi_font_advance(const rw_font *font, uint32_t cp, bool bold);

static inline int rwi_advance(const rwi_metrics *m, uint32_t cp) {
  if (m->ascii && cp >= ' ' && cp <= '~') {
    const rw_font_glyph *g = &m->ascii[cp - ' '];
    return (g->w ? g->w : g->advance) * m->pixel + m->spacing;
  }
  return rwi_font_advance(m->font, cp, m->bold);
}

static inline uint32_t rwi_next_char(const char **p, const char *end) {
  unsigned char c = (unsigned char)**p;
  if (c >= 0x80u)
    return rw_utf8_next(p, end);
  ++*p;
  return c;
}

/* The metrics from `pos` on, and in `*end` where they end. `t` needs its font and spans, in which
 * `len` is the end of each. */
rwi_metrics rwi_metrics_at(const rw_text_layout *t, int pos, int *end);

/* rw_wrap_next for a text with spans. */
bool rwi_wrap_styled(rw_wrap *w, const rw_text_layout *t);

#endif /* RWI_METRICS_H */
