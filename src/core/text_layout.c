/* Text layout: lines that are kept, and only laid out again where the text has changed. */
#include "internal.h"
#include "metrics.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

/* Lines before a change that can be affected by it: how a line ends depends on the word that does
 * not fit any more, which is part of the next one. */
#define LINES_BEFORE 2

/* In one block of memory, followed by the lines, the spans and the text. The number of lines is
 * even for the sake of the pointers in the spans. */
typedef struct kept {
  rw_text_layout t;
  int max_w;
  int line_cap, span_cap, text_cap;
} kept;

static rw_text_row *lines_in(kept *k) { return (rw_text_row *)(void *)(k + 1); }
static rw_text_span *spans_in(kept *k) {
  return (rw_text_span *)(void *)((char *)(k + 1) + (size_t)k->line_cap * sizeof(rw_text_row));
}
static char *text_in(kept *k) { return (char *)(spans_in(k) + k->span_cap); }

/* ---- Characters ---- */

static bool is_continuation(char c) { return ((unsigned char)c & 0xc0u) == 0x80u; }

static bool is_attached(const char *text, int len, int pos) {
  const char *p = text + pos;
  return (unsigned char)*p >= 0xe0u && rw_is_zero_width(rw_utf8_next(&p, text + len));
}

int rw_char_next(const char *text, int len, int pos) {
  do {
    if (pos < len)
      ++pos;
    while (pos < len && is_continuation(text[pos]))
      ++pos;
  } while (pos < len && is_attached(text, len, pos));
  return pos;
}

int rw_char_prev(const char *text, int len, int pos) {
  do {
    if (pos > 0)
      --pos;
    while (pos > 0 && is_continuation(text[pos]))
      --pos;
  } while (pos > 0 && is_attached(text, len, pos));
  return pos;
}

/* ---- Laying out ---- */

/* How many bytes are the same, from the start and from the end. */
static int same_start(const char *a, const char *b, int n) {
  enum { BLOCK = 256 };
  int i = 0;
  while (n - i >= BLOCK && memcmp(a + i, b + i, BLOCK) == 0)
    i += BLOCK;
  while (i < n && a[i] == b[i])
    ++i;
  return i;
}

static int same_end(const char *a_end, const char *b_end, int n) {
  enum { BLOCK = 256 };
  int i = 0;
  while (n - i >= BLOCK && memcmp(a_end - i - BLOCK, b_end - i - BLOCK, BLOCK) == 0)
    i += BLOCK;
  while (i < n && a_end[-i - 1] == b_end[-i - 1])
    ++i;
  return i;
}

static bool same_look(const rw_text_span *a, const rw_text_span *b) {
  return a->len == b->len && a->color == b->color && a->font == b->font && a->bold == b->bold &&
         a->underline == b->underline && a->link == b->link;
}

static bool is_wider(const rw_text_span *s) { return s->font != NULL || s->bold; }

/* Makes room without losing what is there. */
static kept *reserve(void **slot, int lines, int spans, int text) {
  kept *old = *slot, *k;
  int more = old ? 2 : 1; /* texts that change once will change again */
  int line_cap, span_cap, text_cap;
  if (old && lines <= old->line_cap && spans <= old->span_cap && text <= old->text_cap)
    return old;
  line_cap = (lines + (more - 1) * lines / 2 + 1) & ~1;
  span_cap = spans * more;
  text_cap = text + (more - 1) * text / 2;
  k = rwi_alloc(sizeof(*k) + (size_t)line_cap * sizeof(rw_text_row) +
                (size_t)span_cap * sizeof(rw_text_span) + (size_t)text_cap);
  if (old)
    *k = *old;
  k->line_cap = line_cap;
  k->span_cap = span_cap;
  k->text_cap = text_cap;
  if (old)
    memcpy(lines_in(k), lines_in(old), (size_t)old->t.row_count * sizeof(rw_text_row));
  free(old);
  *slot = k;
  return k;
}

