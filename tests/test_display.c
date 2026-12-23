/* Windows that the GPU shows: whatever is in them has to look as if the CPU had painted it. */
#include "test.h"

#include "gpu/display.h"

#include <razorwings/component.h>
#include <razorwings/path.h>

#include <stdio.h>
#include <stdlib.h>
#ifdef __linux__
#include <unistd.h>
#endif

enum { W = 400, H = 300, ITEMS = 9, SCENES = 3 };
enum { GL_COLOR_BUFFER_BIT = 0x4000, GL_SCISSOR_TEST = 0x0c11, GL_RGBA = 0x1908 };
enum { GL_UNSIGNED_BYTE = 0x1401 };

static uint32_t ours[W * H * 16], shown[W * H * 16], wanted[W * H * 16];

/* ---- A window with anything in it, and another one that is the same but without the GPU ---- */

typedef enum kind { RECT, PANEL, TEXT, IMAGE, SHAPE, EFFECT, SCENE, KINDS } kind;

typedef struct item {
  kind kind;
  rw_rect r, clip;
  rw_color color;
  float opacity;
  int scene;
} item;

typedef struct window {
  const item *items; /* the same for both */
  rw_gl gl[SCENES];
  bool popup;
} window;

/* Four colors, so that it can be seen what is up and what is left. */
static void draw(const rw_gl_frame *f, void *user) {
  void (*color)(float, float, float, float), (*clear)(unsigned), (*enable)(unsigned);
  void (*scissor)(int, int, int, int);
  const float shade = *(const float *)user;
  *(void **)&color = f->function("glClearColor");
  *(void **)&clear = f->function("glClear");
  *(void **)&enable = f->function("glEnable");
  *(void **)&scissor = f->function("glScissor");
  enable(GL_SCISSOR_TEST);
  for (int i = 0; i < 4; ++i) {
    scissor(i % 2 * (f->w / 2), i / 2 * (f->h / 2), f->w, f->h);
    color(i % 2 ? 1.0f : 0.0f, i / 2 ? 0.8f : 0.2f, shade, i == 3 ? 0.3f : 0.0f);
    clear(GL_COLOR_BUFFER_BIT);
  }
}

static void invert(rw_canvas *out, const rw_canvas *below, rw_rect r, const void *data) {
  (void)data;
  for (int y = r.y * out->scale, x0, x1, b0, b1; y < (r.y + r.h) * out->scale; ++y) {
    uint32_t *row = rw_canvas_row(out, y, &x0, &x1), *from = rw_canvas_row(below, y, &b0, &b1);
    for (int x = x0; row && from && x < x1; ++x)
      row[x] = ~from[x];
  }
}
static const rw_effect effect = {.cpu = invert, .reach = 2};

static void view(rw_ui *ui, void *user) {
  static const uint32_t pixels[4] = {0xffff0000u, 0x8000ff00u, 0x400000ffu, 0u};
  static const rw_image image = {pixels, 2, 2, 0u};
  window *w = user;
  for (int i = 0; i < ITEMS; ++i) {
    const item *t = &w->items[i];
    char id[8];
    snprintf(id, sizeof(id), "%d", i);
    rw_clip_push(ui, t->clip);
    rw_opacity_begin(ui, t->opacity);
    switch (t->kind) {
    case RECT:
      rw_draw_rect(ui, t->r, t->color);
      break;
    case PANEL:
      rw_draw_panel(ui, t->r, 9, t->color, RW_RGB(200, 90, 10));
      break;
    case TEXT:
      rw_draw_text(ui, t->r.x, t->r.y, t->color, "On top of it", 12u);
      break;
    case IMAGE:
      rw_draw_image(ui, t->r, &image);
      break;
    case SHAPE: {
      rw_path p = {0};
      rw_path_ellipse(&p, (float)t->r.x + 50.0f, (float)t->r.y + 40.0f, 45.5f, 30.0f);
      rw_draw_fill(ui, &p, rw_linear(0.0f, 0.0f, t->color, (float)W, 0.0f, RW_RGB(0, 99, 200)));
      rw_path_free(&p);
      break;
    }
    case EFFECT:
      rw_draw_effect(ui, t->r, &effect, NULL, 0u);
      break;
    default:
      rw_anchor(ui, RW_ALIGN_START, RW_ALIGN_START, t->r.x, t->r.y);
      rw_gl_show(ui, id, &w->gl[t->scene], t->r.w, t->r.h, 0u);
    }
    rw_opacity_end(ui);
    rw_clip_pop(ui);
  }
  if (w->popup && !rw_popup_is_open(ui, rw_make_id(ui, "popup")))
    rw_popup_open(ui, rw_make_id(ui, "popup"));
  if (rw_popup_begin(ui, rw_make_id(ui, "popup"), (rw_rect){40, 30, 80, 20}, 150)) {
    rw_text(ui, "Above everything"); /* fades in */
    rw_gl_show(ui, "in it", &w->gl[0], 100, 50, 0u);
    rw_popup_end(ui);
  }
}

