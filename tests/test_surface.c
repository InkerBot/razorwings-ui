/* Pictures from elsewhere: only what has changed is painted, input is passed on, and OpenGL. */
#include "test.h"

#include <razorwings/gl.h>

#include <stdio.h>
#include <stdlib.h>

enum { W = 400, H = 300 };
static uint32_t px[W * H * 16], full[W * H * 16];

/* ---- What is painted ---- */

typedef struct page {
  rw_surface surface;
  rw_rect r;
  float opacity;
  int late_w; /* gets this width after it has been shown */
} page;

static void page_view(rw_ui *ui, void *user) {
  page *p = user;
  RW_OPACITY(ui, p->opacity) { rw_draw_surface(ui, p->r, &p->surface); }
  if (p->late_w && p->surface.w != p->late_w)
    rw_surface_resize(&p->surface, p->late_w, 40);
}

/* Pixels painted to bring the window up to date, or -1 if it is wrong then. */
static int repaint(driver *d, int scale) {
  const rw_rect *dirty;
  int area = 0, n;
  rw_ui_invalidate(d->ui);
  update(d);
  n = rw_ui_repaint(d->ui, px, W * scale, RW_PIXEL_BGRX, &dirty);
  for (int i = 0; i < n; ++i)
    area += dirty[i].w * dirty[i].h;
  rw_ui_paint_rect(d->ui, full, W * scale, RW_PIXEL_BGRX, (rw_rect){0, 0, W * scale, H * scale});
  return memcmp(px, full, (size_t)(W * H * scale * scale) * sizeof(*px)) == 0 ? area : -1;
}

static void fill(rw_surface *s, rw_rect r, uint32_t color) {
  for (int y = r.y; y < r.y + r.h; ++y) {
    for (int x = r.x; x < r.x + r.w; ++x)
      s->pixels[y * s->w + x] = color;
  }
  rw_surface_changed(s, r);
}

static void test_painting(void) {
  static uint32_t from[60 * 50];
  page p = {.r = {0, 0, W, H}, .opacity = 1.0f};
  driver d = drive(page_view, &p);
  int area;
  rw_surface_resize(&p.surface, W, H);
  fill(&p.surface, (rw_rect){0, 0, W, H}, RW_RGB(10, 20, 30));
  CHECK_INT(repaint(&d, 1), W * H);
  CHECK(px[0] == RW_RGB(10, 20, 30) && px[W * H - 1] == RW_RGB(10, 20, 30));
  CHECK_INT(repaint(&d, 1), 0);
  fill(&p.surface, (rw_rect){200, 100, 3, 3}, RW_RGB(255, 0, 0));
  area = repaint(&d, 1);
  CHECK(area > 0 && area <= 128 * 128);
  CHECK(px[101 * W + 201] == RW_RGB(255, 0, 0));
  rw_surface_changed(&p.surface, (rw_rect){-50, -50, 20, 20}); /* outside */
  CHECK_INT(repaint(&d, 1), 0);

  p.opacity = 0.5f;
  CHECK_INT(repaint(&d, 1), W * H);
  CHECK(px[101 * W + 201] != RW_RGB(255, 0, 0));
  p.opacity = 1.0f;

  /* Copying takes only what has changed, but everything if the size has. */
  for (int i = 0; i < 60 * 50; ++i)
    from[i] = RW_RGB(0, 0, 200);
  rw_surface_copy(&p.surface, 50, 50, from, 60, (rw_rect){0, 0, 1, 1});
  CHECK(p.surface.w == 50 && p.surface.pixels[50 * 50 - 1] == RW_RGB(0, 0, 200));
  for (int i = 0; i < 60 * 50; ++i)
    from[i] = RW_RGB(0, 200, 0);
  rw_surface_copy(&p.surface, 50, 50, from, 60, (rw_rect){40, 40, 100, 100});
  CHECK(p.surface.pixels[40 * 50 + 40] == RW_RGB(0, 200, 0));
  CHECK(p.surface.pixels[39 * 50 + 40] == RW_RGB(0, 0, 200));
  CHECK(repaint(&d, 1) > 0);

  /* A new one at the same address, after the same number of changes. */
  for (int i = 0; i < 2; ++i) {
    rw_surface_free(&p.surface);
    rw_surface_resize(&p.surface, W, H);
    fill(&p.surface, (rw_rect){0, 0, W, H}, i == 0 ? RW_RGB(1, 1, 1) : RW_RGB(2, 2, 2));
    CHECK_INT(repaint(&d, 1), W * H);
  }
  CHECK(px[0] == RW_RGB(2, 2, 2));

  p.late_w = 30; /* the pixels that were shown are gone when it is painted: no harm done */
  (void)repaint(&d, 1);
  CHECK(repaint(&d, 1) >= 0);
  rw_surface_free(&p.surface);
  p.late_w = 0;
  CHECK(repaint(&d, 1) >= 0);
  drive_end(&d);
}