/* Turns the lengths of the spans into where they end, at a character. */
static void take_spans(rw_ui *ui, const char *text, int len, const rw_text_opts *o) {
  int end = 0;
  ui->spans.count = 0;
  for (int i = 0; i < o->span_count && end < len; ++i) {
    rw_text_span *s = RWI_PUSH(ui->spans);
    *s = o->spans[i];
    end = s->len > len - end ? len : end + rwi_max(s->len, 0);
    while (end < len && is_continuation(text[end]))
      ++end;
    s->len = end;
  }
}

/* Lays out from line `first` on. Returns the first of the old lines that are still right, but for
 * having moved: those after a change that begins `changed_end` bytes into the text. */
static int lay_out(rw_ui *ui, const kept *old, const rw_text_layout *t, int max_w, int first,
                   int changed_end) {
  const rw_text_row *lines = old ? old->t.rows : NULL;
  int old_count = old ? old->t.row_count : 0, moved = old ? t->len - old->t.len : 0, next = first;
  int from = first > 0 ? lines[first].start : 0, end;
  bool styled = t->span_count > 0;
  rw_wrap w = rw_wrap_make(t->font, t->text + from, (size_t)(t->len - from),
                           max_w > 0 ? max_w : INT_MAX / 2);
  ui->fresh.count = 0;
  if (max_w == RW_ONE_LINE) {
    rw_text_row *line = RWI_PUSH(ui->fresh);
    *line = (rw_text_row){0, t->len, 0};
    for (int at = 0; at < t->len; at = end) {
      const rwi_metrics m = rwi_metrics_at(t, at, &end);
      for (const char *p = t->text + at; p < t->text + end;)
        line->w += rwi_advance(&m, rwi_next_char(&p, t->text + end));
    }
    return old_count;
  }
  while (styled ? rwi_wrap_styled(&w, t) : rw_wrap_next(&w)) {
    int start = (int)(w.line - t->text);
    if (start >= changed_end) {
      while (next < old_count && lines[next].start + moved < start)
        ++next;
      if (next < old_count && lines[next].start + moved == start)
        return next;
    }
    *RWI_PUSH(ui->fresh) = (rw_text_row){start, start + (int)w.len, w.width};
  }
  return old_count;
}

const rw_text_layout *rw_layout_text(rw_ui *ui, rw_id id, const char *text, size_t size,
                                     rw_text_opts o) {
  void **slot = rwi_state_block(ui, rw_child_id(id, "text"));
  kept *k = *slot;
  int len = (int)size, first = 0, changed_end = INT_MAX, rest, kept_lines, moved, count;
  bool same = k && k->t.font == ui->font && k->max_w == o.w, looks_same, wider = false;
  rw_text_layout t = {0};
  rw_text_row *lines;

  take_spans(ui, text, len, &o);
  looks_same = k && k->t.span_count == ui->spans.count;
  for (int i = 0; i < ui->spans.count; ++i) {
    looks_same = looks_same && same_look(&ui->spans.at[i], &k->t.spans[i]);
    wider = wider || is_wider(&ui->spans.at[i]);
  }
  for (int i = 0; same && !looks_same && !wider && i < k->t.span_count; ++i)
    wider = is_wider(&k->t.spans[i]);
  same = same && (looks_same || !wider);
  if (same) { /* the lines are, except where the text is different */
    int shorter = rwi_min(len, k->t.len), start = same_start(k->t.text, text, shorter);
    if (start == len && len == k->t.len && looks_same)
      return &k->t;
    if (!wider || len == k->t.len) /* otherwise wide spans are at other letters now */
      changed_end = len - same_end(k->t.text + k->t.len, text + len, shorter - start);
    first = rwi_max(rw_text_row_of(&k->t, start) - LINES_BEFORE, 0);
  }

  t.text = text;
  t.len = len;
  t.font = ui->font;
  t.spans = ui->spans.at;
  t.span_count = ui->spans.count;
  rest = lay_out(ui, k, &t, o.w, first, changed_end);
  kept_lines = k ? k->t.row_count - rest : 0;
  moved = k ? len - k->t.len : 0;
  count = first + ui->fresh.count + kept_lines;

  k = reserve(slot, rwi_max(count, k ? k->t.row_count : 0), t.span_count, len + 1);
  lines = lines_in(k);
  if (kept_lines > 0)
    memmove(lines + count - kept_lines, lines + rest, (size_t)kept_lines * sizeof(*lines));
  for (int i = count - kept_lines; i < count && moved != 0; ++i) {
    lines[i].start += moved;
    lines[i].end += moved;
  }
  if (ui->fresh.count > 0)
    memcpy(lines + first, ui->fresh.at, (size_t)ui->fresh.count * sizeof(*lines));
  if (t.span_count > 0)
    memcpy(spans_in(k), t.spans, (size_t)t.span_count * sizeof(*t.spans));
  memmove(text_in(k), text, (size_t)len);
  text_in(k)[len] = '\0';

  for (int i = 0; i < count; ++i)
    t.w = rwi_max(t.w, lines[i].w);
  t.h = count * RW_LINE_H - (RW_LINE_H - RW_TEXT_H);
  t.row_count = count;
  t.rows = lines;
  t.spans = spans_in(k);
  t.text = text_in(k);
  k->t = t;
  k->max_w = o.w;
  return &k->t;
}

