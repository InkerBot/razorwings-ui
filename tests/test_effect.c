/* Effects: they see what is below them, follow its changes, and are not run more often than needed.
 * The picture after partial repainting always has to equal one painted as a whole. */
#include "test.h"

#include <razorwings/component.h>

#include <stdio.h>
#include <stdlib.h>

enum { W = 400, H = 300, REACH = 6 };
static uint32_t px[W * H], other[W * H];
static int runs;

/* ---- The mean of a pixel and four others at a distance, on the CPU and the GPU ---- */

typedef struct mix {
  float distance, invert;
} mix;

static uint32_t at(const rw_canvas *cv, int x, int y) {
  int x0, x1;
  y = y < cv->clip_y0 ? cv->clip_y0 : y >= cv->clip_y1 ? cv->clip_y1 - 1 : y;
  const uint32_t *row = rw_canvas_row(cv, y, &x0, &x1);
  return row[x < x0 ? x0 : x >= x1 ? x1 - 1 : x];
}

static void mean_cpu(rw_canvas *out, const rw_canvas *below, rw_rect r, const void *data) {
  const mix *m = data;
  int d = (int)m->distance * out->scale, x0, x1;
  ++runs;
  for (int y = r.y * out->scale; y < (r.y + r.h) * out->scale; ++y) {
    uint32_t *row = rw_canvas_row(out, y, &x0, &x1);
    for (int x = x0; row && x < x1; ++x) {
      uint32_t c[5] = {at(below, x, y), at(below, x - d, y), at(below, x + d, y),
                       at(below, x, y - d), at(below, x, y + d)};
      row[x] = 0u;
      for (int shift = 0; shift < 24; shift += 8) {
        uint32_t sum = 2u;
        for (int i = 0; i < 5; ++i)
          sum += c[i] >> shift & 255u;
        row[x] |= (m->invert > 0.0f ? 255u - sum / 5u : sum / 5u) << shift;
      }
    }
  }
}

static const rw_effect mean = {
    .cpu = mean_cpu,
    .reach = REACH,
    .shaders = {{"vec4 effect(vec2 at) {\n"
                 "  float d = data[0].x * scale;\n"
                 "  return (below(at) + below(at - vec2(d, 0)) + below(at + vec2(d, 0)) +\n"
                 "          below(at - vec2(0, d)) + below(at + vec2(0, d))) / 5.0;\n"
                 "}",
                 0},
                {"vec4 effect(vec2 at) {\n"
                 "  vec4 c = previous(at);\n"
                 "  return data[0].y > 0.0 ? 1.0 - c : c;\n"
                 "}",
                 0}}};

/* ---- Changes ---- */

typedef struct scene {
  rw_rect box; /* below the effect */
  rw_color color;
  rw_rect on_top;
  mix m;
  float opacity;
  bool shown;
} scene;

static const rw_rect place = {100, 100, 120, 60};

static void scene_view(rw_ui *ui, void *user) {
  scene *s = user;
  rw_draw_rect(ui, s->box, s->color);
  if (s->shown) {
    rw_opacity_begin(ui, s->opacity);
    rw_draw_effect(ui, place, &mean, &s->m, sizeof(s->m));
    rw_opacity_end(ui);
  }
  rw_draw_rect(ui, s->on_top, RW_RGB(9, 9, 9));
}

/* Repaints what has changed. Returns how often an effect was run for it. */
static int repaint(driver *d) {
  const rw_rect *dirty;
  int before = runs, result;
  rw_ui_invalidate(d->ui);
  update(d);
  rw_ui_repaint(d->ui, px, W, RW_PIXEL_BGRX, &dirty);
  result = runs - before;
  rw_ui_paint_rect(d->ui, other, W, RW_PIXEL_BGRX, (rw_rect){0, 0, W, H});
  CHECK(memcmp(px, other, sizeof(px)) == 0);
  CHECK_INT(runs - before, result); /* the result is still there */
  return result;
}

static uint32_t pixel(int x, int y) { return px[y * W + x] & 0xffffffu; }