static void close_all(const rwi_dmabuf *m) {
#ifdef __linux__ /* only there they can be opened */
  for (int i = 0; i < m->planes; ++i)
    close(m->fd[i]);
#else
  (void)m;
#endif
}

/* ---- Comparing ---- */

/* The largest difference of a color, or 255 if nothing is shown. Opacity must be complete. */
static int compare(driver *gpu, driver *cpu, rwi_display *display, int scale, int target) {
  const rwi_display_functions *f = rwi_display_functions_of(gpu->ui);
  void (*read)(int, int, int, int, unsigned, unsigned, void *);
  const int w = W * scale, h = H * scale;
  const rw_rect *dirty;
  int count, most = 0;

  rw_ui_invalidate(gpu->ui);
  rw_ui_invalidate(cpu->ui);
  update(gpu);
  update(cpu);
  count = rw_ui_repaint(gpu->ui, ours, w, RW_PIXEL_BGRX, &dirty);
  rw_ui_paint(cpu->ui, wanted, w, RW_PIXEL_RGBA);
  if (!f->draw(display, target, ours, w, h, dirty, count))
    return 255;
  *(void **)&read = rwi_gl_function("glReadPixels");
  read(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, shown);
  for (int i = 0; i < w * h; ++i) {
    for (int shift = 0; shift < 32; shift += 8) {
      int d = abs((int)(shown[i] >> shift & 255u) - (int)(wanted[i] >> shift & 255u));
      most = d > most ? d : most;
    }
  }
  return most;
}

static void change(item *t) {
  t->kind = rand() % KINDS;
  t->scene = rand() % SCENES;
  t->r = (rw_rect){rand() % W - 40, rand() % H - 40, 20 + rand() % 200, 20 + rand() % 150};
  t->clip = rand() % 3 ? (rw_rect){0, 0, W, H} : (rw_rect){rand() % 200, rand() % 150, 150, 120};
  t->color = RW_RGBA(rand() % 256, rand() % 256, rand() % 256, rand() % 2 ? 255 : rand() % 256);
  t->opacity = rand() % 3 ? 1.0f : (float)(rand() % 100) / 100.0f;
}

/* What is drawn with software cannot be given to other programs, but the rest works. */
static bool export_all(driver *d, rwi_display *display, int scale) {
  bool ok = true;
  for (int i = 0; i < RWI_TARGETS; ++i) {
    rwi_dmabuf m = {0};
    ok = rwi_display_functions_of(d->ui)->export(display, i, W * scale, H * scale, &m) && ok;
    ok = ok && m.w == W * scale && m.h == H * scale;
    ok = ok && (m.surface || (m.planes > 0 && m.stride[0] >= W * scale * 4));
    close_all(&m);
  }
  return ok;
}

static const char *renderer(void) {
  const char *(*get)(unsigned);
  *(void **)&get = rwi_gl_function("glGetString");
  return get(0x1f01);
}

/* ---- Work that is not done ---- */

typedef struct one {
  rw_gl gl;
  int draws;
  bool hidden, effect;
} one;

static void count(const rw_gl_frame *f, void *user) {
  static const float shade = 0.5f;
  draw(f, (void *)&shade);
  ++((one *)user)->draws;
}

static void one_view(rw_ui *ui, void *user) {
  one *o = user;
  rw_text(ui, "Text");
  if (!o->hidden)
    rw_gl_show(ui, "one", &o->gl, 200, 100, 0u);
  if (o->effect)
    rw_draw_effect(ui, (rw_rect){50, 40, 30, 30}, &effect, NULL, 0u);
}

/* Shows the window. Returns the number of rectangles that the CPU has painted. */
static int show_one(driver *d, rwi_display *display, bool *changed) {
  const rw_rect *dirty;
  int n;
  rw_ui_invalidate(d->ui);
  *changed = update(d);
  n = rw_ui_repaint(d->ui, ours, W, RW_PIXEL_BGRX, &dirty);
  CHECK(rwi_display_functions_of(d->ui)->draw(display, 0, ours, W, H, dirty, n));
  return n;
}

