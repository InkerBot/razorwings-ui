/* What a picture costs with the CPU and with the GPU: rw_bench_gpu [/dev/dri/renderD128]. Medians,
 * in microseconds, without running the view. The GPU works on its own, so it has two numbers: how
 * long the program is busy, and until the picture is finished. Build with optimization. */
#define _POSIX_C_SOURCE 200809L

#include "core/internal.h"
#include "gpu/display.h"

#include <razorwings/gl.h>
#include <razorwings/host.h>
#include <razorwings/widgets.h>

#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

void gallery_view(rw_ui *ui, void *user);
extern int gallery_state;

static int number; /* of the picture */

/* ---- Views ---- */

static void draw_scene(const rw_gl_frame *f, void *user) {
  void (*color)(float, float, float, float), (*clear)(unsigned);
  (void)user;
  *(void **)&color = f->function("glClearColor");
  *(void **)&clear = f->function("glClear");
  color(0.0f, (float)(number % 9) / 9.0f, 0.5f, 1.0f);
  clear(0x4000u);
}

static rw_gl scene = {.draw = draw_scene, .samples = 4};

static void scene_view(rw_ui *ui, void *user) { /* in the whole window */
  (void)user;
  rw_anchor(ui, RW_ALIGN_START, RW_ALIGN_START, 0, 0);
  rw_gl_show(ui, "scene", &scene, ui->px_w / ui->scale, ui->px_h / ui->scale, 0u);
}

/* 13 pixels to the side. */
static void blur(rw_canvas *out, const rw_canvas *below, rw_rect r, const void *data) {
  int x0, x1, b0, b1;
  (void)data;
  for (int y = r.y * out->scale; y < (r.y + r.h) * out->scale; ++y) {
    uint32_t *row = rw_canvas_row(out, y, &x0, &x1);
    const uint32_t *from = rw_canvas_row(below, y, &b0, &b1);
    for (int x = x0; row && from && x < x1; ++x) {
      uint32_t red = 0u, green = 0u, blue = 0u;
      for (int k = -6; k <= 6; ++k) {
        const uint32_t c = from[x + k < b0 ? b0 : x + k >= b1 ? b1 - 1 : x + k];
        red += c >> 16 & 255u;
        green += c >> 8 & 255u;
        blue += c & 255u;
      }
      row[x] = RW_RGB(red / 13u, green / 13u, blue / 13u);
    }
  }
}

static const rw_effect blur_effect = {.cpu = blur,
                                      .reach = 6,
                                      .shaders = {{"vec4 effect(vec2 at) {\n"
                                                   "  vec4 c = vec4(0.0);\n"
                                                   "  for (int k = -6; k <= 6; ++k)\n"
                                                   "    c += below(at + vec2(float(k), 0.0));\n"
                                                   "  return vec4((c / 13.0).rgb, 1.0);\n"
                                                   "}\n"}}};

static void blur_view(rw_ui *ui, void *user) {
  gallery_view(ui, user);
  rw_draw_effect(ui, (rw_rect){0, 0, 4000, 4000}, &blur_effect, NULL, 0u);
}

/* ---- What happens ---- */

static void hover(rw_ui *ui, int scale) {
  rw_ui_pointer_move(ui, 40 * scale, (number & 1 ? 60 : 250) * scale);
}

static void wheel(rw_ui *ui, int scale) {
  rw_ui_pointer_move(ui, 200 * scale, 500 * scale);
  rw_ui_wheel(ui, number / 20 % 2 ? 1.0f : -1.0f);
}

static void everything(rw_ui *ui, int scale) { /* another background */
  rw_theme t = rw_theme_dark;
  (void)scale;
  t.background ^= (uint32_t)(number & 1);
  rw_set_theme(ui, &t);
  rw_gl_changed(&scene);
}

/* ---- Measuring ---- */

static double now_us(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (double)t.tv_sec * 1e6 + (double)t.tv_nsec / 1e3;
}

static int by_value(const void *a, const void *b) {
  const double x = *(const double *)a, y = *(const double *)b;
  return (x > y) - (x < y);
}

static void measure(const char *name, rw_view_fn view, void (*act)(rw_ui *, int), int w, int h,
                    int scale, const rwi_native *native) {
  enum { WARM = 12, N = 81 };
  static double busy[N], finished[N];
  uint32_t *pixels = malloc((size_t)w * (size_t)h * sizeof(*pixels));
  printf("  %-16s", name);
  for (int gpu = 0; gpu < 2; ++gpu) {
    rw_ui *ui = rw_ui_create();
    rwi_display *display = NULL;
    void (*finish)(void) = NULL;
    uint64_t now = 1000u;
    rw_ui_set_viewport(ui, w, h, (float)scale);
    rw_ui_set_gpu(ui, gpu != 0);
    if (gpu) {
      if (!(display = rwi_display_open(ui, native))) {
        puts("  no GPU");
        rw_ui_destroy(ui);
        break;
      }
      for (int i = 0; i < RWI_TARGETS; ++i) {
        rwi_dmabuf m = {0};
        (void)rwi_display_export(display, i, w, h, &m);
        for (int k = 0; k < m.planes; ++k)
          close(m.fd[k]);
      }
    }
    for (int i = -WARM; i < N; ++i) {
      const rw_rect *dirty;
      double start;
      int count;
      ++number;
      now += 16u;
      act(ui, scale);
      rw_ui_update(ui, now, view, &gallery_state);
      if (display) { /* its context is current until a scene is drawn */
        start = now_us();
        if (!rwi_display_draw(display, (i + WARM) % RWI_TARGETS, &dirty, &count))
          printf("  lost\n");
        busy[i < 0 ? 0 : i] = now_us() - start;
        *(void **)&finish = rwi_gl_function("glFinish");
        finish();
      } else {
        start = now_us();
        rw_ui_repaint(ui, pixels, w, RW_PIXEL_BGRX, &dirty);
      }
      finished[i < 0 ? 0 : i] = now_us() - start;
    }
    qsort(busy, N, sizeof(double), by_value);
    qsort(finished, N, sizeof(double), by_value);
    if (display) {
      printf("   GPU: busy %8.0f, finished %8.0f\n", busy[N / 2], finished[N / 2]);
      rwi_display_close(display);
    } else {
      printf("   CPU %8.0f", finished[N / 2]);
    }
    rw_ui_destroy(ui);
  }
  free(pixels);
}

int main(int argc, char **argv) {
  static const int sizes[][3] = {{1280, 800, 1}, {1920, 1080, 1}, {3840, 2160, 2}};
  rwi_native native = {0};
  struct stat info;
  if (argc > 1 && stat(argv[1], &info) == 0)
    native.device = (uint64_t)info.st_rdev;
  gallery_state = 2;
  for (size_t i = 0u; i < sizeof(sizes) / sizeof(sizes[0]); ++i) {
    const int w = sizes[i][0], h = sizes[i][1], s = sizes[i][2];
    printf("%dx%d @%dx\n", w, h, s);
    measure("hover", gallery_view, hover, w, h, s, &native);
    measure("wheel", gallery_view, wheel, w, h, s, &native);
    measure("whole picture", gallery_view, everything, w, h, s, &native);
    measure("blurred", blur_view, everything, w, h, s, &native);
    measure("OpenGL scene", scene_view, everything, w, h, s, &native);
  }
  rw_gl_free(&scene);
  return 0;
}