/* Any size, stretched over any rectangle. */
static void test_random_changes(void) {
  int wrong = 0;
  srand(3);
  for (int i = 0; i < 24; ++i) {
    const int scale = 1 + i % 4, w = 1 + rand() % 500, h = 1 + rand() % 400;
    page p = {.r = {rand() % 100 - 30, rand() % 100 - 30, 1 + rand() % 400, 1 + rand() % 300},
              .opacity = i % 3 ? 1.0f : 0.6f};
    driver d = drive(page_view, &p);
    rw_ui_set_viewport(d.ui, W * scale, H * scale, (float)scale);
    rw_surface_resize(&p.surface, w, h);
    for (int k = 0; k < 12; ++k) {
      rw_rect r = {rand() % w, rand() % h, 1 + rand() % 80, 1 + rand() % 80};
      fill(&p.surface, rw_intersect(r, (rw_rect){0, 0, w, h}),
           RW_RGBA(rand() % 256, rand() % 256, rand() % 256, k % 2 ? 255 : 128));
      wrong += repaint(&d, scale) < 0;
    }
    drive_end(&d);
    rw_surface_free(&p.surface);
  }
  CHECK_INT(wrong, 0);
}

/* ---- Input ---- */

typedef struct remote {
  rw_surface surface;
  unsigned flags, mods;
  int shortcuts, clicks, down, up, last_down, last_up;
  bool focused, was_held, released;
  rw_mouse_button button;
  char text[32];
} remote;

static void remote_view(rw_ui *ui, void *user) {
  remote *m = user;
  rw_interaction it;
  int key;
  m->shortcuts += rw_shortcut(ui, RW_MOD_CTRL, 'S');
  rw_button(ui, "Before");
  it = rw_surface_show(ui, "remote", &m->surface, 200, 100, m->flags);
  m->focused = it.focused;
  m->clicks += it.clicked;
  if (it.released) {
    m->released = true;
    m->button = it.button;
  }
  while (it.focused && (key = rw_take_any_key(ui, &m->mods)) != RW_KEY_NONE)
    ++m->down, m->last_down = key;
  while (it.focused && (key = rw_take_released_key(ui)) != RW_KEY_NONE)
    ++m->up, m->last_up = key;
  if (it.focused)
    strcat(m->text, rw_take_text(ui));
  rw_button(ui, "After");
}

