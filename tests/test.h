/* Minimal test harness, and a driver that plays the role of the window. */
#ifndef RW_TEST_H
#define RW_TEST_H

#include <razorwings/host.h>
#include <razorwings/motion.h>
#include <razorwings/widgets.h>

#include <string.h>

void test_check(bool ok, const char *file, int line, const char *what);
void test_check_int(long a, long b, const char *file, int line, const char *what);
void test_check_str(const char *a, const char *b, const char *file, int line, const char *what);
#define CHECK(c) test_check((c), __FILE__, __LINE__, #c)
#define CHECK_INT(a, b) test_check_int((long)(a), (long)(b), __FILE__, __LINE__, #a " == " #b)
#define CHECK_STR(a, b) test_check_str((a), (b), __FILE__, __LINE__, #a " == " #b)

/* Lines of the built-in font. */
#define RW_TEXT_H 16
#define RW_LINE_H 18

/* A font from a string that has the content of a file, together with the built-in one. */
rw_font *font_from(const char *file, size_t size);

typedef struct driver {
  rw_ui *ui;
  rw_view_fn view;
  void *user;
  uint64_t now;
} driver;

/* 400x300 window at scale 1, already showing the view. */
driver drive(rw_view_fn view, void *user);
void drive_end(driver *d);
bool update(driver *d);
void wait_ms(driver *d, int ms);
void settle(driver *d); /* until all animations have ended */
void move_to(driver *d, int x, int y);
void press(driver *d, int x, int y);
void release(driver *d, int x, int y);
void click(driver *d, rw_rect r); /* its center */
void key(driver *d, int key, unsigned mods);
void type(driver *d, const char *text); /* key and text events, like a real keyboard */

/* Random events, after each of which partial painting has to show the whole picture. `user` starts
 * with an int that is set to one of `pages` numbers. */
void test_fuzz(rw_view_fn view, void *user, int pages, unsigned seed, int steps);

void test_canvas(void);
void test_display(void);
void test_drag(void);
void test_edit(void);
void test_effect(void);
void test_effect_gpu(void);
void test_fields(void);
void test_font(void);
void test_ime(void);
void test_keyboard(void);
void test_layout(void);
void test_motion(void);
void test_paint(void);
void test_path(void);
void test_primitives(void);
void test_scroll(void);
void test_surface(void);
void test_surface_gl(void);
void test_text(void);
void test_ui(void);
void test_shape(void);
void test_widgets(void);
void test_window(void);
void test_board_0(void);
void test_board_1(void);
void test_board_2(void);
void test_board_3(void);
void test_board_4(void);
void test_board_5(void);
void test_drawing_0(void);
void test_drawing_1(void);
void test_drawing_2(void);
void test_drawing_3(void);
void test_drawing_4(void);
void test_drawing_5(void);
void test_drawing_6(void);
void test_drawing_7(void);
void test_drawing_8(void);
void test_drawing_9(void);
void test_drawing_10(void);
void test_drawing_11(void);
void test_drawing_12(void);
void test_drawing_13(void);
void test_drawing_14(void);
void test_drawing_15(void);
void test_gallery_0(void);
void test_gallery_1(void);
void test_gallery_2(void);
void test_gallery_3(void);
void test_inspector(void);
void test_workbench_0(void);
void test_workbench_1(void);
void test_workbench_2(void);
void test_workbench_3(void);

#endif /* RW_TEST_H */
