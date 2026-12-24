/* Components that draw themselves: a chart, a curve to drag, a pie that knows its slices, and
 * pixels computed one by one, in which one can move around. See path.h, and component.h. */
#include <razorwings/razorwings.h>

#include <stdio.h>
#include <string.h>

typedef struct drawing {
  int kind; /* of the chart */
  int slice;
  bool crisp, moving;
  float zoom;
  rw_point handles[2]; /* 0..1 from the lower left corner */
  double x, y;         /* middle of the fractal */
  int steps;
} drawing;

#define START_X (-0.745)
#define START_Y 0.11

/* The same color with another alpha. */
static rw_color fade(rw_color c, unsigned alpha) { return (c & 0xffffffu) | (uint32_t)alpha << 24; }

/* ---- Chart ---- */

static void chart(rw_ui *ui, const drawing *d) {
  static const float values[] = {12, 18, 15, 26, 31, 24, 38, 35, 47, 44, 58, 52};
  enum { COUNT = sizeof(values) / sizeof(values[0]) };
  const rw_theme *t = rw_get_theme(ui);
  rw_color color = t->tone[RW_TONE_ACCENT].fg;
  rw_rect r = rw_layout(ui, RW_FILL, 150);
  rw_interaction it = rw_interact(ui, rw_make_id(ui, "chart"), r, 0u);
  float left = (float)r.x, bottom = (float)(r.y + r.h), step = (float)r.w / COUNT;
  rw_path p = {.crisp = d->crisp};

  for (int i = 1; i < 4; ++i) {
    float y = (float)(r.y + r.h * i / 4) + 0.5f;
    rw_path_move(&p, left, y);
    rw_path_line(&p, left + (float)r.w, y);
  }
  rw_draw_stroke(ui, &p, (rw_pen){.width = 1, .dash = 4, .gap = 4}, rw_solid(t->line));
  rw_path_clear(&p);

  if (d->kind == 1) { /* bars, round at the top */
    for (int i = 0; i < COUNT; ++i) {
      float h = values[i] * 2.4f, x = left + step * ((float)i + 0.2f);
      rw_path_rrect(&p, x, bottom - h, step * 0.6f, h + 6.0f, 4.0f);
    }
    rw_clip_push(ui, r);
    rw_draw_fill(ui, &p, rw_linear(0, (float)r.y, color, 0, bottom, fade(color, 70)));
    rw_clip_pop(ui);
  } else { /* a smooth line, and what is below it */
    for (int pass = 0; pass < 2; ++pass) {
      float x = left + step / 2, y = bottom - values[0] * 2.4f;
      rw_path_clear(&p);
      rw_path_move(&p, x, y);
      for (int i = 1; i < COUNT; ++i) {
        float x1 = x + step, y1 = bottom - values[i] * 2.4f;
        rw_path_cubic(&p, x + step / 2, y, x + step / 2, y1, x1, y1);
        x = x1, y = y1;
      }
      if (pass == 0) {
        rw_path_line(&p, x, bottom);
        rw_path_line(&p, left + step / 2, bottom);
        rw_draw_fill(ui, &p, rw_linear(0, (float)r.y, fade(color, 110), 0, bottom, fade(color, 0)));
      } else {
        rw_draw_stroke(ui, &p, (rw_pen){.width = 2, .round = true}, rw_solid(color));
      }
    }
  }
  if (it.hovered) {
    char text[16];
    int i = r.w > 0 ? (it.mouse_x - r.x) * COUNT / r.w : 0, w;
    i = i < 0 ? 0 : i >= COUNT ? COUNT - 1 : i;
    float x = left + step * ((float)i + 0.5f), y = bottom - values[i] * 2.4f;
    rw_path_clear(&p);
    rw_path_ellipse(&p, x, y, 4, 4);
    rw_draw_fill(ui, &p, rw_solid(t->background));
    rw_draw_stroke(ui, &p, (rw_pen){.width = 2}, rw_solid(t->text));
    (void)snprintf(text, sizeof(text), "%.0f", (double)values[i]);
    w = rw_measure_text(ui, text, strlen(text), 0).w;
    rw_draw_text(ui, (int)x - w / 2, (int)y - 24, t->text, text, strlen(text));
  }
  rw_path_free(&p);
}

