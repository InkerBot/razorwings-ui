/* UTF-8 decoding, text measurement and word wrapping. */
#include "metrics.h"

uint32_t rw_utf8_next(const char **p, const char *end) {
  const unsigned char *s = (const unsigned char *)*p;
  size_t left = (size_t)(end - *p);
  uint32_t cp = s[0], min;
  size_t n;

  if (cp < 0x80u) {
    *p += 1;
    return cp;
  }
  if ((cp & 0xe0u) == 0xc0u) {
    n = 2u, cp &= 0x1fu, min = 0x80u;
  } else if ((cp & 0xf0u) == 0xe0u) {
    n = 3u, cp &= 0x0fu, min = 0x800u;
  } else if ((cp & 0xf8u) == 0xf0u) {
    n = 4u, cp &= 0x07u, min = 0x10000u;
  } else {
    *p += 1;
    return 0xfffdu;
  }
  for (size_t i = 1u; i < n; ++i) {
    if (i >= left || (s[i] & 0xc0u) != 0x80u) {
      *p += 1;
      return 0xfffdu;
    }
    cp = (cp << 6) | (s[i] & 0x3fu);
  }
  if (cp < min || cp > 0x10ffffu || (cp >= 0xd800u && cp <= 0xdfffu)) {
    *p += 1;
    return 0xfffdu;
  }
  *p += n;
  return cp;
}

/* East Asian wide and fullwidth blocks, and emoji. */
bool rw_is_wide(uint32_t c) {
  static const uint32_t ranges[][2] = {{0x1100, 0x115f}, {0x2e80, 0xa4cf},   {0xac00, 0xd7a3},
                                       {0xf900, 0xfaff}, {0xfe30, 0xfe6f},   {0xff00, 0xff60},
                                       {0xffe0, 0xffe6}, {0x1f300, 0x1faff}, {0x20000, 0x3fffd}};
  if (c < ranges[0][0])
    return false;
  for (size_t i = 0u; i < sizeof(ranges) / sizeof(ranges[0]); ++i) {
    if (c >= ranges[i][0] && c <= ranges[i][1])
      return true;
  }
  return false;
}

bool rw_is_zero_width(uint32_t c) {
  if (c < 0x200bu || (c > 0x2064u && c < 0xfe00u))
    return false;
  return c <= 0x200fu || (c >= 0x202au && c <= 0x202eu) || (c >= 0x2060u && c <= 0x2064u) ||
         (c >= 0xfe00u && c <= 0xfe0fu) || c == 0xfeffu || (c >= 0xe0100u && c <= 0xe01efu);
}

static inline rwi_metrics metrics_of(const rw_font *font, bool bold) {
  rwi_metrics m = {font ? font : &rw_font_block, NULL, 0, 0, bold};
  m.bold = bold || m.font->bold;
  m.spacing = m.font->spacing;
  for (const rw_font *f = m.font; f; f = f->fallback) {
    if (f->count == 0 || f->glyphs[0].codepoint > '~')
      continue;
    if (f->count > '~' - ' ' && f->glyphs[0].codepoint == ' ' &&
        f->glyphs['~' - ' '].codepoint == '~') {
      m.ascii = f->glyphs;
      m.pixel = f->pixel;
      m.spacing += m.bold ? f->pixel : 0;
    }
    break;
  }
  return m;
}

rwi_metrics rwi_metrics_of(const rw_font *font, bool bold) { return metrics_of(font, bold); }

int rw_text_width(const rw_font *font, const char *text, size_t len) {
  const rwi_metrics m = metrics_of(font, false);
  const char *p = text, *end = text + len;
  int w = 0;
  while (p < end)
    w += rwi_advance(&m, rwi_next_char(&p, end));
  return w;
}

size_t rw_text_fit(const rw_font *font, const char *text, size_t len, int max_w, int *width) {
  const rwi_metrics m = metrics_of(font, false);
  const char *p = text, *end = text + len;
  int w = 0;
  while (p < end) {
    const char *next = p;
    int cw = rwi_advance(&m, rwi_next_char(&next, end));
    if (w + cw > max_w)
      break;
    w += cw;
    p = next;
  }
  *width = w;
  return (size_t)(p - text);
}

rw_wrap rw_wrap_make(const rw_font *font, const char *text, size_t len, int max_w) {
  rw_wrap w = {0};
  w.next = text;
  w.end = text + len;
  w.font = font;
  w.max_w = max_w;
  return w;
}

/* Long identifiers, paths and hashes may break after these. */
static bool is_delimiter(uint32_t c) {
  return c == '/' || c == ',' || c == '|' || c == '-' || c == ':' || c == '=';
}

static bool is_in(uint32_t c, const uint16_t *set, size_t n) {
  for (size_t i = 0u; i < n; ++i) {
    if (c == set[i])
      return true;
  }
  return false;
}

