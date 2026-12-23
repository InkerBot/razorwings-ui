/* Shapes, gradients, access to pixels, and drawing functions of the application. */
#include "test.h"

#include <razorwings/component.h>

#include <stdlib.h>

enum { W = 96, H = 64 };
static uint32_t px[W * H], other[W * H];

static rw_canvas canvas(int scale) {
  rw_canvas cv = rw_canvas_make(px, W, H, W, scale, RW_PIXEL_BGRX);
  memset(px, 0, sizeof(px));
  return cv;
}

static int at(int x, int y) { return (int)(px[y * W + x] & 255u); }

/* Covered pixels, given that white was painted on black. */
static double area(void) {
  double sum = 0.0;
  for (int i = 0; i < W * H; ++i)
    sum += (px[i] & 255u) / 255.0;
  return sum;
}

#define CHECK_NEAR(a, b, tolerance) CHECK((a) > (b) - (tolerance) && (a) < (b) + (tolerance))

static const rw_brush white = {.color = RW_RGB(255, 255, 255)};

static void test_fill(void) {
  rw_path p = {0};
  rw_canvas cv = canvas(1);

  rw_canvas_fill(&cv, &p, white); /* nothing */
  rw_path_rect(&p, 3.0f, 4.0f, 5.0f, 6.0f);
  rw_canvas_fill(&cv, &p, white);
  CHECK_INT(at(2, 4), 0);
  CHECK_INT(at(3, 4), 255);
  CHECK_INT(at(7, 9), 255);
  CHECK_INT(at(8, 9), 0);
  CHECK_INT(at(7, 10), 0);
  CHECK_NEAR(area(), 30.0, 0.001);

  rw_path_clear(&p);
  cv = canvas(1);
  rw_path_rect(&p, 10.5f, 10.25f, 4.0f, 2.0f);
  rw_canvas_fill(&cv, &p, white);
  CHECK_NEAR(at(10, 11), 127, 3);
  CHECK_NEAR(at(12, 10), 191, 3);
  CHECK_NEAR(at(12, 12), 64, 3);
  CHECK_NEAR(area(), 8.0, 0.1);

  /* The same circle at different scales, and partly outside. */
  for (int scale = 1; scale <= 3; ++scale) {
    cv = canvas(scale);
    rw_path_clear(&p);
    rw_path_ellipse(&p, 15.0f, 10.0f, 9.0f, 9.0f);
    rw_canvas_fill(&cv, &p, white);
    CHECK_NEAR(area() / (scale * scale), 3.14159 * 81.0, 1.0);
  }
  rw_path_clear(&p);
  cv = canvas(1);
  rw_path_ellipse(&p, 0.0f, 0.0f, 20.0f, 20.0f);
  rw_canvas_fill(&cv, &p, white);
  CHECK_NEAR(area(), 3.14159 * 100.0, 1.0);

  /* Nested shapes. */
  for (int hole = 0; hole < 2; ++hole) {
    rw_path_clear(&p);
    cv = canvas(1);
    p.even_odd = hole != 0;
    rw_path_rect(&p, 10.0f, 10.0f, 20.0f, 20.0f);
    rw_path_rect(&p, 15.0f, 15.0f, 10.0f, 10.0f);
    rw_canvas_fill(&cv, &p, white);
    CHECK_NEAR(area(), hole ? 300.0 : 400.0, 0.001);
    CHECK(rw_path_contains(&p, 20.0f, 20.0f) == !hole);
    CHECK(rw_path_contains(&p, 11.0f, 20.0f) && !rw_path_contains(&p, 9.0f, 20.0f));
  }
  p.even_odd = false;

  /* A slice of a circle. */
  rw_path_clear(&p);
  cv = canvas(1);
  rw_path_move(&p, 30.0f, 30.0f);
  rw_path_arc(&p, 30.0f, 30.0f, 20.0f, 0.0f, 90.0f);
  rw_path_close(&p);
  rw_canvas_fill(&cv, &p, white);
  CHECK_NEAR(area(), 3.14159 * 100.0, 1.0);
  CHECK(at(35, 35) == 255 && at(25, 35) == 0 && at(35, 25) == 0);
  CHECK_INT(rw_path_bounds(&p, 0.0f).x, 30);

  /* Coordinates that make no sense must not do any harm. */
  rw_path_clear(&p);
  {
    float zero = 0.0f, nan = zero / zero, huge = 1e30f;
    rw_path_move(&p, nan, huge);
    rw_path_cubic(&p, huge, -huge, nan, nan, 5.0f, huge);
    rw_path_arc(&p, huge, nan, huge, nan, huge);
    rw_path_arc(&p, 5.0f, 5.0f, 3.0f, 0.0f, huge * huge);
    rw_path_quad(&p, huge * huge, 0.0f, 1.0f, 1.0f);
    rw_path_line(&p, -huge, -huge);
    rw_path_ellipse(&p, 10.0f, 10.0f, huge, -5.0f);
    rw_path_rrect(&p, 0.0f, 0.0f, -4.0f, 8.0f, 100.0f);
    rw_canvas_fill(&cv, &p, white);
    rw_canvas_stroke(&cv, &p, (rw_pen){.width = 3.0f, .dash = 1.0f, .gap = 1.0f}, white);
    rw_canvas_stroke(&cv, &p, (rw_pen){.width = huge}, white);
    rw_canvas_stroke(&cv, &p, (rw_pen){.width = nan}, white);
  }
  rw_path_free(&p);
}

