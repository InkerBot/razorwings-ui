/* Cards, list items, collapsible sections and tables. */
#include "common.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/* ---- Cards ---- */

/* Background shared by cards and items. */
static void surface(rw_ui *ui, rw_rect r, rw_interaction it, rw_card_opts o) {
  const rw_theme *t = rw_get_theme(ui);
  const rw_swatch *tone = &t->tone[o.tone];
  float hot = o.clickable ? rw_hover_fade(ui) : 0.0f;
  bool toned = o.tone != RW_TONE_NEUTRAL;
  rw_color fill = o.filled ? tone->bg : t->surface, border = toned ? tone->border : t->border;

  fill = rw_mix(fill, t->surface_hover, hot);
  border = rw_mix(border, t->border_hover, hot);
  if (o.selected)
    fill = t->surface_selected, border = t->tone[RW_TONE_ACCENT].border;
  if (it.focus_ring)
    border = t->text;
  if (it.hovered && o.clickable)
    rw_set_cursor(ui, RW_CURSOR_HAND);
  rw_draw_panel(ui, r, t->radius, fill, border);
  if (toned && !o.filled)
    rw_draw_rect(ui, (rw_rect){r.x + 2, r.y + 6, 3, r.h - 12}, tone->fg);
  if (o.clickable)
    rw_draw_icon(ui, r.x + r.w - 15, r.y + (r.h - 8) / 2, &rw_icon_chevron_right,
                 o.selected ? t->tone[RW_TONE_ACCENT].fg : rw_mix(t->text_muted, t->text, hot));
}

bool rw_card_begin_ex(rw_ui *ui, const char *id, rw_card_opts opts) {
  rw_id card = rw_make_id(ui, id ? id : "card");
  rw_box_opts box = {12, 10, opts.clickable ? 22 : 12, 10, 6};
  rw_interaction it = {0};
  rw_rect r = rw_box_begin(ui, box);
  if (opts.clickable)
    it = rw_interact(ui, card, r, RW_FOCUSABLE);
  surface(ui, r, it, opts);
  return it.clicked;
}

void rw_card_begin(rw_ui *ui) {
  rw_card_opts opts = {0};
  (void)rw_card_begin_ex(ui, NULL, opts);
}

void rw_card_end(rw_ui *ui) { rw_box_end(ui); }

/* ---- Items ---- */

bool rw_item(rw_ui *ui, const char *title, const char *detail, rw_tone tone, bool selected) {
  const rw_theme *t = rw_get_theme(ui);
  rw_card_opts opts = {0};
  rw_id id = rw_make_id(ui, title);
  size_t title_len = rw_label_len(title), detail_len = detail ? strlen(detail) : 0u;
  bool stacked = detail && rw_layout_width(ui, RW_FILL) < 420;
  rw_rect r = rw_layout(ui, RW_FILL, stacked ? 44 : 26);
  rw_interaction it = rw_interact(ui, id, r, RW_FOCUSABLE);
  int w = r.w - 32;
  rw_color detail_color = tone == RW_TONE_NEUTRAL ? t->text_dim : t->tone[tone].fg;

  opts.tone = tone;
  opts.clickable = true;
  opts.selected = selected;
  surface(ui, r, it, opts);
  if (stacked) {
    rw_draw_text_fit(ui, r.x + 10, r.y + 6, w, t->text, title, title_len);
    rw_draw_text_fit(ui, r.x + 10, r.y + 24, w, detail_color, detail, detail_len);
  } else if (detail) {
    int split = w * 2 / 5;
    rw_draw_text_fit(ui, r.x + 10, r.y + 6, split - 8, t->text, title, title_len);
    rw_draw_text_fit(ui, r.x + 10 + split, r.y + 6, w - split, detail_color, detail, detail_len);
  } else {
    rw_draw_text_fit(ui, r.x + 10, r.y + 6, w, t->text, title, title_len);
  }
  return it.clicked;
}

bool rw_collapsible(rw_ui *ui, const char *label, bool open_by_default) {
  const rw_theme *t = rw_get_theme(ui);
  rw_id id = rw_make_id(ui, label);
  int *toggled = rw_state(ui, id);
  rw_rect r = rw_layout(ui, RW_FILL, RWI_CONTROL_H);
  rw_interaction it = rw_interact(ui, id, r, RW_FOCUSABLE);
  const rw_color clear = t->surface_hover & 0xffffffu;
  float hot;
  bool open;

  if (it.clicked)
    *toggled = !*toggled;
  open = open_by_default != (*toggled != 0);
  if (it.hovered)
    rw_set_cursor(ui, RW_CURSOR_HAND);
  hot = it.focus_ring ? 1.0f : rw_hover_fade(ui);
  if (hot > 0.0f)
    rw_draw_panel(ui, r, t->control_radius, rw_mix(clear, t->surface_hover, hot),
                  it.focus_ring ? t->text : 0u);
  rw_draw_icon(ui, r.x + 5, r.y + 8, open ? &rw_icon_chevron_down : &rw_icon_chevron_right,
               t->tone[RW_TONE_ACCENT].fg);
  rwi_label(ui, r, 20, t->text, label);
  return open;
}

