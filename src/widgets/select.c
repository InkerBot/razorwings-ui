/* Drop-down selection and menus. */
#include "common.h"

#define REST_MS 180 /* until the pointer has opened a submenu, or left it */

/* One line of a popup. */
static rw_interaction option(rw_ui *ui, rw_id id, const char *label, bool current, bool marked) {
  const rw_theme *t = rw_get_theme(ui);
  int natural = rwi_text_w(ui, label, rw_label_len(label)) + 18 + 6;
  rw_rect r;
  rw_interaction it;
  rw_align_self(ui, RW_ALIGN_STRETCH); /* all as wide as the widest */
  r = rw_layout(ui, natural, 22);
  it = rw_interact(ui, id, r, 0u);
  if (it.hovered || marked)
    rw_draw_panel(ui, r, 3, t->surface_hover, 0u);
  if (it.hovered)
    rw_set_cursor(ui, RW_CURSOR_HAND);
  if (current)
    rw_draw_icon(ui, r.x + 5, r.y + 7, &rw_icon_check, t->tone[RW_TONE_ACCENT].fg);
  rwi_label(ui, (rw_rect){r.x, r.y, r.w - 6, r.h}, 18, current ? t->text : t->text_dim, label);
  return it;
}

bool rw_select(rw_ui *ui, const char *label, const char *const *items, int count, int *index) {
  const rw_theme *t = rw_get_theme(ui);
  rw_id id = rw_make_id(ui, label), popup = rw_child_id(id, "popup");
  rw_rect r = rwi_field(ui, label, NULL, RWI_CONTROL_H);
  rw_interaction it = rw_interact(ui, id, r, RW_FOCUSABLE);
  rw_swatch c = rwi_control_colors(ui, it);
  int *marked = rw_state(ui, id); /* line the arrow keys have moved to */
  bool open = rw_popup_is_open(ui, popup), moved = false;
  int choice = -1, delta = 0;

  if (it.focused || open)
    delta = rw_take_key(ui, 0u, RW_KEY_DOWN) ? 1 : rw_take_key(ui, 0u, RW_KEY_UP) ? -1 : 0;
  if (open) {
    if (delta && count > 0) {
      *marked = (*marked + delta + count) % count;
      moved = true;
    }
    if (it.by_key)
      choice = *marked;
  } else if (it.clicked) {
    *marked = *index;
    moved = true; /* bring the current item into view */
    rw_popup_open(ui, popup);
  } else if (delta && count > 0) {
    choice = rwi_clampi(*index + delta, 0, count - 1);
  }

  if (it.hovered)
    rw_set_cursor(ui, RW_CURSOR_HAND);
  if (open)
    c.border = t->tone[RW_TONE_ACCENT].border;
  rw_draw_panel(ui, r, t->control_radius, c.bg, c.border);
  if (*index >= 0 && *index < count)
    rwi_label(ui, (rw_rect){r.x, r.y, r.w - 24, r.h}, 9, c.fg, items[*index]);
  rw_draw_icon(ui, r.x + r.w - 17, r.y + 8, open ? &rw_icon_chevron_up : &rw_icon_chevron_down,
               t->text_muted);

  if (rw_popup_begin(ui, popup, r, r.w)) {
    for (int i = 0; i < count; ++i) {
      rw_push_id_int(ui, i);
      if (option(ui, rw_make_id(ui, "option"), items[i], i == *index, i == *marked).clicked)
        choice = i;
      if (moved && i == *marked)
        rw_reveal(ui, rw_last_rect(ui));
      rw_pop_id(ui);
    }
    rw_popup_end(ui);
  }
  if (choice < 0)
    return false;
  if (open)
    rw_popup_close_id(ui, popup);
  if (choice == *index)
    return false;
  *index = choice;
  rw_again(ui);
  return true;
}

/* ---- Menus ---- */

bool rw_menu_begin(rw_ui *ui, const char *label) {
  const rw_theme *t = rw_get_theme(ui);
  rw_id id = rw_make_id(ui, label), popup = rw_child_id(id, "menu");
  size_t len = rw_label_len(label);
  rw_rect r = rw_layout(ui, rwi_text_w(ui, label, len) + (len ? 36 : RWI_CONTROL_H), RWI_CONTROL_H);
  rw_interaction it = rw_interact(ui, id, r, RW_FOCUSABLE);
  rw_swatch c = rwi_control_colors(ui, it);

  if (it.clicked && !rw_popup_is_open(ui, popup))
    rw_popup_open(ui, popup);
  if (it.hovered)
    rw_set_cursor(ui, RW_CURSOR_HAND);
  rw_draw_panel(ui, r, t->control_radius, c.bg, c.border);
  if (len) {
    rwi_label(ui, r, 11, c.fg, label);
    rw_draw_icon(ui, r.x + r.w - 17, r.y + 8, &rw_icon_chevron_down, t->text_muted);
  } else {
    rw_draw_icon(ui, r.x + 8, r.y + 8, &rw_icon_menu, c.fg);
  }
  return rw_popup_begin(ui, popup, r, rwi_maxi(r.w, 180));
}

/* Whether the pointer rests on the last widget. */
static bool rests(rw_ui *ui) {
  int ms = rw_hover_ms(ui);
  if (ms >= 0 && ms < REST_MS)
    rw_wake_after(ui, REST_MS - ms);
  return ms >= REST_MS;
}

bool rw_menu_item(rw_ui *ui, const char *label) {
  bool clicked = option(ui, rw_make_id(ui, label), label, false, false).clicked;
  if (clicked)
    rw_popup_close(ui);
  else if (rests(ui))
    rw_popup_open(ui, 0u);
  return clicked;
}

static rw_id submenu_of(rw_id item) { return rw_child_id(item, "menu"); }

bool rw_submenu_begin(rw_ui *ui, const char *label) {
  rw_id id = rw_make_id(ui, label), popup = submenu_of(id);
  bool open = rw_popup_is_open(ui, popup);
  bool clicked = option(ui, id, label, false, open).clicked;
  rw_rect r = rw_last_rect(ui);
  rw_draw_icon(ui, r.x + r.w - 12, r.y + 7, &rw_icon_chevron_right, rw_get_theme(ui)->text_muted);
  if (!open && (clicked || rests(ui)))
    rw_popup_open(ui, popup);
  return rw_popup_begin_ex(ui, popup, r, (rw_popup_opts){.width = 140, .beside = true});
}

void rw_submenu_end(rw_ui *ui) {
  rw_popup_end(ui);
  /* One of its items has closed it. */
  if (!rw_popup_is_open(ui, submenu_of(rw_last_id(ui))))
    rw_popup_close(ui);
}

void rw_menu_end(rw_ui *ui) { rw_popup_end(ui); }

bool rw_context_menu_begin(rw_ui *ui, const char *label) {
  rw_id popup = rw_child_id(rw_make_id(ui, label), "menu");
  int *at = rw_state(ui, popup);
  if (rw_context_clicked(ui)) {
    rw_mouse_pos(ui, &at[0], &at[1]);
    rw_popup_open(ui, popup);
  }
  return rw_popup_begin(ui, popup, (rw_rect){at[0], at[1], 0, 0}, 140);
}