static void test_crisp(void) {
  rw_path p = {.crisp = true};
  rw_canvas cv = canvas(2);
  int wrong = 0;
  rw_path_ellipse(&p, 20.0f, 15.0f, 13.3f, 11.2f);
  rw_path_quad(&p, 45.0f, 0.0f, 40.0f, 30.0f);
  rw_canvas_fill(&cv, &p, white);
  for (int y = 0; y < H; ++y) {
    for (int x = 0; x < W; ++x) {
      bool inside = rw_path_contains(&p, (float)(x / 2) + 0.5f, (float)(y / 2) + 0.5f);
      wrong += at(x, y) != (inside ? 255 : 0);
    }
  }
  CHECK_INT(wrong, 0);
  rw_path_free(&p);
}

static void test_stroke(void) {
  rw_path p = {0};
  rw_canvas cv = canvas(1);
  rw_brush half = rw_solid(RW_RGBA(255, 255, 255, 128));
  int most = 0;

  rw_path_move(&p, 5.0f, 10.5f);
  rw_path_line(&p, 45.0f, 10.5f);
  rw_canvas_stroke(&cv, &p, (rw_pen){.width = 1.0f}, white);
  CHECK(at(5, 10) == 255 && at(44, 10) == 255 && at(45, 10) == 0 && at(4, 10) == 0);
  CHECK_NEAR(area(), 40.0, 0.001);
  cv = canvas(1);
  rw_canvas_stroke(&cv, &p, (rw_pen){.width = 6.0f, .round = true}, white);
  CHECK_NEAR(area(), 240.0 + 3.14159 * 9.0, 1.0);
  cv = canvas(1);
  rw_canvas_stroke(&cv, &p, (rw_pen){.width = 2.0f, .dash = 6.0f, .gap = 4.0f}, white);
  CHECK_NEAR(area(), 48.0, 0.5);
  CHECK(at(10, 10) == 255 && at(12, 10) == 0 && at(15, 10) == 255);

  /* A ring, and a line that crosses itself: nowhere is it painted twice. */
  rw_path_clear(&p);
  cv = canvas(1);
  rw_path_ellipse(&p, 40.0f, 30.0f, 20.0f, 20.0f);
  rw_canvas_stroke(&cv, &p, (rw_pen){.width = 4.0f}, white);
  CHECK_NEAR(area(), 2.0 * 3.14159 * 20.0 * 4.0, 2.0);
  CHECK_INT(at(40, 30), 0);
  rw_path_move(&p, 10.0f, 10.0f);
  rw_path_line(&p, 80.0f, 50.0f);
  rw_path_line(&p, 80.0f, 10.0f);
  rw_path_line(&p, 10.0f, 50.0f);
  rw_path_close(&p);
  cv = canvas(1);
  rw_canvas_stroke(&cv, &p, (rw_pen){.width = 5.0f}, half);
  for (int i = 0; i < W * H; ++i)
    most = (int)(px[i] & 255u) > most ? (int)(px[i] & 255u) : most;
  CHECK_NEAR(most, 128, 3);
  rw_path_free(&p);
}

