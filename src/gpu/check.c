#include "painter.h"

#include <stdlib.h>

enum { W = 144, H = 96, SCALE = 2 };

static void paint_stripes(rw_canvas *cv, rw_rect r, const void *data) {
  (void)data;
  for (int x = r.x; x < r.x + r.w; x += 3)
    rw_canvas_rect(cv, (rw_rect){x, r.y, 1, r.h}, RW_RGBA(255, 160, 0, 200));
}

static void view(rw_ui *ui, void *user) {
  static const uint32_t pixels[4] = {0xffff0000u, 0x8000ff00u, 0x400000ffu, 0xff808080u};
  static const rw_image image = {pixels, 2, 2, 0u};
  static const rw_icon icon = {8, 8, {0x1800u, 0x3c00u, 0x7e00u, 0xff00u, 0x3c00u, 0x3c00u}};
  rw_path path = {0};
  (void)user;
  rw_draw_rect(ui, (rw_rect){2, 1, 40, 9}, RW_RGB(20, 60, 200));
  rw_draw_panel(ui, (rw_rect){4, 4, 30, 20}, 7, RW_RGBA(200, 220, 90, 180), RW_RGB(200, 90, 10));
  rw_draw_text(ui, 36, 4, RW_RGB(250, 250, 250), "Ag9", 3u);
  rw_draw_line(ui, 2, 46, 40, 28, 2, RW_RGB(0, 160, 90));
  rw_draw_icon(ui, 44, 22, &icon, RW_RGB(230, 40, 140));
  rw_draw_image(ui, (rw_rect){56, 20, 11, 7}, &image);
  rw_path_ellipse(&path, 26.0f, 34.0f, 14.5f, 9.0f);
  rw_draw_fill(ui, &path,
               rw_linear(10.0f, 0.0f, RW_RGB(255, 0, 90), 40.0f, 9.0f, RW_RGBA(0, 99, 200, 120)));
  rw_path_free(&path);
  rw_draw_custom(ui, (rw_rect){46, 32, 24, 12}, paint_stripes, NULL, 0u);
}

/* Rounding makes small differences. */
static bool alike(uint32_t a, uint32_t b) {
  for (int shift = 0; shift < 24; shift += 8) {
    const int d = (int)(a >> shift & 255u) - (int)(b >> shift & 255u);
    if (d < -6 || d > 6)
      return false;
  }
  return true;
}

bool rwi_painter_works(rwi_painter *p, const rwi_gl_api *gl) {
  uint32_t *pixels = rwi_alloc(2u * W * H * sizeof(*pixels)), *wanted = pixels + W * H;
  rw_ui *ui = rw_ui_create(), *last;
  const rwi_picture *picture;
  const rw_rect *dirty;
  int count;
  bool ok = false;

  rw_ui_set_viewport(ui, W, H, (float)SCALE);
  rw_ui_update(ui, 0u, view, NULL);
  rw_ui_paint(ui, wanted, W, RW_PIXEL_RGBA);
  last = rwi_painter_use(p, ui);
  picture = rwi_painter_paint(p, &dirty, &count);
  if (picture) {
    gl->BindFramebuffer(GL_FRAMEBUFFER, picture->frame);
    gl->ReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    ok = rwi_gl_ok(gl);
  }
  for (int i = 0; i < W * H; ++i)
    ok = ok && alike(pixels[i], wanted[i]);
  rwi_painter_use(p, last);
  rw_ui_destroy(ui);
  free(pixels);
  return ok;
}
