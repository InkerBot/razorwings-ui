/* Partial repainting. That it gives the same picture as painting everything is checked with random
 * input in test_widgets.c. */
#include "test.h"

#include <razorwings/component.h>

#include <stdlib.h>

enum { W = 400, H = 300 };
static uint32_t px[W * H], other[W * H];

typedef struct scene {
  char first[32];
  rw_rect box;
  rw_color color;
  bool swap, line;
  uint32_t image[4];
  uint32_t version;
} scene;

static void scene_view(rw_ui *ui, void *user) {
  scene *s = user;
  rw_image image = {s->image, 2, 2, s->version};
  rw_rect a = {200, 100, 40, 40}, b = {220, 120, 40, 40};
  rw_text(ui, s->first);
  rw_button(ui, "Button");
  rw_text(ui, "Below");
  rw_draw_rect(ui, s->swap ? b : a, s->swap ? RW_RGB(0, 0, 255) : RW_RGB(255, 0, 0));
  rw_draw_rect(ui, s->swap ? a : b, s->swap ? RW_RGB(255, 0, 0) : RW_RGB(0, 0, 255));
  rw_draw_rect(ui, s->box, s->color);
  rw_draw_image(ui, (rw_rect){300, 200, 8, 8}, &image);
  if (s->line)
    rw_draw_line(ui, 390, 10, 350, 60, 2, RW_RGB(255, 255, 255));
}

static int area(const rw_rect *r, int n) {
  int sum = 0;
  for (int i = 0; i < n; ++i)
    sum += r[i].w * r[i].h;
  return sum;
}

/* Repaints and returns the damaged area; the result has to equal a complete picture. */
static int repaint(driver *d, bool expect_change) {
  const rw_rect *dirty = NULL;
  rw_rect all = {0, 0, W, H};
  int n;
  CHECK(update(d) == expect_change);
  n = rw_ui_repaint(d->ui, px, W, RW_PIXEL_BGRX, &dirty);
  for (int i = 0; i < n; ++i) {
    CHECK(dirty[i].w > 0 && dirty[i].h > 0);
    CHECK(rw_intersect(dirty[i], all).w == dirty[i].w &&
          rw_intersect(dirty[i], all).h == dirty[i].h);
    for (int k = 0; k < i; ++k)
      CHECK_INT(rw_intersect(dirty[i], dirty[k]).w * rw_intersect(dirty[i], dirty[k]).h, 0);
  }
  n = area(dirty, n);
  rw_ui_paint_rect(d->ui, other, W, RW_PIXEL_BGRX, all);
  CHECK(memcmp(px, other, sizeof(px)) == 0);
  return n;
}

