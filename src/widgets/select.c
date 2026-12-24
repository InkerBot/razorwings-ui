/* Drop-down selection and menus. */
#include "common.h"

#include <string.h>

#define REST_MS 180 /* until the pointer has opened a submenu, or left it */

#define NARROW 0x80000000u /* with the flags of rw_interact: the popup does not have to fit it */

/* One line of a popup. `note` on the right may be NULL. */
static rw_interaction option(rw_ui *ui, rw_id id, const char *label, const char *note,
                             const rw_icon *icon, unsigned flags) {
  const rw_theme *t = rw_get_theme(ui);
  const bool current = (flags & RW_CURRENT) != 0u;
  const size_t note_len = note ? strlen(note) : 0u;
  const int note_w = note ? rwi_text_w(ui, note, note_len) + 24 : 0;
  int natural = flags & NARROW ? 1 : rwi_text_w(ui, label, rw_label_len(label)) + 24 + note_w;
  rw_rect r;
  rw_interaction it;
  rw_align_self(ui, RW_ALIGN_STRETCH); /* all as wide as the widest */
  r = rw_layout(ui, natural, rwi_row_h(ui));
  it = rw_interact(ui, id, r, RW_OPTION | (flags & ~NARROW));
  if (it.marked)
    rw_draw_panel(ui, r, 3, t->surface_hover, 0u);
  if (it.hovered)
    rw_set_cursor(ui, RW_CURSOR_HAND);
  if (icon)
    rw_draw_icon(ui, r.x + 9 - icon->w / 2, r.y + (r.h - icon->h) / 2, icon,
                 current ? t->tone[RW_TONE_ACCENT].fg : t->text_dim);
  rwi_label(ui, (rw_rect){r.x, r.y, r.w - 6 - note_w, r.h}, 18,
            current || it.marked ? t->text : t->text_dim, label);
  if (note)
    rw_draw_text(ui, r.x + r.w - 6 - (note_w - 24), r.y + (r.h - rw_get_text_h(ui)) / 2,
                 t->text_muted, note, note_len);
  return it;
}

bool rwi_choice(rw_ui *ui, const char *label, bool current, bool fits) {
  return option(ui, rw_make_id(ui, "option"), label, NULL, current ? &rw_icon_check : NULL,
                (current ? RW_CURRENT : 0u) | (fits ? 0u : NARROW))
      .clicked;
}

void rwi_drop_down_frame(rw_ui *ui, rw_rect r, rw_swatch c, bool open) {
  const rw_theme *t = rw_get_theme(ui);
  if (open)
    c.border = t->tone[RW_TONE_ACCENT].border;
  rw_draw_panel(ui, r, t->control_radius, c.bg, c.border);
  rw_draw_icon(ui, r.x + r.w - 17, r.y + (r.h - 8) / 2,
               open ? &rw_icon_chevron_up : &rw_icon_chevron_down, t->text_muted);
}

/* The next item that begins with what has been typed, from `at` on. */
static int typed_item(rw_ui *ui, const char *const *items, int count, int at) {
  const char *typed = rw_take_text(ui);
  for (int i = 1; typed[0] && typed[0] != ' ' && i <= count; ++i) {
    const int k = (rwi_maxi(at, -1) + i) % count;
    if (rwi_begins_with(items[k], typed))
      return k;
  }
  return -1;
}

