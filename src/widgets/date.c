/* Dates and the calendar. */
#include "input.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#define WEEKS 6
#define CELL_W 30
#define BUTTON_W 26

/* ---- Calculating ---- */

static bool is_leap(int y) { return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0; }

static int month_days(int y, int m) {
  static const int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  return days[m - 1] + (m == 2 && is_leap(y));
}

bool rw_date_valid(rw_date d) {
  return d.year >= 1 && d.year <= 9999 && d.month >= 1 && d.month <= 12 && d.day >= 1 &&
         d.day <= month_days(d.year, d.month);
}

int rw_date_to_days(rw_date d) {
  /* Years begin in March here, so that the leap day is the last one. */
  const int y = d.year - (d.month <= 2), era = (y >= 0 ? y : y - 399) / 400, of_era = y - era * 400;
  const int of_year = (153 * (d.month + (d.month > 2 ? -3 : 9)) + 2) / 5 + d.day - 1;
  return era * 146097 + of_era * 365 + of_era / 4 - of_era / 100 + of_year - 719468;
}

rw_date rw_date_from_days(int days) {
  const int z = days + 719468, era = (z >= 0 ? z : z - 146096) / 146097, of_era = z - era * 146097;
  const int year = (of_era - of_era / 1460 + of_era / 36524 - of_era / 146096) / 365;
  const int of_year = of_era - (365 * year + year / 4 - year / 100), m = (5 * of_year + 2) / 153;
  rw_date d;
  d.day = of_year - (153 * m + 2) / 5 + 1;
  d.month = m < 10 ? m + 3 : m - 9;
  d.year = year + era * 400 + (d.month <= 2);
  return d;
}

static rw_date today(void) {
  const time_t now = time(NULL);
  const struct tm *t = localtime(&now);
  return t ? (rw_date){t->tm_year + 1900, t->tm_mon + 1, t->tm_mday} : (rw_date){2000, 1, 1};
}

static bool same(rw_date a, rw_date b) {
  return a.year == b.year && a.month == b.month && a.day == b.day;
}

static rw_date add_months(rw_date d, int n) {
  const int months = rwi_clampi(d.year * 12 + d.month - 1 + n, 12, 9999 * 12 + 11);
  d.year = months / 12;
  d.month = months % 12 + 1;
  d.day = rwi_mini(d.day, month_days(d.year, d.month));
  return d;
}

static bool allowed(rw_date d, const rw_date_opts *o) {
  const int days = rw_date_to_days(d);
  return rw_date_valid(d) && (!o->min.year || days >= rw_date_to_days(o->min)) &&
         (!o->max.year || days <= rw_date_to_days(o->max));
}

static rw_date limited(rw_date d, const rw_date_opts *o) {
  if (allowed(d, o))
    return d;
  if (o->min.year && rw_date_to_days(d) < rw_date_to_days(o->min))
    return o->min;
  return o->max.year ? o->max : d;
}

/* ---- Calendar ---- */

/* What it remembers: the month that is shown, and the date it has been chosen for. */
enum { ST_YEAR, ST_MONTH, ST_FOR };

static bool day_cell(rw_ui *ui, rw_rect r, rw_date d, bool current, bool other_month, bool ring,
                     bool off) {
  const rw_theme *t = rw_get_theme(ui);
  const rw_swatch *accent = &t->tone[RW_TONE_ACCENT];
  char text[4];
  rw_interaction it;
  rw_color color;
  int len;
  rw_disabled_begin(ui, off);
  it = rw_interact(ui, rw_make_id(ui, "day"), r, 0u);
  color = other_month ? t->text_muted : t->text;
  if (it.hovered)
    rw_set_cursor(ui, RW_CURSOR_HAND);
  if (current || it.hovered)
    rw_draw_panel(ui, r, t->control_radius, current ? accent->bg : t->surface_hover,
                  current ? (ring ? t->text : accent->border) : 0u);
  else if (same(d, today()))
    rw_draw_panel(ui, r, t->control_radius, 0u, t->border_hover);
  len = snprintf(text, sizeof(text), "%d", d.day % 100);
  rw_draw_text(ui, r.x + (r.w - rwi_text_w(ui, text, (size_t)len)) / 2,
               r.y + (r.h - rw_get_text_h(ui)) / 2, current ? accent->fg : color, text,
               (size_t)len);
  rw_disabled_end(ui);
  return it.clicked;
}

