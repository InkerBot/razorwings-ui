/* Choosing colors. */
#include "input.h"

#include <stdio.h>
#include <string.h>

#define FIELD_H 130
#define BAR_H 14
#define SWATCH_W 26

/* ---- Hue, saturation and value, all from 0 to 1 ---- */

typedef struct hsv {
  float h, s, v;
} hsv;

static float clamp01(float x) { return x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x; }
static uint32_t to_byte(float x) { return (uint32_t)(clamp01(x) * 255.0f + 0.5f); }

static rw_color from_hsv(hsv c) {
  const float h = clamp01(c.h) * 6.0f;
  float part[3];
  for (int i = 0; i < 3; ++i) { /* red, green, blue: the same curve, shifted */
    float x = h + (float)((3 - i) % 3) * 2.0f;
    x = x >= 6.0f ? x - 6.0f : x;
    x = x < 3.0f ? 2.0f - x : x - 4.0f;
    part[i] = c.v * (1.0f - c.s * (1.0f - clamp01(x)));
  }
  return RW_RGB(to_byte(part[0]), to_byte(part[1]), to_byte(part[2]));
}

/* Gray has no hue, and black no saturation either: these stay what they were. */
static hsv to_hsv(rw_color color, hsv before) {
  const float r = (float)(color >> 16 & 255u) / 255.0f, g = (float)(color >> 8 & 255u) / 255.0f;
  const float b = (float)(color & 255u) / 255.0f;
  const float top = r > g ? (r > b ? r : b) : (g > b ? g : b);
  const float low = r < g ? (r < b ? r : b) : (g < b ? g : b), range = top - low;
  hsv c = {before.h, top > 0.0f ? range / top : before.s, top};
  if (range > 0.0f) {
    c.h = top == r ? (g - b) / range : top == g ? 2.0f + (b - r) / range : 4.0f + (r - g) / range;
    c.h = (c.h < 0.0f ? c.h + 6.0f : c.h) / 6.0f;
  }
  return c;
}

/* ---- Picker ---- */

typedef struct picker {
  hsv c;
  rw_color made; /* what it stands for, to notice when the app has changed the color */
  bool known;
} picker;

static void gradient(rw_ui *ui, rw_rect r, rw_color a, rw_color b, bool down) {
  rw_path p = {0};
  const float x = (float)r.x, y = (float)r.y, w = (float)r.w, h = (float)r.h;
  rw_path_rect(&p, x, y, w, h);
  rw_draw_fill(ui, &p, rw_linear(x, y, a, down ? x : x + w, down ? y + h : y, b));
  rw_path_free(&p);
}

/* Squares behind translucent colors. */
static void checkers(rw_ui *ui, rw_rect r) {
  rw_draw_rect(ui, r, RW_RGB(200, 200, 200));
  for (int y = 0; y < r.h; y += 5) {
    for (int x = (y / 5 & 1) * 5; x < r.w; x += 10)
      rw_draw_rect(ui, rw_intersect((rw_rect){r.x + x, r.y + y, 5, 5}, r), RW_RGB(140, 140, 140));
  }
}

static float by_keys(rw_ui *ui, float at, float step, int less, int more) {
  return clamp01(at + step * (float)(rw_take_key(ui, 0u, more) - rw_take_key(ui, 0u, less)));
}