/* ---- Trees ---- */

bool rw_tree_begin(rw_ui *ui, const char *label, bool open_by_default) {
  rw_box_opts indent = {16, 0, 0, 0, 2};
  if (!rw_fold_begin(ui, rw_collapsible(ui, label, open_by_default)))
    return false;
  rw_box_begin(ui, indent);
  rw_push_id(ui, label);
  return true;
}

void rw_tree_end(rw_ui *ui) {
  rw_pop_id(ui);
  rw_box_end(ui);
  rw_fold_end(ui);
}

/* ---- Panes ---- */

bool rw_splitter(rw_ui *ui, const char *label, int *size, int min, int max) {
  const rw_theme *t = rw_get_theme(ui);
  const bool upright = rw_in_row(ui);
  const int sign = rw_after_flex(ui) ? -1 : 1, step = 16;
  rw_id id = rw_make_id(ui, label);
  int *grab = rw_state(ui, id); /* pointer position minus size, or plus for the pane after it */
  rw_rect r = upright ? rw_layout(ui, 1, RW_FILL) : rw_layout(ui, RW_FILL, 1);
  rw_interaction it = rw_interact(ui, id, upright ? rw_inset(r, -4, 0) : rw_inset(r, 0, -4),
                                  RW_FOCUSABLE | RW_DRAGGABLE);
  int mouse = upright ? it.mouse_x : it.mouse_y, next = *size;

  if (it.pressed)
    *grab = mouse - sign * *size;
  if (it.held)
    next = sign * (mouse - *grab);
  if (it.focused) {
    int back = rw_take_key(ui, 0u, upright ? RW_KEY_LEFT : RW_KEY_UP);
    next += sign * step * (rw_take_key(ui, 0u, upright ? RW_KEY_RIGHT : RW_KEY_DOWN) - back);
  }
  if (it.hovered || it.held)
    rw_set_cursor(ui, upright ? RW_CURSOR_RESIZE_H : RW_CURSOR_RESIZE_V);
  if (it.hovered || it.held || it.focus_ring) /* three pixels wide */
    r = upright ? rw_inset(r, -1, 0) : rw_inset(r, 0, -1);
  rw_draw_rect(ui, r,
               it.held || it.focus_ring ? t->tone[RW_TONE_ACCENT].fg
               : it.hovered             ? t->border_hover
                                        : t->line);
  next = it.held || next != *size ? rwi_clampi(next, min, max) : next;
  if (next == *size)
    return false;
  *size = next;
  rw_again(ui);
  return true;
}

/* ---- Tables ---- */

#define CELL_PAD 8

static void cell(rw_ui *ui, rw_table *t, rw_color color, const char *text) {
  const rw_column *c;
  size_t len = strlen(text);
  int w, room, dx = 0;
  if (t->col >= t->count)
    return;
  c = &t->columns[t->col];
  w = c->width > 0 ? c->width : t->share;
  room = rwi_maxi(w - 2 * CELL_PAD, 0);
  if (c->align_right)
    dx = rwi_maxi(room - rwi_text_w(ui, text, len), 0);
  rw_draw_text_fit(ui, t->x + CELL_PAD + dx, t->rect.y + (t->rect.h - RW_TEXT_H) / 2, room - dx,
                   color, text, len);
  t->x += w;
  ++t->col;
}

static void next_row(rw_ui *ui, rw_table *t) {
  t->rect = rw_layout(ui, RW_FILL, RW_TABLE_ROW_H);
  t->x = t->rect.x;
  t->col = 0;
}

rw_table rw_table_begin(rw_ui *ui, const rw_column *columns, int count) {
  const rw_theme *theme = rw_get_theme(ui);
  rw_box_opts plain = {0};
  rw_table t = {0};
  int fixed = 0, sharing = 0;

  rw_box_begin(ui, plain);
  t.columns = columns;
  t.count = count;
  for (int i = 0; i < count; ++i) {
    fixed += columns[i].width;
    sharing += columns[i].width <= 0;
  }
  next_row(ui, &t);
  t.share = sharing ? rwi_maxi(t.rect.w - fixed, 0) / sharing : 0;
  for (int i = 0; i < count; ++i)
    cell(ui, &t, theme->text_muted, columns[i].title);
  rw_draw_rect(ui, (rw_rect){t.rect.x, t.rect.y + t.rect.h - 1, t.rect.w, 1}, theme->border);
  return t;
}

bool rw_table_row(rw_ui *ui, rw_table *t, bool selected) {
  const rw_theme *theme = rw_get_theme(ui);
  rw_id id = rw_make_id(ui, "row");
  rw_interaction it;
  float hot;
  next_row(ui, t);
  it = rw_interact(ui, id, t->rect, 0u);
  hot = rw_hover_fade(ui);
  if (selected || hot > 0.0f || (t->row & 1))
    rw_draw_panel(ui, t->rect, 3,
                  selected ? theme->surface_selected
                           : rw_mix(t->row & 1 ? theme->surface : theme->surface_hover & 0xffffffu,
                                    theme->surface_hover, hot),
                  0u);
  ++t->row;
  return it.clicked;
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

void rw_table_end(rw_ui *ui) { rw_box_end(ui); }
