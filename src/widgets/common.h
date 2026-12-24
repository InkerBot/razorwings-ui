/* Helpers shared by the built-in widgets. Like any custom component, widgets use only the public
 * component.h; nothing in this directory may include the core's internal.h. */
#ifndef RWI_WIDGETS_COMMON_H
#define RWI_WIDGETS_COMMON_H

#include <razorwings/drag.h>
#include <razorwings/motion.h>
#include <razorwings/widgets.h>

/* Height of the label above a field, with the space below it. */
static inline int rwi_label_h(const rw_ui *ui) { return rw_get_line_h(ui) + 2; }
/* Rows of popups, and what is as high as they are. */
static inline int rwi_row_h(const rw_ui *ui) { return rw_get_control_h(ui) - 2; }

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
 * right-aligned on the same line and may be NULL. If the field is not filled in correctly, that is
 * shown below, and `*wrong` becomes true. */
rw_rect rwi_field(rw_ui *ui, rw_id id, const char *label, const char *note, int height,
                  bool *wrong);
/* The line below a wrong field, starting at `y`. */
void rwi_error(rw_ui *ui, int x, int y, int w, const char *message);
/* Border of a field for text. */
rw_color rwi_field_border(const rw_ui *ui, rw_id id, bool wrong);

/* Without regard to case. rwi_find returns where `part` begins, or -1, and how long it is there. */
bool rwi_begins_with(const char *text, const char *part);
int rwi_find(const char *text, size_t len, const char *part, int *matched);

/* A line of a popup for one of several values. True if it has been chosen. `fits`: the popup
 * becomes as wide as the label; that does not go well with rw_list. */
bool rwi_choice(rw_ui *ui, const char *label, bool current, bool fits);
/* The frame of a field that opens a popup, with an arrow at its end. */
void rwi_drop_down_frame(rw_ui *ui, rw_rect r, rw_swatch colors, bool open);

/* Text centered vertically in `r`, starting `dx` from its left edge. */
void rwi_label(rw_ui *ui, rw_rect r, int dx, rw_color color, const char *label);

#endif /* RWI_WIDGETS_COMMON_H */
