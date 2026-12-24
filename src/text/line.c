/* Lines of text: units in the order they are seen, where lines end, and what is at a place. */
#include "fonts.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

#define TAB_SPACES 4

static int min(int a, int b) { return a < b ? a : b; }
static int max(int a, int b) { return a > b ? a : b; }

static rwi_text plain_text(const rw_font *font, const char *text, size_t len) {
  rwi_text t = {text, (int)len, rwi_font(font), NULL, 0};
  return t;
}

static bool same_font(const rw_text_span *a, const rw_text_span *b) {
  return a->font == b->font && a->bold == b->bold && a->italic == b->italic;
}

const rw_font *rwi_font_at(const rwi_text *t, int pos, int *end) {
  static const rw_text_span plain = {0};
  const rw_text_span *s;
  int lo = 0, hi = t->span_count;
  while (lo < hi) { /* the first span that ends after it */
    int mid = (lo + hi) / 2;
    if (t->spans[mid].len > pos)
      hi = mid;
    else
      lo = mid + 1;
  }
  s = lo < t->span_count ? &t->spans[lo] : &plain;
  /* Words must not be taken apart where only the color changes. */
  *end = pos;
  for (; *end < t->len && *end - pos <= 2 * RWI_MAX_UNIT; ++lo) {
    const rw_text_span *after = lo < t->span_count ? &t->spans[lo] : &plain;
    if (!same_font(s, after))
      break;
    *end = after == &plain ? t->len : min(after->len, t->len);
  }
  if (s->bold || s->italic)
    return rw_font_variant(s->font ? s->font : t->font, 1.0f, s->bold ? 700 : 0, s->italic);
  return rwi_font(s->font ? s->font : t->font);
}

/* ---- Where lines may end ---- */

