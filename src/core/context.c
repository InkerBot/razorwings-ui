/* Lifetime, configuration, services, and running the view until it has settled. */
#include "internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- Utilities ---- */

static void *check_alloc(void *p) {
  if (!p) {
    fputs("RazorWings-UI: out of memory\n", stderr);
    abort();
  }
  return p;
}

void *rwi_alloc(size_t size) { return check_alloc(calloc(1u, size)); }

void *rwi_grow(void *at, int count, int *cap, int extra, size_t elem) {
  if (count + extra > *cap) {
    int next = *cap ? *cap : 32;
    while (next < count + extra)
      next *= 2;
    at = check_alloc(realloc(at, (size_t)next * elem));
    *cap = next;
  }
  return at;
}

void rwi_misuse(const char *what) {
  fprintf(stderr, "RazorWings-UI: %s\n", what);
#ifndef NDEBUG
  abort();
#endif
}

/* ---- Lifetime and viewport ---- */

static void update_scale(rw_ui *ui) {
  ui->scale = rwi_clamp(ui->auto_scale + ui->zoom, 1, 4);
  ui->w = (ui->px_w + ui->scale - 1) / ui->scale;
  ui->h = (ui->px_h + ui->scale - 1) / ui->scale;
  ui->resized = true;
  ui->shown_valid = false;
  rw_ui_invalidate(ui);
}

rw_ui *rw_ui_create(void) {
  rw_ui *ui = rwi_alloc(sizeof(*ui));
  ui->frame_gap = RWI_FRAME_MS;
  ui->theme = rw_theme_dark;
  ui->auto_scale = 1;
  ui->px_w = 960;
  ui->px_h = 640;
  rw_set_font(ui, NULL);
  update_scale(ui);
  return ui;
}

void rw_ui_destroy(rw_ui *ui) {
  if (!ui)
    return;
  rwi_free_states(ui);
  rwi_windows_free(ui);
  if (ui->effects)
    ui->effects->free(ui);
  for (int i = 0; i < ui->events.count; ++i)
    free(ui->events.at[i].long_text);
  free(ui->composition);
  free(ui->around.at);
  free(ui->clip_text);
  rw_font_free(ui->own_font);
  free(ui->fonts.at);
  free(ui->events.at);
  free(ui->cells);
  free(ui->shown);
  free(ui->dirty.at);
  free(ui->order.at);
  free(ui->cmds.at);
  free(ui->data.at);
  free(ui->hits.at);
  free(ui->regions.at);
  free(ui->tab_stops.at);
  free(ui->groups.at);
  free(ui->options.at);
  free(ui->ids.at);
  free(ui->clips.at);
  free(ui->opacities.at);
  free(ui->sources.at);
  free(ui->targets.at);
  free(ui->drag.data);
  free(ui->tracks.at);
  free(ui->seen.at);
  free(ui->fresh.at);
  free(ui->spans.at);
  free(ui);
}

void rw_ui_set_viewport(rw_ui *ui, int width, int height, float dpi_scale) {
  int auto_scale = rwi_clamp((int)(dpi_scale + 0.55f), 1, 4); /* 1.45 and up doubles */
  width = rwi_max(width, 1);
  height = rwi_max(height, 1);
  if (width == ui->px_w && height == ui->px_h && auto_scale == ui->auto_scale)
    return;
  ui->px_w = width;
  ui->px_h = height;
  ui->auto_scale = auto_scale;
  update_scale(ui);
}

void rw_ui_set_insets(rw_ui *ui, int left, int top, int right, int bottom) {
  if (left == ui->inset_l && top == ui->inset_t && right == ui->inset_r && bottom == ui->inset_b)
    return;
  ui->inset_l = rwi_max(left, 0);
  ui->inset_t = rwi_max(top, 0);
  ui->inset_r = rwi_max(right, 0);
  ui->inset_b = rwi_max(bottom, 0);
  rw_ui_invalidate(ui);
}

void rw_ui_invalidate(rw_ui *ui) { ui->invalid = true; }

void rw_zoom_by(rw_ui *ui, int steps) {
  /* Zoom is limited to what the scale can actually do, so every step has an effect. */
  ui->zoom = rwi_clamp(ui->auto_scale + ui->zoom + steps, 1, 4) - ui->auto_scale;
  update_scale(ui);
}

int rw_get_scale(const rw_ui *ui) { return ui->scale; }

void rw_zoom_reset(rw_ui *ui) {
  ui->zoom = 0;
  update_scale(ui);
}

/* ---- Configuration and services ---- */

