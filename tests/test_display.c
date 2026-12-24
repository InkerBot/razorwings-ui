/* Windows that the GPU paints: whatever is in them has to look as if the CPU had painted it. */
#include "test.h"

#include "gpu/display.h"

#include <razorwings/component.h>
#include <razorwings/path.h>
#include <razorwings/surface.h>

#include <stdio.h>
#include <stdlib.h>
#ifdef __linux__
#include <unistd.h>
#endif

enum { W = 400, H = 300, ITEMS = 14, SCENES = 3, FONTS = 6 };
enum { GL_COLOR_BUFFER_BIT = 0x4000, GL_SCISSOR_TEST = 0x0c11, GL_RGBA = 0x1908 };
enum { GL_UNSIGNED_BYTE = 0x1401, GL_READ_FRAMEBUFFER = 0x8ca8, GL_DRAW_BINDING = 0x8ca6 };

static uint32_t shown[W * H * 16], wanted[W * H * 16];

/* ---- A window with anything in it, and another one that is the same but without the GPU ---- */

typedef enum kind {
  RECT,
  PANEL,
  LINE,
  TEXT,
  ICON,
  IMAGE,
  IMAGE_PART,
  SURFACE,
  SHAPE,
  STROKE,
  CUSTOM,
  EFFECT,
  SHADERS,
  SCENE,
  KINDS
} kind;

typedef struct item {
  kind kind;
  rw_rect r, clip;
  rw_color color;
  float opacity;
  int scene, random;
} item;

