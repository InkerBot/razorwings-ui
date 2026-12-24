/* What a compositor without decorations leaves to us, and cursors. */
#include "client.h"

/* Our own frame, for compositors that do not draw one. Sizes are in surface units. */
#define DOUBLE_CLICK_MS 400u
#define BAR_BUTTON_W 36
#define EDGE 6
#define EDGE_COLOR 0x48000000u /* premultiplied */

/* ---- Our own frame ---- */

static const rw_icon icon_close = {
    10, 10, {0xc0c0, 0xe1c0, 0x7380, 0x3f00, 0x1e00, 0x1e00, 0x3f00, 0x7380, 0xe1c0, 0xc0c0}};
static const rw_icon icon_maximize = {
    10, 10, {0xffc0, 0xffc0, 0x80c0, 0x80c0, 0x80c0, 0x80c0, 0x80c0, 0x80c0, 0x80c0, 0xffc0}};
static const rw_icon icon_restore = {
    10, 10, {0x3fc0, 0x3fc0, 0x2040, 0xffc0, 0xff40, 0x8140, 0x81c0, 0x8100, 0x8100, 0xff00}};
static const rw_icon icon_minimize = {10, 10, {0, 0, 0, 0, 0, 0, 0, 0, 0xffc0, 0xffc0}};

button rwi_frame_button_at(const window *v, int px, int py) {
  int i = (v->width - 1 - px) / BAR_BUTTON_W;
  button order[3] = {CLOSE, v->can_maximize ? MAXIMIZE : MINIMIZE,
                     v->can_maximize ? MINIMIZE : NO_BUTTON};
  if (px < 0 || px >= v->width || py < 0 || py >= BAR_H || i > 2)
    return NO_BUTTON;
  return order[i] == MINIMIZE && !v->can_minimize ? NO_BUTTON : order[i];
}

static void paint_bar(window *v, buffer *b) {
  const rw_theme *t = rw_get_theme(v->shell.ui);
  int s = (int)(ui_scale(v) + 0.55f), w, h, text_w, right; /* rounded like the content */
  rw_canvas cv;
  size_t fit;

  s = s < 1 ? 1 : s > 4 ? 4 : s;
  w = (b->width + s - 1) / s;
  h = (b->height + s - 1) / s;
  cv = rw_canvas_make(b->pixels, b->width, b->height, b->width, s, RW_PIXEL_BGRX);
  cv.font = rw_get_font(v->shell.ui);
  rw_canvas_rect(&cv, (rw_rect){0, 0, w, h}, t->panel | 0xff000000u);
  rw_canvas_rect(&cv, (rw_rect){0, h - 1, w, 1}, t->line);
  right = w;
  for (int i = 0; i < 3; ++i) {
    button what = rwi_frame_button_at(v, v->width - 1 - i * BAR_BUTTON_W, 0);
    const rw_icon *icon = what == CLOSE      ? &icon_close
                          : what == MINIMIZE ? &icon_minimize
                          : v->maximized     ? &icon_restore
                                             : &icon_maximize;
    int from = to_pixels(v, v->width - (i + 1) * BAR_BUTTON_W) / s;
    bool hot = what == v->bar_hot && (v->bar_down == NO_BUTTON || v->bar_down == what);
    rw_color color = v->activated ? t->text : t->text_muted;
    if (what == NO_BUTTON)
      continue;
    if (hot && what == CLOSE)
      color = t->tone[RW_TONE_DANGER].fg;
    if (hot)
      rw_canvas_rect(&cv, (rw_rect){from, 0, right - from, h - 1},
                     what == CLOSE ? t->tone[RW_TONE_DANGER].bg : t->control_hover.bg);
    rw_canvas_icon(&cv, from + (right - from - 10) / 2, (h - 11) / 2, icon, color);
    right = from;
  }
  fit = rw_text_fit(cv.font, v->shell.title, strlen(v->shell.title), right - 16, &text_w);
  rw_canvas_text(&cv, 10, (h - rw_font_text_height(cv.font)) / 2, v->shell.title, fit,
                 v->activated ? t->text : t->text_muted);
}