static bool is_space(char c) { return c == ' ' || c == '\t' || c == '\n'; }
static bool is_digit(uint32_t c) { return c >= '0' && c <= '9'; }
static bool is_alphanumeric(uint32_t c) {
  return is_digit(c) || ((c | 0x20u) >= 'a' && (c | 0x20u) <= 'z');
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

/* Whether a unit ends between two characters, and whether a line may. A delimiter at the start of a
 * unit is part of what follows, like the sign of a number. */
static bool separates(uint32_t before, uint32_t after, bool at_start, bool *breaks) {
  const bool delimited = is_delimiter(before) && !at_start &&
                         (after >= 0x80u || is_alphanumeric(after)) &&
                         !(is_digit(after) && (before == ',' || before == ':'));
  if (before < 0x80u && after < 0x80u) /* most of the time */
    return *breaks = delimited;
  *breaks = false;
  if (before == 0x200bu) /* zero width space */
    return *breaks = true;
  if (rw_is_wide(before) || rw_is_wide(after)) {
    *breaks = !sticks_to_previous(after) && !sticks_to_next(before);
    return true;
  }
  return *breaks = delimited && !sticks_to_previous(after);
}

/* ---- Units ---- */

/* 1 for letters that are written from right to left, 0 for others, -1 for what adapts. */
static int direction_of(uint32_t cp) {
  switch (rwi_char(cp)->bidi) {
  case RWI_BIDI_R:
  case RWI_BIDI_AL:
    return 1;
  case RWI_BIDI_L:
  case RWI_BIDI_EN:
  case RWI_BIDI_AN:
    return 0;
  default:
    return -1;
  }
}

/* The unit that begins at `pos` and ends at `end` at the latest. If its direction is -1, it is that
 * of its letters. */
static rwi_unit next_unit(const rwi_text *t, int pos, int end, const rw_font *f, int rtl) {
  const char *text = t->text;
  const bool guess = rtl < 0;
  rwi_unit u = {.start = pos, .font = f};
  uint32_t before = 0u;
  int i = pos, w = 0;
  if (is_space(text[pos])) {
    while (i < end && i < pos + RWI_MAX_UNIT && text[i] == text[pos])
      ++i;
    u.end = i;
    u.spaces = true;
    u.rtl = rtl > 0;
    u.w = (i - pos) * f->space * (text[pos] == '\t' ? TAB_SPACES : 1);
    return u;
  }
  u.plain = f->family->pixel;
  while (i < end) {
    const unsigned char c = (unsigned char)text[i];
    uint32_t cp = c;
    int next = i + 1;
    if (is_space(text[i]))
      break;
    if (c >= 0x80u || (next < end && (unsigned char)text[next] >= 0x80u)) {
      const char *p = text + i;
      cp = rw_utf8_next(&p, text + end);
      next = rwi_cluster_next(text, end, i);
    }
    if (i > pos && separates(before, cp, i == pos + 1, &u.breaks))
      break;
    if (guess) {
      int d = direction_of(cp);
      if (rtl >= 0 && d >= 0 && d != rtl)
        break;
      rtl = d >= 0 ? d : rtl;
    }
    if (next - pos > RWI_MAX_UNIT) {
      if (i > pos)
        break;
      next = pos + RWI_MAX_UNIT; /* a letter with a lot of marks */
      while (((unsigned char)text[next] & 0xc0u) == 0x80u)
        --next;
    }
    if (c > ' ' && c < 0x7fu && next == i + 1)
      w += f->ascii[c - ' '];
    else
      u.plain = false;
    before = cp;
    i = next;
  }
  if (i == end && end < t->len && !is_space(text[end])) { /* the font or the direction changes */
    const char *p = text + end;
    (void)separates(before, rw_utf8_next(&p, text + t->len), false, &u.breaks);
  }
  u.end = i;
  u.rtl = rtl > 0;
  u.plain = u.plain && !u.rtl;
  u.w = u.plain ? w : rwi_word_of(rwi_font(f), text + pos, i - pos, u.rtl)->width;
  return u;
}

/* Goes through the units of a text in the order they are read. */
typedef struct reader {
  const rwi_text *t;
  const rw_font *font;
  int pos, end, font_end;
  int rtl; /* see next_unit */
} reader;

static reader read_units(const rwi_text *t, int start, int end, int rtl) {
  reader r = {t, NULL, start, end, start, rtl};
  return r;
}

static bool next(reader *r, rwi_unit *u) {
  if (r->pos >= r->end)
    return false;
  if (r->font_end - r->pos < RWI_MAX_UNIT && (!r->font || r->font_end < r->t->len))
    r->font = rwi_font_at(r->t, r->pos, &r->font_end);
  *u = next_unit(r->t, r->pos, min(r->end, r->font_end), r->font, r->rtl);
  r->pos = u->end;
  return true;
}

/* Where a character is inside of its unit. */
static void find_character(const rwi_text *t, const rwi_unit *u, int pos, int *left, int *right) {
  const char *text = t->text + u->start;
  const int len = u->end - u->start, at = pos - u->start;
  int from = 0, to = len, l = INT_MAX, r = 0, pen = 0, count = 0, index = 0;
  const rwi_word *word;
  if (u->spaces) {
    const int one = u->w / len;
    *left = (u->rtl ? len - 1 - at : at) * one;
    *right = *left + one;
    return;
  }
  if (u->plain) {
    *left = 0;
    for (int i = 0; i < at; ++i)
      *left += u->font->ascii[text[i] - ' '];
    *right = *left + u->font->ascii[text[at] - ' '];
    return;
  }
  /* The glyphs that it is one of the characters of: a ligature has several, which share it. */
  word = rwi_word_of(rwi_font(u->font), text, len, u->rtl);
  for (int i = 0; i < word->count; ++i) {
    const int c = word->glyphs[i].cluster;
    from = c <= at ? max(from, c) : from;
    to = c > at ? min(to, c) : to;
  }
  for (int i = 0; i < word->count; ++i) {
    const rwi_glyph *g = &word->glyphs[i];
    if (g->cluster >= from && g->cluster < to) {
      l = min(l, pen);
      r = max(r, pen + g->advance);
    }
    pen += g->advance;
  }
  if (l > r)
    l = r = u->rtl ? u->w : 0;
  for (int i = from; i < to; i = rwi_cluster_next(text, to, i), ++count)
    index = i <= at ? count : index;
  if (u->rtl) {
    *right = r - (r - l) * index / count;
    *left = r - (r - l) * (index + 1) / count;
  } else {
    *left = l + (r - l) * index / count;
    *right = l + (r - l) * (index + 1) / count;
  }
}

/* The place between two characters of a unit. */
static int place_in(const rwi_text *t, const rwi_unit *u, int pos) {
  int left, right;
  if (pos >= u->end)
    return u->rtl ? 0 : u->w;
  if (pos <= u->start)
    return u->rtl ? u->w : 0;
  find_character(t, u, pos, &left, &right);
  return u->rtl ? right : left;
}

/* The characters of a unit that take up no more than `w`. */
static int fit_in(const rwi_text *t, const rwi_unit *u, int w) {
  int pos = u->start;
  while (pos < u->end) {
    int after = min(rwi_cluster_next(t->text, u->end, pos), u->end);
    int x = place_in(t, u, after);
    if ((u->rtl ? u->w - x : x) > w)
      break;
    pos = after;
  }
  return pos;
}

/* ---- Lines ---- */

static rwi_unit *add_unit(rwi_family *m, int count) {
  if (count == m->unit_room) {
    int room = m->unit_room ? m->unit_room * 2 : 64;
    rwi_unit *more = realloc(m->units, (size_t)room * sizeof(*more));
    if (!more)
      abort();
    m->units = more;
    m->unit_room = room;
  }
  return &m->units[count];
}

static void find_levels(rwi_family *m, const char *text, int len, bool rtl) {
  int count = 0;
  if (len > m->level_room) {
    free(m->codepoints);
    free(m->levels);
    m->level_room = len + len / 2;
    m->codepoints = malloc((size_t)m->level_room * sizeof(*m->codepoints));
    m->levels = malloc((size_t)m->level_room);
    if (!m->codepoints || !m->levels)
      abort();
  }
  for (const char *p = text; p < text + len;)
    m->codepoints[count++] = rw_utf8_next(&p, text + len);
  (void)rwi_bidi_levels(m->codepoints, count, rtl, m->levels);
}

/* From the order in which it is read to the one in which it is seen. */
static void reorder(rwi_unit *units, int count) {
  int highest = 0, lowest = 255;
  for (int i = 0; i < count; ++i) {
    highest = max(highest, units[i].level);
    lowest = min(lowest, units[i].level | 1);
  }
  for (int level = highest; level >= lowest; --level) {
    for (int i = 0; i < count; ++i) {
      int a = i, b;
      while (i < count && units[i].level >= level)
        ++i;
      for (b = i - 1; a < b; ++a, --b) {
        rwi_unit u = units[a];
        units[a] = units[b];
        units[b] = u;
      }
    }
  }
}

/* One after the other. */
static void place(rwi_unit *units, rwi_line *line) {
  line->units = units;
  for (int i = 0; i < line->count; ++i) {
    units[i].x = line->w;
    line->w += units[i].w;
  }
}

rwi_line rwi_line_of(const rwi_text *t, int start, int end, bool rtl) {
  rwi_family *m = rwi_font(t->font)->family;
  rwi_line line = {NULL, 0, 0};
  rwi_unit u;
  if (!rtl && !rwi_has_rtl(t->text + start, (size_t)(end - start))) {
    reader r = read_units(t, start, end, 0);
    while (next(&r, &u))
      *add_unit(m, line.count++) = u;
  } else {
    int index = 0;
    find_levels(m, t->text + start, end - start, rtl);
    for (int pos = start; pos < end;) {
      const uint8_t level = m->levels[index];
      const char *p = t->text + pos;
      reader r;
      while (p < t->text + end && m->levels[index] == level) {
        (void)rw_utf8_next(&p, t->text + end);
        ++index;
      }
      r = read_units(t, pos, (int)(p - t->text), level & 1);
      while (next(&r, &u)) {
        u.level = level;
        *add_unit(m, line.count++) = u;
      }
      pos = r.end;
    }
    reorder(m->units, line.count);
  }
  place(m->units, &line);
  return line;
}

rwi_line rwi_run_of(const rwi_text *t, int start, int end, bool rtl) {
  rwi_family *m = rwi_font(t->font)->family;
  reader r = read_units(t, start, end, rtl);
  rwi_line line = {NULL, 0, 0};
  rwi_unit u;
  while (next(&r, &u)) {
    u.level = rtl;
    *add_unit(m, line.count++) = u;
  }
  if (rtl)
    reorder(m->units, line.count);
  place(m->units, &line);
  return line;
}

/* Most text is ASCII, and in the pixel font that is only an addition. -1 if it is not that easy. */
static int simple_width(const rwi_text *t, int start, int end) {
  const rw_font *f = t->font;
  int w = 0;
  if (!f || !f->family->pixel || t->span_count > 0)
    return -1;
  for (int i = start; i < end; ++i) {
    const unsigned c = (unsigned char)t->text[i] - (unsigned)' ';
    if (c >= 95u)
      return -1;
    w += f->ascii[c];
  }
  return w;
}

int rwi_line_width(const rwi_text *t, int start, int end, bool rtl) {
  reader r;
  rwi_unit u;
  int w = simple_width(t, start, end);
  if (w >= 0)
    return w;
  w = 0;
  if (rtl || rwi_has_rtl(t->text + start, (size_t)(end - start)))
    return rwi_line_of(t, start, end, rtl).w;
  r = read_units(t, start, end, 0);
  while (next(&r, &u))
    w += u.w;
  return w;
}

int rwi_break_line(const rwi_text *t, int start, int max_w, bool rtl, int *next_line, int *width) {
  const int limit = max_w < INT_MAX / RWI_ONE ? max_w * RWI_ONE : INT_MAX;
  /* Looking for letters from right to left in all of a long paragraph would be done again for each
   * of its lines. So that is left to the units. */
  reader r = read_units(t, start, t->len, rtl ? -1 : 0);
  rwi_unit u;
  int w = 0, end = t->len, resume = t->len;
  int opportunity = -1, opportunity_w = 0; /* the last one */
  bool breaks = false, rtl_inside = rtl, cut = false;
  while (next(&r, &u)) {
    if (!rtl_inside && !u.plain && !u.spaces &&
        rwi_has_rtl(t->text + u.start, (size_t)(u.end - u.start))) {
      rtl_inside = true;
      r.rtl = -1;
      r.pos = u.start;
      continue;
    }
    if (u.spaces && t->text[u.start] == '\n') {
      end = resume = u.start;
      break;
    }
    if (u.spaces || breaks) {
      opportunity = u.start;
      opportunity_w = w;
    }
    if (u.w > limit - w) {
      if (u.spaces) {
        end = u.start;
      } else if (opportunity >= 0 && opportunity_w >= limit / 2) {
        /* Not if that would leave more than half of the line empty. */
        end = opportunity;
        w = opportunity_w;
      } else {
        const int first = min(rwi_cluster_next(t->text, u.end, start), u.end);
        end = max(fit_in(t, &u, limit - w), first);
        cut = !u.plain;
        while (cut && end > first && rwi_line_width(t, start, end, rtl) > limit)
          end = rwi_cluster_prev(t->text, t->len, end); /* its letters have another shape now */
        w += place_in(t, &u, end);
      }
      resume = end;
      while (resume < t->len && (t->text[resume] == ' ' || t->text[resume] == '\t'))
        ++resume;
      break;
    }
    w += u.w;
    breaks = u.breaks;
  }
  *next_line = resume == t->len ? -1 : resume + (t->text[resume] == '\n');
  *width = rtl_inside || cut ? rwi_line_width(t, start, end, rtl) : w;
  return end;
}

int rwi_fit(const rwi_text *t, int max_w, int *width) {
  const int limit = max(max_w, 0) * RWI_ONE;
  int w = simple_width(t, 0, t->len), end = t->len;
  reader r;
  rwi_unit u;
  if (w >= 0 && w <= limit) {
    *width = rwi_round_up(w);
    return end;
  }
  w = 0;
  r = read_units(t, 0, t->len, rwi_has_rtl(t->text, (size_t)t->len) ? -1 : 0);
  while (next(&r, &u)) {
    if (u.w > limit - w) {
      end = fit_in(t, &u, limit - w);
      break;
    }
    w += u.w;
  }
  /* Letters may take another shape, now that they are the last ones. */
  while ((w = rwi_line_width(t, 0, end, false)) > limit && end > 0)
    end = rwi_cluster_prev(t->text, t->len, end);
  *width = rwi_round_up(w);
  return end;
}

/* ---- Places on a line ---- */

int rwi_line_x(const rwi_text *t, const rwi_line *l, int end, int pos) {
  for (int i = 0; i < l->count; ++i) {
    const rwi_unit *u = &l->units[i];
    if ((pos >= u->start && pos < u->end) || (pos >= end && u->end == end))
      return u->x + place_in(t, u, pos);
  }
  return 0;
}

int rwi_line_at(const rwi_text *t, const rwi_line *l, int x, int *left, int *right, bool *rtl) {
  for (int i = 0; i < l->count; ++i) {
    const rwi_unit *u = &l->units[i];
    if (x < u->x || x >= u->x + u->w)
      continue;
    for (int pos = u->start; pos < u->end; pos = rwi_cluster_next(t->text, u->end, pos)) {
      find_character(t, u, pos, left, right);
      if (x >= u->x + *left && x < u->x + *right) {
        *left += u->x;
        *right += u->x;
        *rtl = u->rtl;
        return pos;
      }
    }
  }
  return -1;
}

bool rwi_unit_range(const rwi_text *t, const rwi_unit *u, int from, int to, int *x, int *w) {
  int a, b;
  from = max(from, u->start);
  to = min(to, u->end);
  if (from >= to)
    return false;
  a = place_in(t, u, from);
  b = place_in(t, u, to);
  *x = u->x + min(a, b);
  *w = max(a, b) - min(a, b);
  return true;
}

/* ---- For everybody ---- */

int rw_char_next(const char *text, int len, int pos) { return rwi_cluster_next(text, len, pos); }
int rw_char_prev(const char *text, int len, int pos) { return rwi_cluster_prev(text, len, pos); }

int rw_text_width(const rw_font *font, const char *text, size_t len) {
  const rwi_text t = plain_text(font, text, len);
  return rwi_round_up(rwi_line_width(&t, 0, t.len, false));
}

size_t rw_text_fit(const rw_font *font, const char *text, size_t len, int max_w, int *width) {
  const rwi_text t = plain_text(font, text, len);
  return (size_t)rwi_fit(&t, max_w, width);
}

rw_wrap rw_wrap_make(const rw_font *font, const char *text, size_t len, int max_w) {
  rw_wrap w = {0};
  w.text = text;
  w.total = len;
  w.font = font;
  w.max_w = max_w;
  w.next = 0;
  w.new_paragraph = true;
  return w;
}

bool rw_wrap_next(rw_wrap *w) {
  const rwi_text t = plain_text(w->font, w->text, w->total);
  int start = w->next, end, width;
  if (start < 0)
    return false;
  if (w->new_paragraph) {
    const char *stop = memchr(t.text + start, '\n', (size_t)(t.len - start));
    w->rtl = rwi_bidi_base(t.text + start,
                           stop ? (size_t)(stop - t.text - start) : (size_t)(t.len - start)) == 1;
  }
  end = rwi_break_line(&t, start, w->max_w, w->rtl, &w->next, &width);
  w->line = t.text + start;
  w->len = (size_t)(end - start);
  w->width = rwi_round_up(width);
  w->new_paragraph = w->next > 0 && t.text[w->next - 1] == '\n';
  return true;
}

int rw_text_height(const rw_font *font, const char *text, size_t len, int max_w) {
  rw_wrap w = rw_wrap_make(font, text, len, max_w);
  int lines = 0;
  while (rw_wrap_next(&w))
    ++lines;
  return (lines - 1) * rw_font_line_height(font) + rw_font_text_height(font);
}
