/* RazorWings-UI: the window that the view is in, more windows, and the file dialogs of the system.
 *
 * With app.h all of this works on Windows, Linux and macOS. On a phone, and where the UI is
 * embedded (host.h) and its host does not say otherwise, there is one window: others appear in it
 * as dialogs, and what does not exist there does nothing. */
#ifndef RAZORWINGS_WINDOW_H
#define RAZORWINGS_WINDOW_H

#include <razorwings/ui.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- This window ---- */

/* Costs nothing if it is the same as before, so the view can say it every time:
 *   rw_set_title(ui, doc->changed ? "* Notes" : "Notes");  */
void rw_set_title(rw_ui *ui, const char *title);
/* A square picture, best with 64 or more pixels a side. It is borrowed, like all images, and shown
 * again when its version changes. NULL = the one of the system. */
void rw_set_icon(rw_ui *ui, const rw_image *icon);

/* The window fills the screen, without a frame. The system can refuse, and the user can leave it by
 * other means: rw_is_fullscreen tells how it is. */
void rw_set_fullscreen(rw_ui *ui, bool on);
bool rw_is_fullscreen(const rw_ui *ui);

/* True once when the user wants to close the window. A window closes by itself unless its view asks
 * this. One that does has to call rw_quit when it is time:
 *   if (doc->changed && rw_close_requested(ui))
 *     doc->ask = true;
 *   RW_MODAL(ui, "Discard the changes?", &doc->ask) {
 *     if (rw_button(ui, "Discard")) rw_quit(ui);
 *   }  */
bool rw_close_requested(rw_ui *ui);

/* ---- More windows ---- */

typedef struct rw_window_opts {
  const char *title;
  int width, height;         /* at first; 0 = 480x360 */
  int min_width, min_height; /* 0 = 160x120 */
  bool modal;                /* the window that this view is in has to wait */
  const rw_image *icon;      /* NULL = the one of the window that this view is in */
  rw_view_fn view;
  void *user; /* passed to the view */
} rw_window_opts;

/* A window that exists for as long as the view calls this with *open; closing it sets *open to
 * false. It has an rw_ui of its own, but all windows run in the same thread and can share state:
 * after an event in one of them, the others run as well. It begins with the theme and the font of
 * this one, and follows when they change.
 *
 * Its view does not run any more once this is no longer called. So the place to free what a window
 * shows is the view that calls this.
 *
 *   rw_window(ui, "inspector", &g->inspecting,
 *             (rw_window_opts){.title = "Inspector", .view = inspector, .user = g});  */
void rw_window(rw_ui *ui, const char *id, bool *open, rw_window_opts opts);

/* ---- File dialogs ---- */

typedef enum rw_file_mode {
  RW_FILE_OPEN = 0,
  RW_FILE_OPEN_SEVERAL,
  RW_FILE_SAVE,  /* the system asks before a file is replaced; writing it is up to you */
  RW_FILE_FOLDER /* choose a folder */
} rw_file_mode;

typedef struct rw_file_opts {
  rw_file_mode mode;
  const char *title;  /* NULL = what the system says */
  const char *folder; /* to begin in, NULL = up to the system */
  const char *name;   /* suggested for RW_FILE_SAVE */
  /* Names and their extensions in turn: "Pictures|png jpg|Everything|*". NULL = everything */
  const char *types;
} rw_file_opts;

/* Opens a dialog and returns at once. The answer comes later, to rw_chosen_file with the same id,
 * which means the same everywhere in the view. Returns false if there are no such dialogs, or if
 * one is open already.
 *
 *   if (rw_button(ui, "Open...")) rw_file_dialog(ui, "open", (rw_file_opts){0});
 *   for (const char *f = NULL; (f = rw_chosen_file(ui, "open", f)) != NULL;) load(f);  */
bool rw_file_dialog(rw_ui *ui, const char *id, rw_file_opts opts);
/* The files that have just been chosen, one after the other, as UTF-8 paths; NULL after the last
 * one. Nothing if the dialog was cancelled. */
const char *rw_chosen_file(rw_ui *ui, const char *id, const char *previous);

#ifdef __cplusplus
}
#endif

#endif /* RAZORWINGS_WINDOW_H */