/* Closing punctuation and units stay with the character before them... */
static bool sticks_to_previous(uint32_t c) {
  static const uint16_t set[] = {
      /* 、。〃々〉》」』】〕〗〙〛〞〟 */
      0x3001, 0x3002, 0x3003, 0x3005, 0x3009, 0x300b, 0x300d, 0x300f, 0x3011, 0x3015, 0x3017,
      0x3019, 0x301b, 0x301e, 0x301f,
      /* kana: sound marks and repetition */
      0x3099, 0x309a, 0x309b, 0x309c, 0x309d, 0x309e, 0x30fb, 0x30fc, 0x30fd, 0x30fe,
      /* ！％），．：；？］｝～｡｣､￠ */
      0xff01, 0xff05, 0xff09, 0xff0c, 0xff0e, 0xff1a, 0xff1b, 0xff1f, 0xff3d, 0xff5d, 0xff5e,
      0xff61, 0xff63, 0xff64, 0xffe0,
      /* ·’”…‰′″›℃ and °¢ */
      0x00b7, 0x2019, 0x201d, 0x2026, 0x2030, 0x2032, 0x2033, 0x203a, 0x2103, 0x00b0, 0x00a2};
  if (c < 0x80u)
    return c == ',' || c == '.' || c == ';' || c == ':' || c == '!' || c == '?' || c == ')' ||
           c == ']' || c == '}' || c == '%';
  return is_in(c, set, sizeof(set) / sizeof(set[0]));
}

/* ...and opening punctuation and currencies with the one after them. */
static bool sticks_to_next(uint32_t c) {
  static const uint16_t set[] = {/* 〈《「『【〔〖〘〚〝 */
                                 0x3008, 0x300a, 0x300c, 0x300e, 0x3010, 0x3014, 0x3016, 0x3018,
                                 0x301a, 0x301d,
                                 /* ＄（［｛｢￡￥ and ‘“‹£¥ */
                                 0xff04, 0xff08, 0xff3b, 0xff5b, 0xff62, 0xffe1, 0xffe5, 0x2018,
                                 0x201c, 0x2039, 0x00a3, 0x00a5};
  if (c < 0x80u)
    return c == '(' || c == '[' || c == '{' || c == '$';
  return is_in(c, set, sizeof(set) / sizeof(set[0]));
}

/* Whether a line may end between two characters, neither of which is a space. */
static bool may_break(uint32_t before, uint32_t after) {
  if (before < 0x80u && after < 0x80u) /* most of the time */
    return is_delimiter(before);
  if (rw_is_zero_width(after) || sticks_to_previous(after) || sticks_to_next(before))
    return false;
  if (before == after && before == 0x2014u) /* a Chinese dash is two characters long */
    return false;
  return is_delimiter(before) || rw_is_wide(before) || rw_is_wide(after);
}

/* `t` is NULL for text without spans, which must not pay for them. */
RWI_INLINE bool next_line(rw_wrap *w, const rw_text_layout *t) {
  rwi_metrics m = metrics_of(w->font, false);
  const char *change; /* where other metrics begin */
  const char *start = w->next, *p = start;
  const char *brk = NULL, *brk_next = NULL; /* last opportunity: end of line, start of next */
  uint32_t before = 0u;
  int brk_w = 0, width = 0;

  if (w->done)
    return false;
  w->line = change = start;
  while (p < w->end && *p != '\n') {
    const char *at = p;
    uint32_t cp;
    int cw, end;
    if (t && p >= change) {
      m = rwi_metrics_at(t, (int)(p - t->text), &end);
      change = t->text + end;
    }
    cp = rwi_next_char(&p, w->end);
    cw = rwi_advance(&m, cp);
    if (cp == ' ' || (before && before != ' ' && may_break(before, cp))) {
      brk = at;
      brk_next = cp == ' ' ? p : at;
      brk_w = width;
    }
    if (at > start && width + cw > w->max_w) {
      /* Take the opportunity unless it would leave more than half of the line empty. */
      const char *next = at;
      if (cp != ' ' && brk && brk_w * 2 >= w->max_w) {
        at = brk;
        next = brk_next;
        width = brk_w;
      }
      while (next < w->end && *next == ' ')
        ++next;
      if (next == w->end)
        w->done = true;
      else if (*next == '\n')
        ++next;
      w->len = (size_t)(at - start);
      w->width = width;
      w->next = next;
      return true;
    }
    width += cw;
    if (cp < 0x200bu || !rw_is_zero_width(cp))
      before = cp;
  }
  w->len = (size_t)(p - start);
  w->width = width;
  if (p < w->end)
    w->next = p + 1;
  else
    w->done = true;
  return true;
}

bool rw_wrap_next(rw_wrap *w) { return next_line(w, NULL); }
bool rwi_wrap_styled(rw_wrap *w, const rw_text_layout *t) { return next_line(w, t); }

int rw_text_height(const rw_font *font, const char *text, size_t len, int max_w) {
  rw_wrap w = rw_wrap_make(font, text, len, max_w);
  int lines = 0;
  while (rw_wrap_next(&w))
    ++lines;
  return lines * RW_LINE_H - (RW_LINE_H - RW_TEXT_H);
}
