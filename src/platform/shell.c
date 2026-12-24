#include "shell.h"

#include "../core/window.h"
#include "../gpu/display.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LONG_PRESS_MS 500u
#define GPU_RETRY_MS 1000u

static int or_default(int v, int fallback) { return v > 0 ? v : fallback; }

static char *copy_of(const char *s) {
  size_t size = strlen(s) + 1u;
  char *copy = malloc(size);
  if (!copy)
    abort();
  memcpy(copy, s, size);
  return copy;
}

/* Takes over the theme and the font of the owner if they have changed. */
static void follow_owner(rwi_shell *s) {
  const rw_theme *theme = rw_get_theme(s->owner->ui);
  const rw_font *font = rw_get_font(s->owner->ui);
  if (memcmp(&s->owner_theme, theme, sizeof(*theme)) != 0) {
    memcpy(&s->owner_theme, theme, sizeof(*theme));
    rw_set_theme(s->ui, theme);
  }
  if (font != s->owner_font) {
    s->owner_font = font;
    rw_set_font(s->ui, font);
  }
  rw_ui_set_gpu(s->ui, rwi_ui_wants_gpu(s->owner->ui));
}

static void load_font(rwi_shell *s, const rw_font_desc *desc) {
  s->font = rw_font_create(desc);
  if (!s->font) {
    fprintf(stderr, "RazorWings-UI: there is no font %s\n",
            desc->path     ? desc->path
            : desc->family ? desc->family
                           : "in the data");
    s->font = rw_font_create(NULL);
  }
  rw_set_font(s->ui, s->font);
}

void rwi_shell_start(rwi_shell *s, const rw_app *app, rwi_shell *owner,
                     const rwi_platform *platform, void *ctx, void (*wake)(void *ctx),
                     void *wake_ctx) {
  memset(s, 0, sizeof(*s));
  s->app = *app;
  s->app.title = app->title ? app->title : "RazorWings-UI";
  s->app.width = or_default(app->width, 960);
  s->app.height = or_default(app->height, 640);
  s->app.min_width = or_default(app->min_width, 320);
  s->app.min_height = or_default(app->min_height, 240);
  s->ui = rw_ui_create();
  rw_ui_set_gpu(s->ui, true);
  s->gpu_wanted = true;
  rw_ui_set_waker(s->ui, wake, wake_ctx);
  s->platform = platform;
  s->ctx = ctx;
  s->owner = owner;
  s->title = copy_of(s->app.title);
  rwi_ui_set_windows(s->ui, platform->open != NULL);
  rw_ui_set_file_dialogs(s->ui, platform->ask_files != NULL);
  rw_set_icon(s->ui, app->icon);
  rw_set_fullscreen(s->ui, app->fullscreen);
  if (owner) {
    while (owner->next)
      owner = owner->next;
    owner->next = s;
    follow_owner(s);
  } else {
    if (app->theme)
      rw_set_theme(s->ui, app->theme);
    load_font(s, &app->font);
  }
  if (app->on_start)
    app->on_start(s->ui, app->user);
}

static void close_window(rwi_shell *s);

void rwi_shell_stop(rwi_shell *s) {
  while (!s->owner && s->next)
    close_window(s->next);
  if (s->app.on_stop)
    s->app.on_stop(s->ui, s->app.user);
  rwi_shell_lose_gpu(s);
  rw_ui_destroy(s->ui);
  rw_font_free(s->font);
  free(s->pixels);
  free(s->title);
  memset(s, 0, sizeof(*s));
}

/* ---- Windows ---- */

static rwi_shell *main_of(rwi_shell *s) {
  while (s->owner)
    s = s->owner;
  return s;
}

void rwi_shell_wake(rwi_shell *any) {
  for (rwi_shell *s = main_of(any); s; s = s->next)
    rw_ui_invalidate(s->ui);
}

static void set_blocked(rwi_shell *s, bool blocked) {
  if (blocked == s->blocked)
    return;
  s->blocked = blocked;
  rwi_ui_block(s->ui, blocked);
  if (s->platform->set_enabled)
    s->platform->set_enabled(s->ctx, s, !blocked);
}

static bool has_modal(const rwi_shell *w, const rwi_shell *owner) {
  for (; w; w = w->next) {
    if (w->owner == owner && w->modal)
      return true;
  }
  return false;
}

