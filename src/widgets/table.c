/* Tables. */
#include "common.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define CELL_PAD 8
#define MIN_W 40
#define MAX_W 4000
#define GRIP 4 /* how far from the edge of a column it can be dragged */

/* ---- Columns ---- */

static int min_width(const rw_column *c) { return c->min_width > 0 ? c->min_width : MIN_W; }

/* Width that has been set for a column, or 0. */
static int own_width(const rw_table *t, int column) {
  const int *widths = t->opts ? t->opts->widths : NULL;
  return widths && widths[column] > 0 ? widths[column] : t->columns[column].width;
}

static int column_width(const rw_table *t, int column) {
  const int w = own_width(t, column);
  return w > 0 ? w : rwi_maxi(t->share, t->opts ? min_width(&t->columns[column]) : 0);
}

static void share_space(rw_table *t, int w) {
  int fixed = 0, sharing = 0;
  for (int i = 0; i < t->count; ++i) {
    const int own = own_width(t, i);
    fixed += own;
    sharing += own <= 0;
  }
  t->share = sharing ? rwi_maxi(w - fixed, 0) / sharing : 0;
}

/* ---- Cells ---- */

static void cell(rw_ui *ui, rw_table *t, rw_color color, const char *text) {
  size_t len = strlen(text);
  int w, room, dx = 0;
  if (t->col >= t->count)
    return;
  w = column_width(t, t->col);
  room = rwi_maxi(w - 2 * CELL_PAD, 0);
  if (t->columns[t->col].align_right)
    dx = rwi_maxi(room - rwi_text_w(ui, text, len), 0);
  rw_draw_text_fit(ui, t->x + CELL_PAD + dx, t->rect.y + (t->rect.h - rw_get_text_h(ui)) / 2,
                   room - dx, color, text, len);
  t->x += w;
  ++t->col;
}

void rw_table_cell(rw_ui *ui, rw_table *t, const char *text) {
  cell(ui, t, rw_get_theme(ui)->text_dim, text);
}

void rw_table_cell_tone(rw_ui *ui, rw_table *t, rw_tone tone, const char *text) {
  cell(ui, t, rw_get_theme(ui)->tone[tone].fg, text);
}

void rw_table_cellf(rw_ui *ui, rw_table *t, const char *fmt, ...) {
  char buf[256];
  va_list args;
  va_start(args, fmt);
  (void)vsnprintf(buf, sizeof(buf), fmt, args);
  va_end(args);
  rw_table_cell(ui, t, buf);
}

void rw_table_cell_begin(rw_ui *ui, rw_table *t) {
  const int w = t->col < t->count ? column_width(t, t->col) : 1;
  rw_anchor(ui, RW_ALIGN_START, RW_ALIGN_START, t->x - t->rect.x + CELL_PAD, t->rect.y - t->top);
  rw_width(ui, rwi_maxi(w - 2 * CELL_PAD, 1));
  rw_height(ui, t->rect.h);
  rw_row_begin(ui);
  if (t->col < t->count && t->columns[t->col].align_right)
    rw_spacer(ui);
  t->x += w;
  ++t->col;
}

void rw_table_cell_end(rw_ui *ui) { rw_row_end(ui); }

/* ---- Rows ---- */

int rw_table_row_h(const rw_ui *ui) { return rw_get_control_h(ui); }

static void next_row(rw_ui *ui, rw_table *t) {
  t->rect = rw_layout(ui, RW_FILL, rw_table_row_h(ui));
  t->x = t->rect.x;
  t->col = 0;
}

static rw_interaction row(rw_ui *ui, rw_table *t, bool selected, bool current) {
  const rw_theme *theme = rw_get_theme(ui);
  rw_id id = rw_make_id(ui, "row");
  rw_interaction it;
  float hot;
  next_row(ui, t);
  it = rw_interact(ui, id, t->rect, RW_OPTION | (current ? RW_CURRENT : 0u));
  hot = rw_hover_fade(ui);
  if (selected || hot > 0.0f || (t->row & 1))
    rw_draw_panel(ui, t->rect, 3,
                  selected ? theme->surface_selected
                           : rw_mix(t->row & 1 ? theme->surface : theme->surface_hover & 0xffffffu,
                                    theme->surface_hover, hot),
                  0u);
  if (it.focus_ring)
    rw_draw_panel(ui, t->rect, 3, 0u, theme->text);
  ++t->row;
  return it;
}

/* ---- Simple tables ---- */

