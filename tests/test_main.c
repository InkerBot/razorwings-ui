#include "test.h"

#include <stdio.h>

static int checks, failures;

void test_check(bool ok, const char *file, int line, const char *what) {
  ++checks;
  if (!ok) {
    ++failures;
    fprintf(stderr, "%s:%d: failed: %s\n", file, line, what);
  }
}

void test_check_int(long a, long b, const char *file, int line, const char *what) {
  test_check(a == b, file, line, what);
  if (a != b)
    fprintf(stderr, "    %ld != %ld\n", a, b);
}

void test_check_str(const char *a, const char *b, const char *file, int line, const char *what) {
  test_check(strcmp(a, b) == 0, file, line, what);
  if (strcmp(a, b) != 0)
    fprintf(stderr, "    \"%s\" != \"%s\"\n", a, b);
}

/* ---- Driver ---- */

bool update(driver *d) { return rw_ui_update(d->ui, d->now, d->view, d->user); }

rw_font *font_from(const char *file, size_t size) {
  const rw_font_data data = {file, size, NULL};
  return rw_font_create(&(rw_font_desc){.data = &data, .no_system_fonts = true});
}

driver drive(rw_view_fn view, void *user) {
  driver d = {rw_ui_create(), view, user, 10000u};
  rw_ui_set_viewport(d.ui, 400, 300, 1.0f);
  update(&d);
  return d;
}

void drive_end(driver *d) { rw_ui_destroy(d->ui); }

void wait_ms(driver *d, int ms) {
  d->now += (uint64_t)ms;
  update(d);
}

void settle(driver *d) {
  for (int i = 0; i < 500; ++i) {
    int delay = rw_ui_wake_delay(d->ui, d->now);
    if (delay < 0 || delay > 16)
      break;
    wait_ms(d, 16);
  }
}

void move_to(driver *d, int x, int y) {
  rw_ui_pointer_move(d->ui, x, y);
  update(d);
}

void press(driver *d, int x, int y) {
  rw_ui_pointer_down(d->ui, x, y);
  update(d);
}

void release(driver *d, int x, int y) {
  rw_ui_pointer_up(d->ui, x, y);
  update(d);
}

void click(driver *d, rw_rect r) {
  int x = r.x + r.w / 2, y = r.y + r.h / 2;
  d->now += 1000u; /* never a double click */
  move_to(d, x, y);
  press(d, x, y);
  release(d, x, y);
}

void key(driver *d, int k, unsigned mods) {
  rw_ui_key(d->ui, k, mods);
  update(d);
}

void type(driver *d, const char *text) {
  for (const char *p = text, *end = text + strlen(text); p < end;) {
    const char *start = p;
    char one[8] = {0};
    uint32_t cp = rw_utf8_next(&p, end);
    memcpy(one, start, (size_t)(p - start));
    if (cp < 128u)
      rw_ui_key(d->ui, (int)cp, 0u);
    rw_ui_text(d->ui, one);
  }
  update(d);
}

/* ---- All tests, or only those named on the command line ---- */

static const struct {
  const char *name;
  void (*run)(void);
} suites[] = {{"canvas", test_canvas},
              {"display", test_display},
              {"drag", test_drag},
              {"edit", test_edit},
              {"effect", test_effect},
              {"effect_gpu", test_effect_gpu},
              {"fields", test_fields},
              {"font", test_font},
              {"ime", test_ime},
              {"keyboard", test_keyboard},
              {"layout", test_layout},
              {"motion", test_motion},
              {"paint", test_paint},
              {"path", test_path},
              {"primitives", test_primitives},
              {"scroll", test_scroll},
              {"surface", test_surface},
              {"surface_gl", test_surface_gl},
              {"text", test_text},
              {"ui", test_ui},
              {"shape", test_shape},
              {"widgets", test_widgets},
              {"window", test_window},
              {"board_0", test_board_0},
              {"board_1", test_board_1},
              {"board_2", test_board_2},
              {"board_3", test_board_3},
              {"board_4", test_board_4},
              {"board_5", test_board_5},
              {"drawing_0", test_drawing_0},
              {"drawing_1", test_drawing_1},
              {"drawing_2", test_drawing_2},
              {"drawing_3", test_drawing_3},
              {"drawing_4", test_drawing_4},
              {"drawing_5", test_drawing_5},
              {"drawing_6", test_drawing_6},
              {"drawing_7", test_drawing_7},
              {"drawing_8", test_drawing_8},
              {"drawing_9", test_drawing_9},
              {"drawing_10", test_drawing_10},
              {"drawing_11", test_drawing_11},
              {"drawing_12", test_drawing_12},
              {"drawing_13", test_drawing_13},
              {"drawing_14", test_drawing_14},
              {"drawing_15", test_drawing_15},
              {"gallery_0", test_gallery_0},
              {"gallery_1", test_gallery_1},
              {"gallery_2", test_gallery_2},
              {"gallery_3", test_gallery_3},
              {"inspector", test_inspector},
              {"workbench_0", test_workbench_0},
              {"workbench_1", test_workbench_1},
              {"workbench_2", test_workbench_2},
              {"workbench_3", test_workbench_3}};

int main(int argc, char **argv) {
  for (size_t i = 0u; i < sizeof(suites) / sizeof(suites[0]); ++i) {
    bool wanted = argc < 2;
    for (int k = 1; k < argc; ++k)
      wanted = wanted || strcmp(argv[k], suites[i].name) == 0;
    if (wanted)
      suites[i].run();
  }
  printf("%d checks, %d failed\n", checks, failures);
  return failures || checks == 0 ? 1 : 0;
}