static void test_input(void) {
  remote m = {.flags = RW_FOCUSABLE | RW_DRAGGABLE | RW_ANY_BUTTON | RW_ALL_KEYS | RW_TEXT_INPUT};
  driver d = drive(remote_view, &m);
  static const int keys[] = {RW_KEY_TAB, RW_KEY_ENTER, RW_KEY_SPACE, RW_KEY_ESCAPE, 'S'};
  key(&d, 'S', RW_MOD_CTRL);
  CHECK_INT(m.shortcuts, 1);
  key(&d, RW_KEY_TAB, 0u);
  key(&d, RW_KEY_TAB, 0u);
  CHECK(m.focused);
  for (int i = 0; i < 5; ++i) {
    key(&d, keys[i], keys[i] == 'S' ? RW_MOD_CTRL : 0u);
    CHECK_INT(m.down, i + 1);
    CHECK_INT(m.last_down, keys[i]);
  }
  CHECK_INT(m.mods, RW_MOD_CTRL);
  CHECK_INT(m.shortcuts, 1);
  CHECK_INT(m.clicks, 0);
  CHECK(m.focused);

  rw_ui_key_state(d.ui, 'A', true);
  rw_ui_key_state(d.ui, 'B', true);
  rw_ui_key_state(d.ui, 'A', false);
  update(&d);
  CHECK(m.up == 1 && m.last_up == 'A');
  rw_ui_key_state(d.ui, 'C', true);
  rw_ui_keys_up(d.ui);
  update(&d);
  CHECK_INT(m.up, 3);
  type(&d, "ok");
  CHECK_STR(m.text, "ok");

  key(&d, RW_KEY_TAB, RW_MOD_CTRL);
  CHECK(!m.focused);
  key(&d, 'S', RW_MOD_CTRL);
  CHECK_INT(m.shortcuts, 2);
  key(&d, RW_KEY_TAB, RW_MOD_SHIFT);
  CHECK(m.focused);
  m.down = 0;
  key(&d, RW_KEY_BACK, 0u);
  CHECK(m.down == 0 && rw_ui_should_quit(d.ui));

  /* A button that is let go somewhere else */
  rw_ui_button_down(d.ui, RW_BUTTON_MIDDLE, 100, 80);
  update(&d);
  CHECK(!m.released);
  rw_ui_button_up(d.ui, RW_BUTTON_MIDDLE, 390, 290);
  update(&d);
  CHECK(m.released && m.button == RW_BUTTON_MIDDLE && m.clicks == 0);
  m.released = false;
  press(&d, 100, 80);
  release(&d, 100, 80);
  CHECK(m.released && m.button == RW_BUTTON_LEFT && m.clicks == 1);
  drive_end(&d);
}

void embed_view(rw_ui *ui, void *user);
extern int embed_state;

void test_surface(void) {
  test_fuzz(embed_view, &embed_state, 2, 11u, 600);
  test_painting();
  test_random_changes();
  test_input();
}

/* ---- OpenGL ---- */

enum { GL_COLOR_BUFFER_BIT = 0x4000, GL_SCISSOR_TEST = 0x0c11 };

typedef struct picture {
  int draws, fresh, w, h;
  float red;
} picture;

/* Everything in one color, and a green corner at the lower left; leaves the scissors on. */
static void draw(const rw_gl_frame *f, void *user) {
  void (*color)(float, float, float, float), (*clear)(unsigned), (*enable)(unsigned);
  void (*disable)(unsigned), (*scissor)(int, int, int, int);
  picture *p = user;
  *(void **)&color = f->function("glClearColor");
  *(void **)&clear = f->function("glClear");
  *(void **)&enable = f->function("glEnable");
  *(void **)&disable = f->function("glDisable");
  *(void **)&scissor = f->function("glScissor");
  ++p->draws;
  p->fresh += f->fresh;
  p->w = f->w;
  p->h = f->h;
  disable(GL_SCISSOR_TEST);
  color(p->red, 0.0f, 0.2f, 0.0f); /* transparency is ignored */
  clear(GL_COLOR_BUFFER_BIT);
  enable(GL_SCISSOR_TEST);
  scissor(0, 0, f->w / 4, f->h / 4);
  color(0.0f, 1.0f, 0.0f, 1.0f);
  clear(GL_COLOR_BUFFER_BIT);
}

static void gray(rw_canvas *out, const rw_canvas *below, rw_rect r, const void *data) {
  (void)out, (void)below, (void)r, (void)data;
}
static const rw_effect effect = {.cpu = gray,
                                 .shaders = {{"vec4 effect(vec2 at) { return below(at); }", 0}}};

