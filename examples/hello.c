/* The smallest useful application. */
#include <razorwings/razorwings.h>

static int clicks;

static void view(rw_ui *ui, void *user) {
  (void)user;
  rw_title(ui, "Hello, pixels");
  rw_textf(ui, "Clicked %d times", clicks);
  RW_ROW(ui) {
    if (rw_button_tone(ui, RW_TONE_ACCENT, "Click me"))
      ++clicks;
    if (rw_button(ui, "Reset"))
      clicks = 0;
  }
}

static const rw_app app = {.title = "Hello", .width = 360, .height = 160, .view = view};
RW_MAIN(app)