/* ---- Positions and places ---- */

/* The first span that ends after `pos`. */
static int span_at(const rw_text_layout *t, int pos) {
  int lo = 0, hi = t->span_count;
  while (lo < hi) {
    int mid = (lo + hi) / 2;
    if (t->spans[mid].len > pos)
      hi = mid;
    else
      lo = mid + 1;
  }
  return lo;
}

rwi_metrics rwi_metrics_at(const rw_text_layout *t, int pos, int *end) {
  int i = span_at(t, pos);
  const rw_text_span *s = i < t->span_count ? &t->spans[i] : NULL;
  *end = s ? s->len : t->len;
  return rwi_metrics_of(s && s->font ? s->font : t->font, s && s->bold);
}

static int width(const rw_text_layout *t, int from, int to) {
  int w = 0, end;
  for (; from < to; from = end) {
    const rwi_metrics m = rwi_metrics_at(t, from, &end);
    end = rwi_min(end, to);
    for (const char *p = t->text + from; p < t->text + end;)
      w += rwi_advance(&m, rwi_next_char(&p, t->text + end));
  }
  return w;
}

int rw_text_row_of(const rw_text_layout *t, int pos) {
  int lo = 0, hi = t->row_count - 1; /* the last line that starts at or before it */
  while (lo < hi) {
    int mid = (lo + hi + 1) / 2;
    if (t->rows[mid].start <= pos)
      lo = mid;
    else
      hi = mid - 1;
  }
  return lo;
}

rw_rect rw_text_caret(const rw_text_layout *t, int pos) {
  int i = rw_text_row_of(t, pos);
  const rw_text_row *line = &t->rows[i];
  return (rw_rect){width(t, line->start, rwi_min(pos, line->end)), i * RW_LINE_H, 2, RW_TEXT_H};
}

/* The character of a line that `x` is on, or its end; and where it begins and ends. */
static int char_at(const rw_text_layout *t, const rw_text_row *line, int x, int *left, int *right) {
  int pos = line->start;
  *left = *right = 0;
  while (pos < line->end) {
    int next = rwi_min(rw_char_next(t->text, t->len, pos), line->end);
    *right = *left + width(t, pos, next);
    if (x < *right)
      break;
    *left = *right;
    pos = next;
  }
  return pos;
}