static void test_damage(void) {
  scene s = {.first = "Title", .box = {100, 200, 10, 10}, .color = RW_RGB(1, 2, 3)};
  driver d = drive(scene_view, &s);
  const rw_rect *dirty;
  int n;

  memset(px, 0, sizeof(px));
  n = rw_ui_repaint(d.ui, px, W, RW_PIXEL_BGRX, &dirty);
  CHECK_INT(area(dirty, n), W * H); /* nothing known about the buffer */
  CHECK_INT(rw_ui_repaint(d.ui, px, W, RW_PIXEL_BGRX, &dirty), 0);
  CHECK_INT(rw_ui_damage(d.ui).w, 0);

  /* Running the view again does not damage anything. */
  rw_ui_invalidate(d.ui);
  CHECK_INT(repaint(&d, false), 0);

  /* Only the title changes, although the text of all later commands has moved in memory. */
  strcpy(s.first, "Longer title");
  rw_ui_invalidate(d.ui);
  n = repaint(&d, true);
  CHECK(n > 0 && n <= 4 * 64 * 3 * 16);

  /* Hovering a button. */
  rw_ui_pointer_move(d.ui, 30, 45);
  n = repaint(&d, true);
  CHECK(n > 0 && n <= 2 * 64 * 4 * 16);

  /* Moving damages both places. */
  s.box.x = 300;
  rw_ui_invalidate(d.ui);
  CHECK_INT(repaint(&d, true), 2 * 64 * 2 * 16);

  /* The same rectangles in another order. */
  s.swap = true;
  rw_ui_invalidate(d.ui);
  CHECK(repaint(&d, true) > 0);
  CHECK_INT(px[130 * W + 230] & 0xffffffu, 0xff0000);

  /* An image whose pixels have changed. */
  s.image[0] = 0xff00ff00u;
  ++s.version;
  rw_ui_invalidate(d.ui);
  CHECK(repaint(&d, true) > 0);
  CHECK_INT(px[200 * W + 300] & 0xffffffu, 0x00ff00);

  s.line = true;
  rw_ui_invalidate(d.ui);
  CHECK(repaint(&d, true) > 0);
  CHECK_INT(px[10 * W + 390] & 0xffffffu, 0xffffff);
  CHECK_INT(px[60 * W + 350] & 0xffffffu, 0xffffff);

  /* Changes add up until they are painted, and those taken back do not count. */
  s.color = RW_RGB(200, 0, 0);
  rw_ui_invalidate(d.ui);
  CHECK(update(&d));
  s.color = RW_RGB(1, 2, 3);
  s.line = false;
  rw_ui_invalidate(d.ui);
  CHECK(update(&d));
  n = rw_ui_repaint(d.ui, px, W, RW_PIXEL_BGRX, &dirty);
  CHECK(n > 0);
  for (int i = 0; i < n; ++i)
    CHECK(dirty[i].x >= 320 && dirty[i].y < 80);

  /* Another buffer, theme or size. */
  n = rw_ui_repaint(d.ui, other, W, RW_PIXEL_BGRX, &dirty);
  CHECK_INT(area(dirty, n), W * H);
  CHECK(memcmp(px, other, sizeof(px)) == 0);
  rw_ui_repaint(d.ui, px, W, RW_PIXEL_BGRX, &dirty);
  rw_set_theme(d.ui, &rw_theme_light);
  CHECK_INT(repaint(&d, true), W * H);
  rw_ui_set_viewport(d.ui, W - 1, H - 1, 2.0f);
  CHECK(update(&d));
  n = rw_ui_repaint(d.ui, px, W, RW_PIXEL_BGRX, &dirty);
  CHECK_INT(area(dirty, n), (W - 1) * (H - 1));
  drive_end(&d);
}

/* Two buffers in turn, as on Android: the system copies what is outside the area we ask for, or
 * tells us to paint more. */
static void test_swap_chain(void) {
  scene s = {.first = "Title", .box = {100, 200, 10, 10}, .color = RW_RGB(1, 2, 3)};
  driver d = drive(scene_view, &s);
  uint32_t *front = px, *back = other;
  memset(px, 0, sizeof(px));
  memset(other, 0, sizeof(other));
  for (int i = 0; i < 12; ++i) {
    uint32_t *swap = front, *full = calloc(W * H, sizeof(*full));
    rw_rect r = rw_ui_damage(d.ui);
    if (i == 6)
      r = (rw_rect){0, 0, W, H};
    for (int y = 0; y < H; ++y) {
      for (int x = 0; x < W; ++x) {
        if (!rw_contains(r, x, y))
          back[y * W + x] = front[y * W + x];
      }
    }
    rw_ui_paint_rect(d.ui, back, W, RW_PIXEL_BGRX, r);
    CHECK_INT(rw_ui_damage(d.ui).w, 0);
    rw_ui_paint_rect(d.ui, full, W, RW_PIXEL_BGRX, (rw_rect){0, 0, W, H});
    CHECK(memcmp(back, full, sizeof(px)) == 0);
    free(full);
    front = back;
    back = swap;
    s.box.x = 20 + i * 30;
    s.swap = i % 3 == 0;
    rw_ui_invalidate(d.ui);
    update(&d);
  }
  /* A part that does not cover the damage leaves the rest damaged. */
  rw_ui_paint_rect(d.ui, back, W, RW_PIXEL_BGRX, (rw_rect){0, 0, 10, 10});
  CHECK(rw_ui_damage(d.ui).w > 0);
  drive_end(&d);
}

void test_paint(void) {
  test_damage();
  test_swap_chain();
}
