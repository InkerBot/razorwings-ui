#include "shell.h"

#include "../gpu/display.h"

#include <stdlib.h>
#include <string.h>

#define LONG_PRESS_MS 500u

static int or_default(int v, int fallback) { return v > 0 ? v : fallback; }

void rwi_shell_start(rwi_shell *s, const rw_app *app, void (*wake)(void *ctx), void *ctx) {
  memset(s, 0, sizeof(*s));
  s->app = *app;
  s->app.title = app->title ? app->title : "RazorWings-UI";
  s->app.width = or_default(app->width, 960);
  s->app.height = or_default(app->height, 640);
  s->app.min_width = or_default(app->min_width, 320);
  s->app.min_height = or_default(app->min_height, 240);
  s->ui = rw_ui_create();
  rw_ui_set_gpu(s->ui, true);
  rw_ui_set_waker(s->ui, wake, ctx);
  if (app->theme)
    rw_set_theme(s->ui, app->theme);
  if (app->font)
    rw_set_font(s->ui, app->font);
  if (app->on_start)
    app->on_start(s->ui, app->user);
}

void rwi_shell_stop(rwi_shell *s) {
  if (s->app.on_stop)
    s->app.on_stop(s->ui, s->app.user);
  rwi_shell_lose_gpu(s);
  rw_ui_destroy(s->ui);
  free(s->pixels);
  memset(s, 0, sizeof(*s));
}

bool rwi_shell_update(rwi_shell *s, uint64_t now_ms) {
  if (s->touched_at && now_ms - s->touched_at >= LONG_PRESS_MS) {
    s->touched_at = 0u;
    rw_ui_context_click(s->ui, s->touch_x, s->touch_y);
  }
  return rw_ui_update(s->ui, now_ms, s->app.view, s->app.user);
}

int rwi_shell_delay(const rwi_shell *s, uint64_t now_ms) {
  int delay = rw_ui_wake_delay(s->ui, now_ms);
  if (s->touched_at) {
    uint64_t rested = now_ms - s->touched_at;
    int left = rested < LONG_PRESS_MS ? (int)(LONG_PRESS_MS - rested) : 0;
    delay = delay < 0 || left < delay ? left : delay;
  }
  return delay;
}

int rwi_shell_repaint(rwi_shell *s, int width, int height, rw_pixel_format format,
                      const rw_rect **dirty) {
  size_t need = (size_t)(width > 0 ? width : 0) * (size_t)(height > 0 ? height : 0);
  *dirty = NULL;
  if (need == 0u)
    return 0;
  if (need > s->capacity) {
    free(s->pixels);
    s->pixels = malloc(need * sizeof(*s->pixels));
    s->capacity = s->pixels ? need : 0u;
    if (!s->pixels)
      return 0;
  }
  s->width = width;
  s->height = height;
  return rw_ui_repaint(s->ui, s->pixels, width, format, dirty);
}

bool rwi_shell_use_gpu(rwi_shell *s, const rwi_native *native) {
  const rwi_display_functions *gpu = rwi_display_functions_of(s->ui);
  if (!s->display && gpu && !s->no_gpu) {
    s->display = gpu->open(s->ui, native);
    s->no_gpu = !s->display;
  }
  return s->display != NULL;
}

bool rwi_shell_show(rwi_shell *s, int target, int width, int height) {
  const rwi_display_functions *gpu = rwi_display_functions_of(s->ui);
  const rw_rect *dirty;
  int count = rwi_shell_repaint(s, width, height, RW_PIXEL_BGRX, &dirty);
  if (s->pixels && gpu->draw(s->display, target, s->pixels, width, height, dirty, count))
    return true;
  rwi_shell_lose_gpu(s);
  return false;
}

void rwi_shell_lose_gpu(rwi_shell *s) {
  if (s->display)
    rwi_display_functions_of(s->ui)->close(s->display);
  s->display = NULL;
  s->no_gpu = true;
}

rw_rect rwi_shell_caret(const rwi_shell *s) {
  rw_rect r = rw_ui_get_caret(s->ui);
  r.h += r.h / 4; /* the underline */
  return r;
}

void rwi_shell_key_down(rwi_shell *s, uint32_t code, int key) {
  int free_slot = -1;
  if (key == RW_KEY_NONE)
    return;
  for (int i = 0; i < RWI_SHELL_KEYS; ++i) {
    if (s->keys[i].key == RW_KEY_NONE)
      free_slot = i;
    else if (s->keys[i].code == code) /* repeated */
      return;
  }
  if (free_slot < 0)
    return;
  s->keys[free_slot].code = code;
  s->keys[free_slot].key = key;
  rw_ui_key_state(s->ui, key, true);
}

void rwi_shell_key_up(rwi_shell *s, uint32_t code) {
  for (int i = 0; i < RWI_SHELL_KEYS; ++i) {
    if (s->keys[i].key != RW_KEY_NONE && s->keys[i].code == code) {
      rw_ui_key_state(s->ui, s->keys[i].key, false);
      s->keys[i].key = RW_KEY_NONE;
    }
  }
}

void rwi_shell_keys_up(rwi_shell *s) {
  memset(s->keys, 0, sizeof(s->keys));
  rw_ui_keys_up(s->ui);
}

void rwi_shell_touch_down(rwi_shell *s, int x, int y, float dpi_scale, uint64_t now_ms) {
  s->touched_at = now_ms;
  s->touch_x = x;
  s->touch_y = y;
  s->touch_slop = (int)(10.0f * dpi_scale);
  rw_ui_touch_down(s->ui, x, y);
}

void rwi_shell_touch_move(rwi_shell *s, int x, int y) {
  if (abs(x - s->touch_x) > s->touch_slop || abs(y - s->touch_y) > s->touch_slop)
    s->touched_at = 0u;
  rw_ui_pointer_move(s->ui, x, y);
}

void rwi_shell_touch_up(rwi_shell *s, int x, int y) {
  s->touched_at = 0u;
  rw_ui_pointer_up(s->ui, x, y);
  rw_ui_pointer_leave(s->ui);
}

void rwi_shell_touch_cancel(rwi_shell *s) {
  s->touched_at = 0u;
  rw_ui_pointer_cancel(s->ui);
  rw_ui_pointer_leave(s->ui);
}
