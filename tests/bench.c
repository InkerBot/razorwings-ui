/* Timings of typical situations: rw_bench. Medians, in microseconds. "update" runs the view,
 * "paint" is what has to be painted afterwards. Build with optimization. */
#ifdef _WIN32
#include <windows.h>
#elif !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200112L
#endif

#include <razorwings/host.h>
#include <razorwings/widgets.h>

#include <stdio.h>
#include <stdlib.h>
#include <time.h>

void gallery_view(rw_ui *ui, void *user);
void workbench_view(rw_ui *ui, void *user);
extern int gallery_state, workbench_state;

static double now_us(void) {
#ifdef _WIN32
  LARGE_INTEGER count, per_second;
  QueryPerformanceCounter(&count);
  QueryPerformanceFrequency(&per_second);
  return (double)count.QuadPart * 1e6 / (double)per_second.QuadPart;
#else
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (double)ts.tv_sec * 1e6 + (double)ts.tv_nsec / 1e3;
#endif
}

typedef struct bench {
  rw_ui *ui;
  rw_view_fn view;
  void *user;
  uint32_t *pixels;
  int w;
  uint64_t now;
} bench;

static int by_value(const void *a, const void *b) {
  double x = *(const double *)a, y = *(const double *)b;
  return (x > y) - (x < y);
}

/* Median time of update and repaint after `act`. */
static void measure(bench *b, const char *name, void (*act)(bench *, int)) {
  enum { N = 301 };
  static double update[N], paint[N];
  for (int i = 0; i < N; ++i) {
    double t0, t1;
    const rw_rect *dirty;
    act(b, i);
    b->now += 16u;
    t0 = now_us();
    bool changed = rw_ui_update(b->ui, b->now, b->view, b->user);
    t1 = now_us();
    if (changed)
      rw_ui_repaint(b->ui, b->pixels, b->w, RW_PIXEL_BGRX, &dirty);
    update[i] = t1 - t0;
    paint[i] = now_us() - t1;
  }
  qsort(update, N, sizeof(double), by_value);
  qsort(paint, N, sizeof(double), by_value);
  printf("  %-22s update %8.1f us   paint %8.1f us\n", name, update[N / 2], paint[N / 2]);
}

static void act_idle(bench *b, int i) { (void)b, (void)i; }
static void act_view(bench *b, int i) { (void)i, rw_ui_invalidate(b->ui); }
static void act_hover(bench *b, int i) {
  int s = b->w > 2000 ? 2 : 1;
  rw_ui_pointer_move(b->ui, 40 * s, (i & 1 ? 60 : 250) * s);
}
static void act_wheel(bench *b, int i) {
  int s = b->w > 2000 ? 2 : 1;
  rw_ui_pointer_move(b->ui, 200 * s, 500 * s);
  rw_ui_wheel(b->ui, i / 20 % 2 ? 1.0f : -1.0f);
}
static void act_full(bench *b, int i) {
  (void)i;
  rw_ui_paint(b->ui, b->pixels, b->w, RW_PIXEL_BGRX);
}

/* 2000 rows of widgets, all of them built every time. */
static void stress_view(rw_ui *ui, void *user) {
  static bool on[2000];
  char text[64];
  (void)user;
  RW_SCROLL(ui, "all") {
    for (int i = 0; i < 2000; ++i) {
      rw_push_id_int(ui, i);
      RW_ROW(ui) {
        (void)snprintf(text, sizeof(text), "Row number %d with some text", i);
        rw_flex(ui, 1);
        rw_text(ui, text);
        rw_checkbox(ui, "Enabled", &on[i]);
        rw_button(ui, "Edit");
      }
      rw_pop_id(ui);
    }
  }
}

/* Long paragraphs: measuring and wrapping. */
static void prose_view(rw_ui *ui, void *user) {
  static char text[4096];
  (void)user;
  if (!text[0]) {
    for (size_t i = 0; i + 1 < sizeof(text); ++i)
      text[i] = i % 7 == 6 ? ' ' : (char)('a' + i % 26);
  }
  RW_SCROLL(ui, "prose") {
    for (int i = 0; i < 30; ++i)
      rw_text(ui, text);
  }
}

static void run(const char *title, rw_view_fn view, void *user, int w, int h, float scale) {
  bench b = {rw_ui_create(), view, user, malloc((size_t)w * (size_t)h * 4u), w, 1000u};
  const rw_rect *dirty;
  printf("%s, %dx%d @%gx\n", title, w, h, (double)scale);
  rw_ui_set_viewport(b.ui, w, h, scale);
  rw_ui_update(b.ui, b.now, b.view, b.user);
  rw_ui_repaint(b.ui, b.pixels, w, RW_PIXEL_BGRX, &dirty);
  measure(&b, "idle", act_idle);
  measure(&b, "view, no change", act_view);
  measure(&b, "hover", act_hover);
  measure(&b, "wheel", act_wheel);
  {
    enum { N = 101 };
    static double t[N];
    for (int i = 0; i < N; ++i) {
      double t0 = now_us();
      act_full(&b, i);
      t[i] = now_us() - t0;
    }
    qsort(t, N, sizeof(double), by_value);
    printf("  %-22s %-18s   paint %8.1f us\n", "whole picture", "", t[N / 2]);
  }
  rw_ui_destroy(b.ui);
  free(b.pixels);
}

int main(void) {
  static const char *const pages[] = {"gallery basics", "gallery forms", "gallery data"};
  for (int page = 0; page < 3; ++page) {
    gallery_state = page;
    run(pages[page], gallery_view, &gallery_state, 1280, 800, 1.0f);
  }
  workbench_state = 0;
  run("workbench", workbench_view, &workbench_state, 1280, 800, 1.0f);
  gallery_state = 2;
  run("gallery data", gallery_view, &gallery_state, 3840, 2160, 2.0f);
  run("2000 rows", stress_view, NULL, 1280, 800, 1.0f);
  run("120 KB of text", prose_view, NULL, 1280, 800, 1.0f);
  return 0;
}
