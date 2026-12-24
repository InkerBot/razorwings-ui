/* RazorWings-UI: native window and event loop for Windows, Linux, macOS, iOS and Android.
 *
 *   static const rw_app app = {.title = "Hello", .width = 480, .height = 320, .view = view};
 *   RW_MAIN(app)
 *
 * RW_MAIN provides the entry point on every platform. On desktop systems you can also write your
 * own main() and call rw_app_run(). */
#ifndef RAZORWINGS_APP_H
#define RAZORWINGS_APP_H

#include <razorwings/ui.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct rw_app {
  const char *title;
  int width, height;         /* initial window size; 0 = 960x640 */
  int min_width, min_height; /* 0 = 320x240 */
  rw_view_fn view;
  void *user;            /* passed to every callback */
  const rw_theme *theme; /* NULL = rw_theme_dark */
  rw_font_desc font;     /* {0} = the built-in one, see font.h */
  const rw_image *icon;  /* see rw_set_icon; NULL = the one of the system */
  bool fullscreen;       /* to begin with */
  rw_view_fn on_start;   /* optional: before the first view */
  rw_view_fn on_stop;    /* optional: after the window has closed */
} rw_app;

/* Runs until the window is closed, and closes all others (window.h) with it. Returns 0, or nonzero
 * if no window could be opened. */
int rw_app_run(const rw_app *app);

#if defined(__ANDROID__)
/* Defined by RW_MAIN and called by the library's ANativeActivity_onCreate. */
const rw_app *rw_android_app(void);
#define RW_MAIN(app)                                                                               \
  const rw_app *rw_android_app(void) { return &(app); }
#else
#define RW_MAIN(app)                                                                               \
  int main(int argc, char **argv) {                                                                \
    (void)argc;                                                                                    \
    (void)argv;                                                                                    \
    return rw_app_run(&(app));                                                                     \
  }
#endif

#ifdef __cplusplus
}
#endif

#endif /* RAZORWINGS_APP_H */