static void test_changes(void) {
  scene s = {.box = {100, 100, 60, 60},
             .color = RW_RGB(250, 100, 50),
             .m = {REACH, 0.0f},
             .opacity = 1.0f,
             .shown = true};
  driver d = drive(scene_view, &s);
  uint32_t bg = rw_theme_dark.background & 0xffffffu;

  CHECK_INT(repaint(&d), 1);
  CHECK_INT(pixel(130, 130), 0xfa6432);
  CHECK(pixel(161, 130) != bg); /* it reaches one that the box is in */
  CHECK_INT(pixel(159 + REACH + 1, 130), bg);
  CHECK_INT(repaint(&d), 0);

  /* On top of it, and far away. */
  s.on_top = (rw_rect){120, 120, 10, 10};
  CHECK_INT(repaint(&d), 0);
  CHECK_INT(pixel(125, 125), 0x090909);
  s.on_top = (rw_rect){350, 250, 10, 10};
  CHECK_INT(repaint(&d), 0);

  /* Below it, and next to it but within reach. */
  s.box.w = 70;
  CHECK_INT(repaint(&d), 1);
  s.box = (rw_rect){90, 80, 200, 18};
  CHECK_INT(repaint(&d), 1);
  CHECK(pixel(130, 101) != bg);
  CHECK_INT(pixel(130, 110), bg);

  /* Its own data, and how opaque it is. */
  s.box = place;
  s.m.invert = 1.0f;
  CHECK_INT(repaint(&d), 1);
  CHECK_INT(pixel(150, 130), 0x059bcd);
  s.opacity = 0.5f;
  repaint(&d);
  CHECK(pixel(150, 130) >> 16 > 0x70 && pixel(150, 130) >> 16 < 0x90);

  s.shown = false;
  CHECK_INT(repaint(&d), 0);
  CHECK_INT(pixel(150, 130), 0xfa6432);
  drive_end(&d);
}

/* The other order of colors gives the same picture. */
static void test_format(void) {
  scene s = {.box = place, .color = RW_RGB(250, 100, 50), .m = {1.0f, 0.0f}, .opacity = 1.0f};
  driver d = drive(scene_view, &s);
  s.shown = true;
  repaint(&d);
  rw_ui_paint(d.ui, other, W, RW_PIXEL_RGBA);
  CHECK_INT(other[130 * W + 150], 0xff3264fa);
  drive_end(&d);
}

/* ---- Many at once: on top of each other, scrolled, cut off, at every scale ---- */

typedef struct crowd {
  rw_rect box[6], effect[4];
  mix m[4];
  float opacity[4];
  bool window; /* one of them in a layer above */
} crowd;

static void crowd_view(rw_ui *ui, void *user) {
  crowd *c = user;
  RW_SCROLL(ui, "all") {
    rw_rect r = rw_layout(ui, RW_FILL, 500);
    for (int i = 0; i < 6; ++i) {
      rw_rect box = c->box[i], e = c->effect[i % 4];
      rw_draw_rect(ui, (rw_rect){r.x + box.x, r.y + box.y, box.w, box.h},
                   RW_RGBA(40 * i, 255 - 30 * i, 99, i % 2 ? 255 : 120));
      rw_draw_text(ui, r.x + box.x, r.y + box.y, RW_RGB(255, 255, 255), "text", 4u);
      if (i < 4) {
        rw_opacity_begin(ui, c->opacity[i]);
        rw_draw_effect(ui, (rw_rect){r.x + e.x, r.y + e.y, e.w, e.h}, &mean, &c->m[i],
                       sizeof(c->m[i]));
        rw_opacity_end(ui);
      }
    }
  }
  if (c->window) {
    rw_float_begin(ui, rw_make_id(ui, "float"), 60, 40);
    rw_draw_effect(ui, rw_layout(ui, 90, 50), &mean, &c->m[0], sizeof(c->m[0]));
    rw_float_end(ui);
  }
}

static rw_rect anywhere(void) {
  return (rw_rect){rand() % 440 - 40, rand() % 340 - 40, 1 + rand() % 150, 1 + rand() % 100};
}

