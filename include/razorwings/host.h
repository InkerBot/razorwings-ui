/* RazorWings-UI: embedding.
 *
 * app.h opens a native window for you. Use this header instead to run the UI inside your own
 * window, game engine or test: feed events, update, and paint when asked to.
 *
 *   rw_ui *ui = rw_ui_create();
 *   for (;;) {
 *     rw_ui_set_viewport(ui, width, height, dpi_scale);
 *     ... rw_ui_pointer_move / down / up, rw_ui_key, rw_ui_text ...
 *     if (rw_ui_update(ui, now_ms, view, user)) {
 *       const rw_rect *dirty;
 *       int n = rw_ui_repaint(ui, pixels, stride, RW_PIXEL_BGRX, &dirty);
 *       ... show the n rectangles of pixels ...
 *     }
 *     ... wait for the next event, at most rw_ui_wake_delay(ui, now_ms) ...
 *   }  */
#ifndef RAZORWINGS_HOST_H
#define RAZORWINGS_HOST_H

#include <razorwings/component.h>
#include <razorwings/window.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The library aborts when it runs out of memory; rw_ui_create never returns NULL. */
rw_ui *rw_ui_create(void);
void rw_ui_destroy(rw_ui *ui);

/* Sizes and positions in this header are physical pixels. */
void rw_ui_set_viewport(rw_ui *ui, int width, int height, float dpi_scale);
/* Safe area: status bar, notch, home indicator, on-screen keyboard. */
void rw_ui_set_insets(rw_ui *ui, int left, int top, int right, int bottom);

typedef struct rw_clipboard {
  void *ctx;
  bool (*write)(void *ctx, const char *text);
  char *(*read)(void *ctx); /* malloc'ed UTF-8 text or NULL */
} rw_clipboard;
/* Without this call, copy and paste work within the UI only. */
void rw_ui_set_clipboard(rw_ui *ui, rw_clipboard clipboard);

/* Whether the GPU may be used. The picture is the same without it.
 *
 * With app.h this is on, and the GPU does everything if there is one. It can be changed at any time
 * and is the same for all windows; in rw_app.on_start it comes before the first picture.
 *
 * If you paint into your own memory, only effects (rw_draw_effect) can use the GPU. Then it is off,
 * because it changes the current OpenGL context of the thread. */
void rw_ui_set_gpu(rw_ui *ui, bool on);
/* Whether the GPU paints the window now. */
bool rw_ui_uses_gpu(const rw_ui *ui);

/* Events are queued and handled in order by rw_ui_update. */
void rw_ui_pointer_move(rw_ui *ui, int x, int y);
void rw_ui_pointer_down(rw_ui *ui, int x, int y);
void rw_ui_touch_down(rw_ui *ui, int x, int y); /* the same with a finger, which scrolls */
void rw_ui_pointer_up(rw_ui *ui, int x, int y);
void rw_ui_pointer_cancel(rw_ui *ui); /* release without clicking */
void rw_ui_pointer_leave(rw_ui *ui);  /* the mouse left the window, or the finger was lifted */
void rw_ui_context_click(rw_ui *ui, int x, int y); /* a long press */
/* Any mouse button; the left one is the same as above. A widget that does not ask for the right one
 * gets a context click. */
void rw_ui_button_down(rw_ui *ui, rw_mouse_button button, int x, int y);
void rw_ui_button_up(rw_ui *ui, rw_mouse_button button, int x, int y);
void rw_ui_wheel(rw_ui *ui, float notches);   /* positive scrolls towards the top */
void rw_ui_scroll(rw_ui *ui, int delta_y);    /* precise; positive scrolls towards the bottom */
void rw_ui_wheel_x(rw_ui *ui, float notches); /* the same sideways, towards the left... */
void rw_ui_scroll_x(rw_ui *ui, int delta_x);  /* ...and the right */
void rw_ui_key(rw_ui *ui, int key, unsigned mods); /* pressed, or repeated */
/* For rw_key_held, besides rw_ui_key: a key goes down or up. When the window loses the keyboard,
 * call rw_ui_keys_up, because nobody will tell. */
void rw_ui_key_state(rw_ui *ui, int key, bool down);
void rw_ui_keys_up(rw_ui *ui);
/* Modifiers that are down; costs nothing if they are the same as before. */
void rw_ui_mods(rw_ui *ui, unsigned mods);
void rw_ui_text(rw_ui *ui, const char *utf8); /* typed text; control characters are ignored */

/* ---- Things that another program drags over the window; see drag.h ---- */

/* It is at this place now. `type` is RW_DRAG_FILES, RW_DRAG_TEXT or a name of your own. */
void rw_ui_drag_over(rw_ui *ui, const char *type, int x, int y);
void rw_ui_drag_leave(rw_ui *ui);
/* It was let go. Files are given as UTF-8 paths that end with 0 each, included in `size`. */
void rw_ui_drag_drop(rw_ui *ui, const char *type, int x, int y, const void *data, size_t size);
/* After an update: would it be taken at this place? */
bool rw_ui_drag_accepted(const rw_ui *ui);