void rw_set_theme(rw_ui *ui, const rw_theme *theme) {
  ui->theme = *theme;
  rw_ui_invalidate(ui);
}

const rw_theme *rw_get_theme(const rw_ui *ui) { return &ui->theme; }

void rw_set_font(rw_ui *ui, const rw_font *font) {
  if (!font && !ui->own_font) {
    static const rw_font_desc built_in = {.no_system_fonts = true};
    ui->own_font = rw_font_create(&built_in);
  }
  if (ui->fonts.count == 0)
    ui->font = font ? font : ui->own_font;
  else
    ui->fonts.at[0] = font ? font : ui->own_font; /* once all of them are popped */
  rw_ui_invalidate(ui);
}

void rw_font_push(rw_ui *ui, const rw_font *font) {
  *RWI_PUSH(ui->fonts) = ui->font;
  ui->font = font ? font : ui->font;
}

void rw_font_pop(rw_ui *ui) {
  if (ui->fonts.count > 0)
    ui->font = ui->fonts.at[--ui->fonts.count];
  else
    rwi_misuse("rw_font_pop without rw_font_push");
}

const rw_font *rw_get_font(const rw_ui *ui) { return ui->font; }

void rw_ui_set_gpu(rw_ui *ui, bool on) { ui->gpu_wanted = on; }
bool rwi_ui_wants_gpu(const rw_ui *ui) { return ui->gpu_wanted; }
bool rw_ui_uses_gpu(const rw_ui *ui) { return ui->gl_display != NULL; }

void rw_ui_set_clipboard(rw_ui *ui, rw_clipboard clipboard) { ui->clipboard = clipboard; }

bool rw_copy(rw_ui *ui, const char *text) {
  size_t len = strlen(text);
  char *copy = rwi_alloc(len + 1u);
  memcpy(copy, text, len);
  free(ui->clip_text);
  ui->clip_text = copy;
  return ui->clipboard.write ? ui->clipboard.write(ui->clipboard.ctx, text) : true;
}

const char *rw_paste(rw_ui *ui) {
  if (ui->clipboard.read) {
    free(ui->clip_text);
    ui->clip_text = ui->clipboard.read(ui->clipboard.ctx);
  }
  return ui->clip_text ? ui->clip_text : "";
}

uint64_t rw_time_ms(const rw_ui *ui) { return ui->now; }

void rw_wake_after(rw_ui *ui, int ms) {
  uint64_t at = ui->now + (uint64_t)rwi_max(ms, 1);
  if (!ui->wake_at || at < ui->wake_at)
    ui->wake_at = at;
}

void rw_ui_set_waker(rw_ui *ui, void (*wake)(void *ctx), void *ctx) {
  ui->wake = wake;
  ui->wake_ctx = ctx;
}

void rw_wake(rw_ui *ui) {
  if (ui->wake)
    ui->wake(ui->wake_ctx);
}

/* ---- Running the view ---- */

/* The time between two pictures of an animation, for windows that do not know better. */
#define FRAME_MAX_MS 100

static void begin_pass(rw_ui *ui) {
  ++ui->pass;
  ui->again = false;
  ui->invalid = false;
  ui->animating = false;
  ui->wake_at = 0u;
  ui->cursor = RW_CURSOR_ARROW;
  ui->caret = (rw_rect){0, 0, 0, 0};
  ui->around.count = 0;
  ui->focus_seen = ui->active_seen = ui->watches_keys = false;
  ui->popups_seen = ui->popup_depth = 0;
  ui->next_floor = 0;
  ui->layer = 0;
  ui->opacity = RWI_OPAQUE;
  ui->inert = false;
  ui->drag.drawn = false;
  ui->disabled = false;
  ui->disabled_stack = 0u;
  ui->last_id = 0u;
  ui->last_rect = (rw_rect){0, 0, 0, 0};
  ui->last_hovered = false;
  ui->cmds.count = ui->data.count = ui->hits.count = ui->regions.count = 0;
  ui->tab_stops.count = ui->ids.count = ui->clips.count = ui->tracks.count = ui->seen.count = 0;
  ui->groups.count = ui->options.count = 0;
  ui->group = -1;
  ui->form = 0u;
  ui->next_error = NULL;
  ui->font = ui->fonts.count > 0 ? ui->fonts.at[0] : ui->font;
  ui->fonts.count = 0;
  ui->opacities.count = ui->sources.count = ui->targets.count = 0;
  rwi_root_begin(ui);
}