static void test_brushes(void) {
  rw_path p = {0};
  rw_canvas cv = canvas(1);
  rw_path_rect(&p, 0.0f, 0.0f, W, H);
  rw_canvas_fill(&cv, &p, rw_linear(10, 0, RW_RGB(0, 0, 0), 74, 0, RW_RGB(255, 255, 255)));
  CHECK_INT(at(0, 5), 0);
  CHECK_NEAR(at(42, 5), 128, 4);
  CHECK_INT(at(80, 40), 255);
  for (int x = 1; x < W; ++x)
    CHECK(at(x, 20) >= at(x - 1, 20) && at(x, 20) == at(x, 50));
  rw_canvas_fill(&cv, &p, rw_radial(40, 30, 20, RW_RGB(255, 255, 255), RW_RGB(0, 0, 0)));
  CHECK(at(40, 30) > 240 && at(61, 30) == 0 && at(40, 9) == 0);
  CHECK_NEAR(at(50, 30), 128, 8);
  CHECK_NEAR(at(40, 40), at(50, 30), 2);
  rw_canvas_fill(&cv, &p, rw_linear(5, 5, RW_RGB(9, 9, 9), 5, 5, RW_RGB(1, 1, 1))); /* no length */
  CHECK_INT(at(3, 3), 9);
  rw_path_free(&p);
}

static float number(int most) { return (float)(rand() % (most * 16)) / 16.0f - 8.0f; }

static void random_path(rw_path *p) {
  int parts = 1 + rand() % 3;
  rw_path_clear(p);
  p->even_odd = rand() % 2;
  for (int i = 0; i < parts; ++i) {
    rw_path_move(p, number(60), number(50));
    for (int k = rand() % 6; k >= 0; --k) {
      switch (rand() % 4) {
      case 0:
        rw_path_quad(p, number(60), number(50), number(60), number(50));
        break;
      case 1:
        rw_path_cubic(p, number(60), number(50), number(60), number(50), number(60), number(50));
        break;
      case 2:
        rw_path_arc(p, number(60), number(50), number(20) + 9.0f, number(300), number(300));
        break;
      default:
        rw_path_line(p, number(60), number(50));
      }
    }
    if (rand() % 2)
      rw_path_close(p);
  }
}

/* Random shapes: compared with asking for many points, and painted in parts. */
static void test_random(void) {
  rw_path p = {0};
  double worst = 0.0;
  int different = 0;
  srand(5);
  for (int i = 0; i < 150; ++i) {
    int scale = 1 + rand() % 3, wrong = 0;
    rw_pen pen = {.width = 0.3f + (float)(rand() % 50) / 8.0f, .round = rand() % 2};
    rw_brush brush = rand() % 2
                         ? rw_linear(3, 4, RW_RGBA(255, 0, 0, 200), 40, 30, RW_RGB(0, 9, 255))
                         : rw_radial(20, 20, 30, RW_RGB(255, 255, 0), RW_RGBA(0, 255, 0, 9));
    rw_canvas cv = canvas(scale);
    random_path(&p);
    if (rand() % 3 == 0)
      pen.dash = 0.5f + (float)(rand() % 9), pen.gap = 0.5f + (float)(rand() % 9);

    if (i < 40) {
      p.crisp = false;
      rw_canvas_fill(&cv, &p, white);
      for (int y = 1; y < H; y += 3) {
        for (int x = 1; x < W; x += 3) {
          int hits = 0;
          for (int k = 0; k < 64; ++k)
            hits += rw_path_contains(&p, ((float)x + ((float)(k % 8) + 0.5f) / 8.0f) / (float)scale,
                                     ((float)y + ((float)(k / 8) + 0.5f) / 8.0f) / (float)scale);
          {
            double d = at(x, y) / 255.0 - hits / 64.0;
            worst = d > worst ? d : -d > worst ? -d : worst;
            wrong += d > 0.13 || d < -0.13;
          }
        }
      }
      CHECK(wrong <= 3);
    }

    p.crisp = rand() % 3 == 0;
    cv = canvas(scale);
    rw_canvas_fill(&cv, &p, brush);
    rw_canvas_stroke(&cv, &p, pen, brush);
    memcpy(other, px, sizeof(px));
    memset(px, 0, sizeof(px));
    for (int y = 0; y < H; y += 7) {
      for (int x = 0; x < W; x += 13) {
        cv.clip_x0 = x;
        cv.clip_y0 = y;
        cv.clip_x1 = x + 13 < W ? x + 13 : W;
        cv.clip_y1 = y + 7 < H ? y + 7 : H;
        rw_canvas_fill(&cv, &p, brush);
        rw_canvas_stroke(&cv, &p, pen, brush);
      }
    }
    different += memcmp(px, other, sizeof(px)) != 0;
  }
  CHECK_INT(different, 0);
  CHECK(worst < 0.4);
  rw_path_free(&p);
}

