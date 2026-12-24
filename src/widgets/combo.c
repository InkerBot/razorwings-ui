/* Choosing by typing: fields with a popup of the items that match. */
#include "input.h"

#include <stdlib.h>
#include <string.h>

#define ARROW_W 24
#define ROWS 10

typedef struct combo {
  char text[256];
  bool typing; /* the text is what the user searches for, otherwise that of the current item */
} combo;

typedef struct matches {
  int *at;
  int count;
} matches;

/* The items that contain `text`, first those that begin with it. To be freed. */
static matches find(const char *const *items, int count, const char *text) {
  matches m = {malloc((size_t)rwi_maxi(count, 1) * sizeof(int)), 0};
  int inside = 0, unused;
  if (!m.at)
    abort(); /* like the rest of the library */
  for (int i = 0; i < count; ++i) {
    if (rwi_begins_with(items[i], text))
      m.at[m.count++] = i;
    else if (rwi_find(items[i], rw_label_len(items[i]), text, &unused) >= 0)
      m.at[count - 1 - inside++] = i;
  }
  for (int i = 0; i < inside / 2; ++i) { /* they have been collected from the end */
    const int a = count - inside + i, b = count - 1 - i, kept = m.at[a];
    m.at[a] = m.at[b];
    m.at[b] = kept;
  }
  memmove(m.at + m.count, m.at + count - inside, (size_t)inside * sizeof(int));
  m.count += inside;
  return m;
}

/* Opens it with all items, of which only those that can be seen are built. */
static void open_all(rw_ui *ui, rw_id popup, int current) {
  rw_popup_open(ui, popup);
  rw_options_mark(ui, popup, current);
}

/* The popup. Returns the item that has been chosen, or -1. */
static int choose(rw_ui *ui, rw_id popup, rw_rect r, const char *const *items, int count,
                  const char *text, int current) {
  const int row = rwi_row_h(ui);
  const rw_popup_opts opts = {.width = r.w, .max_height = ROWS * row, .free = r};
  int choice = -1;
  matches m;
  rw_list l;
  if (!rw_popup_begin_ex(ui, popup, r, opts))
    return -1;
  m = find(items, count, text);
  rw_set_gap(ui, 0);
  l = rw_list_begin(ui, m.count, row);
  while (rw_list_next(ui, &l)) {
    const int i = m.at[l.index];
    if (rwi_choice(ui, items[i], i == current, false))
      choice = i;
  }
  if (m.count == 0)
    rw_text_line(ui, rw_get_theme(ui)->text_muted, "-");
  free(m.at);
  rw_popup_end(ui);
  return choice;
}

static void copy(char *buf, size_t cap, const char *text, size_t len) {
  len = len < cap ? len : cap - 1u;
  while (len > 0u && ((unsigned char)text[len] & 0xc0u) == 0x80u)
    --len; /* no half characters */
  memmove(buf, text, len);
  buf[len] = '\0';
}

bool rw_combo(rw_ui *ui, const char *label, const char *const *items, int count, int *index) {
  rwi_line line = {.id = rw_make_id(ui, label), .right = ARROW_W};
  rw_id popup = rw_child_id(line.id, "popup"), arrow_id = rw_child_id(line.id, "arrow");
  combo *c = rw_state_data(ui, rw_child_id(line.id, "combo"), sizeof(*c));
  const char *now = *index >= 0 && *index < count ? items[*index] : "";
  bool open = rw_popup_is_open(ui, popup), focused;
  int choice;
  rw_rect r, arrow;

  if (!c->typing)
    copy(c->text, sizeof(c->text), now, rw_label_len(now));
  r = line.frame = rwi_field(ui, line.id, label, NULL, rw_get_control_h(ui), &line.wrong);
  if (rwi_line_edit(ui, &line, c->text, sizeof(c->text))) {
    c->typing = true;
    if (!open)
      rw_popup_open(ui, popup);
    rw_options_mark(ui, popup, c->text[0] ? 0 : -1);
  }
  focused = rw_has_focus(ui, line.id);

  arrow = (rw_rect){r.x + r.w - ARROW_W, r.y, ARROW_W, r.h};
  if (rw_interact(ui, arrow_id, arrow, 0u).clicked) {
    open ? rw_popup_close_id(ui, popup) : open_all(ui, popup, *index);
    rw_focus(ui, line.id);
    focused = true;
  } else if (focused && !open && rw_take_key(ui, 0u, RW_KEY_DOWN)) {
    open_all(ui, popup, *index);
  }
  if (rw_hovered(ui))
    rw_set_cursor(ui, RW_CURSOR_HAND);
  open = rw_popup_is_open(ui, popup);
  rw_draw_icon(ui, arrow.x + 7, r.y + (r.h - 8) / 2,
               open ? &rw_icon_chevron_up : &rw_icon_chevron_down, rw_get_theme(ui)->text_muted);
  if (!focused) {
    rw_popup_close_id(ui, popup);
    c->typing = false;
  }

  choice = choose(ui, popup, r, items, count, c->typing ? c->text : "", *index);
  if (choice >= 0) {
    c->typing = false;
    rw_popup_close_id(ui, popup);
    rwi_line_select(ui, line.id, items[choice], true);
  } else if (open && !rw_popup_is_open(ui, popup)) {
    c->typing = false; /* it has been closed without a choice */
    rw_again(ui);
  }
  if (choice < 0 || choice == *index)
    return false;
  *index = choice;
  rw_again(ui);
  return true;
}

bool rw_input_suggest(rw_ui *ui, const char *label, char *buf, size_t cap, const char *const *items,
                      int count) {
  rwi_line line = {.id = rw_make_id(ui, label)};
  rw_id popup = rw_child_id(line.id, "popup");
  bool changed, any = false;
  int choice, unused;

  line.frame = rwi_field(ui, line.id, label, NULL, rw_get_control_h(ui), &line.wrong);
  changed = rwi_line_edit(ui, &line, buf, cap);
  if (changed || rw_popup_is_open(ui, popup)) {
    for (int i = 0; i < count && !any && buf[0]; ++i)
      any = rwi_find(items[i], strlen(items[i]), buf, &unused) >= 0 && strcmp(items[i], buf) != 0;
    if (!any || !rw_has_focus(ui, line.id))
      rw_popup_close_id(ui, popup);
    else if (changed && !rw_popup_is_open(ui, popup))
      rw_popup_open(ui, popup);
    else if (changed)
      rw_options_mark(ui, popup, -1);
  }
  choice = choose(ui, popup, line.frame, items, count, buf, -1);
  if (choice >= 0) {
    copy(buf, cap, items[choice], strlen(items[choice]));
    rwi_line_select(ui, line.id, buf, false);
    rw_popup_close_id(ui, popup);
    rw_again(ui);
    changed = true;
  }
  return changed;
}
