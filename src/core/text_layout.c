/* Text layout: lines that are kept, and only laid out again where the text has changed. */
#include "internal.h"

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

static bool is_continuation(char c) { return ((unsigned char)c & 0xc0u) == 0x80u; }

/* The way text.c and line.c want it. */
static rwi_text text_of(const rw_text_layout *t) {
  rwi_text s = {t->text, t->len, t->font, t->spans, t->span_count};
  return s;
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
         a->italic == b->italic && a->underline == b->underline && a->link == b->link;
}

static bool is_wider(const rw_text_span *s) { return s->font != NULL || s->bold || s->italic; }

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

/* The paragraph around a position: where it begins, and its direction. */
static int paragraph_of(const rw_text_layout *t, int pos, bool *rtl) {
  int start = pos;
  const char *stop = memchr(t->text + pos, '\n', (size_t)(t->len - pos));
  while (start > 0 && t->text[start - 1] != '\n')
    --start;
  *rtl = rwi_bidi_base(t->text + start,
                       (size_t)((stop ? stop : t->text + t->len) - t->text - start)) == 1;
  return start;
}

/* Lays out from line `*first` on, or from an earlier one if necessary. Returns the first of the old
 * lines that are still right, but for having moved: those after a change that begins `changed_end`
 * bytes into the text. */
static int lay_out(rw_ui *ui, const kept *old, const rw_text_layout *t, int max_w, int *first,
                   int changed_end) {
  const rw_text_row *lines = old ? old->t.rows : NULL;
  int old_count = old ? old->t.row_count : 0, moved = old ? t->len - old->t.len : 0, next;
  int start = *first > 0 ? lines[*first].start : 0, paragraph;
  const rwi_text s = text_of(t);
  bool rtl;
  ui->fresh.count = 0;
  if (max_w == RW_ONE_LINE) {
    rtl = rwi_bidi_base(t->text, (size_t)t->len) == 1;
    *RWI_PUSH(ui->fresh) =
        (rw_text_row){0, t->len, rwi_round_up(rwi_line_width(&s, 0, t->len, rtl)), rtl};
    return old_count;
  }
  paragraph = paragraph_of(t, start, &rtl);
  while (*first > 0 && lines[*first].start > paragraph && lines[*first - 1].rtl != rtl)
    start = lines[--*first].start; /* the change has turned all of it around */
  next = *first;
  while (start >= 0) {
    int from = start, end, w;
    if (from >= changed_end) {
      while (next < old_count && lines[next].start + moved < from)
        ++next;
      if (next < old_count && lines[next].start + moved == from && lines[next].rtl == rtl)
        return next;
    }
    end = rwi_break_line(&s, from, max_w > 0 ? max_w : INT_MAX, rtl, &start, &w);
    *RWI_PUSH(ui->fresh) = (rw_text_row){from, end, rwi_round_up(w), rtl};
    if (start > 0 && t->text[start - 1] == '\n')
      (void)paragraph_of(t, start, &rtl);
  }
  return old_count;
}

/* Lines are as high as the largest font needs. */
static void measure_lines(rw_text_layout *t) {
  const rw_font *f = rwi_font(t->font);
  int below = f->text_h - f->baseline;
  t->line_h = f->line_h;
  t->baseline = f->baseline;
  for (int i = 0; i < t->span_count; ++i) {
    f = t->spans[i].font;
    if (!f)
      continue;
    t->line_h = rwi_max(t->line_h, f->line_h);
    t->baseline = rwi_max(t->baseline, f->baseline);
    below = rwi_max(below, f->text_h - f->baseline);
  }
  t->text_h = t->baseline + below;
  t->line_h = rwi_max(t->line_h, t->text_h);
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
  rest = lay_out(ui, k, &t, o.w, &first, changed_end);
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
  t.align_w = o.w > 0 ? rwi_max(o.w, t.w) : t.w;
  measure_lines(&t);
  t.h = (count - 1) * t.line_h + t.text_h;
  t.row_count = count;
  t.rows = lines;
  t.spans = spans_in(k);
  t.text = text_in(k);
  k->t = t;
  k->max_w = o.w;
  return &k->t;
}

/* ---- Positions and places ---- */