/* Closes a window, and those that its own view wants. */
static void close_window(rwi_shell *s) {
  rwi_shell *owner = s->owner, *others = main_of(s);
  for (rwi_shell *w = others; w;) {
    if (w->owner == s) {
      close_window(w);
      w = others; /* the list has changed */
    } else {
      w = w->next;
    }
  }
  for (rwi_shell *w = others; w; w = w->next) {
    if (w->next == s)
      w->next = s->next;
  }
  set_blocked(owner, has_modal(others, owner)); /* first, or the keyboard goes to another program */
  s->platform->close(s->ctx, s);
}

static const rwi_window *wanted(const rwi_shell *s) {
  return rwi_ui_window(s->owner->ui, s->number);
}

bool rwi_shell_is_over(const rwi_shell *s) {
  for (; s->owner; s = s->owner) {
    if (s->number && !wanted(s))
      return true;
  }
  return false;
}

static rwi_shell *showing(rwi_shell *first, const rwi_shell *owner, uint32_t number) {
  while (first && (first->owner != owner || first->number != number))
    first = first->next;
  return first;
}

/* The windows that the view of `owner` wants and that are not there yet. */
static void open_windows(rwi_shell *main_window, rwi_shell *owner) {
  const rwi_window *at;
  int count = rwi_ui_windows(owner->ui, &at);
  for (int i = 0; i < count; ++i) {
    const rw_window_opts *o = &at[i].opts;
    const uint32_t number = at[i].number;
    const rw_app app = {.title = o->title ? o->title : owner->title,
                        .width = o->width,
                        .height = o->height,
                        .min_width = o->min_width,
                        .min_height = o->min_height,
                        .view = o->view,
                        .user = o->user,
                        .icon = o->icon ? o->icon : rw_ui_get_icon(owner->ui)};
    rwi_shell *s;
    if (at[i].closed || showing(main_window, owner, number))
      continue;
    if (o->modal)
      set_blocked(owner, true);
    s = owner->platform->open(owner->ctx, &app, owner, o->modal);
    if (s) {
      s->number = number;
      s->modal = o->modal;
    } else {
      set_blocked(owner, has_modal(main_window, owner));
      rwi_ui_window_closed(owner->ui, number);
    }
  }
}

/* What the view says about its window. */
static void update_window(rwi_shell *s) {
  const rwi_platform *p = s->platform;
  const rwi_window *w = s->owner ? wanted(s) : NULL;
  const char *title = rw_ui_get_title(s->ui);
  const rw_image *icon = rw_ui_get_icon(s->ui);
  const rw_file_opts *files = rw_ui_file_request(s->ui);
  const bool fullscreen = rw_ui_wants_fullscreen(s->ui);

  title = title ? title : w ? w->opts.title : NULL;
  if (title && strcmp(title, s->title) != 0) {
    free(s->title);
    s->title = copy_of(title);
    if (p->set_title)
      p->set_title(s->ctx, s, title);
  }
  if (icon ? icon->pixels != s->icon || icon->version != s->icon_version : s->icon != NULL) {
    s->icon = icon ? icon->pixels : NULL;
    s->icon_version = icon ? icon->version : 0u;
    if (p->set_icon)
      p->set_icon(s->ctx, s, icon);
  }
  if (fullscreen != s->fullscreen) {
    s->fullscreen = fullscreen;
    if (p->set_fullscreen)
      p->set_fullscreen(s->ctx, s, fullscreen);
  }
  if (files && p->ask_files)
    p->ask_files(s->ctx, s, files);
}

/* Closes one window that is not wanted any more, or that the user has closed. */
static bool close_one(rwi_shell *main_window) {
  for (rwi_shell *s = main_window->next; s; s = s->next) {
    bool quits = rw_ui_should_quit(s->ui);
    if (!quits && wanted(s))
      continue;
    if (quits)
      rwi_ui_window_closed(s->owner->ui, s->number);
    close_window(s);
    return true;
  }
  return false;
}

/* After an event in one window the others run as well: they may show the same things. */
static void share_events(rwi_shell *main_window) {
  for (rwi_shell *s = main_window; s; s = s->next) {
    uint32_t handled = rwi_ui_handled(s->ui);
    if (handled == s->handled)
      continue;
    s->handled = handled;
    for (rwi_shell *other = main_window; other; other = other->next) {
      if (other != s)
        rw_ui_invalidate(other->ui);
    }
  }
}

bool rwi_shell_sync(rwi_shell *main_window) {
  if (rw_ui_should_quit(main_window->ui))
    return false;
  while (close_one(main_window)) {
  }
  if (main_window->platform->open) {
    for (rwi_shell *s = main_window; s; s = s->next)
      open_windows(main_window, s);
  }
  for (rwi_shell *s = main_window; s; s = s->next) {
    if (s->owner)
      follow_owner(s);
    update_window(s);
  }
  share_events(main_window);
  for (rwi_shell *s = main_window; s && s->platform->refresh; s = s->next) {
    if (rw_ui_wake_delay(s->ui, 0u) == 0)
      s->platform->refresh(s->ctx, s);
  }
  return true;
}

