/* What all native shells have in common. A shell only translates events, shows pixels, and
 * provides a timer and the clipboard.
 *
 * The picture is kept in a buffer, so that only what has changed is painted and shown, and nothing
 * at all is painted when the system merely wants to have a part of the window again. */
#ifndef RWI_SHELL_H
#define RWI_SHELL_H

#include <razorwings/app.h>
#include <razorwings/drag.h>
#include <razorwings/host.h>
#include <razorwings/motion.h>

#define RWI_SHELL_KEYS 16

typedef struct rwi_shell {
  rw_app app; /* with defaults filled in */
  rw_ui *ui;
  uint32_t *pixels; /* width * height, NULL before the first paint */
  int width, height;
  size_t capacity;
  uint64_t touched_at; /* when a finger was put down that may turn out to rest; 0 = none */
  int touch_x, touch_y, touch_slop;
  struct {
    uint32_t code; /* of the system */
    int key;
  } keys[RWI_SHELL_KEYS]; /* that are down; key RW_KEY_NONE = free */
  struct rwi_display *display; /* while the GPU shows the window; see src/gpu/display.h */
  bool no_gpu;                 /* it cannot */
} rwi_shell;

/* `wake` is called in any thread, even before this returns. It has to make the thread of the UI
 * call rw_ui_invalidate and rwi_shell_update. */
void rwi_shell_start(rwi_shell *s, const rw_app *app, void (*wake)(void *ctx), void *ctx);
void rwi_shell_stop(rwi_shell *s);

/* Runs the view; true if the picture has changed. */
bool rwi_shell_update(rwi_shell *s, uint64_t now_ms);
/* Milliseconds until the next update without events, -1 for never. */
int rwi_shell_delay(const rwi_shell *s, uint64_t now_ms);

/* Brings the buffer up to date. Returns the number of rectangles that have to be shown again. */
int rwi_shell_repaint(rwi_shell *s, int width, int height, rw_pixel_format format,
                      const rw_rect **dirty);

/* Lets the GPU show the window if there are OpenGL scenes and it can. True if it does. */
struct rwi_native;
bool rwi_shell_use_gpu(rwi_shell *s, const struct rwi_native *native);
/* Does what rwi_shell_repaint does and shows the result, or puts it into a target. After false the
 * GPU is not used any more, and everything has to be painted again. */
bool rwi_shell_show(rwi_shell *s, int target, int width, int height);
/* Closes the display and does not open it again, unless no_gpu is set back. */
void rwi_shell_lose_gpu(rwi_shell *s);

/* The text cursor and what is below it: candidates of an input method must not cover this. Empty if
 * there is nothing to type into. */
rw_rect rwi_shell_caret(const rwi_shell *s);

/* Keys that are held, besides rw_ui_key. The system's code tells them apart when they go up: what
 * they mean may have changed by then, with Shift or the layout. */
void rwi_shell_key_down(rwi_shell *s, uint32_t code, int key);
void rwi_shell_key_up(rwi_shell *s, uint32_t code);
void rwi_shell_keys_up(rwi_shell *s); /* the window has lost the keyboard */

/* Fingers. One that rests on the screen is a right click. */
void rwi_shell_touch_down(rwi_shell *s, int x, int y, float dpi_scale, uint64_t now_ms);
void rwi_shell_touch_move(rwi_shell *s, int x, int y);
void rwi_shell_touch_up(rwi_shell *s, int x, int y);
void rwi_shell_touch_cancel(rwi_shell *s);

#endif /* RWI_SHELL_H */