static void test_random(void) {
  crowd c = {0};
  driver d = drive(crowd_view, &c);
  srand(7);
  for (int i = 0; i < 4; ++i)
    c.opacity[i] = 1.0f;
  for (int step = 0; step < 240; ++step) {
    int i = rand() % 4;
    if (step % 60 == 0) /* sizes that are no multiple of the scale */
      rw_ui_set_viewport(d.ui, W - step / 60, H - step / 60, 1.0f + (float)(step / 60));
    switch (rand() % 6) {
    case 0:
    case 1:
      c.box[rand() % 6] = anywhere();
      break;
    case 2:
      c.effect[i] = anywhere();
      break;
    case 3:
      c.m[i] = (mix){(float)(rand() % (REACH + 1)), (float)(rand() % 2)};
      break;
    case 4:
      c.opacity[i] = (float)(rand() % 5) / 4.0f;
      c.window = rand() % 2;
      break;
    default:
      rw_ui_pointer_move(d.ui, 100, 100);
      rw_ui_scroll(d.ui, rand() % 200 - 100);
    }
    memset(other, 0, sizeof(other));
    if (step % 60 == 0)
      memset(px, 0, sizeof(px));
    repaint(&d);
  }
  drive_end(&d);
}

void test_effect(void) {
  test_changes();
  test_format();
  test_random();
}

/* ---- The same on the GPU ---- */

static int difference(uint32_t a, uint32_t b) {
  int most = 0;
  for (int shift = 0; shift < 24; shift += 8) {
    int d = abs((int)(a >> shift & 255u) - (int)(b >> shift & 255u));
    most = d > most ? d : most;
  }
  return most;
}

/* Leaves the picture as it is: small differences between neighbours survive a lower resolution. */
static void nothing_cpu(rw_canvas *out, const rw_canvas *below, rw_rect r, const void *data) {
  (void)out, (void)below, (void)r, (void)data;
  ++runs;
}
static const rw_effect nothing = {
    .cpu = nothing_cpu,
    .reach = 8,
    .shaders = {
        {"vec4 effect(vec2 at) { return below(at); }", 4},
        {"vec4 effect(vec2 at) {\n"
         "  bool inside = all(greaterThan(at, rect.xy)) && all(lessThan(at, rect.xy + rect.zw));\n"
         "  return inside ? previous(at) : vec4(0);\n"
         "}",
         0}}};
static const rw_effect broken = {.cpu = nothing_cpu, .shaders = {{"this is no shader", 0}}};

static void slope_view(rw_ui *ui, void *user) {
  for (int i = 0; i < 100; ++i)
    rw_draw_rect(ui, (rw_rect){4 * i, 0, 4, H}, RW_RGB(2 * i, 0, 255 - i));
  for (int i = 0; i < 100; ++i)
    rw_draw_rect(ui, (rw_rect){0, 3 * i, W, 3}, RW_RGBA(0, 255, 0, i));
  rw_draw_effect(ui, (rw_rect){37, 41, 201, 133}, user, NULL, 0u);
}

/* Paints the view with and without the GPU, and returns the largest difference. */
static int compare(rw_view_fn view, void *user, float scale) {
  int most = 0, before = runs;
  for (int gpu = 0; gpu < 2; ++gpu) {
    rw_ui *ui = rw_ui_create();
    rw_ui_set_gpu(ui, gpu == 1);
    rw_ui_set_viewport(ui, W, H, scale);
    rw_ui_update(ui, 1000u, view, user);
    if (gpu == 1)
      before = runs;
    rw_ui_paint(ui, gpu ? other : px, W, RW_PIXEL_BGRX);
    rw_ui_destroy(ui);
  }
  for (int i = 0; i < W * H; ++i) {
    int d = difference(px[i], other[i]);
    most = d > most ? d : most;
  }
  return runs == before ? most : -1; /* the CPU had to do it */
}

void test_effect_gpu(void) {
  crowd c = {.window = true};
  if (compare(slope_view, (void *)(uintptr_t)&nothing, 1.0f) < 0) {
    puts("no GPU");
    return;
  }
  srand(3);
  for (float scale = 1.0f; scale <= 4.0f; scale += 1.0f) {
    int most = compare(slope_view, (void *)(uintptr_t)&nothing, scale);
    CHECK(most >= 0 && most <= 4);
    for (int i = 0; i < 6; ++i)
      c.box[i] = anywhere();
    for (int i = 0; i < 4; ++i) {
      c.effect[i] = anywhere();
      c.m[i] = (mix){(float)(1 + rand() % REACH), (float)(i % 2)};
      c.opacity[i] = 1.0f;
    }
    most = compare(crowd_view, &c, scale);
    CHECK(most >= 0 && most <= 3);
  }
  CHECK_INT(compare(slope_view, (void *)(uintptr_t)&broken, 1.0f), -1);
  CHECK(memcmp(px, other, sizeof(px)) == 0);
}