static void test_pixels(void) {
  static const uint32_t sheet[4] = {0xffff0000u, 0xff00ff00u, 0xff0000ffu, 0x80ffffffu};
  rw_image image = {sheet, 2, 2, 0u};
  rw_canvas cv = canvas(2), fine = rw_canvas_physical(&cv);
  int x0, x1;
  uint32_t *row;

  rw_canvas_rect(&fine, (rw_rect){1, 1, 1, 1}, RW_RGB(0, 0, 7));
  CHECK(at(1, 1) == 7 && at(2, 1) == 0);
  rw_canvas_set_clip(&cv, (rw_rect){10, 5, 20, 5});
  CHECK(rw_canvas_row(&cv, 9, &x0, &x1) == NULL && rw_canvas_row(&cv, 20, &x0, &x1) == NULL);
  row = rw_canvas_row(&cv, 10, &x0, &x1);
  CHECK(row == px + 10 * W && x0 == 20 && x1 == 60);
  CHECK_INT(rw_canvas_native(&cv, 0x00123456u), 0xff123456u);
  cv.format = RW_PIXEL_RGBA;
  CHECK_INT(rw_canvas_native(&cv, 0x80123456u), 0xff563412u);
  px[0] = 0xff000000u;
  rw_canvas_blend(&px[0], 0xffc80000u, 255u);
  CHECK_INT(px[0], 0xffc80000u);
  rw_canvas_blend(&px[0], 0xff000000u, 0u);
  CHECK_INT(px[0], 0xffc80000u);

  cv = canvas(1);
  rw_canvas_image_part(&cv, (rw_rect){0, 0, 4, 4}, &image, (rw_rect){1, 0, 1, 1}, 0xffffffffu);
  CHECK_INT(px[3 * W + 3], 0xff00ff00u);
  CHECK_INT(px[4], 0u);
  rw_canvas_image_part(&cv, (rw_rect){0, 0, 4, 4}, &image, (rw_rect){0, 0, 1, 1}, 0xff80ff00u);
  CHECK_INT(px[0], 0xff800000u);
  cv = canvas(1); /* two pixels more on each side than there are */
  rw_canvas_image_part(&cv, (rw_rect){0, 0, 6, 6}, &image, (rw_rect){-2, -2, 6, 6}, 0xffffffffu);
  CHECK(px[2 * W + 2] == 0xffff0000u && px[1 * W + 2] == 0u && px[2 * W + 1] == 0u &&
        px[2 * W + 4] == 0u && px[4 * W + 2] == 0u);
}

/* ---- Recorded ---- */

typedef struct dial {
  double value; /* needs an address that is a multiple of 8 */
  rw_color color;
  int *calls;
} dial;

