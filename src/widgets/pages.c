/* Buttons for pages. */
#include "common.h"

#include <stdio.h>

#define GAP 4
#define SLOTS 7 /* 1 ... 4 5 6 ... 20 */

static bool page_button(rw_ui *ui, const char *text, const rw_icon *icon, int w, bool current,
                        bool start, bool off) {
  const rw_theme *t = rw_get_theme(ui);
  const int h = rwi_row_h(ui);
  rw_interaction it;
  rw_swatch c;
  rw_rect r;
  rw_disabled_begin(ui, off);
  r = rw_layout(ui, w, h);
  it = rw_interact(ui, rw_make_id(ui, "page"), r, RW_OPTION | (current && start ? RW_CURRENT : 0u));
  c = current ? t->tone[RW_TONE_ACCENT] : rwi_control_colors(ui, it);
  if (it.focus_ring)
    c.border = t->text;
  if (it.hovered)
    rw_set_cursor(ui, RW_CURSOR_HAND);
  rw_draw_panel(ui, r, t->control_radius, c.bg, c.border);
  if (icon)
    rw_draw_icon(ui, r.x + (r.w - 8) / 2, r.y + (r.h - 8) / 2, icon, c.fg);
  else
    rwi_label(ui, r, (r.w - rwi_text_w(ui, text, rw_label_len(text))) / 2, c.fg, text);
  rw_disabled_end(ui);
  return it.clicked;
}

bool rw_pagination(rw_ui *ui, const char *id, int *page, int pages) {
  const int last = rwi_maxi(pages, 1) - 1, now = rwi_clampi(*page, 0, last);
  char text[32];
  int w, slots, from, to, next = *page;
  bool focused;
  (void)snprintf(text, sizeof(text), "%d", last + 1);
  w = rwi_maxi(rwi_text_w(ui, text, rw_label_len(text)) + 12, rwi_row_h(ui));
  /* An odd number of buttons between the arrows, always the same so that they stay in place. */
  slots = (rw_layout_width(ui, RW_FILL) + GAP) / (w + GAP) - 2;
  slots = rwi_clampi(rwi_mini(slots, last + 1), 1, SLOTS);
  from = rwi_clampi(now - slots / 2, 0, last + 1 - slots);
  to = from + slots - 1;

  rw_push_id(ui, id);
  rw_row_begin(ui);
  rw_set_gap(ui, GAP);
  /* The mark starts at the current page, but does not follow it. */
  focused = rw_options_begin(ui, rw_make_id(ui, "pages"), RW_SIDEWAYS).focused;
  if (page_button(ui, "", &rw_icon_chevron_left, w, false, false, now == 0))
    next = now - 1;
  for (int i = from; i <= to; ++i) {
    /* The first and the last page can always be reached. */
    const bool skips = slots >= 5 && ((i == from + 1 && from > 0) || (i == to - 1 && to < last));
    const int target = slots < 5 ? i : i == from ? 0 : i == to ? last : i;
    (void)snprintf(text, sizeof(text), "%d", target + 1);
    if (page_button(ui, skips ? "..." : text, NULL, w, !skips && target == now, !focused, false))
      next = target;
  }
  if (page_button(ui, "", &rw_icon_chevron_right, w, false, false, now == last))
    next = now + 1;
  rw_options_end(ui);
  rw_row_end(ui);
  rw_pop_id(ui);
  if (next == *page)
    return false;
  *page = next;
  rw_again(ui);
  return true;
}