/* Saturation to the right, value upwards. */
static bool shades(rw_ui *ui, hsv *c) {
  const rw_theme *t = rw_get_theme(ui);
  const hsv before = *c;
  rw_id id = rw_make_id(ui, "shades");
  rw_rect r = rw_layout(ui, RW_FILL, FIELD_H), dot;
  rw_interaction it = rw_interact(ui, id, r, RW_FOCUSABLE | RW_DRAGGABLE);
  if (it.held) {
    c->s = clamp01((float)(it.mouse_x - r.x) / (float)rwi_maxi(r.w - 1, 1));
    c->v = 1.0f - clamp01((float)(it.mouse_y - r.y) / (float)rwi_maxi(r.h - 1, 1));
  }
  if (it.focused) {
    c->s = by_keys(ui, c->s, 0.02f, RW_KEY_LEFT, RW_KEY_RIGHT);
    c->v = by_keys(ui, c->v, 0.02f, RW_KEY_DOWN, RW_KEY_UP);
  }
  gradient(ui, r, RW_RGB(255, 255, 255), from_hsv((hsv){c->h, 1.0f, 1.0f}), false);
  gradient(ui, r, 0u, RW_RGB(0, 0, 0), true);
  rw_draw_panel(ui, r, 0, 0u, it.focus_ring ? t->text : t->border);
  dot = (rw_rect){r.x + (int)(c->s * (float)(r.w - 1) + 0.5f) - 5,
                  r.y + (int)((1.0f - c->v) * (float)(r.h - 1) + 0.5f) - 5, 11, 11};
  rw_draw_panel(ui, dot, 5, 0u, RW_RGB(0, 0, 0));
  rw_draw_panel(ui, rw_inset(dot, 1, 1), 4, 0u, RW_RGB(255, 255, 255));
  return c->s != before.s || c->v != before.v;
}

/* Bar with a knob, on top of what `paint` has drawn. */
static bool bar(rw_ui *ui, rw_rect r, rw_interaction it, float *at) {
  const rw_theme *t = rw_get_theme(ui);
  const float before = *at;
  rw_rect knob;
  if (it.held)
    *at = clamp01((float)(it.mouse_x - r.x) / (float)rwi_maxi(r.w - 1, 1));
  if (it.focused)
    *at = by_keys(ui, *at, 0.01f, RW_KEY_LEFT, RW_KEY_RIGHT);
  rw_draw_panel(ui, r, 0, 0u, it.focus_ring ? t->text : t->border);
  knob = (rw_rect){r.x + (int)(*at * (float)(r.w - 1) + 0.5f) - 3, r.y - 1, 7, r.h + 2};
  rw_draw_panel(ui, knob, 2, RW_RGB(255, 255, 255), RW_RGB(0, 0, 0));
  return *at != before;
}

static bool pick(rw_ui *ui, rw_id id, rw_color *color, bool opacity) {
  picker *p = rw_state_data(ui, id, sizeof(*p));
  const rw_color before = *color;
  uint32_t alpha = opacity ? *color >> 24 : 255u;
  bool changed;
  rw_interaction it;
  rw_rect r;
  if (!p->known || p->made != (*color | 0xff000000u)) {
    p->c = to_hsv(*color, p->c);
    p->made = *color | 0xff000000u;
    p->known = true;
  }
  changed = shades(ui, &p->c);

  r = rw_layout(ui, RW_FILL, BAR_H);
  it = rw_interact(ui, rw_make_id(ui, "hue"), r, RW_FOCUSABLE | RW_DRAGGABLE);
  for (int i = 0; i < 6; ++i) {
    const int x = r.x + r.w * i / 6;
    gradient(ui, (rw_rect){x, r.y, r.x + r.w * (i + 1) / 6 - x, r.h},
             from_hsv((hsv){(float)i / 6.0f, 1.0f, 1.0f}),
             from_hsv((hsv){(float)(i + 1) / 6.0f, 1.0f, 1.0f}), false);
  }
  changed = bar(ui, r, it, &p->c.h) || changed;
  if (changed)
    p->made = from_hsv(p->c);

  if (opacity) {
    float level = (float)alpha / 255.0f;
    r = rw_layout(ui, RW_FILL, BAR_H);
    it = rw_interact(ui, rw_make_id(ui, "opacity"), r, RW_FOCUSABLE | RW_DRAGGABLE);
    checkers(ui, r);
    gradient(ui, r, p->made & 0xffffffu, p->made, false);
    if (bar(ui, r, it, &level))
      alpha = to_byte(level);
  }
  *color = (changed ? p->made & 0xffffffu : *color & 0xffffffu) | alpha << 24;
  if (*color == before)
    return false;
  rw_again(ui);
  return true;
}