rw_table rw_table_begin(rw_ui *ui, const rw_column *columns, int count) {
  const rw_theme *theme = rw_get_theme(ui);
  rw_box_opts plain = {0};
  rw_table t = {0};
  t.columns = columns;
  t.count = count;
  t.opened = -1;
  t.top = rw_box_begin(ui, plain).y;
  rw_options_begin(ui, rw_make_id(ui, "table"), 1);
  next_row(ui, &t);
  share_space(&t, t.rect.w);
  for (int i = 0; i < count; ++i)
    cell(ui, &t, theme->text_muted, columns[i].title);
  rw_draw_rect(ui, (rw_rect){t.rect.x, t.rect.y + t.rect.h - 1, t.rect.w, 1}, theme->border);
  return t;
}

bool rw_table_row(rw_ui *ui, rw_table *t, bool selected) {
  t->index = t->row;
  return row(ui, t, selected, selected).clicked;
}

void rw_table_end(rw_ui *ui) {
  rw_options_end(ui);
  rw_box_end(ui);
}

/* ---- Tables that scroll ---- */

/* What one of them remembers: an item counted from 1, from which Shift selects, whether the mark
 * has to follow the current item to another row, and where the edge of a column is held. */
enum { ST_ANCHOR, ST_RESORTED, ST_GRAB };

static int item_in(const rw_table *t, int r) { return t->opts->order ? t->opts->order[r] : r; }

static int row_of(const rw_table *t, int item) {
  for (int r = 0; r < t->opts->rows; ++r) {
    if (item_in(t, r) == item)
      return r;
  }
  return -1;
}

static bool title(rw_ui *ui, const rw_table *t, int i, rw_rect r) {
  const rw_theme *theme = rw_get_theme(ui);
  const rw_column *c = &t->columns[i];
  rw_table_sort *sort = t->opts->sort;
  const bool sorts = sort && !c->unsorted, by_this = sorts && sort->column == i;
  const size_t len = rw_label_len(c->title);
  const int arrow = by_this ? 12 : 0, room = rwi_maxi(r.w - 2 * CELL_PAD - arrow, 0);
  const int text_w = rwi_mini(rwi_text_w(ui, c->title, len), room);
  int x = r.x + CELL_PAD + (c->align_right ? room - text_w : 0);
  rw_color color = by_this ? theme->text : theme->text_muted;
  bool clicked = false;
  if (sorts) {
    rw_interaction it = rw_interact(ui, rw_make_id(ui, "title"), r, RW_OPTION);
    clicked = it.clicked;
    if (it.hovered)
      rw_set_cursor(ui, RW_CURSOR_HAND);
    color = rw_mix(color, theme->text, rw_hover_fade(ui));
    if (it.focus_ring)
      rw_draw_panel(ui, r, 3, theme->surface_hover, theme->text);
  }
  rw_draw_text_fit(ui, x, r.y + (r.h - rw_get_text_h(ui)) / 2, room, color, c->title, len);
  if (by_this)
    rw_draw_icon(ui, x + text_w + 4, r.y + (r.h - 8) / 2,
                 sort->descending ? &rw_icon_chevron_down : &rw_icon_chevron_up,
                 theme->tone[RW_TONE_ACCENT].fg);
  if (!clicked)
    return false;
  sort->descending = by_this && !sort->descending;
  sort->column = i;
  return true;
}

/* The right edge of a column, which can be dragged. */
static void edge(rw_ui *ui, rw_table *t, int i, rw_rect r) {
  const rw_theme *theme = rw_get_theme(ui);
  int *width = &t->opts->widths[i], *grab = &rw_state(ui, t->id)[ST_GRAB];
  const int right = r.x + r.w;
  rw_interaction it = rw_interact(ui, rw_make_id(ui, "edge"),
                                  (rw_rect){right - GRIP, r.y, 2 * GRIP, r.h}, RW_DRAGGABLE);
  if (it.hovered || it.held)
    rw_set_cursor(ui, RW_CURSOR_RESIZE_H);
  if (it.pressed)
    *grab = it.mouse_x - right;
  if (it.pressed && it.click_count == 2) {
    *width = 0;
    rw_again(ui);
  } else if (it.held && it.moved) {
    const int w = rwi_clampi(it.mouse_x - *grab - r.x, min_width(&t->columns[i]), MAX_W);
    if (w != *width) {
      *width = w;
      rw_again(ui);
    }
  }
  rw_draw_rect(ui, (rw_rect){right - 1, r.y + 5, 1, r.h - 10},
               it.held      ? theme->tone[RW_TONE_ACCENT].fg
               : it.hovered ? theme->border_hover
                            : theme->line);
}

