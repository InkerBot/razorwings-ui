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
#include <razorwings/window.h>

#define RWI_SHELL_KEYS 16

struct rwi_shell;

/* What the system does for the windows, with the structure of the shell for each, which begins with
 * a rwi_shell. */
typedef struct rwi_platform {
  /* Opens a window for a view: calls rwi_shell_start with `app` and `owner`. NULL if that fails. As
   * a whole NULL if there can be only one window. */
  struct rwi_shell *(*open)(void *ctx, const rw_app *app, struct rwi_shell *owner, bool modal);
  /* Closes one that was opened like this, and calls rwi_shell_stop. */
  void (*close)(void *ctx, struct rwi_shell *s);
  /* All of these are optional. */
  void (*set_title)(void *ctx, struct rwi_shell *s, const char *title);
  void (*set_icon)(void *ctx, struct rwi_shell *s, const rw_image *icon);
  void (*set_fullscreen)(void *ctx, struct rwi_shell *s, bool on);
  void (*set_enabled)(void *ctx, struct rwi_shell *s, bool on); /* a modal window opens, closes */
  /* The view has to run soon, though there was no event. For shells that do not look at
   * rwi_shell_delay of each window all the time. */
  void (*refresh)(void *ctx, struct rwi_shell *s);
  /* Shows a file dialog. The answer goes to rw_ui_files_chosen, even if there is none. */
  void (*ask_files)(void *ctx, struct rwi_shell *s, const rw_file_opts *opts);
} rwi_platform;

typedef struct rwi_shell {
  rw_app app; /* with defaults filled in */
  rw_ui *ui;
  rw_font *font; /* NULL: it has the one of its owner */
  const rwi_platform *platform;
  void *ctx;

  /* All windows are in a list, which begins with the main one. */
  struct rwi_shell *next, *owner; /* owner: the one whose view wants this one */
  uint32_t number;                /* what it is called there; 0 = the main window */
  uint32_t handled;               /* events that the others know about */
  bool modal, blocked;
  bool fullscreen; /* what the system was asked for last */
  char *title;     /* that it shows */
  const uint32_t *icon;
  uint32_t icon_version;
  rw_theme owner_theme; /* when we last looked */
  const rw_font *owner_font;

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
  bool gpu_wanted;             /* what rw_ui_set_gpu said when we last looked */
  int gpu_losses;              /* how often it has stopped working */
  uint64_t updated_at;
  uint64_t gpu_retry_at; /* 0 = never */
} rwi_shell;

/* `platform` gets `ctx`. `wake` is called in any thread, even before this returns. It has to make
 * the thread of the UI call rwi_shell_wake and rwi_shell_update. `owner` is NULL for the main
 * window. */
void rwi_shell_start(rwi_shell *s, const rw_app *app, rwi_shell *owner,
                     const rwi_platform *platform, void *ctx, void (*wake)(void *ctx),
                     void *wake_ctx);
/* The main window takes all others with it. */
void rwi_shell_stop(rwi_shell *s);
/* Every window has to run: somebody has called rw_wake. */
void rwi_shell_wake(rwi_shell *any);

/* Does what the views want: opens and closes windows, changes titles and so on. Call it for the
 * main window after updates, in the main loop and not while a window handles an event, because that
 * window may be gone afterwards. Returns false when the app ends. */
bool rwi_shell_sync(rwi_shell *main_window);
/* The window fills the screen now, or not any more. */
void rwi_shell_fullscreen(rwi_shell *s, bool on);
/* A picture for a system that wants to have it in a certain size: `size` * `size` pixels. */
void rwi_shell_scale_icon(const rw_image *icon, uint32_t *pixels, int size);
/* Takes the types of rw_file_opts apart. Returns what follows, or NULL if this was the last one.
 * `name` and `extensions` (separated by spaces) are cut off if they are too long. */
const char *rwi_shell_next_type(const char *types, char name[128], char extensions[256]);

/* Its view, or that of a window that led to it, is not wanted any more. It will be closed, and must
 * neither run nor be painted: what it shows may be gone already. */
bool rwi_shell_is_over(const rwi_shell *s);
/* Runs the view; true if the picture has changed. */
bool rwi_shell_update(rwi_shell *s, uint64_t now_ms);
/* Milliseconds until the next update without events, -1 for never. */
int rwi_shell_delay(const rwi_shell *s, uint64_t now_ms);

/* Brings the buffer up to date. Returns the number of rectangles that have to be shown again. */
int rwi_shell_repaint(rwi_shell *s, int width, int height, rw_pixel_format format,
                      const rw_rect **dirty);

/* Lets the GPU paint and show the window if it can. True if it does. */
struct rwi_native;
bool rwi_shell_use_gpu(rwi_shell *s, const struct rwi_native *native);
/* Paints what has changed and shows it, or puts it into a target. After false the GPU is not used
 * for now, and everything has to be painted again. It gets a second chance, but no third one. */
bool rwi_shell_show(rwi_shell *s, int target, const rw_rect **dirty, int *count);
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