/* Where the keys lead to. */
static bool move_by_key(rw_ui *ui, rw_date *d, const rw_date_opts *o) {
  static const struct {
    int key, days, months;
  } moves[] = {{RW_KEY_LEFT, -1, 0}, {RW_KEY_RIGHT, 1, 0},    {RW_KEY_UP, -7, 0},
               {RW_KEY_DOWN, 7, 0},  {RW_KEY_PAGE_UP, 0, -1}, {RW_KEY_PAGE_DOWN, 0, 1}};
  const rw_date from = rw_date_valid(*d) ? *d : limited(today(), o);
  for (int i = 0; i < 6; ++i) {
    if (rw_take_key(ui, 0u, moves[i].key)) {
      const rw_date to = moves[i].months ? add_months(from, moves[i].months)
                                         : rw_date_from_days(rw_date_to_days(from) + moves[i].days);
      *d = limited(!rw_date_valid(*d) || !rw_date_valid(to) ? from : to, o);
      return true;
    }
  }
  return false;
}

/* `clicked` becomes true when a day is, even the current one. */
static bool calendar(rw_ui *ui, rw_id id, rw_date *date, const rw_date_opts *o, bool keys,
                     bool ring, bool *clicked) {
  static const char *const names[] = {"Mo", "Tu", "We", "Th", "Fr", "Sa", "Su"};
  const rw_theme *t = rw_get_theme(ui);
  const int h = rwi_row_h(ui), first_day = rwi_clampi(o->first_weekday, 0, 6);
  int *st = rw_state(ui, id), first, step = 0;
  rw_date before = *date, shown;
  rw_rect r;
  char title[64];

  if (keys)
    (void)move_by_key(ui, date, o);
  if (!st[ST_YEAR] || (rw_date_valid(*date) && st[ST_FOR] != rw_date_to_days(*date))) {
    const rw_date at = rw_date_valid(*date) ? *date : limited(today(), o);
    st[ST_YEAR] = at.year;
    st[ST_MONTH] = at.month;
    st[ST_FOR] = rw_date_to_days(at);
  }
  shown = (rw_date){st[ST_YEAR], st[ST_MONTH], 1};

  rw_width(ui, 7 * CELL_W);
  rw_col_begin(ui);
  rw_set_gap(ui, 2);
  rw_row_begin(ui);
  rw_set_gap(ui, 2);
  if (rw_icon_button(ui, "##back", &rw_icon_chevron_left))
    step = -1;
  if (o->months)
    (void)snprintf(title, sizeof(title), "%s %d", o->months[shown.month - 1], shown.year);
  else
    (void)snprintf(title, sizeof(title), "%d-%02d", shown.year, shown.month);
  rw_flex(ui, 1);
  r = rw_layout(ui, 7 * CELL_W - 2 * h, h);
  rwi_label(ui, r, (r.w - rwi_text_w(ui, title, strlen(title))) / 2, t->text, title);
  if (rw_icon_button(ui, "##forth", &rw_icon_chevron_right))
    step = 1;
  rw_row_end(ui);
  if (step) {
    shown = add_months(shown, step);
    st[ST_YEAR] = shown.year;
    st[ST_MONTH] = shown.month;
    rw_again(ui);
  }

  r = rw_layout(ui, 7 * CELL_W, rw_get_line_h(ui));
  for (int i = 0; i < 7; ++i) {
    const char *name = (o->weekdays ? o->weekdays : names)[(i + first_day) % 7];
    const rw_rect cell = {r.x + r.w * i / 7, r.y, r.w / 7, r.h};
    rwi_label(ui, cell, (cell.w - rwi_text_w(ui, name, strlen(name))) / 2, t->text_muted, name);
  }
  /* 1970-01-01 was a Thursday. */
  first = rw_date_to_days(shown);
  first -= ((first + 3 - first_day) % 7 + 7) % 7;
  for (int week = 0; week < WEEKS; ++week) {
    r = rw_layout(ui, 7 * CELL_W, h);
    for (int i = 0; i < 7; ++i) {
      const rw_date d = rw_date_from_days(first + week * 7 + i);
      const rw_rect cell = {r.x + r.w * i / 7, r.y, r.w / 7, r.h};
      const bool current = same(d, *date);
      if (day_cell(ui, cell, d, current, d.month != shown.month, ring, !allowed(d, o))) {
        *date = d;
        *clicked = true;
      }
    }
  }
  rw_col_end(ui);
  if (same(before, *date))
    return false;
  rw_again(ui);
  return true;
}