static void titles(rw_ui *ui, rw_table *t) {
  const rw_theme *theme = rw_get_theme(ui);
  const rw_rect r = t->rect;
  rw_options_begin(ui, rw_child_id(t->id, "titles"), RW_SIDEWAYS);
  for (int i = 0, x = r.x; i < t->count; x += column_width(t, i++))
    t->sorted = title(ui, t, i, (rw_rect){x, r.y, column_width(t, i), r.h}) || t->sorted;
  rw_options_end(ui);
  for (int i = 0, x = r.x, w; t->opts->widths && i < t->count; ++i, x += w) {
    w = column_width(t, i);
    edge(ui, t, i, (rw_rect){x, r.y, w, r.h});
  }
  rw_draw_rect(ui, (rw_rect){r.x, r.y + r.h - 1, r.w, 1}, theme->border);
}

static void select_all(rw_ui *ui, rw_table *t) {
  bool *selected = t->opts->selected;
  if (!selected || !rw_has_focus(ui, t->id) || !rw_take_key(ui, RW_MOD_CTRL, 'A'))
    return;
  for (int r = 0; r < t->opts->rows; ++r)
    selected[item_in(t, r)] = true;
  t->changed = true;
}

rw_table rw_table_open(rw_ui *ui, const char *name, const rw_column *columns, int count,
                       const rw_table_opts *opts) {
  const int h = rw_table_row_h(ui);
  rw_table t = {0};
  rw_scroll_opts scroll = {.height = opts->height};
  int *st;
  t.id = rw_make_id(ui, name);
  t.columns = columns;
  t.count = count;
  t.opts = opts;
  t.opened = -1;
  st = rw_state(ui, t.id);
  for (int i = 0; i < count; ++i) {
    const int own = own_width(&t, i);
    scroll.content_w += own > 0 ? own : min_width(&columns[i]);
  }
  rw_push_id(ui, name);
  rw_scroll_begin_ex(ui, "rows", scroll);
  rw_set_gap(ui, 0);
  t.top = rw_layout(ui, RW_FILL, 0).y;
  t.rect = rw_sticky(ui, h);
  share_space(&t, t.rect.w);
  titles(ui, &t);
  rw_clip_push(ui, (rw_rect){t.rect.x, t.rect.y + h, t.rect.w, 1 << 20});

  rw_options_begin(ui, t.id, 1);
  select_all(ui, &t);
  if (t.sorted) {
    st[ST_RESORTED] = 1;
    rw_again(ui);
  } else if (st[ST_RESORTED]) {
    st[ST_RESORTED] = 0;
    if (opts->current && *opts->current >= 0)
      rw_options_mark(ui, t.id, row_of(&t, *opts->current));
  }
  t.list = rw_list_begin(ui, opts->rows, h);
  return t;
}

/* The user has chosen an item. `keeps`: the others stay selected; `range`: from the last one. */
static void choose(rw_ui *ui, rw_table *t, int item, bool keeps, bool range) {
  int *anchor = &rw_state(ui, t->id)[ST_ANCHOR];
  bool *selected = t->opts->selected;
  if (selected) {
    const int from = range && *anchor ? row_of(t, *anchor - 1) : -1;
    const int to = t->list.index;
    const bool was = selected[item];
    for (int r = 0; r < t->opts->rows && !keeps; ++r)
      selected[item_in(t, r)] = false;
    for (int r = rwi_mini(from, to); from >= 0 && r <= rwi_maxi(from, to); ++r)
      selected[item_in(t, r)] = true;
    selected[item] = from >= 0 || !keeps || !was;
    if (from < 0)
      *anchor = item + 1;
  }
  if (t->opts->current)
    *t->opts->current = item;
  t->changed = true;
  rw_again(ui);
}

bool rw_table_next(rw_ui *ui, rw_table *t) {
  const rw_table_opts *o = t->opts;
  rw_interaction it;
  bool selected, current;
  if (!rw_list_next(ui, &t->list)) {
    rw_options_end(ui);
    rw_clip_pop(ui);
    rw_scroll_end(ui);
    rw_pop_id(ui);
    return false;
  }
  t->index = item_in(t, t->list.index);
  t->row = t->list.index;
  current = o->current && *o->current == t->index;
  selected = o->selected ? o->selected[t->index] : current;
  it = row(ui, t, selected, current);
  if (it.clicked || it.reached) {
    const unsigned mods = rw_mods(ui);
    const bool ctrl = (mods & RW_MOD_CTRL) != 0u, shift = (mods & RW_MOD_SHIFT) != 0u;
    if (it.by_key && selected && !ctrl)
      t->opened = t->index;
    else if (!it.reached || !ctrl || shift) /* Ctrl with the arrow keys only moves the mark */
      choose(ui, t, t->index, ctrl && o->selected, shift);
  }
  if (it.pressed && it.click_count == 2)
    t->opened = t->index;
  return true;
}
