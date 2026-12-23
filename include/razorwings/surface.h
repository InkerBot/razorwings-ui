/* RazorWings-UI: pictures made by something else, such as a browser without a window, a video
 * decoder or an emulator. For OpenGL see gl.h.
 *
 *   static rw_surface page;
 *
 *   rw_interaction it = rw_surface_show(ui, "page", &page, RW_FILL, 400, RW_FOCUSABLE | RW_WHEEL);
 *   rw_rect r = rw_last_rect(ui);
 *   if (it.wheel_y) browser_scroll(it.mouse_x - r.x, it.mouse_y - r.y, it.wheel_y);
 *
 *   // when the browser has painted
 *   rw_surface_copy(&page, w, h, pixels, w, changed);
 *   rw_wake(ui);
 *
 * Everything here belongs to the thread of the UI. If the other side has a thread of its own, let
 * it paint into its own memory, protect that with a lock, and call rw_wake; the view then takes the
 * lock and copies. */
#ifndef RAZORWINGS_SURFACE_H
#define RAZORWINGS_SURFACE_H

#include <razorwings/component.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct rw_surface { /* starts as {0} */
  uint32_t *pixels;         /* w * h of them, 0xAARRGGBB, not premultiplied, from the top left */
  int w, h;
  uint64_t *versions; /* private */
} rw_surface;

/* Only what has changed is painted again, in steps of about 64 pixels. Changes made outside of the
 * view need a rw_wake, those made in it after the surface was shown a rw_again. */
void rw_surface_copy(rw_surface *s, int w, int h, const uint32_t *pixels, int stride,
                     rw_rect changed);
/* The same in two steps, for writing to `pixels` directly. Another size than before makes all of
 * them transparent. */
void rw_surface_resize(rw_surface *s, int w, int h);
void rw_surface_changed(rw_surface *s, rw_rect changed);
/* When it is no longer shown, for example in rw_app.on_stop. */
void rw_surface_free(rw_surface *s);

/* Stretched over `r`; sharp if it has rw_get_scale times the size of that. */
void rw_draw_surface(rw_ui *ui, rw_rect r, const rw_surface *s);

/* A widget with nothing but the surface in it; `w` and `h` as for rw_layout, `flags` as for
 * rw_interact. To pass on all input, use RW_FOCUSABLE | RW_DRAGGABLE | RW_WHEEL | RW_ANY_BUTTON |
 * RW_ALL_KEYS, and RW_TEXT_INPUT while there is something to type into. Then look at the result,
 * and while it is `focused`, at rw_take_any_key, rw_take_released_key and rw_take_text. */
rw_interaction rw_surface_show(rw_ui *ui, const char *id, const rw_surface *s, int w, int h,
                               unsigned flags);

#ifdef __cplusplus
}
#endif

#endif /* RAZORWINGS_SURFACE_H */