void rwi_shell_fullscreen(rwi_shell *s, bool on) {
  if (on == rw_is_fullscreen(s->ui))
    return;
  s->fullscreen = on;
  rw_ui_set_fullscreen(s->ui, on);
}

/* Every pixel is the average of the ones it covers, or the nearest one if it covers none. */
void rwi_shell_scale_icon(const rw_image *icon, uint32_t *pixels, int size) {
  for (int y = 0; y < size; ++y) {
    int y0 = y * icon->h / size, y1 = (y + 1) * icon->h / size;
    for (int x = 0; x < size; ++x) {
      int x0 = x * icon->w / size, x1 = (x + 1) * icon->w / size;
      uint64_t sum[4] = {0u, 0u, 0u, 0u}, count = 0u;
      uint32_t color = 0u;
      for (int v = y0; v < (y1 > y0 ? y1 : y0 + 1); ++v) {
        for (int u = x0; u < (x1 > x0 ? x1 : x0 + 1); ++u) {
          uint32_t c = icon->pixels[(size_t)v * (size_t)icon->w + (size_t)u], a = c >> 24;
          for (int i = 0; i < 3; ++i)
            sum[i] += (c >> (8 * i) & 0xffu) * a;
          sum[3] += a;
          ++count;
        }
      }
      for (int i = 0; i < 3 && sum[3] > 0u; ++i)
        color |= (uint32_t)(sum[i] / sum[3]) << (8 * i);
      pixels[(size_t)y * (size_t)size + (size_t)x] = color | (uint32_t)(sum[3] / count) << 24;
    }
  }
}

static const char *type_part(const char *from, char *to, size_t size) {
  size_t len = strcspn(from, "|"), used = len < size ? len : size - 1u;
  memcpy(to, from, used);
  to[used] = '\0';
  return from[len] ? from + len + 1u : NULL;
}

const char *rwi_shell_next_type(const char *types, char name[128], char extensions[256]) {
  extensions[0] = '\0';
  types = type_part(types, name, 128u);
  return types ? type_part(types, extensions, 256u) : NULL;
}

/* ---- Updates ---- */

/* The application can change its mind. True if the window has to be painted in another way. */
static bool follow_wish(rwi_shell *s) {
  const bool wanted = rwi_ui_wants_gpu(s->ui);
  if (wanted == s->gpu_wanted)
    return false;
  s->gpu_wanted = wanted;
  rwi_shell_lose_gpu(s);
  s->no_gpu = !wanted;
  s->gpu_losses = 0;
  s->gpu_retry_at = 0u;
  return true;
}

bool rwi_shell_update(rwi_shell *s, uint64_t now_ms) {
  bool changed;
  s->updated_at = now_ms;
  if (s->gpu_retry_at && now_ms >= s->gpu_retry_at) {
    s->gpu_retry_at = 0u;
    s->no_gpu = false;
  }
  if (rwi_shell_is_over(s))
    return false;
  if (s->owner) {
    const rwi_window *w = s->number ? wanted(s) : NULL;
    if (w) {
      s->app.view = w->opts.view;
      s->app.user = w->opts.user;
    }
  }
  if (s->touched_at && now_ms - s->touched_at >= LONG_PRESS_MS) {
    s->touched_at = 0u;
    rw_ui_context_click(s->ui, s->touch_x, s->touch_y);
  }
  changed = rw_ui_update(s->ui, now_ms, s->app.view, s->app.user);
  return follow_wish(s) || changed;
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
  if (!s->display && !s->no_gpu) {
    s->display = rwi_display_open(s->ui, native);
    s->no_gpu = !s->display;
  }
  if (s->display && s->pixels) { /* until it is lost */
    free(s->pixels);
    s->pixels = NULL;
    s->capacity = 0u;
  }
  return s->display != NULL;
}

bool rwi_shell_show(rwi_shell *s, int target, const rw_rect **dirty, int *count) {
  if (rwi_display_draw(s->display, target, dirty, count))
    return true;
  fputs("RazorWings-UI: the GPU has stopped working\n", stderr);
  rwi_shell_lose_gpu(s);
  /* A GPU that was reset needs some time. */
  s->gpu_retry_at = ++s->gpu_losses > 1 ? 0u : s->updated_at + GPU_RETRY_MS;
  return false;
}

void rwi_shell_lose_gpu(rwi_shell *s) {
  if (s->display)
    rwi_display_close(s->display);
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