/* How far a line is moved to the right. */
static int offset_of(const rw_text_layout *t, const rw_text_row *row) {
  return row->rtl ? t->align_w - row->w : 0;
}

static rwi_line line_of(const rw_text_layout *t, const rw_text_row *row) {
  const rwi_text s = text_of(t);
  return rwi_line_of(&s, row->start, row->end, row->rtl);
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
  const rwi_text s = text_of(t);
  int i = rw_text_row_of(t, pos);
  const rw_text_row *row = &t->rows[i];
  const rwi_line line = line_of(t, row);
  int x = rwi_round(rwi_line_x(&s, &line, row->end, pos)) + offset_of(t, row);
  return (rw_rect){x, i * t->line_h, 2, t->text_h};
}

int rw_text_at(const rw_text_layout *t, int x, int y) {
  const rwi_text s = text_of(t);
  int i = y / t->line_h, left, right, pos;
  const rw_text_row *row;
  const rwi_unit *u;
  rwi_line line;
  bool rtl;
  if (y < 0)
    return 0;
  if (i >= t->row_count)
    return t->len;
  row = &t->rows[i];
  line = line_of(t, row);
  if (line.count == 0)
    return row->start;
  x = (x - offset_of(t, row)) * RWI_ONE;
  if (x < 0) {
    u = &line.units[0];
    return u->rtl ? u->end : u->start;
  }
  pos = rwi_line_at(&s, &line, x, &left, &right, &rtl);
  if (pos < 0) {
    u = &line.units[line.count - 1];
    return u->rtl ? u->start : u->end;
  }
  return (x >= left + (right - left) / 2) != rtl
             ? rwi_min(rw_char_next(t->text, t->len, pos), row->end)
             : pos;
}

int rw_text_hit(const rw_text_layout *t, int x, int y) {
  const rwi_text s = text_of(t);
  int i = y / t->line_h, left, right;
  rwi_line line;
  bool rtl;
  if (y < 0 || i >= t->row_count)
    return -1;
  line = line_of(t, &t->rows[i]);
  return rwi_line_at(&s, &line, (x - offset_of(t, &t->rows[i])) * RWI_ONE, &left, &right, &rtl);
}

/* Goes through the pieces of a line that a range covers, from left to right. The first call needs
 * an
 * `*i` of 0. */
static bool next_piece(const rw_text_layout *t, const rwi_line *line, int from, int to, int *i,
                       int *left, int *right) {
  const rwi_text s = text_of(t);
  bool found = false;
  for (; *i < line->count; ++*i) {
    int x, w;
    if (!rwi_unit_range(&s, &line->units[*i], from, to, &x, &w)) {
      if (found)
        break;
      continue;
    }
    if (found && x > *right)
      break;
    *left = found ? *left : x;
    *right = x + w;
    found = true;
  }
  return found;
}

rw_rect rw_text_range(const rw_text_layout *t, int line, int from, int to) {
  const rw_text_row *row = &t->rows[line];
  rw_rect r = {0, line * t->line_h, 0, t->line_h};
  from = rwi_clamp(from, row->start, row->end);
  to = rwi_clamp(to, row->start, row->end);
  if (from < to) {
    const rwi_line l = line_of(t, row);
    int left, right, end = -1;
    for (int i = 0; next_piece(t, &l, from, to, &i, &left, &right);) {
      r.x = end < 0 ? rwi_round(left) : r.x;
      end = rwi_round(right);
    }
    r.w = rwi_max(end - r.x, 0);
    r.x += offset_of(t, row);
  }
  return r;
}

/* ---- Drawing ---- */

/* The first line that can be seen if the text begins at `y`, and the one after the last. Letters
 * can reach above and below their line. */
static int visible_lines(const rw_ui *ui, const rw_text_layout *t, int y, int *end) {
  const int beyond = t->text_h / 2;
  int above = ui->clip.y - y - beyond, below = ui->clip.y + ui->clip.h - y + beyond;
  *end = rwi_clamp((below + t->line_h - 1) / t->line_h, 0, t->row_count);
  return above > 0 ? rwi_min(above / t->line_h, *end) : 0;
}

/* Just below the letters. */
static rw_rect underline_of(const rw_text_layout *t, int left, int right, int y) {
  return (rw_rect){left, y + t->baseline + 2, right - left - 1, rwi_max(t->text_h / 16, 1)};
}