/* ---- Curve ---- */

static bool curve(rw_ui *ui, drawing *d) {
  const rw_theme *t = rw_get_theme(ui);
  rw_rect r = rw_layout(ui, RW_FILL, 150), in = rw_inset(r, 12, 12);
  rw_point at[2];
  rw_path p = {.crisp = d->crisp};
  bool changed = false;

  rw_draw_panel(ui, r, t->control_radius, t->field, t->control.border);
  for (int i = 0; i < 2; ++i) {
    rw_id id = rw_child_id(rw_make_id(ui, "curve"), i ? "end" : "start");
    rw_rect grip = {in.x + (int)(d->handles[i].x * (float)in.w) - 9,
                    in.y + (int)((1.0f - d->handles[i].y) * (float)in.h) - 9, 18, 18};
    rw_interaction it = rw_interact(ui, id, grip, RW_DRAGGABLE);
    if (it.hovered || it.held)
      rw_set_cursor(ui, RW_CURSOR_HAND);
    if (it.held && !it.pressed && in.w > 0) {
      float x = (float)(it.mouse_x - in.x) / (float)in.w;
      float y = 1.0f - (float)(it.mouse_y - in.y) / (float)in.h;
      d->handles[i].x = x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x;
      d->handles[i].y = y < 0.0f ? 0.0f : y > 1.0f ? 1.0f : y;
      changed = true;
    }
    at[i].x = (float)in.x + d->handles[i].x * (float)in.w;
    at[i].y = (float)in.y + (1.0f - d->handles[i].y) * (float)in.h;
  }

  rw_path_move(&p, (float)in.x, (float)(in.y + in.h));
  rw_path_line(&p, at[0].x, at[0].y);
  rw_path_move(&p, (float)(in.x + in.w), (float)in.y);
  rw_path_line(&p, at[1].x, at[1].y);
  rw_draw_stroke(ui, &p, (rw_pen){.width = 1}, rw_solid(t->text_muted));
  rw_path_clear(&p);
  rw_path_move(&p, (float)in.x, (float)(in.y + in.h));
  rw_path_cubic(&p, at[0].x, at[0].y, at[1].x, at[1].y, (float)(in.x + in.w), (float)in.y);
  rw_draw_stroke(ui, &p, (rw_pen){.width = 3, .round = true},
                 rw_linear((float)in.x, 0, t->tone[RW_TONE_ACCENT].fg, (float)(in.x + in.w), 0,
                           t->tone[RW_TONE_SPECIAL].fg));
  rw_path_clear(&p);
  for (int i = 0; i < 2; ++i)
    rw_path_ellipse(&p, at[i].x, at[i].y, 5, 5);
  rw_draw_fill(ui, &p, rw_solid(t->text));
  rw_path_free(&p);
  return changed;
}

/* ---- Pie ---- */

