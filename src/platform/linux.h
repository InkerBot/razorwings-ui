/* What the two shells for Linux have in common. */
#ifndef RWI_LINUX_H
#define RWI_LINUX_H

#include "shell.h"

/* Both run the application and return its exit code, or RWI_NO_DISPLAY if there is no such display.
 * In that case no callback of the application has been called. */
#define RWI_NO_DISPLAY (-1)
int rwi_run_wayland(const rw_app *app);
int rwi_run_x11(const rw_app *app);

uint64_t rwi_now_ms(void);
/* RW_UI_SCALE, or 0 if it is not set. */
float rwi_scale_from_env(void);
/* X11 key symbols, which xkbcommon uses as well, to RW_KEY_*. */
int rwi_key_of_symbol(unsigned long symbol);

/* Lets other threads end a poll: rwi_wake is for rwi_shell_start, with a pointer to the descriptor,
 * and rwi_woken takes note of it. */
int rwi_wake_open(void);
void rwi_wake(void *fd);
bool rwi_woken(int fd);

/* The clipboard belongs to a window and dies with it. If there is a clipboard tool, it takes over.
 */
void rwi_hand_over_clipboard(const char *text);
/* Turns the content of a text/uri-list into file names for rw_ui_drag_drop, in place. Returns the
 * number of bytes; what is not a file is left out. */
size_t rwi_files_of_uris(char *text);
/* Writes to a pipe. The reader may be slow, or gone. */
void rwi_write_all(int fd, const char *text, size_t len);

#endif /* RWI_LINUX_H */