void rw_draw_text_range(rw_ui *ui, int x, int y, rw_color color, const rw_text_layout *t, int from,
                        int to, bool underline) {
  int end, n = visible_lines(ui, t, y, &end);
  for (n = rwi_max(n, rw_text_row_of(t, from)); n < end && t->rows[n].start < to; ++n) {
    const rw_text_row *row = &t->rows[n];
    const rwi_line line = line_of(t, row);
    const int dx = x + offset_of(t, row), top = y + n * t->line_h;
    int left, right;
    for (int i = 0; next_piece(t, &line, from, rwi_min(to, row->end), &i, &left, &right);) {
      int x0 = dx + rwi_round(left), x1 = dx + rwi_round(right);
      if (x1 > x0)
        rw_draw_rect(ui,
                     underline ? underline_of(t, x0, x1, top)
                               : (rw_rect){x0, top - 1, x1 - x0, t->line_h},
                     color);
    }
  }
}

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

/* Units next to each other that belong together: the same font, direction and color. */
static void draw_spans(rw_ui *ui, int x, int y, rw_color color, const rw_text_layout *t,
                       const rwi_line *line) {
  static const rw_text_span plain = {0};
  const rwi_text s = text_of(t);
  for (int i = 0, last; i < line->count; i = last + 1) {
    const rwi_unit *u = &line->units[i];
    int from = u->start, to = u->end, x0, w;
    last = i;
    while (last + 1 < line->count && line->units[last + 1].font == u->font &&
           line->units[last + 1].rtl == u->rtl &&
           (u->rtl ? line->units[last + 1].end == from : line->units[last + 1].start == to)) {
      ++last;
      from = u->rtl ? line->units[last].start : from;
      to = u->rtl ? to : line->units[last].end;
    }
    for (int k = span_at(t, from), at = from; at < to; ++k) {
      const rw_text_span *span = k < t->span_count ? &t->spans[k] : &plain;
      const int end = span == &plain ? to : rwi_min(span->len, to);
      const rw_color c = span->color  ? span->color
                         : span->link ? ui->theme.tone[RW_TONE_ACCENT].fg
                                      : color;
      int first = -1, left = INT_MAX, right = 0;
      rwi_run run = {.font = u->font, .direction = u->rtl ? RWI_ALL_RTL : RWI_ALL_LTR};
      for (int n = i; n <= last; ++n) { /* only the units that it is in */
        const rwi_unit *v = &line->units[n];
        if (!rwi_unit_range(&s, v, at, end, &x0, &w))
          continue;
        if (first < 0) {
          first = n;
          run.start = v->start;
          run.end = v->end;
          run.x = v->x;
        }
        run.start = rwi_min(run.start, v->start);
        run.end = rwi_max(run.end, v->end);
        run.w = v->x + v->w - run.x;
        left = rwi_min(left, x0);
        right = rwi_max(right, x0 + w);
      }
      if (first >= 0) {
        run.from = at;
        run.to = end;
        rwi_draw_run(ui, x, y + t->baseline - u->font->baseline, c, t->text, &run);
        left = x + rwi_round(left);
        right = x + rwi_round(right);
        if ((span->underline || span->link) && right > left + 1)
          rw_draw_rect(ui, underline_of(t, left, right, y), c);
      }
      at = end;
    }
  }
}

void rw_draw_text_layout(rw_ui *ui, int x, int y, rw_color color, const rw_text_layout *t) {
  int end;
  for (int i = visible_lines(ui, t, y, &end); i < end; ++i) {
    const rw_text_row *row = &t->rows[i];
    const int left = x + offset_of(t, row), top = y + i * t->line_h;
    if (t->span_count == 0) {
      const rwi_run run = {.font = t->font,
                           .direction = row->rtl ? RWI_RTL_PARAGRAPH : RWI_LTR_PARAGRAPH,
                           .start = row->start,
                           .end = row->end,
                           .from = row->start,
                           .to = row->end,
                           .w = row->w * RWI_ONE};
      rwi_draw_run(ui, left, top, color, t->text, &run);
    } else {
      const rwi_line line = line_of(t, row);
      draw_spans(ui, left, top, color, t, &line);
    }
  }
}