void rwi_frame_show_bar(window *v) {
  wayland *x = v->x;
  int w = to_pixels(v, v->width), h = to_pixels(v, BAR_H);
  buffer *b = rwi_buffer_find(v->bar_buffers, 2, w, h);
  if (!b || !rwi_buffer_resize(x, b, w, h, false))
    return;
  paint_bar(v, b);
  rwi_surface_attach(x, v->bar, b);
  rwi_surface_damage(x, v->bar, (rw_rect){0, 0, w, h});
  if (v->bar_viewport)
    rwi_viewport_set_size(x, v->bar_viewport, v->width, BAR_H);
  else
    rwi_wl_send(&x->wl, v->bar, WL_SURFACE_SET_BUFFER_SCALE, "u", v->scale / 120);
  rwi_surface_commit(x, v->bar);
  v->bar_dirty = false;
}

/* Translucent strips around the window, to resize it: one pixel, stretched. */
void rwi_frame_show_edges(window *v) {
  wayland *x = v->x;
  int bar = bar_height(v), w = v->width, h = v->height + bar;
  rw_rect at[4] = {{-EDGE, -bar - EDGE, w + 2 * EDGE, EDGE},
                   {-EDGE, v->height, w + 2 * EDGE, EDGE},
                   {-EDGE, -bar, EDGE, h},
                   {w, -bar, EDGE, h}};
  bool visible = bar > 0 && !v->maximized && !v->tiled;
  if (!v->edges[0])
    return;
  if (!v->edge_buffer.id) {
    if (!rwi_buffer_resize(x, &v->edge_buffer, 1, 1, true))
      return;
    v->edge_buffer.pixels[0] = EDGE_COLOR;
  }
  for (int i = 0; i < 4; ++i) {
    rwi_surface_attach(x, v->edges[i], visible ? &v->edge_buffer : NULL);
    rwi_surface_damage(x, v->edges[i], (rw_rect){0, 0, 1, 1});
    rwi_viewport_set_size(x, v->edge_viewports[i], at[i].w, at[i].h);
    rwi_wl_send(&x->wl, v->edge_subsurfaces[i], WL_SUBSURFACE_SET_POSITION, "uu", at[i].x, at[i].y);
    rwi_surface_commit(x, v->edges[i]);
  }
}

static uint32_t create_subsurface(window *v, uint32_t surface) {
  wayland *x = v->x;
  uint32_t id = rwi_wl_new(&x->wl, WL_SUBSURFACE);
  rwi_wl_send(&x->wl, x->subcompositor, WL_SUBCOMPOSITOR_GET_SUBSURFACE, "uuu", id, surface,
              v->surface);
  return id;
}

void rwi_frame_create(window *v) {
  wayland *x = v->x;
  if (v->bar || !x->subcompositor)
    return;
  v->bar = rwi_surface_create(x);
  v->bar_subsurface = create_subsurface(v, v->bar);
  v->bar_viewport = v->fractional_scale ? rwi_surface_attach_viewport(x, v->bar) : 0u;
  rwi_wl_send(&x->wl, v->bar_subsurface, WL_SUBSURFACE_SET_POSITION, "uu", 0u, -BAR_H);
  for (int i = 0; i < 4 && x->viewporter; ++i) {
    v->edges[i] = rwi_surface_create(x);
    v->edge_subsurfaces[i] = create_subsurface(v, v->edges[i]);
    v->edge_viewports[i] = rwi_surface_attach_viewport(x, v->edges[i]);
  }
}

uint32_t rwi_frame_edges_at(const window *v, int px, int py) {
  int h = v->height + bar_height(v), corner = 2 * EDGE;
  bool top = py < 0, bottom = py >= h, left = px < 0, right = px >= v->width;
  if (top || bottom) { /* corners are longer than the frame is wide */
    left = px < corner;
    right = px >= v->width - corner;
  } else {
    top = py < corner - EDGE;
    bottom = py >= h - corner + EDGE;
  }
  return (top ? 1u : 0u) | (bottom ? 2u : 0u) | (left ? 4u : 0u) | (right ? 8u : 0u);
}

