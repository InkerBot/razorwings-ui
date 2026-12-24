/* Fields for numbers. */
#include "number.h"
#include "input.h"

#include <stdio.h>
#include <string.h>

#define BUTTONS_W 22
#define LARGEST 1e15 /* beyond that not every whole number has a double of its own */

bool rwi_parse_number(const char *s, double *value) {
  double whole = 0.0, scale = 1.0;
  bool negative = false, digits = false, fraction = false;
  while (*s == ' ')
    ++s;
  if (*s == '-' || *s == '+')
    negative = *s++ == '-';
  for (; (*s >= '0' && *s <= '9') || ((*s == '.' || *s == ',') && !fraction); ++s) {
    if (*s == '.' || *s == ',') {
      fraction = true;
      continue;
    }
    digits = true;
    if (whole >= LARGEST / 10.0) {
      if (!fraction)
        return false;
      continue; /* more precise than it can be */
    }
    whole = whole * 10.0 + (double)(*s - '0');
    scale *= fraction ? 10.0 : 1.0;
  }
  while (*s == ' ')
    ++s;
  *value = negative ? -(whole / scale) : whole / scale;
  return digits && *s == '\0';
}

void rwi_format_number(char *buf, size_t size, double value, int decimals) {
  char *sign = buf;
  (void)snprintf(buf, size, "%.*f", decimals, value);
  for (char *p = buf; *p; ++p) { /* the same everywhere, whatever the locale says */
    if (*p == ',')
      *p = '.';
  }
  if (buf[0] == '-' && !buf[strspn(buf, "-0.")])
    memmove(sign, sign + 1, strlen(sign)); /* not -0.00 */
}

typedef struct number {
  char text[48];
  bool typing;
} number;

/* One of the two small buttons at the end. */
static bool arrow(rw_ui *ui, rw_id id, rw_rect r, const rw_icon *icon, bool off) {
  const rw_theme *t = rw_get_theme(ui);
  rw_interaction it;
  rw_disabled_begin(ui, off);
  it = rw_interact(ui, id, r, 0u);
  if (it.hovered)
    rw_set_cursor(ui, RW_CURSOR_HAND);
  rw_draw_icon(ui, r.x + (r.w - 8) / 2, r.y + (r.h - 8) / 2 + it.held, icon,
               rw_mix(t->text_muted, t->text, rw_hover_fade(ui)));
  rw_disabled_end(ui);
  return it.clicked;
}

/* What the user wants to add. */
static double steps(rw_ui *ui, rw_id id, rw_rect r, double value, rw_number_opts o, bool limits) {
  const rw_rect up = {r.x + r.w - BUTTONS_W, r.y, BUTTONS_W, r.h / 2};
  const rw_rect down = {up.x, r.y + r.h / 2, up.w, r.h - r.h / 2};
  double by = 0.0;
  if (rw_has_focus(ui, id)) {
    by += rw_take_key(ui, 0u, RW_KEY_UP) - rw_take_key(ui, 0u, RW_KEY_DOWN);
    by += 10.0 * (rw_take_key(ui, 0u, RW_KEY_PAGE_UP) - rw_take_key(ui, 0u, RW_KEY_PAGE_DOWN));
  }
  by += arrow(ui, rw_child_id(id, "up"), up, &rw_icon_chevron_up, limits && value >= o.max);
  by -= arrow(ui, rw_child_id(id, "down"), down, &rw_icon_chevron_down, limits && value <= o.min);
  return by * (o.step > 0.0 ? o.step : 1.0);
}

static bool number_field(rw_ui *ui, const char *label, double *value, rw_number_opts o,
                         bool limits) {
  rwi_line line = {.id = rw_make_id(ui, label), .right = BUTTONS_W};
  number *n = rw_state_data(ui, rw_child_id(line.id, "number"), sizeof(*n));
  const rw_theme *t = rw_get_theme(ui);
  const size_t unit_len = o.unit ? strlen(o.unit) : 0u;
  const int unit_w = unit_len ? rwi_text_w(ui, o.unit, unit_len) + 6 : 0;
  double next = *value, typed = *value, by;
  bool focused;

  o.decimals = rwi_clampi(o.decimals, 0, 9);
  if (!n->typing)
    rwi_format_number(n->text, sizeof(n->text), *value, o.decimals);
  line.right += unit_w;
  line.frame = rwi_field(ui, line.id, label, NULL, rw_get_control_h(ui), &line.wrong);
  if (n->typing)
    line.wrong = line.wrong || !rwi_parse_number(n->text, &typed) ||
                 (limits && (typed < o.min || typed > o.max));
  if (rwi_line_edit(ui, &line, n->text, sizeof(n->text))) {
    n->typing = true;
    if (rwi_parse_number(n->text, &typed) && !(limits && (typed < o.min || typed > o.max)))
      next = typed;
  }
  focused = rw_has_focus(ui, line.id);
  if (unit_len)
    rw_draw_text(ui, line.frame.x + line.frame.w - BUTTONS_W - unit_w + 2,
                 line.frame.y + (line.frame.h - rw_get_text_h(ui)) / 2, t->text_muted, o.unit,
                 unit_len);
  by = steps(ui, line.id, line.frame, *value, o, limits);
  if (by != 0.0)
    next = *value + by;
  /* Everything that has been typed counts in the end, as far as the limits allow. */
  if (n->typing && !focused && rwi_parse_number(n->text, &typed))
    next = typed;
  if (limits)
    next = next < o.min ? o.min : next > o.max ? o.max : next;
  if (n->typing && (!focused || by != 0.0)) {
    n->typing = false;
    rw_again(ui);
  }
  if (next != *value) { /* what is stored is what is shown */
    char text[48];
    rwi_format_number(text, sizeof(text), next, o.decimals);
    (void)rwi_parse_number(text, &next);
  }
  if (next == *value)
    return false;
  *value = next;
  rw_again(ui);
  return true;
}

bool rw_number(rw_ui *ui, const char *label, double *value, rw_number_opts opts) {
  return number_field(ui, label, value, opts, opts.min != 0.0 || opts.max != 0.0);
}

bool rw_number_int(rw_ui *ui, const char *label, int *value, int min, int max) {
  double v = (double)*value;
  if (!number_field(ui, label, &v, (rw_number_opts){.min = min, .max = max}, true))
    return false;
  *value = (int)v;
  return true;
}
