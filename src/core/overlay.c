/* Popups, modals, tooltips and the toast. */
#include "internal.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define TOAST_MS 2200
#define TOOLTIP_MS 500
#define MODAL_W 420
#define POPUP_MS 80
#define MODAL_MS 140
#define TOAST_FADE_MS 160
#define RISE 10.0f /* pixels that modals and the toast come up from below */

/* Two translucent steps give a soft edge that still looks pixelated. */
static void shadow(rw_ui *ui, rw_rect r) {
  rw_draw_rect(ui, (rw_rect){r.x - 4, r.y + 4, r.w + 8, r.h + 4}, ui->theme.shadow);
  rw_draw_rect(ui, (rw_rect){r.x - 2, r.y + 2, r.w + 4, r.h + 2}, ui->theme.shadow);
}

/* Covers everything below, except for `free`, so that it cannot be clicked. Returns true when
 * clicked itself. */
static bool backdrop(rw_ui *ui, rw_id id, rw_rect free) {
  const rw_rect all = {0, 0, ui->w, ui->h}, f = rw_intersect(free, all);
  const int right = f.x + f.w, bottom = f.y + f.h;
  const rw_rect parts[] = {{0, 0, ui->w, f.y},
                           {0, bottom, ui->w, ui->h - bottom},
                           {0, f.y, f.x, f.h},
                           {right, f.y, ui->w - right, f.h}};
  bool clicked = false;
  id = rw_child_id(id, "backdrop");
  if (f.w <= 0 || f.h <= 0)
    return rw_interact(ui, id, all, 0u).clicked;
  for (int i = 0; i < 4; ++i)
    clicked = rw_interact(ui, id, parts[i], 0u).clicked || clicked;
  return clicked;
}

static rw_rect safe_area(const rw_ui *ui) {
  int s = ui->scale;
  int l = ui->inset_l / s + 8, t = ui->inset_t / s + 8;
  return (rw_rect){l, t, rwi_max(ui->w - l - ui->inset_r / s - 8, 1),
                   rwi_max(ui->h - t - ui->inset_b / s - 8, 1)};
}

/* From 0 to 1 while something that was not there before appears. */
static float appear(rw_ui *ui, rw_id id, int ms) {
  rw_motion m = {0};
  m.ms = ms;
  return rw_animate_ex(ui, rw_child_id(id, "appear"), 0.0f, 1.0f, m);
}

static int opacity(float level) { return (int)(level * (float)RWI_OPAQUE + 0.5f); }

/* Common frame of popups and modals. */
static void open_panel(rw_ui *ui, rwi_kind kind, rw_id id, rw_rect r, int pad,
                       const rwi_outside *outside) {
  const rw_theme *t = &ui->theme;
  rwi_open_detached(ui, kind, id, r, (rw_box_opts){pad, pad, pad, pad, t->gap}, outside);
  shadow(ui, r);
  rw_draw_panel(ui, r, t->radius, t->panel, t->border_hover);
  rw_interact(ui, rw_child_id(id, "body"), r, 0u); /* clicks do not fall through */
}

/* ---- Popups ---- */

/* Leaves only the outermost `count` popups open. */
static void keep_popups(rw_ui *ui, int count) {
  if (ui->popup_count > count) {
    ui->popup_count = count;
    ui->again = true;
  }
}

static int popup_index(const rw_ui *ui, rw_id id) {
  int i = 0;
  while (i < ui->popup_count && ui->popups[i] != id)
    ++i;
  return i;
}

void rw_popup_open(rw_ui *ui, rw_id id) {
  keep_popups(ui, ui->popup_depth);
  if (id && ui->popup_count < RWI_POPUPS) {
    ui->popups[ui->popup_count++] = id;
    ui->popups_seen = ui->popup_count; /* in case its place in the view has already passed */
    rwi_options_fresh(ui, id);
    ui->again = true;
  }
}

void rw_popup_close(rw_ui *ui) { keep_popups(ui, rwi_max(ui->popup_depth - 1, 0)); }
void rw_popup_close_id(rw_ui *ui, rw_id id) { keep_popups(ui, popup_index(ui, id)); }
bool rw_popup_is_open(const rw_ui *ui, rw_id id) { return popup_index(ui, id) < ui->popup_count; }

