/* Buttons, check boxes, switches, radio buttons and tabs. */
#include "common.h"

/* ---- Buttons ---- */

bool rw_button_tone(rw_ui *ui, rw_tone tone, const char *label) {
  const rw_theme *t = rw_get_theme(ui);
  size_t len = rw_label_len(label);
  int text_w = rwi_text_w(ui, label, len), dx;
  rw_id id = rw_make_id(ui, label);
  rw_rect r = rw_layout(ui, text_w + 22, rw_get_control_h(ui));
  rw_interaction it = rw_interact(ui, id, r, RW_FOCUSABLE);
  rw_swatch c = rwi_control_colors(ui, it);

  if (tone != RW_TONE_NEUTRAL) {
    c = t->tone[tone];
    c.border = rw_mix(c.border, c.fg, it.focus_ring ? 1.0f : rw_hover_fade(ui));
  }
  if (it.hovered)
    rw_set_cursor(ui, RW_CURSOR_HAND);
  if (it.held)
    r.y += 1; /* pushed in */
  dx = rwi_maxi((r.w - text_w) / 2, 4);
  rw_draw_panel(ui, r, t->control_radius, c.bg, c.border);
  rwi_label(ui, (rw_rect){r.x, r.y, r.w - 4, r.h}, dx, c.fg, label);
  return it.clicked;
}

bool rw_button(rw_ui *ui, const char *label) { return rw_button_tone(ui, RW_TONE_NEUTRAL, label); }

bool rw_icon_button(rw_ui *ui, const char *label, const rw_icon *icon) {
  rw_id id = rw_make_id(ui, label);
  rw_rect r = rw_layout(ui, rw_get_control_h(ui), rw_get_control_h(ui));
  rw_interaction it = rw_interact(ui, id, r, RW_FOCUSABLE);
  rw_swatch c = rwi_control_colors(ui, it);
  if (it.hovered)
    rw_set_cursor(ui, RW_CURSOR_HAND);
  if (it.held)
    r.y += 1;
  rw_draw_panel(ui, r, rw_get_theme(ui)->control_radius, c.bg, c.border);
  rw_draw_icon(ui, r.x + (r.w - icon->w) / 2, r.y + (r.h - icon->h) / 2, icon, c.fg);
  return it.clicked;
}

/* ---- Choices: a small mark with a label next to it ---- */

#define CHOICE_MS 110

typedef struct choice {
  rw_rect mark;
  rw_interaction it;
  rw_swatch colors;
  float on; /* 0 to 1 */
} choice;

static choice choice_begin(rw_ui *ui, const char *label, int mark_w, bool on) {
  const rw_theme *t = rw_get_theme(ui);
  size_t len = rw_label_len(label);
  rw_id id = rw_make_id(ui, label);
  const bool wrong = rw_take_error(ui, id) != NULL;
  rw_rect r =
      rw_layout(ui, mark_w + (len ? 8 + rwi_text_w(ui, label, len) : 0), rw_get_text_h(ui) + 4);
  choice c;
  c.mark = (rw_rect){r.x, r.y + (r.h - 14) / 2, mark_w, 14};
  c.it = rw_interact(ui, id, r, RW_FOCUSABLE);
  c.on = rw_animate(ui, id, on ? 1.0f : 0.0f, CHOICE_MS);
  c.colors = rwi_mix(rwi_control_colors(ui, c.it), t->tone[RW_TONE_ACCENT], c.on);
  if (c.it.focus_ring)
    c.colors.border = t->text;
  if (c.it.hovered)
    rw_set_cursor(ui, RW_CURSOR_HAND);
  if (wrong) /* there is no space for more than that */
    c.colors.border = t->tone[RW_TONE_DANGER].fg;
  rwi_label(ui, r, mark_w + 8,
            wrong ? t->tone[RW_TONE_DANGER].fg : rw_mix(t->text_dim, t->text, rw_hover_fade(ui)),
            label);
  return c;
}

static rw_color mark_color(const rw_ui *ui, float on) {
  rw_color c = rw_get_theme(ui)->tone[RW_TONE_ACCENT].fg;
  return rw_mix(c & 0xffffffu, c, on);
}

bool rw_checkbox(rw_ui *ui, const char *label, bool *value) {
  choice c = choice_begin(ui, label, 14, *value);
  rw_draw_panel(ui, c.mark, 3, c.colors.bg, c.colors.border);
  if (c.on > 0.0f)
    rw_draw_icon(ui, c.mark.x + 3, c.mark.y + 3, &rw_icon_check, mark_color(ui, c.on));
  if (c.it.clicked)
    *value = !*value;
  return c.it.clicked;
}

bool rw_switch(rw_ui *ui, const char *label, bool *value) {
  const rw_theme *t = rw_get_theme(ui);
  choice c = choice_begin(ui, label, 28, *value);
  rw_rect knob = {c.mark.x + 3 + (int)(c.on * 14.0f + 0.5f), c.mark.y + 3, 8, 8};
  rw_draw_panel(ui, c.mark, 7, c.colors.bg, c.colors.border);
  rw_draw_panel(ui, knob, 4, rw_mix(t->text_muted, t->tone[RW_TONE_ACCENT].fg, c.on), 0u);
  if (c.it.clicked)
    *value = !*value;
  return c.it.clicked;
}

bool rw_radio(rw_ui *ui, const char *label, int *value, int option) {
  bool on = *value == option;
  choice c = choice_begin(ui, label, 14, on);
  rw_draw_panel(ui, c.mark, 7, c.colors.bg, c.colors.border);
  if (c.on > 0.0f)
    rw_draw_panel(ui, rw_inset(c.mark, 4, 4), 3, mark_color(ui, c.on), 0u);
  if (c.it.clicked)
    *value = option;
  return c.it.clicked && !on;
}

/* ---- Tabs ---- */

bool rw_tabs(rw_ui *ui, const char *const *labels, int count, int *active) {
  const rw_theme *t = rw_get_theme(ui);
  int before = *active;
  rw_wrap_begin(ui);
  rw_options_begin(ui, rw_child_id(count > 0 ? rw_make_id(ui, labels[0]) : 0u, "tabs"),
                   RW_SIDEWAYS);
  for (int i = 0; i < count; ++i) {
    size_t len = rw_label_len(labels[i]);
    rw_id id = rw_make_id(ui, labels[i]);
    rw_rect r = rw_layout(ui, rwi_text_w(ui, labels[i], len) + 2 * 8, rwi_row_h(ui));
    rw_interaction it = rw_interact(ui, id, r, RW_OPTION | (i == before ? RW_CURRENT : 0u));
    rw_swatch c = t->tone[i == before ? RW_TONE_ACCENT : RW_TONE_NEUTRAL];
    if (i != before)
      c = rwi_mix(c, t->control_hover, rw_hover_fade(ui));
    if (it.focus_ring)
      c.border = t->text;
    if (it.hovered)
      rw_set_cursor(ui, RW_CURSOR_HAND);
    if (it.clicked || it.reached)
      *active = i;
    rw_draw_panel(ui, r, r.h / 2, c.bg, c.border);
    rwi_label(ui, r, 8, c.fg, labels[i]);
  }
  rw_options_end(ui);
  rw_wrap_end(ui);
  if (*active == before)
    return false;
  rw_again(ui);
  return true;
}