typedef struct scenes {
  rw_gl gl[2];
  rw_rect r;
  bool hidden, changing, effect;
} scenes;

static void scenes_view(rw_ui *ui, void *user) {
  scenes *s = user;
  if (s->changing) {
    rw_gl_changed(&s->gl[0]);
    rw_again(ui);
  }
  if (!s->hidden)
    rw_gl_show(ui, "a", &s->gl[0], 160, 120, 0u);
  s->r = rw_last_rect(ui);
  rw_gl_show(ui, "b", &s->gl[1], 80, 40, 0u);
  if (s->effect)
    rw_draw_effect(ui, (rw_rect){0, 0, W, H}, &effect, NULL, 0u);
}

void test_surface_gl(void) {
  picture a = {.red = 1.0f}, b = {.red = 0.6f};
  scenes s = {.gl = {{.draw = draw, .user = &a, .samples = 4}, {.draw = draw, .user = &b}}};
  driver d = drive(scenes_view, &s);
  if (s.gl[0].failed) {
    puts("no OpenGL");
    drive_end(&d);
    rw_gl_free(&s.gl[0]);
    rw_gl_free(&s.gl[1]);
    return;
  }
  rw_ui_set_gpu(d.ui, true);
  CHECK_INT(a.draws, 0); /* not before it is painted */
  CHECK(repaint(&d, 1) > 0);
  CHECK(a.draws == 1 && a.fresh == 1 && a.w == 160 && a.h == 120);
  CHECK(b.draws == 1 && b.fresh == 1 && b.w == 80 && b.h == 40);
  CHECK(px[s.r.y * W + s.r.x] == RW_RGB(255, 0, 51));
  CHECK(px[(s.r.y + 119) * W + s.r.x + 159] == RW_RGB(255, 0, 51));
  CHECK(px[(s.r.y + 119) * W + s.r.x] == RW_RGB(0, 255, 0));
  CHECK(px[(s.r.y + 91) * W + s.r.x + 39] == RW_RGB(0, 255, 0));
  CHECK(px[(s.r.y + 89) * W + s.r.x + 39] == RW_RGB(255, 0, 51));

  CHECK_INT(repaint(&d, 1), 0);
  CHECK_INT(a.draws, 1);
  a.red = 0.0f;
  s.changing = true; /* in every pass, but it is drawn once */
  CHECK(repaint(&d, 1) > 0);
  CHECK(a.draws == 2 && a.fresh == 1 && b.draws == 1);
  CHECK(px[s.r.y * W + s.r.x] == RW_RGB(0, 0, 51));
  s.hidden = true;
  CHECK(repaint(&d, 1) > 0);
  CHECK_INT(a.draws, 2);
  s.hidden = false;
  s.effect = true; /* with a context of its own in between */
  CHECK(repaint(&d, 1) > 0);
  CHECK(a.draws == 3 && b.draws == 1);
  CHECK(px[s.r.y * W + s.r.x] == RW_RGB(0, 0, 51));

  s.changing = false;
  for (int scale = 2; scale <= 4; ++scale) {
    rw_ui_set_viewport(d.ui, W * scale, H * scale, (float)scale);
    CHECK(repaint(&d, scale) > 0);
    CHECK(a.w == 160 * scale && a.h == 120 * scale && a.draws == 2 + scale && a.fresh == 1);
    CHECK(px[((s.r.y + 120) * scale - 1) * W * scale + s.r.x * scale] == RW_RGB(0, 255, 0));
  }
  rw_gl_free(&s.gl[0]); /* and shown once more */
  CHECK(repaint(&d, 4) > 0);
  CHECK_INT(a.fresh, 2);
  drive_end(&d);
  rw_gl_free(&s.gl[0]);
  rw_gl_free(&s.gl[1]);
}