void rwi_frame_locate(const window *v, uint32_t surface, int *px, int *py) {
  if (surface == v->edges[0] || surface == v->edges[1] || surface == v->edges[2])
    *px -= EDGE;
  if (surface == v->edges[3])
    *px += v->width;
  if (surface == v->edges[0])
    *py -= EDGE;
  if (surface == v->edges[1])
    *py += v->height + bar_height(v);
}

static void press_button(window *v, button what) {
  wayland *x = v->x;
  switch (what) {
  case CLOSE:
    rw_ui_request_close(v->shell.ui);
    break;
  case MAXIMIZE:
    if (v->can_maximize)
      rwi_wl_send(&x->wl, v->toplevel,
                  v->maximized ? XDG_TOPLEVEL_UNSET_MAXIMIZED : XDG_TOPLEVEL_SET_MAXIMIZED, "");
    break;
  case MINIMIZE:
    rwi_wl_send(&x->wl, v->toplevel, XDG_TOPLEVEL_SET_MINIMIZED, "");
    break;
  case NO_BUTTON:
    break;
  }
}

void rwi_frame_press(window *v, uint32_t serial) {
  wayland *x = v->x;
  uint64_t now = rwi_now_ms();
  v->bar_down = rwi_frame_button_at(v, x->pointer_x, x->pointer_y);
  v->bar_dirty = true;
  if (v->bar_down != NO_BUTTON)
    return;
  if (now - v->bar_clicked_at < DOUBLE_CLICK_MS) {
    v->bar_clicked_at = 0u;
    press_button(v, MAXIMIZE);
  } else {
    v->bar_clicked_at = now;
    rwi_wl_send(&x->wl, v->toplevel, XDG_TOPLEVEL_MOVE, "uu", x->seat, serial);
  }
}

void rwi_frame_release(window *v) {
  wayland *x = v->x;
  if (v->bar_down != NO_BUTTON && v->bar_down == rwi_frame_button_at(v, x->pointer_x, x->pointer_y))
    press_button(v, v->bar_down);
  v->bar_down = NO_BUTTON;
  v->bar_dirty = true;
}

/* ---- Cursor ---- */

/* The first ones are those of rw_cursor. */
enum { CURSOR_NWSE = RW_CURSOR_FORBIDDEN + 1, CURSOR_NESW };

/* clang-format off */
/* For compositors that do not provide shapes. Drawn in white with a black outline. */
static const struct {
  int x, y; /* the point that counts, within the outline */
  rw_icon icon;
} cursor_icons[CURSORS] = {
    {1, 1, {11, 16, {0x8000, 0xc000, 0xe000, 0xf000, 0xf800, 0xfc00, 0xfe00, 0xff00,
                     0xff80, 0xffc0, 0xfc00, 0xee00, 0xce00, 0x8700, 0x0700, 0x0200}}},
    {5, 1, {12, 16, {0x0c00, 0x0c00, 0x0c00, 0x0c00, 0x0d80, 0x0db0, 0x0db0, 0xcdb0,
                     0xeff0, 0xfff0, 0x7ff0, 0x3ff0, 0x3ff0, 0x1fe0, 0x1fe0, 0x0fc0}}},
    {4, 8, {7, 15, {0xee00, 0x1000, 0x1000, 0x1000, 0x1000, 0x1000, 0x1000, 0x1000,
                    0x1000, 0x1000, 0x1000, 0x1000, 0x1000, 0x1000, 0xee00}}},
    {8, 5, {15, 9, {0x1010, 0x3018, 0x701c, 0xfffe, 0xfffe, 0xfffe, 0x701c, 0x3018, 0x1010}}},
    {5, 8, {9, 15, {0x1c00, 0x3e00, 0x7f00, 0xff80, 0x1c00, 0x1c00, 0x1c00, 0x1c00,
                    0x1c00, 0x1c00, 0x1c00, 0xff80, 0x7f00, 0x3e00, 0x1c00}}},
    {6, 7, {13, 14, {0x0600, 0x3660, 0x3660, 0x3668, 0x366c, 0xb6d8, 0xdff8, 0xfff8,
                     0x7ff8, 0x7ff0, 0x3ff0, 0x1fe0, 0x1fe0, 0x1fe0}}},
    {6, 5, {13, 10, {0x3660, 0x7ff0, 0x7ff8, 0xfff8, 0xfff8, 0x7ff8, 0x7ff0, 0x3ff0,
                     0x1fe0, 0x1fe0}}},
    {6, 6, {13, 13, {0x0f80, 0x3fe0, 0x7070, 0x6030, 0xe0d8, 0xc198, 0xc318, 0xc618,
                     0xcc38, 0x6030, 0x7070, 0x3fe0, 0x0f80}}},
    {6, 6, {12, 12, {0xfc00, 0xf800, 0xf000, 0xf800, 0xdc00, 0x8e10, 0x8710, 0x03b0,
                     0x01f0, 0x00f0, 0x01f0, 0x03f0}}},
    {6, 6, {12, 12, {0x03f0, 0x01f0, 0x00f0, 0x01f0, 0x03b0, 0x8710, 0x8e10, 0xdc00,
                     0xf800, 0xf000, 0xf800, 0xfc00}}}};