bool rw_calendar(rw_ui *ui, const char *name, rw_date *date, rw_date_opts opts) {
  rw_id id = rw_make_id(ui, name);
  const rw_box_opts plain = {0};
  rw_interaction it;
  bool changed, clicked = false;
  rw_rect r;
  rw_push_id(ui, name);
  r = rw_box_begin(ui, plain);
  it = rw_interact(ui, id, r, RW_FOCUSABLE);
  changed = calendar(ui, id, date, &opts, it.focused, it.focus_ring, &clicked);
  if (clicked)
    rw_focus(ui, id);
  rw_box_end(ui);
  rw_pop_id(ui);
  return changed;
}

/* ---- Field ---- */

/* Three numbers with anything between them. No text at all is no date. */
static bool parse(const char *s, rw_date *d) {
  int parts[3] = {0}, n = 0;
  while (*s && n < 3) {
    while (*s && (*s < '0' || *s > '9'))
      ++s;
    if (!*s)
      break;
    for (; *s >= '0' && *s <= '9'; ++s)
      parts[n] = parts[n] < 100000 ? parts[n] * 10 + (*s - '0') : parts[n];
    ++n;
  }
  while (*s == ' ')
    ++s;
  *d = (rw_date){parts[0], parts[1], parts[2]};
  return !*s && (n == 0 || (n == 3 && rw_date_valid(*d)));
}

typedef struct date_field {
  char text[32];
  bool typing;
} date_field;

bool rw_date_input(rw_ui *ui, const char *label, rw_date *date, rw_date_opts opts) {
  rwi_line line = {.id = rw_make_id(ui, label), .right = BUTTON_W};
  rw_id popup = rw_child_id(line.id, "popup");
  date_field *f = rw_state_data(ui, rw_child_id(line.id, "date"), sizeof(*f));
  rw_date before = *date, typed;
  bool clicked = false, focused, open;
  rw_rect r, button;

  if (!f->typing) {
    f->text[0] = '\0';
    if (rw_date_valid(*date))
      (void)snprintf(f->text, sizeof(f->text), "%04d-%02d-%02d", date->year, date->month,
                     date->day);
  }
  r = line.frame = rwi_field(ui, line.id, label, NULL, rw_get_control_h(ui), &line.wrong);
  if (f->typing)
    line.wrong = line.wrong || !parse(f->text, &typed) || (typed.year && !allowed(typed, &opts));
  if (rwi_line_edit(ui, &line, f->text, sizeof(f->text))) {
    f->typing = true;
    if (parse(f->text, &typed) && (!typed.year || allowed(typed, &opts)))
      *date = typed;
  }
  focused = rw_has_focus(ui, line.id);
  if (f->typing && !focused) {
    f->typing = false;
    rw_again(ui);
  }

  button = (rw_rect){r.x + r.w - BUTTON_W, r.y, BUTTON_W, r.h};
  open = rw_popup_is_open(ui, popup);
  if (rw_interact(ui, rw_child_id(line.id, "button"), button, 0u).clicked) {
    open ? rw_popup_close_id(ui, popup) : rw_popup_open(ui, popup);
    rw_focus(ui, line.id);
  } else if (focused && !open && rw_take_key(ui, 0u, RW_KEY_DOWN)) {
    rw_popup_open(ui, popup);
  }
  if (rw_hovered(ui))
    rw_set_cursor(ui, RW_CURSOR_HAND);
  rw_draw_icon(ui, button.x + 9, r.y + (r.h - 8) / 2, &rw_icon_calendar,
               rw_mix(rw_get_theme(ui)->text_muted, rw_get_theme(ui)->text, rw_hover_fade(ui)));
  if (rw_popup_begin_ex(ui, popup, r, (rw_popup_opts){.width = 7 * CELL_W, .free = r})) {
    const bool picked =
        calendar(ui, rw_child_id(popup, "calendar"), date, &opts, focused, focused, &clicked);
    if (picked)
      f->typing = false;
    if (clicked || (focused && rw_take_key(ui, 0u, RW_KEY_ENTER)))
      rw_popup_close(ui);
    rw_popup_end(ui);
  }
  if (same(before, *date))
    return false;
  rw_again(ui);
  return true;
}