int rw_text_at(const rw_text_layout *t, int x, int y) {
  int i = y / RW_LINE_H, left, right, pos;
  if (y < 0)
    return 0;
  if (i >= t->row_count)
    return t->len;
  pos = char_at(t, &t->rows[i], x, &left, &right);
  return pos < t->rows[i].end && x >= left + (right - left) / 2
             ? rwi_min(rw_char_next(t->text, t->len, pos), t->rows[i].end)
             : pos;
}

int rw_text_hit(const rw_text_layout *t, int x, int y) {
  int i = y / RW_LINE_H, left, right, pos;
  if (x < 0 || y < 0 || i >= t->row_count)
    return -1;
  pos = char_at(t, &t->rows[i], x, &left, &right);
  return pos < t->rows[i].end ? pos : -1;
}

rw_rect rw_text_range(const rw_text_layout *t, int line, int from, int to) {
  const rw_text_row *l = &t->rows[line];
  rw_rect r = {0, line * RW_LINE_H, 0, RW_LINE_H};
  from = rwi_clamp(from, l->start, l->end);
  to = rwi_clamp(to, l->start, l->end);
  if (from < to) {
    r.x = width(t, l->start, from);
    r.w = from == l->start && to == l->end ? l->w : width(t, from, to);
  }
  return r;
}

/* ---- Drawing ---- */

/* The first line that can be seen if the text begins at `y`, and the one after the last. Accents
 * reach above a line and shadows below it. */
static int visible_lines(const rw_ui *ui, const rw_text_layout *t, int y, int *end) {
  int above = ui->clip.y - y - 2, below = ui->clip.y + ui->clip.h - y + 8;
  *end = rwi_clamp((below + RW_LINE_H - 1) / RW_LINE_H, 0, t->row_count);
  return above > 0 ? rwi_min(above / RW_LINE_H, *end) : 0;
}

void rw_draw_text_range(rw_ui *ui, int x, int y, rw_color color, const rw_text_layout *t, int from,
                        int to, bool underline) {
  int end, i = visible_lines(ui, t, y, &end);
  for (i = rwi_max(i, rw_text_row_of(t, from)); i < end && t->rows[i].start < to; ++i) {
    rw_rect r = rw_text_range(t, i, from, to);
    if (r.w > 0)
      rw_draw_rect(ui,
                   underline ? (rw_rect){x + r.x, y + r.y + RW_TEXT_H, r.w - 1, 1}
                             : (rw_rect){x + r.x, y + r.y - 1, r.w, r.h},
                   color);
  }
}

void rw_draw_text_layout(rw_ui *ui, int x, int y, rw_color color, const rw_text_layout *t) {
  int end;
  for (int i = visible_lines(ui, t, y, &end); i < end; ++i) {
    const rw_text_row *line = &t->rows[i];
    int at = line->start, left = x, top = y + i * RW_LINE_H, k;
    if (t->span_count == 0) {
      rwi_draw_text(ui, x, top, line->w, color, t->text + at, (size_t)(line->end - at));
      continue;
    }
    for (k = span_at(t, at); at < line->end; ++k) {
      static const rw_text_span plain = {0};
      const rw_text_span *s = k < t->span_count ? &t->spans[k] : &plain;
      int to = s == &plain ? line->end : rwi_min(s->len, line->end), w = width(t, at, to);
      rw_color c = s->color ? s->color : s->link ? ui->theme.tone[RW_TONE_ACCENT].fg : color;
      if (s->font || s->bold)
        rwi_draw_text_styled(ui, left, top, w, c, s->font ? s->font : t->font, s->bold,
                             t->text + at, (size_t)(to - at));
      else
        rwi_draw_text(ui, left, top, w, c, t->text + at, (size_t)(to - at));
      if ((s->underline || s->link) && w > 1)
        rw_draw_rect(ui, (rw_rect){left, top + RW_TEXT_H, w - 1, 1}, c);
      left += w;
      at = to;
    }
  }
}
