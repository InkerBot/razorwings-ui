/* Decoding UTF-8, properties of characters, and where one ends and the next begins. */
#include "unicode.h"

#include <razorwings/canvas.h>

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

/* ---- Properties ---- */

const rwi_char_info *rwi_char(uint32_t cp) {
  const uint8_t offset = (uint8_t)cp;
  int page, lo, hi;
  if (cp > 0x10ffffu)
    cp = 0xfffdu;
  page = rwi_char_pages[cp >> 8];
  lo = rwi_page_runs[page];
  hi = rwi_page_runs[page + 1] - 1;
  while (lo < hi) { /* the last run that starts at or before it */
    int mid = (lo + hi + 1) / 2;
    if (rwi_run_starts[mid] <= offset)
      lo = mid;
    else
      hi = mid - 1;
  }
  return &rwi_char_infos[rwi_run_infos[lo]];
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

static const rwi_mirrored *mirrored(uint32_t cp) {
  int lo = 0, hi = rwi_mirror_count - 1;
  while (lo <= hi) {
    int mid = (lo + hi) / 2;
    if (rwi_mirror_pairs[mid].from == cp)
      return &rwi_mirror_pairs[mid];
    if (rwi_mirror_pairs[mid].from < cp)
      lo = mid + 1;
    else
      hi = mid - 1;
  }
  return NULL;
}

uint32_t rwi_mirror(uint32_t cp) {
  const rwi_mirrored *m = mirrored(cp);
  return m ? m->to : cp;
}

int rwi_bracket(uint32_t cp, uint32_t *other) {
  const rwi_mirrored *m = mirrored(cp);
  *other = m ? m->to : 0u;
  return m ? (int)m->bracket : 0;
}

uint32_t rwi_char_compose(uint32_t letter, uint32_t mark) {
  int lo = 0, hi = rwi_composition_count - 1;
  if (letter > 0xffffu || mark > 0xffffu)
    return 0u;
  if (letter >= 0x1100u && letter <= 0x1112u && mark >= 0x1161u && mark <= 0x1175u) /* Hangul */
    return 0xac00u + ((letter - 0x1100u) * 21u + (mark - 0x1161u)) * 28u;
  if (letter >= 0xac00u && letter <= 0xd7a3u && (letter - 0xac00u) % 28u == 0u && mark >= 0x11a8u &&
      mark <= 0x11c2u)
    return letter + (mark - 0x11a7u);
  while (lo <= hi) {
    int mid = (lo + hi) / 2;
    const rwi_composed *c = &rwi_compositions[mid];
    if (c->letter == letter && c->mark == mark)
      return c->whole;
    if (c->letter < letter || (c->letter == letter && c->mark < mark))
      lo = mid + 1;
    else
      hi = mid - 1;
  }
  return 0u;
}

bool rwi_char_decompose(uint32_t cp, uint32_t *letter, uint32_t *mark) {
  if (cp >= 0xac00u && cp <= 0xd7a3u) {
    uint32_t i = cp - 0xac00u;
    *letter = i % 28u ? cp - i % 28u : 0x1100u + i / 588u;
    *mark = i % 28u ? 0x11a7u + i % 28u : 0x1161u + i % 588u / 28u;
    return true;
  }
  if (!(rwi_char(cp)->flags & RWI_CHAR_COMPOSED))
    return false;
  for (int i = 0; i < rwi_decomposition_count; ++i) {
    if (rwi_compositions[i].whole == cp) {
      *letter = rwi_compositions[i].letter;
      *mark = rwi_compositions[i].mark;
      return true;
    }
  }
  return false;
}

bool rwi_has_rtl(const char *text, size_t len) {
  const unsigned char *s = (const unsigned char *)text;
  for (size_t i = 0u; i < len; ++i) {
    unsigned char c = s[i], next;
    if (c < 0xd6u) /* what follows is U+0580 and up, and the first of that is Armenian */
      continue;
    next = i + 1u < len ? s[i + 1u] : 0u;
    if ((c <= 0xdfu && (c > 0xd6u || next > 0x8fu)) || (c == 0xe0u && next <= 0xa3u))
      return true;
    if (c == 0xe2u && (next == 0x80u || next == 0x81u)) { /* marks, embeddings and isolates */
      unsigned char last = i + 2u < len ? s[i + 2u] : 0u;
      if (next == 0x80u ? last == 0x8fu || (last >= 0xaau && last <= 0xaeu)
                        : last >= 0xa6u && last <= 0xa9u)
        return true;
    }
    if (c == 0xefu && (next == 0xacu || next == 0xadu || next == 0xaeu || next == 0xafu ||
                       next == 0xb0u || next == 0xb4u || next == 0xb5u || next == 0xb6u ||
                       next == 0xb7u || next == 0xb9u || next == 0xbau || next == 0xbbu))
      return true; /* presentation forms */
    if (c == 0xf0u && (next == 0x90u || next == 0x9eu))
      return true;
  }
  return false;
}

/* ---- Clusters, after Unicode Standard Annex #29 ---- */

typedef struct walker {
  const char *p, *end;
  const rwi_char_info *before;
  int regional;    /* how many regional indicators come before */
  bool pictograph; /* a pictograph, and perhaps marks, come before */
  int conjunct;    /* 1: a consonant and marks come before, 2: also one that links to the next */
} walker;

/* Takes the character at `p` along. False if a cluster ends before it. */
static bool joins(walker *w) {
  const rwi_char_info *b = w->before, *a;
  const char *next = w->p;
  bool join;
  a = rwi_char(rw_utf8_next(&next, w->end));
  if (!b)
    join = true;
  else if (b->grapheme >= RWI_GRAPHEME_CR && b->grapheme <= RWI_GRAPHEME_CONTROL)
    join = b->grapheme == RWI_GRAPHEME_CR && a->grapheme == RWI_GRAPHEME_LF;
  else if (a->grapheme >= RWI_GRAPHEME_CR && a->grapheme <= RWI_GRAPHEME_CONTROL)
    join = false;
  else if (b->grapheme == RWI_GRAPHEME_L &&
           (a->grapheme == RWI_GRAPHEME_L || a->grapheme == RWI_GRAPHEME_V ||
            a->grapheme >= RWI_GRAPHEME_LV))
    join = true;
  else if ((b->grapheme == RWI_GRAPHEME_LV || b->grapheme == RWI_GRAPHEME_V) &&
           (a->grapheme == RWI_GRAPHEME_V || a->grapheme == RWI_GRAPHEME_T))
    join = true;
  else if ((b->grapheme == RWI_GRAPHEME_LVT || b->grapheme == RWI_GRAPHEME_T) &&
           a->grapheme == RWI_GRAPHEME_T)
    join = true;
  else if (a->grapheme == RWI_GRAPHEME_EXTEND || a->grapheme == RWI_GRAPHEME_ZWJ ||
           a->grapheme == RWI_GRAPHEME_SPACING || b->grapheme == RWI_GRAPHEME_PREPEND)
    join = true;
  else if ((a->flags & RWI_CHAR_CONSONANT) && w->conjunct == 2)
    join = true;
  else if (b->grapheme == RWI_GRAPHEME_ZWJ && w->pictograph && (a->flags & RWI_CHAR_PICTOGRAPH))
    join = true;
  else
    join = b->grapheme == RWI_GRAPHEME_REGIONAL && a->grapheme == RWI_GRAPHEME_REGIONAL &&
           w->regional % 2 == 1;
  if (!join)
    return false;
  w->regional = a->grapheme == RWI_GRAPHEME_REGIONAL ? w->regional + 1 : 0;
  if (a->flags & RWI_CHAR_PICTOGRAPH)
    w->pictograph = true;
  else if (a->grapheme != RWI_GRAPHEME_EXTEND && a->grapheme != RWI_GRAPHEME_ZWJ)
    w->pictograph = false;
  if (a->flags & RWI_CHAR_CONSONANT)
    w->conjunct = 1;
  else if ((a->flags & RWI_CHAR_LINKER) && w->conjunct)
    w->conjunct = 2;
  else if (a->grapheme != RWI_GRAPHEME_EXTEND && a->grapheme != RWI_GRAPHEME_ZWJ)
    w->conjunct = 0;
  w->before = a;
  w->p = next;
  return true;
}

int rwi_cluster_next(const char *text, int len, int pos) {
  walker w = {text + pos, text + len, NULL, 0, false, 0};
  if (pos >= len)
    return len;
  if ((unsigned char)text[pos] < 0x80u && text[pos] != '\r' &&
      (pos + 1 == len || (unsigned char)text[pos + 1] < 0x80u))
    return pos + 1;
  while (w.p < w.end && joins(&w)) {
  }
  return (int)(w.p - text);
}

static bool is_continuation(char c) { return ((unsigned char)c & 0xc0u) == 0x80u; }

static int char_before(const char *text, int pos) {
  int start = pos - 1;
  while (start > 0 && pos - start < 4 && is_continuation(text[start]))
    --start;
  return start;
}

int rwi_cluster_prev(const char *text, int len, int pos) {
  enum { FAR = 400 }; /* longer clusters are not text */
  int start = pos, next;
  if (pos <= 0)
    return 0;
  if ((unsigned char)text[pos - 1] < 0x80u && text[pos - 1] != '\n' &&
      (pos == len || (unsigned char)text[pos] < 0x80u) &&
      (pos == 1 || (unsigned char)text[pos - 2] < 0x80u))
    return pos - 1;
  /* Back to a character that certainly begins a cluster, and forward again. */
  do {
    const char *p = text + (start = char_before(text, start));
    const rwi_char_info *c = rwi_char(rw_utf8_next(&p, text + len));
    const char *q = text + (start > 0 ? char_before(text, start) : 0);
    if (c->grapheme == RWI_GRAPHEME_OTHER &&
        !(c->flags & (RWI_CHAR_PICTOGRAPH | RWI_CHAR_CONSONANT)) &&
        (start == 0 || rwi_char(rw_utf8_next(&q, text + len))->grapheme != RWI_GRAPHEME_PREPEND))
      break;
  } while (start > 0 && pos - start < FAR);
  while ((next = rwi_cluster_next(text, len, start)) < pos)
    start = next;
  return start;
}