static void pie(rw_ui *ui, drawing *d) {
  static const float shares[] = {0.38f, 0.27f, 0.2f, 0.15f};
  static const rw_tone tones[] = {RW_TONE_ACCENT, RW_TONE_SUCCESS, RW_TONE_WARNING,
                                  RW_TONE_SPECIAL};
  const rw_theme *t = rw_get_theme(ui);
  rw_rect r = rw_layout(ui, RW_FILL, 150);
  rw_interaction it = rw_interact(ui, rw_make_id(ui, "pie"), r, 0u);
  float cx = (float)r.x + (float)r.w / 2, cy = (float)r.y + 75, from = -90;
  char text[16];
  int w, over = -1;

  for (int i = 0; i < 4; ++i) {
    float to = from + shares[i] * 360, radius = i == d->slice ? 70.0f : 62.0f;
    rw_path p = {.crisp = d->crisp};
    rw_path_arc(&p, cx, cy, radius, from, to);
    rw_path_arc(&p, cx, cy, 34, to, from);
    rw_path_close(&p);
    if (it.hovered && rw_path_contains(&p, (float)it.mouse_x, (float)it.mouse_y))
      over = i;
    rw_draw_fill(ui, &p, rw_solid(t->tone[tones[i]].fg));
    rw_draw_stroke(ui, &p, (rw_pen){.width = 2}, rw_solid(t->surface));
    rw_path_free(&p);
    from = to;
  }
  if (over >= 0)
    rw_set_cursor(ui, RW_CURSOR_HAND);
  if (it.clicked && over >= 0 && over != d->slice) {
    d->slice = over;
    rw_again(ui);
  }
  (void)snprintf(text, sizeof(text), "%.0f%%", (double)shares[d->slice] * 100.0);
  w = rw_measure_text(ui, text, strlen(text), 0).w;
  rw_draw_text(ui, (int)cx - w / 2, (int)cy - rw_get_text_h(ui) / 2, t->text, text, strlen(text));
}

/* ---- Pixels ---- */

typedef struct fractal {
  double x, y, size;
  int steps;
  rw_color inside, near_edge;
} fractal;

/* Runs while the window is painted, and only for pixels that have to be painted. */
static void paint_fractal(rw_canvas *cv, rw_rect r, const void *data) {
  const fractal *f = data;
  int s = cv->scale, x0, x1;
  for (int y = r.y * s; y < (r.y + r.h) * s; ++y) {
    uint32_t *row = rw_canvas_row(cv, y, &x0, &x1);
    for (int x = x0; row && x < x1; ++x) {
      double a = f->x + ((double)(x - r.x * s) / (r.w * s) - 0.5) * f->size;
      double b = f->y + ((double)(y - r.y * s) / (r.h * s) - 0.5) * f->size * r.h / r.w;
      double u = a, v = b;
      int n = 0;
      for (; n < f->steps && u * u + v * v < 4.0; ++n) {
        double next = u * u - v * v + a;
        v = 2.0 * u * v + b;
        u = next;
      }
      row[x] = rw_canvas_native(cv, f->inside);
      if (n < f->steps)
        rw_canvas_blend(&row[x], rw_canvas_native(cv, f->near_edge),
                        (uint32_t)(255 * n / f->steps));
    }
  }
}

static double fractal_size(float zoom) { return 3.2 / (1.0 + (double)(zoom * zoom) * 60.0); }

