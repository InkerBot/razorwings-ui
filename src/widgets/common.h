/* Helpers shared by the built-in widgets. Like any custom component, widgets use only the public
 * component.h; nothing in this directory may include the core's internal.h. */
#ifndef RWI_WIDGETS_COMMON_H
#define RWI_WIDGETS_COMMON_H

#include <razorwings/drag.h>
#include <razorwings/motion.h>
#include <razorwings/widgets.h>

#define RWI_CONTROL_H 24
#define RWI_LABEL_H 20 /* line above a field */

static inline int rwi_mini(int a, int b) { return a < b ? a : b; }
static inline int rwi_maxi(int a, int b) { return a > b ? a : b; }
static inline int rwi_clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

/* Width of text in the current font. */
static inline int rwi_text_w(const rw_ui *ui, const char *text, size_t len) {
  return rw_text_width(rw_get_font(ui), text, len);
}

/* Colors of a neutral control in its current state; right after rw_interact. */
rw_swatch rwi_control_colors(rw_ui *ui, rw_interaction it);
rw_swatch rwi_mix(rw_swatch a, rw_swatch b, float t);

/* Reserves a full-width field with its label above; a hidden label takes no space. `note` is
 * right-aligned on the same line and may be NULL. */
rw_rect rwi_field(rw_ui *ui, const char *label, const char *note, int height);

/* Text centered vertically in `r`, starting `dx` from its left edge. */
void rwi_label(rw_ui *ui, rw_rect r, int dx, rw_color color, const char *label);

#endif /* RWI_WIDGETS_COMMON_H */
