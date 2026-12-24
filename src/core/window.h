/* Between window.c and the native shells: windows that a view wants to have besides its own. */
#ifndef RWI_WINDOW_H
#define RWI_WINDOW_H

#include <razorwings/window.h>

typedef struct rwi_window {
  uint32_t number; /* never used again for another window */
  rw_id id;
  rw_window_opts opts; /* the title is our own copy */
  uint32_t pass;       /* in which it was asked for last */
  bool closed;         /* by the user; the view has yet to be told */
} rwi_window;

/* The shell can open them. Otherwise they are dialogs inside of the window. */
void rwi_ui_set_windows(rw_ui *ui, bool on);
/* All that are wanted now. Valid until the view runs again. */
int rwi_ui_windows(const rw_ui *ui, const rwi_window **at);
/* NULL if it is not wanted any more. */
const rwi_window *rwi_ui_window(const rw_ui *ui, uint32_t number);
void rwi_ui_window_closed(rw_ui *ui, uint32_t number);

/* The window has to wait for another one: it ignores the pointer and the keyboard. */
void rwi_ui_block(rw_ui *ui, bool on);
/* Changes when the view has run because of an event, which may matter to other windows. */
uint32_t rwi_ui_handled(const rw_ui *ui);

/* Whether it is allowed to use the GPU. */
bool rwi_ui_wants_gpu(const rw_ui *ui);

#endif /* RWI_WINDOW_H */
