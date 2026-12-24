/* Sliders and steppers. */
#include "common.h"

#include <stdio.h>

#define PAGE 0.1f /* of the range: Page Up and Page Down */

/* Track with a draggable knob. `fraction` and `key_step` are relative to the whole range. Returns
 * whether the user is moving the knob, even if it ends up where it was. */
static bool slider(rw_ui *ui, const char *label, const char *value_text, float *fraction,
                   float key_step) {
  const rw_theme *t = rw_get_theme(ui);
  const int knob_w = 10;
  rw_id id = rw_make_id(ui, label);
  bool wrong;
  rw_rect r = rwi_field(ui, id, label, value_text, 16, &wrong);
  rw_interaction it = rw_interact(ui, id, r, RW_FOCUSABLE | RW_DRAGGABLE);
  int travel = rwi_maxi(r.w - knob_w, 1);
  float f = *fraction;
  bool moving = it.held;
  rw_swatch c = rwi_control_colors(ui, it);
  rw_rect track = {r.x, r.y + 5, r.w, 6}, knob;

  if (it.held)
    f = (float)(it.mouse_x - r.x - knob_w / 2) / (float)travel;
  if (it.focused) {
    const float page = key_step > PAGE ? key_step : PAGE;
    const struct {
      int key;
      float by;
    } steps[] = {{RW_KEY_RIGHT, key_step},  {RW_KEY_LEFT, -key_step}, {RW_KEY_PAGE_UP, page},
                 {RW_KEY_PAGE_DOWN, -page}, {RW_KEY_END, 1.0f},       {RW_KEY_HOME, -1.0f}};
    for (int i = 0; i < 6; ++i) {
      if (rw_take_key(ui, 0u, steps[i].key)) {
        f += steps[i].by;
        moving = true;
      }
    }
  }
  f = f < 0.0f ? 0.0f : f > 1.0f ? 1.0f : f;
  if (it.hovered)
    rw_set_cursor(ui, RW_CURSOR_HAND);

  knob = (rw_rect){r.x + (int)(f * (float)travel + 0.5f), r.y + 1, knob_w, 14};
  rw_draw_panel(ui, track, 3, t->field, wrong ? rwi_field_border(ui, id, true) : t->border);
  rw_draw_panel(ui, (rw_rect){track.x, track.y, knob.x - track.x + knob_w / 2, track.h}, 3,
                t->tone[RW_TONE_ACCENT].border, 0u);
  rw_draw_panel(ui, knob, 3, it.held ? t->tone[RW_TONE_ACCENT].fg : c.bg,
                it.held ? t->tone[RW_TONE_ACCENT].fg : c.border);
  *fraction = f;
  return moving;
}

bool rw_slider(rw_ui *ui, const char *label, float *value, float min, float max) {
  char text[32];
  float range = max - min, f = range > 0.0f ? (*value - min) / range : 0.0f;
  (void)snprintf(text, sizeof(text), "%.2f", (double)*value);
  if (!slider(ui, label, text, &f, 0.05f) || min + f * range == *value)
    return false;
  *value = min + f * range;
  rw_again(ui);
  return true;
}

bool rw_slider_int(rw_ui *ui, const char *label, int *value, int min, int max) {
  char text[32];
  float range = (float)(max - min), f = range > 0.0f ? (float)(*value - min) / range : 0.0f;
  int next;
  (void)snprintf(text, sizeof(text), "%d", *value);
  if (!slider(ui, label, text, &f, range > 0.0f ? 1.0f / range : 0.0f))
    return false;
  next = min + (int)(f * range + 0.5f);
  if (next == *value)
    return false;
  *value = next;
  rw_again(ui);
  return true;
}

bool rw_stepper(rw_ui *ui, const char *label, int *value, int min, int max, int step) {
  const rw_theme *t = rw_get_theme(ui);
  int before = *value, next = before;
  char text[32];
  int len = snprintf(text, sizeof(text), "%d", before);
  int text_w = rwi_text_w(ui, text, (size_t)len);
  rw_rect box;

  rw_push_id(ui, label);
  rw_row_begin(ui);
  rw_set_gap(ui, 4);
  if (rw_label_len(label) > 0u) {
    char visible[96];
    (void)snprintf(visible, sizeof(visible), "%.*s", (int)rw_label_len(label), label);
    rw_flex(ui, 1);
    rw_text_line(ui, t->text_dim, visible);
  }
  rw_disabled_begin(ui, before <= min);
  if (rw_icon_button(ui, "-", &rw_icon_minus))
    next = before - step;
  rw_disabled_end(ui);
  box = rw_layout(ui, rwi_maxi(text_w + 12, 48), rw_get_control_h(ui));
  rw_draw_panel(ui, box, t->control_radius, t->field, t->border);
  rwi_label(ui, box, (box.w - text_w) / 2, t->text, text);
  rw_disabled_begin(ui, before >= max);
  if (rw_icon_button(ui, "+", &rw_icon_plus))
    next = before + step;
  rw_disabled_end(ui);
  rw_row_end(ui);
  rw_pop_id(ui);

  *value = next == before ? before : rwi_clampi(next, min, max);
  return *value != before;
}