bool rw_color_picker(rw_ui *ui, const char *name, rw_color *color, bool opacity) {
  rw_id id = rw_make_id(ui, name);
  bool changed;
  rw_push_id(ui, name);
  rw_col_begin(ui);
  changed = pick(ui, id, color, opacity);
  rw_col_end(ui);
  rw_pop_id(ui);
  return changed;
}

/* ---- Field ---- */

static bool parse(const char *s, bool opacity, rw_color *color) {
  uint32_t value = 0u;
  int digits = 0;
  while (*s == ' ' || *s == '#')
    ++s;
  for (; *s && *s != ' '; ++s, ++digits) {
    const char c = *s;
    const int d = c >= '0' && c <= '9'   ? c - '0'
                  : c >= 'a' && c <= 'f' ? c - 'a' + 10
                  : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                         : -1;
    if (d < 0 || digits >= 8)
      return false;
    value = value << 4 | (uint32_t)d;
  }
  if (digits != 6 && !(opacity && digits == 8))
    return false;
  *color = digits == 8 ? value : value | 0xff000000u;
  return true;
}

typedef struct color_field {
  char text[16];
  bool typing;
} color_field;

bool rw_color_input(rw_ui *ui, const char *label, rw_color *color, bool opacity) {
  rwi_line line = {.id = rw_make_id(ui, label), .left = SWATCH_W};
  rw_id popup = rw_child_id(line.id, "popup");
  color_field *f = rw_state_data(ui, rw_child_id(line.id, "color"), sizeof(*f));
  const rw_color before = *color;
  rw_color typed;
  rw_rect r, swatch;
  bool open = rw_popup_is_open(ui, popup), focused;

  if (!f->typing)
    (void)snprintf(f->text, sizeof(f->text), opacity ? "%08X" : "%06X",
                   (unsigned)(opacity ? *color : *color & 0xffffffu));
  r = line.frame = rwi_field(ui, line.id, label, NULL, rw_get_control_h(ui), &line.wrong);
  if (f->typing)
    line.wrong = line.wrong || !parse(f->text, opacity, &typed);
  if (rwi_line_edit(ui, &line, f->text, sizeof(f->text))) {
    f->typing = true;
    if (parse(f->text, opacity, &typed))
      *color = opacity ? typed : (typed & 0xffffffu) | (*color & 0xff000000u);
  }
  focused = rw_has_focus(ui, line.id);
  if (f->typing && !focused) {
    f->typing = false;
    rw_again(ui);
  }

  swatch = (rw_rect){r.x + 4, r.y + 4, SWATCH_W - 4, r.h - 8};
  if (rw_interact(ui, rw_child_id(line.id, "swatch"), swatch, 0u).clicked ||
      (focused && !open && rw_take_key(ui, 0u, RW_KEY_DOWN)))
    open ? rw_popup_close_id(ui, popup) : rw_popup_open(ui, popup);
  if (rw_hovered(ui))
    rw_set_cursor(ui, RW_CURSOR_HAND);
  if (opacity && *color >> 24 < 255u)
    checkers(ui, rw_inset(swatch, 1, 1));
  rw_draw_panel(ui, swatch, 2, opacity ? *color : *color | 0xff000000u,
                rw_get_theme(ui)->border_hover);
  if (rw_popup_begin_ex(ui, popup, r, (rw_popup_opts){.width = 220, .free = r})) {
    const rw_box_opts inner = {4, 4, 4, 4, 8};
    rw_box_begin(ui, inner);
    if (pick(ui, rw_child_id(popup, "picker"), color, opacity))
      f->typing = false;
    rw_box_end(ui);
    rw_popup_end(ui);
  }
  if (*color == before)
    return false;
  rw_again(ui);
  return true;
}