/* ---- Input methods ---- */

/* Shows text that is still being composed at the text cursor. The next rw_ui_text replaces it, ""
 * gives it up. `cursor` is the byte offset of the cursor in it, -1 hides the cursor. */
void rw_ui_compose(rw_ui *ui, const char *utf8, int cursor);
/* Deletes bytes before and after the text cursor or selection. */
void rw_ui_erase(rw_ui *ui, int before, int after);
/* Moves the text cursor and the other end of the selection, both given in bytes from where the text
 * cursor is now. */
void rw_ui_select(rw_ui *ui, int anchor, int caret);
/* Changes when an input method has to start over, because another field has the focus or the text
 * cursor was moved while composing; 0 if there is nothing to type into. */
uint32_t rw_ui_text_session(const rw_ui *ui);
unsigned rw_ui_text_flags(const rw_ui *ui); /* RW_TEXT_INPUT with _LINES and _SECRET, or 0 */
bool rw_ui_wants_text(const rw_ui *ui);     /* show the on-screen keyboard */
rw_rect rw_ui_get_caret(const rw_ui *ui);   /* text cursor; empty if there is none */
/* Text around the cursor, up to about 1000 bytes in each direction, without the composition. "" if
 * the field does not tell. Valid until the next update. */
const char *rw_ui_get_surrounding(const rw_ui *ui, int *caret, int *anchor);

/* ---- The window; see window.h. All of this is optional ---- */

/* The user wants to close it. After the next update rw_ui_should_quit tells whether it may be. */
void rw_ui_request_close(rw_ui *ui);
/* What the view wants, to be looked at after an update. Title and icon are NULL if it has never
 * said anything. */
const char *rw_ui_get_title(const rw_ui *ui);
const rw_image *rw_ui_get_icon(const rw_ui *ui);
bool rw_ui_wants_fullscreen(const rw_ui *ui);
/* Tells how it is now. */
void rw_ui_set_fullscreen(rw_ui *ui, bool on);

/* The host can show file dialogs. rw_ui_file_request then returns one that the view wants, once, or
 * NULL. When it is over, tell what was chosen: names that end with 0 each, or size 0. */
void rw_ui_set_file_dialogs(rw_ui *ui, bool on);
const rw_file_opts *rw_ui_file_request(rw_ui *ui);
void rw_ui_files_chosen(rw_ui *ui, const char *paths, size_t size);

/* ---- Updating ---- */

/* Call after changing state the view depends on from outside the view. */
void rw_ui_invalidate(rw_ui *ui);

/* What rw_wake does: `wake` is called in any thread, and has to make the thread of the UI call
 * rw_ui_invalidate and rw_ui_update. Set it before other threads know the UI. */
void rw_ui_set_waker(rw_ui *ui, void (*wake)(void *ctx), void *ctx);

/* Handles queued events and runs the view as needed. Returns true if the picture changed. */
bool rw_ui_update(rw_ui *ui, uint64_t now_ms, rw_view_fn view, void *user);

/* ---- Painting; the buffer must match the viewport ---- */

/* Paints the whole picture. */
void rw_ui_paint(rw_ui *ui, uint32_t *pixels, int stride, rw_pixel_format format);
/* Brings a buffer up to date that still holds what was painted into it last: only the parts that
 * have changed since are painted. Returns how many there are and points `*dirty` to them; they do
 * not overlap and stay valid until the next call for this UI. A different buffer, stride or format
 * than last time is painted as a whole; if only the content was lost, use rw_ui_paint. */
int rw_ui_repaint(rw_ui *ui, uint32_t *pixels, int stride, rw_pixel_format format,
                  const rw_rect **dirty);
/* For systems with several buffers, or that want to know the damaged area before handing one out:
 * what rw_ui_repaint would paint, as rectangles or as one around them all, and painting just a part
 * of the picture. What has been painted, into whichever buffer, no longer counts as damaged. */
int rw_ui_damage_rects(rw_ui *ui, const rw_rect **dirty);
rw_rect rw_ui_damage(rw_ui *ui);
void rw_ui_paint_rect(rw_ui *ui, uint32_t *pixels, int stride, rw_pixel_format format,
                      rw_rect rect);

/* Milliseconds until rw_ui_update should be called again without events, -1 for never. */
int rw_ui_wake_delay(const rw_ui *ui, uint64_t now_ms);
rw_cursor rw_ui_get_cursor(const rw_ui *ui);
bool rw_ui_should_quit(const rw_ui *ui);

#ifdef __cplusplus
}
#endif

#endif /* RAZORWINGS_HOST_H */