static void test_work(void) {
  static const rwi_native none;
  one o = {.gl = {.draw = count, .user = &o}};
  driver d = drive(one_view, &o);
  const rwi_display_functions *f = rwi_display_functions_of(d.ui);
  rwi_display *display;
  rwi_dmabuf m = {0};
  bool changed;
  CHECK(!f->open(d.ui, &none)); /* the application has not asked for it */
  rw_ui_set_gpu(d.ui, true);
  display = f->open(d.ui, &none);
  (void)f->export(display, 0, W, H, &m);
  close_all(&m);
  CHECK_INT(show_one(&d, display, &changed), 1);
  CHECK_INT(o.draws, 1);
  CHECK_INT(show_one(&d, display, &changed), 0);
  CHECK(!changed && o.draws == 1);
  rw_gl_changed(&o.gl); /* a new picture of the window, but nothing to paint */
  CHECK_INT(show_one(&d, display, &changed), 0);
  CHECK(changed && o.draws == 2);
  o.effect = true; /* looks at the scene */
  CHECK(show_one(&d, display, &changed) > 0);
  rw_gl_changed(&o.gl);
  CHECK(show_one(&d, display, &changed) > 0);
  CHECK(changed && o.draws == 3);
  o.effect = false;
  o.hidden = true;
  CHECK(show_one(&d, display, &changed) > 0);
  rw_gl_changed(&o.gl);
  CHECK_INT(show_one(&d, display, &changed), 0);
  CHECK(!changed && o.draws == 3);
  rw_gl_free(&o.gl);
  o.hidden = false;
  CHECK(show_one(&d, display, &changed) > 0);
  CHECK_INT(o.draws, 4);
  f->close(display);
  drive_end(&d);
  rw_gl_free(&o.gl); /* late, but harmless */
}

void test_display(void) {
  static const rwi_native none;
  float shade = 0.5f;
  item items[ITEMS];
  window a = {.items = items}, b = a;
  driver gpu, cpu;
  rwi_display *display;
  const rwi_display_functions *f;
  int most = 0, scale = 1;
  bool exports;

  srand(5);
  for (int i = 0; i < ITEMS; ++i)
    change(&items[i]);
  items[0] = (item){SCENE, {10, 10, 200, 100}, {0, 0, W, H}, 0u, 1.0f, 0};
  for (int i = 0; i < SCENES; ++i)
    a.gl[i] = b.gl[i] = (rw_gl){.draw = draw, .user = &shade, .samples = i == 1 ? 4 : 0};
  gpu = drive(view, &a);
  cpu = drive(view, &b);
  rw_ui_set_gpu(gpu.ui, true);
  f = rwi_display_functions_of(gpu.ui);
  display = f->open(gpu.ui, &none);
  if (!display) {
    puts("no OpenGL");
    goto end;
  }
  test_work();
  exports = export_all(&gpu, display, 1);
  CHECK(exports || rwi_gl_is_software(renderer()));

  for (int step = 0; step < 700; ++step) {
    switch (rand() % 12) {
    case 0:
      shade = (float)(rand() % 11) / 10.0f;
      for (int i = 0; i < SCENES; ++i) {
        rw_gl_changed(&a.gl[i]);
        rw_gl_changed(&b.gl[i]);
      }
      break;
    case 1:
      a.popup = b.popup = !a.popup;
      if (!a.popup) {
        rw_ui_key(gpu.ui, RW_KEY_ESCAPE, 0u);
        rw_ui_key(cpu.ui, RW_KEY_ESCAPE, 0u);
      }
      break;
    case 2:
      if (step % 5)
        break;
      scale = 1 + rand() % 3;
      rw_ui_set_viewport(gpu.ui, W * scale, H * scale, (float)scale);
      rw_ui_set_viewport(cpu.ui, W * scale, H * scale, (float)scale);
      CHECK_INT(export_all(&gpu, display, scale), exports);
      break;
    case 3:
      rw_gl_free(&a.gl[rand() % SCENES]);
      break;
    case 4: /* does without, and starts again */
      if (step % 4)
        break;
      f->close(display);
      rw_ui_invalidate(gpu.ui);
      rw_ui_invalidate(cpu.ui);
      update(&gpu);
      update(&cpu);
      rw_ui_paint(gpu.ui, ours, W * scale, RW_PIXEL_BGRX);
      rw_ui_paint(cpu.ui, wanted, W * scale, RW_PIXEL_BGRX);
      CHECK(memcmp(ours, wanted, (size_t)(W * H * scale * scale) * 4u) == 0);
      display = f->open(gpu.ui, &none);
      CHECK(display && export_all(&gpu, display, scale) == exports);
      break;
    default:
      change(&items[rand() % ITEMS]);
    }
    if (!display)
      break;
    {
      int d = compare(&gpu, &cpu, display, scale, step % RWI_TARGETS);
      if (d > 3 && most <= 3)
        fprintf(stderr, "step %d: difference %d\n", step, d);
      most = d > most ? d : most;
    }
  }
  CHECK(most <= 3); /* rounding of translucent things, several of them above each other */

end:
  if (display)
    f->close(display);
  drive_end(&gpu);
  drive_end(&cpu);
  for (int i = 0; i < SCENES; ++i) {
    rw_gl_free(&a.gl[i]);
    rw_gl_free(&b.gl[i]);
  }
}