/* The wheel zooms, any mouse button moves, and so do the arrow keys. */
static void look_around(rw_ui *ui, drawing *d, rw_rect r) {
  typedef struct grabbed {
    double x, y;
    int mouse_x, mouse_y;
  } grabbed;
  rw_id id = rw_make_id(ui, "fractal");
  rw_interaction it =
      rw_interact(ui, id, r, RW_FOCUSABLE | RW_DRAGGABLE | RW_ANY_BUTTON | RW_WHEEL);
  grabbed *g = rw_state_data(ui, id, sizeof(*g));
  double size = fractal_size(d->zoom), step = size * rw_frame_ms(ui) / 1500.0;

  if (it.pressed)
    *g = (grabbed){d->x, d->y, it.mouse_x, it.mouse_y};
  if (it.held && it.moved && r.w > 0) {
    d->x = g->x - (it.mouse_x - g->mouse_x) * size / r.w;
    d->y = g->y - (it.mouse_y - g->mouse_y) * size / r.w;
    rw_set_cursor(ui, RW_CURSOR_HAND);
  }
  if (it.wheel_y != 0 && r.w > 0) { /* what is under the pointer stays there */
    float zoom = d->zoom - 0.05f * (float)it.wheel_y / RW_WHEEL_NOTCH;
    d->zoom = zoom < 0.0f ? 0.0f : zoom > 1.0f ? 1.0f : zoom;
    size -= fractal_size(d->zoom);
    d->x += (it.mouse_x - r.x - r.w / 2) * size / r.w;
    d->y += (it.mouse_y - r.y - r.h / 2) * size / r.w;
  }
  if (it.focused) {
    int x = rw_key_held(ui, RW_KEY_RIGHT) - rw_key_held(ui, RW_KEY_LEFT);
    int y = rw_key_held(ui, RW_KEY_DOWN) - rw_key_held(ui, RW_KEY_UP);
    d->x += x * step;
    d->y += y * step;
    if (x != 0 || y != 0)
      rw_next_frame(ui);
  }
  d->x = d->x < -2.5 ? -2.5 : d->x > 1.5 ? 1.5 : d->x;
  d->y = d->y < -1.5 ? -1.5 : d->y > 1.5 ? 1.5 : d->y;

  RW_CONTEXT_MENU(ui, "view") {
    if (rw_menu_item(ui, "Back to the start"))
      d->x = START_X, d->y = START_Y, d->zoom = 0.0f;
    RW_SUBMENU(ui, "Detail") {
      static const char *const names[] = {"Low", "Medium", "High"};
      for (int i = 0; i < 3; ++i)
        if (rw_menu_item(ui, names[i]))
          d->steps = 30 << i;
    }
  }
}

static void pixels(rw_ui *ui, drawing *d) {
  const rw_theme *t = rw_get_theme(ui);
  rw_rect r = rw_layout(ui, RW_FILL, 150);
  float seconds = d->moving ? (float)(rw_time_ms(ui) % 20000u) / 1000.0f : 0.0f;
  float phase = seconds < 10.0f ? seconds : 20.0f - seconds;
  fractal f;
  look_around(ui, d, r);
  memset(&f, 0, sizeof(f));
  f.x = d->x;
  f.y = d->y;
  f.size = fractal_size(d->zoom) / (1.0 + (double)phase);
  f.steps = d->steps;
  f.inside = t->field;
  f.near_edge = t->tone[RW_TONE_WARNING].fg;
  rw_draw_custom(ui, r, paint_fractal, &f, sizeof(f));
  if (d->moving)
    rw_wake_after(ui, 33);
}

/* ---- Window ---- */

void drawing_view(rw_ui *ui, void *user) {
  static const char *const kinds[] = {"Line", "Bars"};
  drawing *d = user;
  RW_SCROLL(ui, "page") {
    RW_ROW(ui) {
      rw_checkbox(ui, "Pixelated", &d->crisp);
      rw_spacer(ui);
      rw_width(ui, 160);
      rw_tabs(ui, kinds, 2, &d->kind);
    }
    RW_GRID(ui, 280) {
      RW_CARD(ui) {
        rw_section(ui, "Chart", NULL);
        chart(ui, d);
      }
      RW_CARD(ui) {
        rw_section(ui, "Curve", "drag the ends");
        curve(ui, d);
      }
      RW_CARD(ui) {
        rw_section(ui, "Shares", "click one");
        pie(ui, d);
      }
      RW_CARD(ui) {
        rw_section(ui, "Pixels", "drag, wheel, right click");
        pixels(ui, d);
        RW_ROW(ui) {
          rw_checkbox(ui, "Move", &d->moving);
          rw_flex(ui, 1);
          rw_slider(ui, "##zoom", &d->zoom, 0.0f, 1.0f);
        }
      }
    }
  }
}

drawing drawing_state = {
    .handles = {{0.15f, 0.85f}, {0.6f, 0.95f}}, .x = START_X, .y = START_Y, .steps = 60};

#ifndef RW_NO_MAIN
static const rw_app app = {
    .title = "Drawing", .width = 720, .height = 520, .view = drawing_view, .user = &drawing_state};
RW_MAIN(app)
#endif
