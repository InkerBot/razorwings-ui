/* RazorWings-UI: animation.
 *
 * There is nothing to start or to stop. Ask for a value in every run of the view, and say where it
 * should be: when that changes, it gets there step by step, and the view runs once per picture
 * until it has arrived. Nothing runs while everything rests.
 *
 *   float x = rw_animate(ui, rw_make_id(ui, "panel"), open ? 0 : -200, 200);
 *   rw_offset(ui, (int)x, 0);
 *   RW_CARD(ui) { ... }
 *
 * A value that is not asked for in one run of the view starts from the beginning the next time. */
#ifndef RAZORWINGS_MOTION_H
#define RAZORWINGS_MOTION_H

#include <razorwings/component.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum rw_curve {
  RW_EASE_OUT = 0, /* fast at first: for what answers the user */
  RW_EASE_IN_OUT,
  RW_EASE_IN,
  RW_EASE_OUT_BACK, /* a little too far, and back */
  RW_LINEAR
} rw_curve;

typedef struct rw_motion {
  int ms;
  int delay; /* before it starts moving */
  rw_curve curve;
} rw_motion;

/* Follows `target`, which it has right from the start when used for the first time. The id only
 * has to be different from those of other values; it can be that of the widget. */
float rw_animate(rw_ui *ui, rw_id id, float target, int ms);
rw_color rw_animate_color(rw_ui *ui, rw_id id, rw_color target, int ms);
/* The same, but starts from `from`. This makes things appear and disappear:
 *   float level = rw_animate_ex(ui, id, 0, shown ? 1 : 0, (rw_motion){150});
 *   if (level > 0) RW_OPACITY(ui, level) { ... }  */
float rw_animate_ex(rw_ui *ui, rw_id id, float from, float target, rw_motion motion);
/* Keeps its speed when the target changes on the way, so it suits what follows the pointer. `ms` is
 * about how long it takes, `bounce` from 0 to 1 how far it swings. */
float rw_spring(rw_ui *ui, rw_id id, float target, int ms, float bounce);
/* Goes from 0 to 1 while the last widget is hovered, and back. */
float rw_hover_fade(rw_ui *ui);

/* For animations of your own, computed from rw_time_ms: runs the view again for the next picture.
 */
void rw_next_frame(rw_ui *ui);
/* Milliseconds since the last picture if the view asked for this one then, at most 100, otherwise
 * 0. Also 0 when the view runs again for the same picture, so it can simply be added up. */
int rw_frame_ms(const rw_ui *ui);
float rw_ease(rw_curve curve, float t);           /* `t` from 0 to 1 */
rw_color rw_mix(rw_color a, rw_color b, float t); /* including the opacity */

/* Off: everything is where it should be at once. For users who asked their system for less motion,
 * and for screenshots. */
void rw_set_motion(rw_ui *ui, bool on);
bool rw_get_motion(const rw_ui *ui);

/* ---- What can be animated ---- */

/* Moves the next widget or container; its surroundings stay as if it had not moved. */
void rw_offset(rw_ui *ui, int dx, int dy);

/* Everything until the matching end is translucent, each part for itself: what is covered shows
 * through. Can be nested. */
void rw_opacity_begin(rw_ui *ui, float opacity);
void rw_opacity_end(rw_ui *ui);
float rw_get_opacity(const rw_ui *ui); /* for rw_draw_custom, which has to apply it itself */

/* Column that unfolds and folds. Build the content and call the end function only if this returned
 * true, which it does until it is closed completely. */
bool rw_fold_begin(rw_ui *ui, bool open);
void rw_fold_end(rw_ui *ui);

#define RW_OPACITY(ui, opacity) RWI_SCOPE(rw_opacity_begin(ui, opacity), rw_opacity_end(ui))
#define RW_FOLD(ui, open) RWI_SCOPE_IF(rw_fold_begin(ui, open), rw_fold_end(ui))

#ifdef __cplusplus
}
#endif

#endif /* RAZORWINGS_MOTION_H */