static rw_rect popup_rect(rw_ui *ui, rw_id id, rw_rect anchor, rw_popup_opts o, int pad) {
  const int *size = rw_state(ui, rw_child_id(id, "content"));
  rw_rect safe = safe_area(ui), r;
  int content = o.max_height > 0 ? rwi_min(size[0], o.max_height) : size[0];
  int want = content + 2 * pad, below, above;
  r.w = rwi_min(rwi_max(rwi_max(o.width, 40), size[1] + 2 * pad), safe.w);
  if (o.beside) { /* the first line of a menu is as high as the anchor */
    r.x = anchor.x + anchor.w + pad;
    if (r.x + r.w > safe.x + safe.w && anchor.x - pad - r.w >= safe.x)
      r.x = anchor.x - pad - r.w;
    r.h = rwi_clamp(want, 2 * pad + 1, rwi_max(safe.h, 2 * pad + 1));
    r.y = rwi_max(rwi_min(anchor.y - pad, safe.y + safe.h - r.h), safe.y);
  } else {
    below = safe.y + safe.h - (anchor.y + anchor.h + 3);
    above = anchor.y - 3 - safe.y;
    r.x = anchor.x;
    r.h = rwi_max(rwi_min(want, rwi_max(below, above)), 2 * pad + 1);
    r.y = r.h <= below || below >= above ? anchor.y + anchor.h + 3 : anchor.y - 3 - r.h;
  }
  r.x = rwi_clamp(r.x, safe.x, safe.x + safe.w - r.w);
  return r;
}

bool rw_popup_begin(rw_ui *ui, rw_id id, rw_rect anchor, int width) {
  return rw_popup_begin_ex(ui, id, anchor, (rw_popup_opts){.width = width});
}

bool rw_popup_begin_ex(rw_ui *ui, rw_id id, rw_rect anchor, rw_popup_opts opts) {
  const int pad = 4;
  rwi_outside outside = rwi_save_outside(ui);
  int index = popup_index(ui, id);
  rw_rect r;

  if (index >= ui->popup_count)
    return false;
  if (index > ui->popup_depth) { /* opened from inside another one that it is not part of */
    index = ui->popup_depth;
    ui->popups[index] = id;
    keep_popups(ui, index + 1);
  }
  ui->popup_depth = index + 1;
  ui->popups_seen = rwi_max(ui->popups_seen, ui->popup_depth);
  ui->clip = (rw_rect){0, 0, ui->w, ui->h};
  ui->layer = rwi_min(ui->layer + 1, RWI_LAYER_TOOLTIP - 1);
  if ((!opts.beside && (backdrop(ui, id, opts.free) || rw_context_clicked(ui))) ||
      (ui->popup_depth == ui->popup_count &&
       (rw_take_key(ui, 0u, RW_KEY_ESCAPE) || rw_take_key(ui, 0u, RW_KEY_BACK)))) {
    rwi_restore_outside(ui, &outside);
    keep_popups(ui, index);
    return false;
  }

  r = popup_rect(ui, id, anchor, opts, pad);
  ui->opacity = opacity(appear(ui, id, POPUP_MS));
  open_panel(ui, RWI_POPUP, id, r, pad, &outside);
  rwi_group_begin(ui, id, 1, true, opts.beside);
  rw_scroll_begin(ui, "content", r.h - 2 * pad);
  rw_set_gap(ui, 2);
  return true;
}

/* Ends the scrolling body and records its size for the next pass. */
static void close_body(rw_ui *ui, rw_id id) {
  const rwi_box *body = rwi_current(ui);
  int *size = rw_state(ui, rw_child_id(id, "content"));
  if (body->kind != RWI_SCROLL)
    return; /* reported by the following rwi_close */
  rwi_remember(ui, &size[0], body->bottom - body->y);
  if (body[-1].kind == RWI_POPUP)
    rwi_remember(ui, &size[1], body->natural_w);
  rw_scroll_end(ui);
}

void rw_popup_end(rw_ui *ui) {
  rwi_group_end(ui);
  if (ui->depth > 2)
    close_body(ui, ui->boxes[ui->depth - 2].id);
  rwi_close(ui, RWI_POPUP);
}

/* ---- Modals ---- */

bool rw_modal_begin(rw_ui *ui, const char *title, bool *open) {
  const rw_theme *t = &ui->theme;
  const int pad = t->pad, header = 24 + t->gap;
  rw_id id;
  rwi_outside outside = rwi_save_outside(ui);
  rw_rect safe = safe_area(ui), r;
  int want;
  bool dismissed;
  float level;
  rwi_next n = ui->next;

  memset(&ui->next, 0, sizeof(ui->next));
  if (open && !*open)
    return false;
  id = rw_make_id(ui, title);
  ui->clip = (rw_rect){0, 0, ui->w, ui->h};
  ui->layer = rwi_min(ui->layer + 1, RWI_LAYER_TOOLTIP - 2);
  ui->next_floor = rwi_max(ui->next_floor, ui->layer);

  level = appear(ui, id, MODAL_MS);
  ui->opacity = opacity(level);
  rw_draw_rect(ui, ui->clip, t->scrim);
  dismissed = backdrop(ui, id, (rw_rect){0, 0, 0, 0});
  want = rw_state(ui, rw_child_id(id, "content"))[0] + 2 * pad + header;
  r.w = rwi_min(n.w > 0 ? n.w : MODAL_W, safe.w);
  r.h = rwi_min(want, safe.h);
  r.x = safe.x + (safe.w - r.w) / 2;
  r.y = safe.y + (safe.h - r.h) / 2 + (int)((1.0f - level) * RISE);

  open_panel(ui, RWI_MODAL, id, r, pad, &outside);
  ui->group = -1;

  rw_height(ui, 24);
  rw_row_begin(ui);
  rw_flex(ui, 1);
  rw_text_line(ui, t->text, title);
  if (open)
    dismissed = rw_icon_button(ui, "##close", &rw_icon_close) || dismissed;
  rw_row_end(ui);

  /* An open popup inside the dialog gets Escape first. */
  if (open && ui->popup_count <= ui->popup_depth && ui->layer >= ui->floor)
    dismissed = rw_back_pressed(ui) || dismissed;
  if (open && dismissed) {
    *open = false;
    ui->again = true;
  }
  rw_scroll_begin(ui, "content", r.h - 2 * pad - header);
  return true;
}