typedef struct window {
  const item *items; /* the same for both, as everything that is not OpenGL */
  rw_font *const *fonts;
  const rw_surface *surface;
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

/* The same with shaders, one of which works at a lower resolution. */
static const rw_effect shaders = {
    .cpu = invert,
    .reach = 3,
    .shaders = {{"vec4 effect(vec2 at) { return below(at); }", 1},
                {"vec4 effect(vec2 at) { return vec4(1.0 - mix(previous(at), below(at), "
                 "data[0].x).rgb, 1.0); }",
                 0}}};

/* Writes pixels in all ways that there are. */
static void scribble(rw_canvas *cv, rw_rect r, const void *data) {
  const rw_color color = *(const rw_color *)data;
  const rw_canvas physical = rw_canvas_physical(cv);
  (void)physical;
  rw_canvas_rrect(cv, r, 12, color, RW_RGB(0, 0, 0));
  rw_canvas_text(cv, r.x + 6, r.y + 6, "custom", 6u, RW_RGB(255, 255, 255));
  for (int y = (r.y + 4) * cv->scale, x0, x1; y < (r.y + 12) * cv->scale; ++y) {
    uint32_t *row = rw_canvas_row(cv, y, &x0, &x1);
    for (int x = x0; row && x < x1; ++x) {
      if (x % 7 == 0 && x >= r.x * cv->scale && x < (r.x + r.w) * cv->scale)
        row[x] = rw_canvas_native(cv, RW_RGB(255, 200, 0));
      else if (x % 7 == 3 && x >= r.x * cv->scale && x < (r.x + r.w) * cv->scale)
        rw_canvas_blend(&row[x], rw_canvas_native(cv, RW_RGB(0, 200, 0)), 90u);
    }
  }
}

static void draw_path(rw_ui *ui, const item *t) {
  const float x = (float)t->r.x, y = (float)t->r.y, w = (float)t->r.w, h = (float)t->r.h;
  const rw_color end = RW_RGBA(0, 99, 200, t->random % 256);
  const rw_brush brush = t->random % 3 == 0 ? rw_solid(t->color)
                         : t->random % 3 == 1
                             ? rw_linear(x, y, t->color, x + w, y + h / 2.0f, end)
                             : rw_radial(x + w / 2.0f, y + h / 2.0f, h, t->color, end);
  const rw_pen pen = {.width = 0.5f + (float)(t->random % 20),
                      .dash = t->random % 2 ? 9.5f : 0.0f,
                      .gap = 7.0f,
                      .round = t->random % 5 > 2};
  rw_path p = {.crisp = t->random % 7 == 0, .even_odd = t->random % 11 > 5};
  rw_path_ellipse(&p, x + w / 2.0f, y + h / 2.0f, w / 2.0f, h / 2.3f);
  rw_path_move(&p, x + 0.3f, y);
  rw_path_line(&p, x + w, y + h * 0.7f);
  rw_path_cubic(&p, x, y + h, x + w, y - 20.0f, x + 10.0f, y + h);
  if (t->kind == SHAPE)
    rw_draw_fill(ui, &p, brush);
  else
    rw_draw_stroke(ui, &p, pen, brush);
  rw_path_free(&p);
}

static void draw_item(rw_ui *ui, window *w, int i) {
  static const uint32_t pixels[4] = {0xffff0000u, 0x8000ff00u, 0x400000ffu, 0u};
  static const rw_image image = {pixels, 2, 2, 0u};
  static const rw_icon icon = {
      13, 9, {0x1800u, 0x3c00u, 0x7e18u, 0xff38u, 0x3c70u, 0x3ce0u, 0xf0u}};
  static const float data = 0.5f;
  const item *t = &w->items[i];
  switch (t->kind) {
  case RECT:
    rw_draw_rect(ui, t->r, t->color);
    break;
  case PANEL:
    rw_draw_panel(ui, t->r, t->random % 30, t->color,
                  t->random % 4 ? RW_RGBA(200, 90, 10, t->random % 2 ? 255 : 99) : 0u);
    break;
  case LINE:
    rw_draw_line(ui, t->r.x, t->r.y + t->random % 90, t->r.x + t->r.w, t->r.y + t->r.h,
                 t->random % 6, t->color);
    break;
  case TEXT:
    rw_font_push(ui, w->fonts[t->random % FONTS]);
    rw_draw_text(ui, t->r.x, t->r.y, t->color | 0x80000000u, "On top of it, g\xc3\xa4njsW", 20u);
    rw_font_pop(ui);
    break;
  case ICON:
    rw_draw_icon(ui, t->r.x + 40, t->r.y + 40, &icon, t->color);
    break;
  case IMAGE:
    rw_draw_image(ui, t->r, &image);
    break;
  case IMAGE_PART: { /* more than there is, so that something stays free */
    const rw_image all = {w->surface->pixels, w->surface->w, w->surface->h, 0u};
    rw_draw_image_part(ui, t->r, &all, (rw_rect){t->random % 90 - 20, -7, 60, 90}, t->color);
    break;
  }
  case SURFACE:
    rw_draw_surface(ui, t->r, w->surface);
    break;
  case SHAPE:
  case STROKE:
    draw_path(ui, t);
    break;
  case CUSTOM:
    rw_draw_custom(ui, t->r, scribble, &t->color, sizeof(t->color));
    break;
  case EFFECT:
    rw_draw_effect(ui, t->r, &effect, NULL, 0u);
    break;
  case SHADERS:
    rw_draw_effect(ui, t->r, &shaders, &data, sizeof(data));
    break;
  default: {
    char id[8];
    snprintf(id, sizeof(id), "%d", i);
    rw_anchor(ui, RW_ALIGN_START, RW_ALIGN_START, t->r.x, t->r.y);
    rw_gl_show(ui, id, &w->gl[t->scene], t->r.w, t->r.h, 0u);
  }
  }
}

static void view(rw_ui *ui, void *user) {
  window *w = user;
  for (int i = 0; i < ITEMS; ++i) {
    rw_clip_push(ui, w->items[i].clip);
    rw_opacity_begin(ui, w->items[i].opacity);
    draw_item(ui, w, i);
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

/* What is in the target now. */
static void read_target(int w, int h) {
  void (*read)(int, int, int, int, unsigned, unsigned, void *), (*bind)(unsigned, unsigned);
  void (*get)(unsigned, int *);
  int frame = 0;
  *(void **)&read = rwi_gl_function("glReadPixels");
  *(void **)&bind = rwi_gl_function("glBindFramebuffer");
  *(void **)&get = rwi_gl_function("glGetIntegerv");
  get(GL_DRAW_BINDING, &frame);
  bind(GL_READ_FRAMEBUFFER, (unsigned)frame);
  read(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, shown);
}

/* The largest difference of a color, or 255 if nothing is shown. Opacity must be complete. */
static int compare(driver *gpu, driver *cpu, rwi_display *display, int scale, int target) {
  const int w = W * scale, h = H * scale;
  const rw_rect *dirty;
  int count, most = 0;

  rw_ui_invalidate(gpu->ui);
  rw_ui_invalidate(cpu->ui);
  update(gpu);
  update(cpu);
  rw_ui_paint(cpu->ui, wanted, w, RW_PIXEL_RGBA);
  if (!rwi_display_draw(display, target, &dirty, &count))
    return 255;
  read_target(w, h);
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
  t->random = rand();
  t->r = (rw_rect){rand() % W - 40, rand() % H - 40, 20 + rand() % 200, 20 + rand() % 150};
  t->clip = rand() % 3 ? (rw_rect){0, 0, W, H} : (rw_rect){rand() % 200, rand() % 150, 150, 120};
  t->color = RW_RGBA(rand() % 256, rand() % 256, rand() % 256, rand() % 2 ? 255 : rand() % 256);
  t->opacity = rand() % 3 ? 1.0f : (float)(rand() % 100) / 100.0f;
}

/* What is drawn with software cannot be given to other programs, but the rest works. */
static bool export_all(rwi_display *display, int scale) {
  bool ok = true;
  for (int i = 0; i < RWI_TARGETS; ++i) {
    rwi_dmabuf m = {0};
    ok = rwi_display_export(display, i, W * scale, H * scale, &m) && ok;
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

/* Shows the window. Returns the number of rectangles that have been painted. */
static int show_one(driver *d, rwi_display *display, bool *changed) {
  const rw_rect *dirty;
  int n = -1;
  rw_ui_invalidate(d->ui);
  *changed = update(d);
  CHECK(rwi_display_draw(display, 0, &dirty, &n));
  return n;
}

static void test_work(void) {
  static const rwi_native none;
  one o = {.gl = {.draw = count, .user = &o}};
  driver d = drive(one_view, &o);
  rwi_display *display;
  rwi_dmabuf m = {0};
  bool changed;
  CHECK(!rwi_display_open(d.ui, &none)); /* the application has not asked for it */
  rw_ui_set_gpu(d.ui, true);
  display = rwi_display_open(d.ui, &none);
  (void)rwi_display_export(display, 0, W, H, &m);
  close_all(&m);
  CHECK_INT(show_one(&d, display, &changed), 1);
  CHECK_INT(o.draws, 1);
  CHECK_INT(show_one(&d, display, &changed), 0);
  CHECK(!changed && o.draws == 1);
  rw_gl_changed(&o.gl);
  CHECK(show_one(&d, display, &changed) > 0);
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
  rwi_display_close(display);
  drive_end(&d);
  rw_gl_free(&o.gl); /* late, but harmless */
}

/* Effects on effects, all of different sizes: each needs what the last one has made. */
static void nested_view(rw_ui *ui, void *user) {
  static const float data = 0.5f;
  (void)user;
  rw_draw_panel(ui, (rw_rect){10, 10, 200, 150}, 20, RW_RGB(200, 30, 90), RW_RGB(0, 0, 0));
  for (int i = 0; i < 6; ++i)
    rw_draw_effect(ui, (rw_rect){20 + 9 * i, 5 + 13 * i, 160 - 21 * i, 140 - 17 * i}, &shaders,
                   &data, sizeof(data));
}

/* More glyphs, edges, gradients and pixels than there is room for at once. */
static void full_view(rw_ui *ui, void *user) {
  rw_font *const *fonts = user;
  const rw_color color = RW_RGBA(200, 90, 0, 120);
  for (int i = 0; i < 3; ++i)
    rw_draw_custom(ui, (rw_rect){i * 9, i * 5, W, H}, scribble, &color, sizeof(color));
  for (int i = 0; i < 95 * 5; ++i) { /* some of them again */
    const char c = (char)(' ' + i % 95);
    rw_font_push(ui, fonts[i / 95 % 4]);
    rw_draw_text(ui, i % 95 * 4, i % 7 * 40, RW_RGB(250, 240, 230), &c, 1u);
    rw_font_pop(ui);
  }
  for (int i = 0; i < 50; ++i) {
    const float x = (float)(i * 8);
    rw_path p = {0};
    rw_path_ellipse(&p, x, 285.0f, 4.0f, 9.0f);
    rw_draw_fill(ui, &p, rw_linear(x, 0.0f, RW_RGB(i * 5, 0, 0), x + 5.0f, 9.0f, 0xff00ff00u));
    rw_path_free(&p);
  }
  for (int i = 0; i < 60; ++i) {
    const float x = (float)(i % 20 * 20), y = (float)(i / 20 * 70);
    rw_path p = {0};
    for (int k = 0; k < 30; ++k) /* all of it edges */
      rw_path_rect(&p, x + (float)k * 5.0f, y + 0.3f, 2.3f, 66.0f);
    rw_draw_fill(ui, &p,
                 rw_linear(x, y, RW_RGB(i * 3, 200, 0), x + 150.0f, y, RW_RGB(0, i * 3, 255)));
    rw_path_free(&p);
  }
}

static void test_view(rw_view_fn what, void *user, int scale, int most) {
  static const rwi_native none;
  driver gpu = drive(what, user), cpu = drive(what, user);
  rwi_display *display;
  rwi_dmabuf m = {0};
  rw_ui_set_gpu(gpu.ui, true);
  rw_ui_set_viewport(gpu.ui, W * scale, H * scale, (float)scale);
  rw_ui_set_viewport(cpu.ui, W * scale, H * scale, (float)scale);
  display = rwi_display_open(gpu.ui, &none);
  (void)rwi_display_export(display, 0, W * scale, H * scale, &m);
  close_all(&m);
  CHECK(compare(&gpu, &cpu, display, scale, 0) <= most);
  rwi_display_close(display);
  drive_end(&gpu);
  drive_end(&cpu);
}

static void test_full(void) {
  rw_font *fonts[4];
  for (int i = 0; i < 4; ++i)
    fonts[i] = rw_font_create(
        &(rw_font_desc){.family = i % 2 ? "serif" : "sans-serif", .size = 52, .italic = i > 1});
  /* Every edge is rounded, and there are dozens above each other. */
  test_view(full_view, fonts, 4, 12);
  for (int i = 0; i < 4; ++i)
    rw_font_free(fonts[i]);
}

/* ---- Everything, at random ---- */

static void fill_surface(rw_surface *s, rw_rect r) {
  for (int y = r.y; y < r.y + r.h; ++y) {
    for (int x = r.x; x < r.x + r.w; ++x)
      s->pixels[y * s->w + x] = (uint32_t)rand() * 2u ^ (uint32_t)rand();
  }
  rw_surface_changed(s, r);
}

static void open_fonts(rw_font **fonts) {
  fonts[0] = rw_font_create(NULL);
  fonts[1] = rw_font_create(&(rw_font_desc){.weight = 700});
  fonts[2] = rw_font_create(&(rw_font_desc){.italic = true});
  fonts[3] = rw_font_create(&(rw_font_desc){.family = "sans-serif", .size = 15});
  fonts[4] = rw_font_create(&(rw_font_desc){.family = "serif", .size = 90, .italic = true});
  fonts[5] = rw_font_create(&(rw_font_desc){.weight = 700, .italic = true, .size = 32});
  for (int i = 0; i < FONTS; ++i) { /* there may be none in the system */
    if (!fonts[i])
      fonts[i] = rw_font_create(NULL);
  }
}

void test_display(void) {
  static const rwi_native none;
  static const char *const names[KINDS] = {"rect",   "panel",  "line",    "text",  "icon",
                                           "image",  "part",   "surface", "shape", "stroke",
                                           "custom", "effect", "shaders", "scene"};
  float shade = 0.5f;
  item items[ITEMS];
  rw_font *fonts[FONTS];
  rw_surface surface = {0};
  window a = {.items = items, .fonts = fonts, .surface = &surface}, b = a;
  driver gpu, cpu;
  rwi_display *display;
  int most = 0, scale = 1;
  bool exports;

  srand(5);
  open_fonts(fonts);
  rw_surface_resize(&surface, 150, 130);
  fill_surface(&surface, (rw_rect){0, 0, 150, 130});
  for (int i = 0; i < ITEMS; ++i)
    change(&items[i]);
  for (int i = 0; i < SCENES; ++i)
    a.gl[i] = b.gl[i] = (rw_gl){.draw = draw, .user = &shade, .samples = i == 1 ? 4 : 0};
  gpu = drive(view, &a);
  cpu = drive(view, &b);
  rw_ui_set_gpu(gpu.ui, true);
  display = rwi_display_open(gpu.ui, &none);
  if (!display) {
    rwi_gl_context any;
    puts("no OpenGL");
    CHECK(!rwi_gl_open(&any, NULL)); /* it is there, but does not paint what it should */
    goto end;
  }
  test_work();
  test_view(nested_view, NULL, 1, 5);
  test_full();
  exports = export_all(display, 1);
  CHECK(exports || rwi_gl_is_software(renderer()));

  for (int step = 0; step < 900; ++step) {
    int changed = -1;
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
      scale = 1 + rand() % 4;
      rw_ui_set_viewport(gpu.ui, W * scale, H * scale, (float)scale);
      rw_ui_set_viewport(cpu.ui, W * scale, H * scale, (float)scale);
      CHECK_INT(export_all(display, scale), exports);
      break;
    case 3:
      rw_gl_free(&a.gl[rand() % SCENES]);
      break;
    case 4: /* does without, and starts again */
      if (step % 4)
        break;
      rwi_display_close(display);
      rw_ui_invalidate(gpu.ui);
      rw_ui_invalidate(cpu.ui);
      update(&gpu);
      update(&cpu);
      rw_ui_paint(gpu.ui, shown, W * scale, RW_PIXEL_BGRX);
      rw_ui_paint(cpu.ui, wanted, W * scale, RW_PIXEL_BGRX);
      CHECK(memcmp(shown, wanted, (size_t)(W * H * scale * scale) * 4u) == 0);
      display = rwi_display_open(gpu.ui, &none);
      CHECK(display && export_all(display, scale) == exports);
      break;
    case 5: /* sometimes to another address */
      if (rand() % 2) {
        rw_surface_free(&surface);
        rw_surface_resize(&surface, 140 + rand() % 20, 130);
        fill_surface(&surface, (rw_rect){0, 0, surface.w, 130});
      } else {
        fill_surface(&surface, (rw_rect){rand() % 100, rand() % 100, 1 + rand() % 40, 20});
      }
      for (int i = 0; i < ITEMS; ++i) { /* images know nothing of it */
        if (items[i].kind == IMAGE_PART)
          change(&items[i]);
      }
      break;
    default:
      changed = rand() % ITEMS;
      change(&items[changed]);
    }
    if (!display)
      break;
    {
      const int d = compare(&gpu, &cpu, display, scale, step % RWI_TARGETS);
      if (d > 5 && most <= 5)
        fprintf(stderr, "step %d, scale %d: difference %d after %s %d\n", step, scale, d,
                changed >= 0 ? names[items[changed].kind] : "something else",
                changed >= 0 ? items[changed].random : 0);
      most = d > most ? d : most;
    }
  }
  printf("largest difference: %d\n", most);
  CHECK(most <= 5); /* rounding of translucent things, several of them above each other */

end:
  if (display)
    rwi_display_close(display);
  drive_end(&gpu);
  drive_end(&cpu);
  for (int i = 0; i < SCENES; ++i) {
    rw_gl_free(&a.gl[i]);
    rw_gl_free(&b.gl[i]);
  }
  for (int i = 0; i < FONTS; ++i)
    rw_font_free(fonts[i]);
  rw_surface_free(&surface);
}