static void paint_dial(rw_canvas *cv, rw_rect r, const void *data) {
  const dial *d = data;
  CHECK_INT((uintptr_t)data % 8u, 0);
  ++*d->calls;
  rw_canvas_set_clip(cv, (rw_rect){0, 0, 10000, 10000}); /* does not help to get out */
  rw_canvas_rect(cv, (rw_rect){r.x - 50, r.y - 50, r.w + 100, r.h + 100}, d->color);
  cv->font = NULL;
  rw_canvas_rect(cv, (rw_rect){r.x, r.y, (int)(d->value * r.w), r.h}, RW_RGB(255, 255, 255));
}

typedef struct scene {
  dial dial;
  rw_rect at;
  float bend;
  bool off;
} scene;

static void scene_view(rw_ui *ui, void *user) {
  static const uint32_t dots[4] = {0xffffffffu, 0xff808080u, 0xff808080u, 0xffffffffu};
  scene *s = user;
  rw_path p = {0};
  rw_image image = {dots, 2, 2, 0u};
  rw_text(ui, "abc"); /* an odd number of bytes in front */
  rw_disabled_begin(ui, s->off);
  rw_draw_custom(ui, s->at, paint_dial, &s->dial, sizeof(s->dial));
  rw_path_move(&p, 200.0f, 100.0f);
  rw_path_quad(&p, 250.0f, 100.0f + s->bend, 300.0f, 100.0f);
  rw_draw_stroke(ui, &p, (rw_pen){.width = 3.0f}, rw_solid(RW_RGB(255, 255, 0)));
  rw_draw_fill(ui, &p, rw_solid(RW_RGBA(0, 0, 255, 90)));
  rw_draw_image_part(ui, (rw_rect){350, 200, 16, 16}, &image, (rw_rect){1, 0, 1, 2},
                     RW_RGB(255, 0, 0));
  rw_disabled_end(ui);
  rw_path_free(&p);
}

static uint32_t window[400 * 300], full[400 * 300];

static int repainted(driver *d) {
  const rw_rect *dirty;
  int n = rw_ui_repaint(d->ui, window, 400, RW_PIXEL_BGRX, &dirty), sum = 0;
  for (int i = 0; i < n; ++i)
    sum += dirty[i].w * dirty[i].h;
  rw_ui_paint(d->ui, full, 400, RW_PIXEL_BGRX);
  CHECK(memcmp(window, full, sizeof(window)) == 0);
  /* What was painted last is what the next call compares with. */
  rw_ui_repaint(d->ui, window, 400, RW_PIXEL_BGRX, &dirty);
  return sum;
}

static void test_recorded(void) {
  int calls = 0, n;
  scene s = {{0.5, RW_RGB(0, 80, 0), &calls}, {100, 150, 60, 20}, 40.0f, false};
  driver d = drive(scene_view, &s);
  repainted(&d);
  CHECK(calls > 0);
  CHECK_INT(window[149 * 400 + 110], window[299 * 400]); /* nothing outside its rectangle */
  CHECK_INT(window[150 * 400 + 100], 0xffffffffu);
  CHECK_INT(window[169 * 400 + 159], 0xff005000u);
  calls = 0;
  rw_ui_invalidate(d.ui);
  CHECK(!update(&d));
  s.dial.value = 0.25;
  rw_ui_invalidate(d.ui);
  CHECK(update(&d));
  n = repainted(&d);
  CHECK(n > 0 && n <= 3 * 64 * 3 * 16);
  s.bend = -40.0f;
  rw_ui_invalidate(d.ui);
  CHECK(update(&d));
  n = repainted(&d);
  CHECK(n > 0 && n <= 3 * 64 * 5 * 16);
  s.off = true;
  s.at.x = 390; /* partly outside the window */
  rw_ui_invalidate(d.ui);
  CHECK(update(&d));
  repainted(&d);
  s.at.x = 500;
  rw_ui_invalidate(d.ui);
  calls = 0;
  update(&d);
  repainted(&d);
  CHECK_INT(calls, 0); /* not visible at all */
  drive_end(&d);
}

void test_path(void) {
  test_fill();
  test_crisp();
  test_stroke();
  test_brushes();
  test_random();
  test_pixels();
  test_recorded();
}