void rw_modal_end(rw_ui *ui) {
  if (ui->depth > 2)
    close_body(ui, ui->boxes[ui->depth - 2].id);
  rwi_close(ui, RWI_MODAL);
}

/* ---- Tooltip ---- */

void rw_tooltip(rw_ui *ui, const char *text) {
  size_t len = strlen(text);
  rw_rect safe = safe_area(ui), r, clip = ui->clip;
  int layer = ui->layer, text_w;
  uint64_t due = ui->hot_since + TOOLTIP_MS;

  if (!ui->last_hovered || ui->down)
    return;
  if (ui->now < due) {
    rw_wake_after(ui, (int)(due - ui->now));
    return;
  }
  text_w = rwi_min(rw_text_width(ui->font, text, len), rwi_min(320, safe.w - 16));
  r.w = text_w + 16;
  r.h = rw_text_height(ui->font, text, len, text_w) + 10;
  r.x = rwi_clamp(ui->last_rect.x, safe.x, safe.x + safe.w - r.w);
  r.y = ui->last_rect.y + ui->last_rect.h + 6;
  if (r.y + r.h > safe.y + safe.h)
    r.y = ui->last_rect.y - 6 - r.h;

  ui->layer = RWI_LAYER_TOOLTIP;
  ui->clip = (rw_rect){0, 0, ui->w, ui->h};
  shadow(ui, r);
  rw_draw_panel(ui, r, 3, ui->theme.panel, ui->theme.border_hover);
  rw_draw_text_wrapped(ui, r.x + 8, r.y + 5, text_w, ui->theme.text_dim, text, len);
  ui->layer = layer;
  ui->clip = clip;
}

/* ---- Toast ---- */

void rw_toast(rw_ui *ui, rw_tone tone, const char *text) { rw_toastf(ui, tone, "%s", text); }

void rw_toastf(rw_ui *ui, rw_tone tone, const char *fmt, ...) {
  va_list args;
  va_start(args, fmt);
  (void)vsnprintf(ui->toast, sizeof(ui->toast), fmt, args);
  va_end(args);
  ui->toast_tone = tone;
  ui->toast_until = ui->now + TOAST_MS;
  ui->again = true;
}

void rwi_toast_draw(rw_ui *ui) {
  const rw_swatch *c = &ui->theme.tone[ui->toast_tone];
  size_t len = strlen(ui->toast);
  rw_rect safe = safe_area(ui), r;
  int text_w, passed, left;
  float level = 1.0f;

  if (!len)
    return;
  if (ui->now >= ui->toast_until) {
    ui->toast[0] = '\0';
    return;
  }
  left = (int)(ui->toast_until - ui->now);
  passed = TOAST_MS - left;
  if (!ui->still && rwi_min(passed, left) <= TOAST_FADE_MS) {
    level = rw_ease(RW_EASE_OUT, (float)rwi_min(passed, left) / (float)TOAST_FADE_MS);
    rw_next_frame(ui);
  }
  rw_wake_after(ui, left > TOAST_FADE_MS && !ui->still ? left - TOAST_FADE_MS : left);

  text_w = rwi_min(rw_text_width(ui->font, ui->toast, len), rwi_min(480, safe.w) - 42);
  r.w = text_w + 42;
  r.h = rw_text_height(ui->font, ui->toast, len, text_w) + 18;
  r.x = safe.x + (safe.w - r.w) / 2;
  r.y = safe.y + safe.h - r.h - 10 + (int)((1.0f - level) * RISE);

  ui->layer = RWI_LAYER_TOAST;
  ui->opacity = opacity(level);
  ui->clip = (rw_rect){0, 0, ui->w, ui->h};
  if (rw_interact(ui, rwi_hash(0u, "toast", 5u), r, 0u).clicked)
    ui->toast[0] = '\0';
  shadow(ui, r);
  rw_draw_panel(ui, r, 2 * ui->theme.radius, c->bg, c->border);
  rw_draw_panel(ui, (rw_rect){r.x + 14, r.y + (r.h - 8) / 2, 8, 8}, 2, c->fg, 0u);
  rw_draw_text_wrapped(ui, r.x + 30, r.y + 9, text_w, ui->theme.text, ui->toast, len);
  ui->layer = 0;
  ui->opacity = RWI_OPAQUE;
}