bool rw_select(rw_ui *ui, const char *label, const char *const *items, int count, int *index) {
  rw_id id = rw_make_id(ui, label), popup = rw_child_id(id, "popup");
  bool wrong;
  rw_rect r = rwi_field(ui, id, label, NULL, rw_get_control_h(ui), &wrong);
  rw_interaction it = rw_interact(ui, id, r, RW_FOCUSABLE);
  rw_swatch c = rwi_control_colors(ui, it);
  const bool open = rw_popup_is_open(ui, popup);
  int choice = -1;

  if (it.focused) {
    const int typed = typed_item(ui, items, count, open ? rw_options_marked(ui, popup) : *index);
    if (typed >= 0 && open)
      rw_options_mark(ui, popup, typed);
    else
      choice = typed;
  }
  if (it.clicked && !open) {
    rw_popup_open(ui, popup);
  } else if (it.focused && !open && count > 0) {
    int delta = rw_take_key(ui, 0u, RW_KEY_DOWN) - rw_take_key(ui, 0u, RW_KEY_UP);
    if (delta)
      choice = rwi_clampi(*index + delta, 0, count - 1);
    if (rw_take_key(ui, RW_MOD_ALT, RW_KEY_DOWN))
      rw_popup_open(ui, popup);
  }

  if (it.hovered)
    rw_set_cursor(ui, RW_CURSOR_HAND);
  if (wrong)
    c.border = rwi_field_border(ui, id, true);
  rwi_drop_down_frame(ui, r, c, open);
  if (*index >= 0 && *index < count)
    rwi_label(ui, (rw_rect){r.x, r.y, r.w - 24, r.h}, 9, c.fg, items[*index]);

  if (rw_popup_begin(ui, popup, r, r.w)) {
    for (int i = 0; i < count; ++i) {
      rw_push_id_int(ui, i);
      if (rwi_choice(ui, items[i], i == *index, true))
        choice = i;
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

/* What a menu bar remembers. The one that is being built is kept under `bar_slot`. */
enum { BAR_COUNT, BAR_AT, BAR_OPEN, BAR_WANTED, BAR_WAS_OPEN };

static int *bar_slot(rw_ui *ui) { return rw_state(ui, rw_child_id(0u, "current menu bar")); }

bool rw_menu_begin(rw_ui *ui, const char *label) {
  const rw_theme *t = rw_get_theme(ui);
  rw_id id = rw_make_id(ui, label), popup = rw_child_id(id, "menu");
  size_t len = rw_label_len(label);
  const int h = rw_get_control_h(ui), *slot = bar_slot(ui);
  int *bar = slot[0] ? rw_state(ui, (rw_id)slot[0]) : NULL;
  const bool open = rw_popup_is_open(ui, popup);
  rw_rect r = rw_layout(ui, len ? rwi_text_w(ui, label, len) + (bar ? 20 : 36) : h, h);
  rw_interaction it = rw_interact(ui, id, r, RW_FOCUSABLE);
  rw_swatch c = rwi_control_colors(ui, it);
  rw_popup_opts opts = {.width = rwi_maxi(r.w, 180)};
  bool opens = !open && (it.clicked || (it.focused && rw_take_key(ui, 0u, RW_KEY_DOWN)));

  if (bar) {
    const int index = ++bar[BAR_AT];
    /* Once one of them is open, pointing at another one is enough. */
    opens = opens || index == bar[BAR_WANTED] || (!open && bar[BAR_WAS_OPEN] && it.hovered);
    if (index == bar[BAR_WANTED])
      bar[BAR_WANTED] = 0;
    if (open)
      bar[BAR_OPEN] = index;
    if (open && it.clicked) {
      rw_popup_close_id(ui, popup);
      opens = false;
    }
    opts.free = *(const rw_rect *)rw_state_data(ui, (rw_id)slot[0], sizeof(rw_rect));
  }
  if (opens)
    rw_popup_open(ui, popup);
  if (it.hovered)
    rw_set_cursor(ui, RW_CURSOR_HAND);
  if (!bar)
    rw_draw_panel(ui, r, t->control_radius, c.bg, c.border);
  else if (open || it.hovered || it.focus_ring)
    rw_draw_panel(ui, r, t->control_radius, t->surface_hover, it.focus_ring ? t->text : 0u);
  if (len) {
    rwi_label(ui, r, bar ? 10 : 11, c.fg, label);
    if (!bar)
      rw_draw_icon(ui, r.x + r.w - 17, r.y + (r.h - 8) / 2, &rw_icon_chevron_down, t->text_muted);
  } else {
    rw_draw_icon(ui, r.x + (r.w - 8) / 2, r.y + (r.h - 8) / 2, &rw_icon_menu, c.fg);
  }
  return rw_popup_begin_ex(ui, popup, r, opts);
}

void rw_menu_bar_begin(rw_ui *ui) {
  rw_id id = rw_make_id(ui, "menu bar");
  int *bar = rw_state(ui, id);
  rw_row_begin(ui);
  rw_set_gap(ui, 0);
  bar_slot(ui)[0] = (int)id;
  *(rw_rect *)rw_state_data(ui, id, sizeof(rw_rect)) = rw_item_rect(ui);
  bar[BAR_WAS_OPEN] = bar[BAR_OPEN];
  if (bar[BAR_OPEN] && bar[BAR_COUNT] > 0) {
    const int step = rw_take_key(ui, 0u, RW_KEY_RIGHT) - rw_take_key(ui, 0u, RW_KEY_LEFT);
    if (step)
      bar[BAR_WANTED] = (bar[BAR_OPEN] - 1 + step + bar[BAR_COUNT]) % bar[BAR_COUNT] + 1;
  } else if (rw_shortcut(ui, 0u, RW_KEY_F1 + 9)) {
    bar[BAR_WANTED] = 1;
  }
  bar[BAR_AT] = bar[BAR_OPEN] = 0;
}

void rw_menu_bar_end(rw_ui *ui) {
  int *slot = bar_slot(ui), *bar = rw_state(ui, (rw_id)slot[0]);
  bar[BAR_COUNT] = bar[BAR_AT];
  slot[0] = 0;
  rw_row_end(ui);
}

/* Whether the pointer rests on the last widget. */
static bool rests(rw_ui *ui) {
  int ms = rw_hover_ms(ui);
  if (ms >= 0 && ms < REST_MS)
    rw_wake_after(ui, REST_MS - ms);
  return ms >= REST_MS;
}

bool rw_menu_item_ex(rw_ui *ui, const char *label, rw_menu_item_opts opts) {
  const rw_icon *icon = opts.checked ? &rw_icon_check : opts.icon;
  bool clicked;
  rw_disabled_begin(ui, opts.disabled);
  clicked = option(ui, rw_make_id(ui, label), label, opts.shortcut, icon, 0u).clicked;
  if (clicked)
    rw_popup_close(ui);
  else if (rests(ui))
    rw_popup_open(ui, 0u);
  rw_disabled_end(ui);
  return clicked;
}

bool rw_menu_item(rw_ui *ui, const char *label) {
  return rw_menu_item_ex(ui, label, (rw_menu_item_opts){0});
}

static rw_id submenu_of(rw_id item) { return rw_child_id(item, "menu"); }

bool rw_submenu_begin(rw_ui *ui, const char *label) {
  rw_id id = rw_make_id(ui, label), popup = submenu_of(id);
  bool open = rw_popup_is_open(ui, popup);
  bool clicked = option(ui, id, label, "", NULL, RW_OPENS).clicked;
  rw_rect r = rw_last_rect(ui);
  rw_draw_icon(ui, r.x + r.w - 12, r.y + (r.h - 8) / 2, &rw_icon_chevron_right,
               rw_get_theme(ui)->text_muted);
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