static void end_pass(rw_ui *ui) {
  rwi_root_end(ui);
  rwi_toast_draw(ui);
  rwi_drag_draw(ui);

  if (ui->next_floor != ui->floor) {
    ui->floor = ui->next_floor;
    ui->again = true;
  }
  if (ui->focus && (!ui->focus_seen || ui->focus_layer < ui->floor)) {
    rwi_set_focus(ui, 0u, 0u, false);
    ui->again = true;
  }
  if (ui->active && !ui->active_seen)
    ui->active = 0u;
  if (ui->popup_count > ui->popups_seen) {
    ui->popup_count = ui->popups_seen;
    ui->again = true;
  }
  /* The picture may have moved under a resting pointer. */
  if (rwi_drag_update(ui))
    ui->again = true;
  if (rwi_update_hot(ui))
    ui->again = true;
  if (rwi_glides(ui))
    ui->animating = true;
  else
    ui->glided_at = ui->now;
  if (ui->invalid)
    ui->again = true;
}

/* Returns whether the view made use of the pressed key. */
static bool run(rw_ui *ui, rw_view_fn view, void *user) {
  bool key_taken = false;
  ++ui->generation;
  ui->frame_ms = ui->animating && ui->now - ui->ran_at < FRAME_MAX_MS ? (int)(ui->now - ui->ran_at)
                 : ui->animating                                      ? FRAME_MAX_MS
                                                                      : 0;
  ui->ran_at = ui->now;
  for (int i = 0; i < RWI_MAX_PASSES; ++i) {
    ui->late = i >= RWI_MAX_PASSES / 2;
    begin_pass(ui);
    view(ui, user);
    end_pass(ui);
    key_taken = key_taken || ui->in.key_taken;
    memset(&ui->in, 0, sizeof(ui->in)); /* later passes must not react to the event again */
    ui->frame_ms = 0;
    if (!ui->again)
      break;
  }
  ui->focus_wanted = 0u; /* there is no such widget */
  ui->built = ui->ran = true;
  rwi_drop_stale_states(ui);
  rwi_windows_sweep(ui);
  return key_taken;
}

bool rw_ui_update(rw_ui *ui, uint64_t now_ms, rw_view_fn view, void *user) {
  bool changed;

  ui->now = now_ms;
  /* Events are interpreted against the current picture, so it has to be up to date. */
  if (ui->animating)
    rwi_glide(ui);
  if (!ui->built || ui->invalid || (ui->wake_at && now_ms >= ui->wake_at))
    run(ui, view, user);
  for (int i = 0; i < ui->events.count; ++i) {
    rwi_event e = ui->events.at[i];
    bool used, matters = !rwi_is_blocked(ui, &e) && rwi_interpret(ui, &e);
    free(e.long_text);
    if (!matters) {
      memset(&ui->in, 0, sizeof(ui->in));
      continue;
    }
    ui->close_asked = false;
    ++ui->handled;
    used = run(ui, view, user);
    if (e.type == RWI_EV_CLOSE && !ui->close_asked)
      ui->quit = true;
    if (e.type == RWI_EV_KEY) {
      ui->drop_text = used && e.key < 128 && !(e.mods & (RW_MOD_CTRL | RW_MOD_ALT)) &&
                      !(ui->focus_flags & RW_ALL_KEYS);
      if (!used && rwi_key_fallback(ui, e.key, e.mods))
        run(ui, view, user);
    }
  }
  /* The next step of an animation, unless an event has just led to one. Those that mean nothing to
   * the view may come much more often than pictures. */
  if (ui->animating && now_ms - ui->ran_at >= (ui->events.count > 0 ? (uint64_t)ui->frame_gap : 1u))
    run(ui, view, user);
  ui->events.count = 0;

  changed = ui->resized;
  if (ui->ran && rwi_picture_changed(ui))
    changed = true;
  ui->ran = ui->resized = false;
  return changed;
}

int rw_ui_wake_delay(const rw_ui *ui, uint64_t now_ms) {
  uint64_t at = ui->animating ? ui->ran_at + (uint64_t)ui->frame_gap : ui->wake_at;
  if (ui->events.count > 0 || ui->invalid)
    return 0;
  if (!at)
    return -1;
  at = ui->wake_at && ui->wake_at < at ? ui->wake_at : at;
  return at > now_ms ? (int)(at - now_ms) : 0;
}

rw_rect rw_ui_get_caret(const rw_ui *ui) {
  int s = ui->scale;
  return (rw_rect){ui->caret.x * s, ui->caret.y * s, ui->caret.w * s, ui->caret.h * s};
}
rw_cursor rw_ui_get_cursor(const rw_ui *ui) { return ui->cursor; }
bool rw_ui_should_quit(const rw_ui *ui) { return ui->quit; }