/* clang-format on */

static void paint_cursor(buffer *b, int scale, const rw_icon *icon) {
  rw_canvas cv = rw_canvas_make(b->pixels, b->width, b->height, b->width, scale, RW_PIXEL_BGRX);
  memset(b->pixels, 0, (size_t)b->width * (size_t)b->height * 4u);
  for (int i = 0; i < 9; ++i)
    rw_canvas_icon(&cv, i % 3, i / 3, icon, RW_RGB(0, 0, 0));
  rw_canvas_icon(&cv, 1, 1, icon, RW_RGB(255, 255, 255));
}

static void set_cursor(wayland *x, int cursor) {
  static const uint8_t shapes[CURSORS] = {1, 4, 9, 26, 27, 16, 17, 15, 29, 28};
  int scale = (x->pointed->scale + 119) / 120;
  buffer *b = &x->cursors[cursor];
  if (!x->pointer || cursor == x->cursor)
    return;
  x->cursor = cursor;
  if (x->shape_device) {
    rwi_wl_send(&x->wl, x->shape_device, CURSOR_SHAPE_DEVICE_SET_SHAPE, "uu", x->enter_serial,
                (uint32_t)shapes[cursor]);
    return;
  }
  if (!x->cursor_surface)
    x->cursor_surface = rwi_surface_create(x);
  if (!b->id || b->width != 18 * scale) {
    if (!rwi_buffer_resize(x, b, 18 * scale, 18 * scale, true))
      return;
    paint_cursor(b, scale, &cursor_icons[cursor].icon);
  }
  rwi_surface_attach(x, x->cursor_surface, b);
  rwi_surface_damage(x, x->cursor_surface, (rw_rect){0, 0, b->width, b->height});
  rwi_wl_send(&x->wl, x->cursor_surface, WL_SURFACE_SET_BUFFER_SCALE, "u", scale);
  rwi_surface_commit(x, x->cursor_surface);
  rwi_wl_send(&x->wl, x->pointer, WL_POINTER_SET_CURSOR, "uuuu", x->enter_serial, x->cursor_surface,
              cursor_icons[cursor].x, cursor_icons[cursor].y);
}

void rwi_cursor_update(wayland *x) {
  uint32_t edges =
      x->over == EDGES ? rwi_frame_edges_at(x->pointed, x->pointer_x, x->pointer_y) : 0u;
  if (x->over == CONTENT)
    set_cursor(x, (int)rw_ui_get_cursor(x->pointed->shell.ui));
  else if (edges == 5u || edges == 10u)
    set_cursor(x, CURSOR_NWSE);
  else if (edges == 6u || edges == 9u)
    set_cursor(x, CURSOR_NESW);
  else if (edges)
    set_cursor(x, edges & 3u ? RW_CURSOR_RESIZE_V : RW_CURSOR_RESIZE_H);
  else if (x->over != NOWHERE)
    set_cursor(x, RW_CURSOR_ARROW);
}
