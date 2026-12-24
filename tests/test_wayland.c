/* The Wayland shell against the reference implementation of the protocol: a compositor without a
 * screen, made with libwayland-server, runs in this process and the application in a thread.
 *
 * The compositor keeps what a real one would show: it copies nothing but the damaged parts of each
 * buffer, and notices when a buffer is painted that it has not released. Time stands still unless a
 * test lets it pass. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE 1
#endif

#include <razorwings/drag.h>
#include <razorwings/gl.h>
#include <razorwings/host.h>
#include <razorwings/widgets.h>
#include <razorwings/window.h>

#include "core/internal.h"
#include "gpu/gl.h"
#include "platform/linux.h"

#include <wayland-server.h>

#include "cursor-shape-v1-server.h"
#include "fractional-scale-v1-server.h"
#include "linux-dmabuf-unstable-v1-server.h"
#include "text-input-unstable-v3-server.h"
#include "viewporter-server.h"
#include "xdg-decoration-unstable-v1-server.h"
#include "xdg-shell-server.h"
#include "xdg-toplevel-icon-v1-server.h"

#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

void gallery_view(rw_ui *ui, void *user);
void workbench_view(rw_ui *ui, void *user);
void board_view(rw_ui *ui, void *user);
extern int gallery_state, workbench_state, board_state; /* really structures */

static int checks, failures;
#define CHECK(c)                                                                                   \
  (++checks,                                                                                       \
   (c) ? (void)0                                                                                   \
       : (void)(++failures, fprintf(stderr, "%s:%d: failed: %s\n", __FILE__, __LINE__, #c)))
#define FAIL(...) (++failures, fprintf(stderr, __VA_ARGS__), fputc('\n', stderr))

/* ---- Time ---- */

static atomic_ullong fake_ms = 1000000u;

int test_clock_gettime(clockid_t id, struct timespec *ts); /* what app_linux.c calls */
int test_clock_gettime(clockid_t id, struct timespec *ts) {
  unsigned long long ms = atomic_load(&fake_ms);
  (void)id;
  ts->tv_sec = (time_t)(ms / 1000u);
  ts->tv_nsec = (long)(ms % 1000u) * 1000000;
  return 0;
}

/* ---- The compositor ---- */

typedef struct options { /* what the compositor is like */
  const char *name;
  const char *missing; /* globals it does not have */
  int seat_version, compositor_version;
  int decoration; /* mode it chooses */
  int hold;       /* frames after which it releases a buffer; 0 = at once */
  int scale120;
  int dmabuf_version; /* 0: it does not take memory of the GPU */
  bool refuses;       /* it says that it does, but then it does not */
} options;

typedef struct surface {
  struct wl_resource *resource, *viewport, *subsurface;
  struct wl_shm_buffer *attached;
  struct wl_resource *attached_resource;
  bool has_attached;
  rw_rect damage[64];
  int damage_count;
  struct wl_resource *frames[8];
  int frame_count;
  int buffer_scale, dest_w, dest_h, x, y;
  uint32_t *image;               /* what can be seen */
  struct wl_resource *on_screen; /* if it is memory of the GPU: its buffer */
  int w, h;
  int commits;
  struct surface *next;
} surface;

typedef struct held { /* a buffer that has not been released */
  struct wl_resource *resource;
  struct wl_listener gone;
  uint32_t *copy;
  int size, left;
  const surface *window; /* whose commits count */
  struct held *next;
} held;

/* Memory of the GPU, first as a description, then as a buffer. */
typedef struct dmabuf {
  rwi_dmabuf m;
} dmabuf;

/* The compositor's own access to the GPU */
static struct {
  rwi_gl_context context;
  uint64_t device, modifier;
} gpu;

/* The newest window. The ones below it wait until it is gone. */
typedef struct opened {
  surface *window;
  struct wl_resource *xdg_surface, *toplevel, *fractional, *decoration;
} opened;

static struct {
  options o;
  opened below[4];
  int below_count;
  struct wl_resource *parent; /* of the newest toplevel */
  uint32_t icon;              /* the pixel in the middle of it */
  int icon_size;
  struct wl_display *display;
  struct wl_client *client;
  struct wl_resource *seat, *pointer, *keyboard, *touch, *xdg_surface, *toplevel, *wm_base, *output;
  struct wl_resource *fractional, *decoration, *data_device, *source, *offer, *text;
  surface *surfaces, *window;
  held *held;
  bool gone, freeze_frames;
  int pongs, commits, gpu_commits;
  uint32_t serial, acked, sent_configure, serial_of_drag;
  rw_rect geometry;
  int min_w, min_h, shape, cursor_surfaces;
  char title[128], request[64];
  const char *offered; /* text of another program */
  char accepted[64];   /* type in which the application would take what is dragged */
  int actions, finished;
  /* text input */
  bool text_enabled, text_pending;
  int text_commits, text_hint, text_purpose, around_caret, around_anchor;
  char around[4001];
  rw_rect text_rect;
} c;

static rw_ui *client_ui;
static rw_view_fn client_view;
static void *client_user;

static uint32_t next_serial(void) { return ++c.serial; }

static surface *surface_of(struct wl_resource *r) {
  return r ? wl_resource_get_user_data(r) : NULL;
}

static void release(held *h) {
  held **at = &c.held;
  while (*at != h)
    at = &(*at)->next;
  *at = h->next;
  if (h->resource) {
    struct wl_shm_buffer *b = wl_shm_buffer_get(h->resource);
    if (memcmp(wl_shm_buffer_get_data(b), h->copy, (size_t)h->size) != 0)
      FAIL("%s: a buffer was painted while the compositor was using it", c.o.name);
    wl_list_remove(&h->gone.link);
    wl_buffer_send_release(h->resource);
  }
  free(h->copy);
  free(h);
}

static void buffer_gone(struct wl_listener *l, void *data) {
  held *h = wl_container_of(l, h, gone);
  (void)data;
  h->resource = NULL;
}

/* What a program finds in the memory. */
static uint32_t *look_at(const rwi_dmabuf *m) {
  enum { TEXTURE_2D = 0x0de1, FRAMEBUFFER = 0x8d40, COLOR = 0x8ce0, RGBA = 0x1908, BYTES = 0x1401 };
  void *(*create_image)(void *, void *, unsigned, void *, const int32_t *);
  void (*gen_textures)(int, unsigned *), (*gen_frames)(int, unsigned *);
  void (*bind_texture)(unsigned, unsigned), (*bind_frame)(unsigned, unsigned);
  void (*attach)(unsigned, unsigned, unsigned, unsigned, int);
  void (*delete_textures)(int, const unsigned *), (*delete_frames)(int, const unsigned *);
  void (*read_pixels)(int, int, int, int, unsigned, unsigned, void *);
  int32_t what[64] = {0x3057, m->w, 0x3056, m->h, 0x3271, (int32_t)m->format};
  uint32_t *pixels = malloc((size_t)m->w * (size_t)m->h * 4u);
  unsigned texture, frame_of_texture;
  void *image;
  int n = 6;
#define GET(f, name) *(void **)&f = rwi_gl_function(name)
  GET(create_image, "eglCreateImageKHR");
  GET(gen_textures, "glGenTextures");
  GET(gen_frames, "glGenFramebuffers");
  GET(bind_texture, "glBindTexture");
  GET(bind_frame, "glBindFramebuffer");
  GET(attach, "glFramebufferTexture2D");
  GET(delete_textures, "glDeleteTextures");
  GET(delete_frames, "glDeleteFramebuffers");
  GET(read_pixels, "glReadPixels");
#undef GET
  for (int i = 0; i < m->planes; ++i) {
    static const int32_t names[4] = {0x3272, 0x3275, 0x3278, 0x3440};
    static const int32_t modifiers[4] = {0x3443, 0x3445, 0x3447, 0x3449};
    const int32_t plane[] = {names[i],         m->fd[i],
                             names[i] + 1,     m->offset[i],
                             names[i] + 2,     m->stride[i],
                             modifiers[i],     (int32_t)(uint32_t)m->modifier,
                             modifiers[i] + 1, (int32_t)(uint32_t)(m->modifier >> 32)};
    memcpy(what + n, plane, sizeof(plane));
    n += 10;
  }
  what[n] = 0x3038;
  CHECK(rwi_gl_enter(&gpu.context));
  image = create_image(gpu.context.display, NULL, 0x3270u, NULL, what);
  CHECK(image != NULL);
  gen_textures(1, &texture);
  bind_texture(TEXTURE_2D, texture);
  CHECK(rwi_gl_use_image(image));
  gen_frames(1, &frame_of_texture);
  bind_frame(FRAMEBUFFER, frame_of_texture);
  attach(FRAMEBUFFER, COLOR, TEXTURE_2D, texture, 0);
  read_pixels(0, 0, m->w, m->h, RGBA, BYTES, pixels);
  for (int i = 0; i < m->w * m->h; ++i)
    pixels[i] = (pixels[i] & 0xff00ff00u) | (pixels[i] & 255u) << 16 | (pixels[i] >> 16 & 255u);
  delete_frames(1, &frame_of_texture);
  delete_textures(1, &texture);
  rwi_gl_image_free(&gpu.context, image);
  return pixels;
}

static void free_dmabuf(dmabuf *b) {
  for (int i = 0; i < b->m.planes; ++i)
    close(b->m.fd[i]);
  free(b);
}

static void dmabuf_gone(struct wl_resource *r) {
  for (surface *s = c.surfaces; s; s = s->next) {
    if (s->on_screen == r)
      s->on_screen = NULL;
  }
  free_dmabuf(wl_resource_get_user_data(r));
}

/* The buffer that was shown is only free when there is another one. */
static void take_down(surface *s) {
  const dmabuf *old = s->on_screen ? wl_resource_get_user_data(s->on_screen) : NULL;
  uint32_t *now;
  if (!old || s->on_screen == s->attached_resource)
    return;
  now = look_at(&old->m);
  if (s->w == old->m.w && s->h == old->m.h &&
      memcmp(now, s->image, (size_t)s->w * (size_t)s->h * 4u) != 0)
    FAIL("%s: the GPU has painted a buffer while the compositor was using it", c.o.name);
  free(now);
  wl_buffer_send_release(s->on_screen);
  s->on_screen = NULL;
}

static void commit_dmabuf(surface *s) {
  const dmabuf *b = wl_resource_get_user_data(s->attached_resource);
  uint32_t *now;
  CHECK(!s->on_screen); /* the same one again */
  s->on_screen = s->attached_resource;
  now = look_at(&b->m);
  if (s->image && s->w == b->m.w && s->h == b->m.h) { /* the rest is not looked at */
    int missed = 0;
    for (int i = 0; i < s->w * s->h; ++i) {
      bool told = now[i] == s->image[i];
      for (int k = 0; k < s->damage_count && !told; ++k)
        told = rw_contains(s->damage[k], i % s->w, i / s->w);
      missed += !told;
    }
    if (missed)
      FAIL("%s: %d pixels have changed without damage", c.o.name, missed);
  }
  free(s->image);
  s->image = now;
  s->w = b->m.w;
  s->h = b->m.h;
  ++c.gpu_commits;
}

static bool is_window(const surface *s) {
  bool below = false;
  for (int i = 0; i < c.below_count; ++i)
    below = below || c.below[i].window == s;
  return below || s == c.window;
}

static void commit(surface *s) {
  ++s->commits;
  ++c.commits;
  if (s->has_attached)
    take_down(s);
  if (s->has_attached && s->attached) {
    int w = wl_shm_buffer_get_width(s->attached), h = wl_shm_buffer_get_height(s->attached);
    const uint32_t *from = wl_shm_buffer_get_data(s->attached);
    if (w != s->w || h != s->h) {
      free(s->image);
      s->image = malloc((size_t)w * (size_t)h * 4u);
      for (int i = 0; i < w * h; ++i)
        s->image[i] = 0xffff00ffu;
      s->w = w;
      s->h = h;
    }
    for (int i = 0; i < s->damage_count; ++i) {
      rw_rect r = rw_intersect(s->damage[i], (rw_rect){0, 0, w, h});
      for (int y = r.y; y < r.y + r.h; ++y)
        memcpy(s->image + y * w + r.x, from + y * w + r.x, (size_t)r.w * 4u);
    }
    if (c.o.hold == 0) {
      wl_buffer_send_release(s->attached_resource);
    } else {
      held *h2 = calloc(1u, sizeof(*h2));
      h2->resource = s->attached_resource;
      h2->size = w * h * 4;
      h2->copy = malloc((size_t)h2->size);
      memcpy(h2->copy, from, (size_t)h2->size);
      h2->left = c.o.hold + 1;
      h2->window = is_window(s) ? s : c.window;
      h2->gone.notify = buffer_gone;
      wl_resource_add_destroy_listener(h2->resource, &h2->gone);
      h2->next = c.held;
      c.held = h2;
    }
    if (is_window(s)) {
      for (held *h2 = c.held, *next; h2; h2 = next) {
        next = h2->next;
        if (h2->window == s && --h2->left == 0)
          release(h2);
      }
    }
  } else if (s->has_attached && s->attached_resource) {
    commit_dmabuf(s);
  } else if (s->has_attached) {
    free(s->image);
    s->image = NULL;
    s->w = s->h = 0;
  }
  s->has_attached = false;
  s->damage_count = 0;
}

static void send_frames(surface *s) {
  for (int i = 0; i < s->frame_count; ++i) {
    wl_callback_send_done(s->frames[i], 0u);
    wl_resource_destroy(s->frames[i]);
  }
  s->frame_count = 0;
}

static void surface_destroyed(struct wl_resource *r) {
  surface *s = surface_of(r), **at = &c.surfaces;
  while (*at != s)
    at = &(*at)->next;
  *at = s->next;
  free(s->image);
  free(s);
}

static int on_request(const void *impl, void *target, uint32_t opcode, const struct wl_message *m,
                      union wl_argument *a);

static struct wl_resource *create(const struct wl_interface *i, int version, uint32_t id,
                                  void *data, void (*destroyed)(struct wl_resource *)) {
  struct wl_resource *r = wl_resource_create(c.client, i, version, id);
  wl_resource_set_dispatcher(r, on_request, NULL, data, destroyed);
  return r;
}

/* Every request of every object, told apart by its name. */
static int on_request(const void *impl, void *target, uint32_t opcode, const struct wl_message *m,
                      union wl_argument *a) {
  struct wl_resource *r = target;
  const char *type = wl_resource_get_class(r), *name = m->name;
  int version = wl_resource_get_version(r);
  bool of_surface = strcmp(type, "wl_surface") == 0;
  surface *s = of_surface ? surface_of(r) : NULL;
#define IS(t, n) (strcmp(type, t) == 0 && strcmp(name, n) == 0)
  (void)impl;
  (void)opcode;
  if (strcmp(name, "destroy") == 0 || strcmp(name, "release") == 0) {
    if (r == c.offer)
      c.offer = NULL;
    if (r == c.source)
      c.source = NULL;
    if (r == c.toplevel) {
      const opened o = c.below_count > 0 ? c.below[--c.below_count] : (opened){0};
      c.window = o.window;
      c.xdg_surface = o.xdg_surface;
      c.toplevel = o.toplevel;
      c.fractional = o.fractional;
      c.decoration = o.decoration;
    }
    if (strcmp(type, "xdg_surface") == 0 || strcmp(type, "wl_surface") == 0)
      CHECK(r != c.xdg_surface && (!c.window || r != c.window->resource)); /* the wrong order */
    wl_resource_destroy(r);
  } else if (IS("wl_compositor", "create_surface")) {
    s = calloc(1u, sizeof(*s));
    s->buffer_scale = 1;
    s->resource = create(&wl_surface_interface, version, a[0].n, s, surface_destroyed);
    s->next = c.surfaces;
    c.surfaces = s;
  } else if (of_surface && strcmp(name, "attach") == 0) {
    s->attached_resource = (struct wl_resource *)a[0].o;
    s->attached = a[0].o ? wl_shm_buffer_get(s->attached_resource) : NULL;
    s->has_attached = true;
  } else if (of_surface && strcmp(name, "damage_buffer") == 0) {
    if (s->damage_count < 64)
      s->damage[s->damage_count++] = (rw_rect){a[0].i, a[1].i, a[2].i, a[3].i};
  } else if (of_surface && strcmp(name, "frame") == 0) {
    s->frames[s->frame_count++] = wl_resource_create(c.client, &wl_callback_interface, 1, a[0].n);
  } else if (of_surface && strcmp(name, "set_buffer_scale") == 0) {
    s->buffer_scale = a[0].i;
  } else if (of_surface && strcmp(name, "commit") == 0) {
    commit(s);
    if (!c.freeze_frames)
      send_frames(s);
  } else if (IS("zwp_linux_dmabuf_v1", "create_params")) {
    create(&zwp_linux_buffer_params_v1_interface, version, a[0].n, calloc(1u, sizeof(dmabuf)),
           dmabuf_gone);
  } else if (IS("zwp_linux_dmabuf_v1", "get_default_feedback")) {
    struct wl_resource *f =
        create(&zwp_linux_dmabuf_feedback_v1_interface, version, a[0].n, NULL, NULL);
    struct wl_array device;
    int table = memfd_create("formats", MFD_CLOEXEC);
    dev_t number = (dev_t)gpu.device;
    wl_array_init(&device);
    memcpy(wl_array_add(&device, sizeof(number)), &number, sizeof(number));
    CHECK(ftruncate(table, 16) == 0);
    zwp_linux_dmabuf_feedback_v1_send_format_table(f, table, 16u);
    zwp_linux_dmabuf_feedback_v1_send_main_device(f, &device);
    zwp_linux_dmabuf_feedback_v1_send_done(f);
    wl_array_release(&device);
    close(table);
  } else if (IS("zwp_linux_buffer_params_v1", "add")) {
    rwi_dmabuf *m = &((dmabuf *)wl_resource_get_user_data(r))->m;
    CHECK((int)a[1].u == m->planes && m->planes < RWI_PLANES);
    m->fd[m->planes] = a[0].h;
    m->offset[m->planes] = (int32_t)a[2].u;
    m->stride[m->planes++] = (int32_t)a[3].u;
    m->modifier = (uint64_t)a[4].u << 32 | a[5].u;
    CHECK(m->modifier == gpu.modifier);
  } else if (strcmp(type, "zwp_linux_buffer_params_v1") == 0 && c.o.refuses) {
    CHECK(strcmp(name, "create") == 0);
    zwp_linux_buffer_params_v1_send_failed(r);
  } else if (strcmp(type, "zwp_linux_buffer_params_v1") == 0) { /* create, create_immed */
    const bool now = strcmp(name, "create_immed") == 0;
    const union wl_argument *size = now ? a + 1 : a;
    dmabuf *b = wl_resource_get_user_data(r);
    struct wl_resource *made;
    b->m.w = size[0].i;
    b->m.h = size[1].i;
    b->m.format = size[2].u;
    made = create(&wl_buffer_interface, 1, now ? a[0].n : 0u, b, dmabuf_gone);
    wl_resource_set_user_data(r, calloc(1u, sizeof(*b)));
    if (!now)
      zwp_linux_buffer_params_v1_send_created(r, made);
  } else if (IS("wl_subcompositor", "get_subsurface")) {
    s = surface_of((struct wl_resource *)a[1].o);
    s->subsurface = create(&wl_subsurface_interface, 1, a[0].n, s, NULL);
  } else if (IS("wl_subsurface", "set_position")) {
    surface_of(r)->x = a[0].i;
    surface_of(r)->y = a[1].i;
  } else if (IS("wp_viewporter", "get_viewport")) {
    create(&wp_viewport_interface, 1, a[0].n, surface_of((struct wl_resource *)a[1].o), NULL);
  } else if (IS("wp_viewport", "set_destination")) {
    surface_of(r)->dest_w = a[0].i;
    surface_of(r)->dest_h = a[1].i;
  } else if (IS("wp_fractional_scale_manager_v1", "get_fractional_scale")) {
    c.fractional = create(&wp_fractional_scale_v1_interface, 1, a[0].n, NULL, NULL);
    wp_fractional_scale_v1_send_preferred_scale(c.fractional, (uint32_t)c.o.scale120);
  } else if (IS("xdg_wm_base", "get_xdg_surface")) {
    if (c.window) {
      CHECK(c.below_count < 4);
      c.below[c.below_count++] =
          (opened){c.window, c.xdg_surface, c.toplevel, c.fractional, c.decoration};
      c.fractional = c.decoration = NULL;
    }
    c.window = surface_of((struct wl_resource *)a[1].o);
    c.xdg_surface = create(&xdg_surface_interface, version, a[0].n, NULL, NULL);
  } else if (IS("xdg_wm_base", "pong")) {
    ++c.pongs;
  } else if (IS("xdg_surface", "get_toplevel")) {
    c.toplevel = create(&xdg_toplevel_interface, version, a[0].n, NULL, NULL);
  } else if (IS("xdg_surface", "ack_configure")) {
    c.acked = a[0].u;
  } else if (IS("xdg_surface", "set_window_geometry")) {
    c.geometry = (rw_rect){a[0].i, a[1].i, a[2].i, a[3].i};
  } else if (IS("xdg_toplevel", "set_title")) {
    snprintf(c.title, sizeof(c.title), "%s", a[0].s);
  } else if (IS("xdg_toplevel", "set_min_size")) {
    c.min_w = a[0].i;
    c.min_h = a[1].i;
  } else if (IS("xdg_toplevel", "set_parent")) {
    c.parent = (struct wl_resource *)a[0].o;
  } else if (IS("xdg_toplevel_icon_manager_v1", "create_icon")) {
    create(&xdg_toplevel_icon_v1_interface, 1, a[0].n, NULL, NULL);
  } else if (IS("xdg_toplevel_icon_v1", "add_buffer")) {
    struct wl_shm_buffer *b = wl_shm_buffer_get((struct wl_resource *)a[0].o);
    const uint32_t *pixels = wl_shm_buffer_get_data(b);
    c.icon_size = wl_shm_buffer_get_width(b);
    CHECK(c.icon_size == wl_shm_buffer_get_height(b));
    c.icon = pixels[c.icon_size * c.icon_size / 2 + c.icon_size / 2];
  } else if (IS("xdg_toplevel_icon_manager_v1", "set_icon")) {
    if (!a[1].o)
      c.icon_size = 0;
  } else if (strcmp(type, "xdg_toplevel") == 0) {
    snprintf(c.request, sizeof(c.request), "%s", name);
    if (strcmp(name, "resize") == 0)
      snprintf(c.request, sizeof(c.request), "resize %u", a[2].u);
  } else if (IS("zxdg_decoration_manager_v1", "get_toplevel_decoration")) {
    c.decoration = create(&zxdg_toplevel_decoration_v1_interface, 1, a[0].n, NULL, NULL);
  } else if (IS("wl_seat", "get_pointer")) {
    c.pointer = create(&wl_pointer_interface, version, a[0].n, NULL, NULL);
  } else if (IS("wl_seat", "get_keyboard")) {
    c.keyboard = create(&wl_keyboard_interface, version, a[0].n, NULL, NULL);
  } else if (IS("wl_seat", "get_touch")) {
    c.touch = create(&wl_touch_interface, version, a[0].n, NULL, NULL);
  } else if (IS("wl_pointer", "set_cursor")) {
    c.cursor_surfaces += a[1].o != NULL;
  } else if (IS("wp_cursor_shape_manager_v1", "get_pointer")) {
    create(&wp_cursor_shape_device_v1_interface, 1, a[0].n, NULL, NULL);
  } else if (IS("wp_cursor_shape_device_v1", "set_shape")) {
    c.shape = (int)a[1].u;
  } else if (IS("wl_data_device_manager", "get_data_device")) {
    c.data_device = create(&wl_data_device_interface, version, a[0].n, NULL, NULL);
  } else if (IS("wl_data_device_manager", "create_data_source")) {
    create(&wl_data_source_interface, version, a[0].n, NULL, NULL);
  } else if (IS("wl_data_device", "set_selection")) {
    c.source = (struct wl_resource *)a[0].o;
  } else if (IS("wl_data_offer", "receive")) {
    ssize_t n = write(a[1].h, c.offered, strlen(c.offered)); /* short enough for the pipe */
    CHECK(n == (ssize_t)strlen(c.offered));
    CHECK(strcmp(a[0].s, c.accepted[0] ? c.accepted : "text/plain;charset=utf-8") == 0);
    close(a[1].h);
  } else if (IS("wl_data_offer", "accept")) {
    CHECK(a[0].u == c.serial_of_drag);
    snprintf(c.accepted, sizeof(c.accepted), "%s", a[1].s ? a[1].s : "");
  } else if (IS("wl_data_offer", "set_actions")) {
    c.actions = (int)a[0].u;
    wl_data_offer_send_action(r, a[0].u & 1u);
  } else if (IS("wl_data_offer", "finish")) {
    CHECK(c.accepted[0] && c.actions == 1); /* anything else is an error of the protocol */
    ++c.finished;
  } else if (IS("zwp_text_input_manager_v3", "get_text_input")) {
    c.text = create(&zwp_text_input_v3_interface, 1, a[0].n, NULL, NULL);
  } else if (IS("zwp_text_input_v3", "enable") || IS("zwp_text_input_v3", "disable")) {
    c.text_pending = name[0] == 'e';
  } else if (IS("zwp_text_input_v3", "set_surrounding_text")) {
    snprintf(c.around, sizeof(c.around), "%s", a[0].s);
    c.around_caret = a[1].i;
    c.around_anchor = a[2].i;
  } else if (IS("zwp_text_input_v3", "set_content_type")) {
    c.text_hint = (int)a[0].u;
    c.text_purpose = (int)a[1].u;
  } else if (IS("zwp_text_input_v3", "set_cursor_rectangle")) {
    c.text_rect = (rw_rect){a[0].i, a[1].i, a[2].i, a[3].i};
  } else if (IS("zwp_text_input_v3", "commit")) {
    ++c.text_commits;
    c.text_enabled = c.text_pending;
  }
#undef IS
  return 0;
}

static void bind_global(struct wl_client *client, void *data, uint32_t version, uint32_t id) {
  const struct wl_interface *i = data;
  struct wl_resource *r;
  c.client = client;
  r = create(i, (int)version, id, NULL, NULL);
  if (i == &wl_seat_interface) {
    c.seat = r;
    wl_seat_send_capabilities(r, 7u);
  } else if (i == &xdg_wm_base_interface) {
    c.wm_base = r;
  } else if (i == &wl_output_interface) {
    c.output = r;
    wl_output_send_scale(r, (c.o.scale120 + 119) / 120);
    wl_output_send_done(r);
  } else if (i == &zwp_linux_dmabuf_v1_interface && version < 4u) {
    zwp_linux_dmabuf_v1_send_format(r, 0x34324258u);
    zwp_linux_dmabuf_v1_send_modifier(r, 0x34324258u, (uint32_t)(gpu.modifier >> 32),
                                      (uint32_t)gpu.modifier);
  }
}

static void client_gone(struct wl_listener *l, void *data) {
  (void)l;
  (void)data;
  c.gone = true;
}

static void add_global(const struct wl_interface *i, int version) {
  if (!c.o.missing || !strstr(c.o.missing, i->name))
    wl_global_create(c.display, i, version, (void *)(uintptr_t)i, bind_global);
}

/* ---- Running the application ---- */

static void remember_ui(rw_ui *ui, void *user) {
  (void)user;
  client_ui = ui;
}

static void *run_client(void *result) {
  static rw_app app;
  app = (rw_app){.title = "Test \xe6\xb5\x8b\xe8\xaf\x95",
                 .width = 400,
                 .height = 300,
                 .view = client_view,
                 .user = client_user,
                 .on_start = remember_ui};
  *(int *)result = rwi_run_wayland(&app);
  return NULL;
}

static void pump(void) {
  wl_display_flush_clients(c.display);
  wl_event_loop_dispatch(wl_display_get_event_loop(c.display), 2000);
}

/* Until the application has nothing more to do. A pong is sent before the results of the same
 * round, so it takes a second one. */
static void settle(void) {
  int before, quiet = 0;
  for (int i = 0; i < 100 && quiet < 2 && !c.gone; ++i) {
    int pongs = c.pongs;
    before = c.commits;
    xdg_wm_base_send_ping(c.wm_base, next_serial());
    for (int k = 0; k < 100 && c.pongs == pongs && !c.gone; ++k)
      pump();
    CHECK(c.pongs > pongs || c.gone);
    quiet = c.commits == before ? quiet + 1 : 0;
  }
}

static void pass_ms(int ms) {
  atomic_fetch_add(&fake_ms, (unsigned long long)ms);
  settle();
}

static void configure(int w, int h, const char *states) { /* one digit each */
  struct wl_array list;
  wl_array_init(&list);
  for (; *states; ++states)
    *(uint32_t *)wl_array_add(&list, 4u) = (uint32_t)(*states - '0');
  if (c.decoration)
    zxdg_toplevel_decoration_v1_send_configure(c.decoration, (uint32_t)c.o.decoration);
  xdg_toplevel_send_configure(c.toplevel, w, h, &list);
  c.sent_configure = next_serial();
  xdg_surface_send_configure(c.xdg_surface, c.sent_configure);
  wl_array_release(&list);
}

/* What the window shows has to be what a painter who starts from nothing would paint. */
static void check_picture(void) {
  const void *target = client_ui->target;
  const int most = c.window->on_screen ? 5 : 0; /* the GPU rounds in another way */
  uint32_t *full;
  int wrong = 0;
  if (c.gone)
    return;
  ++checks;
  full = malloc((size_t)c.window->w * (size_t)c.window->h * 4u);
  rw_ui_paint(client_ui, full, c.window->w, RW_PIXEL_BGRX);
  client_ui->target = target; /* else all of it would be painted the next time */
  for (int i = 0; i < c.window->w * c.window->h; ++i) {
    for (int shift = 0; shift < 24; shift += 8) {
      if (abs((int)(full[i] >> shift & 255u) - (int)(c.window->image[i] >> shift & 255u)) > most) {
        ++wrong;
        break;
      }
    }
  }
  if (wrong)
    FAIL("%s: %d wrong pixels of %dx%d", c.o.name, wrong, c.window->w, c.window->h);
  free(full);
}

static void send_keymap(void) {
  static const char keymap[] =
      "xkb_keymap { xkb_keycodes { include \"evdev+aliases(qwerty)\" };\n"
      "xkb_types { include \"complete\" }; xkb_compat { include \"complete\" };\n"
      "xkb_symbols { include \"pc+us+ru:2+inet(evdev)\" }; };\n";
  int fd = memfd_create("keymap", MFD_CLOEXEC);
  CHECK(write(fd, keymap, sizeof(keymap)) == (ssize_t)sizeof(keymap));
  wl_keyboard_send_keymap(c.keyboard, 1u, fd, sizeof(keymap));
  close(fd);
  if (wl_resource_get_version(c.keyboard) >= 4)
    wl_keyboard_send_repeat_info(c.keyboard, 25, 600);
}

static pthread_t thread;
static int client_result;
static struct wl_listener gone_listener;

static void start(options o, rw_view_fn view, void *user) {
  int fds[2];
  char number[16];
  memset(&c, 0, sizeof(c));
  c.o = o;
  c.display = wl_display_create();
  wl_display_init_shm(c.display);
  add_global(&wl_compositor_interface, o.compositor_version);
  add_global(&wl_subcompositor_interface, 1);
  add_global(&xdg_wm_base_interface, 5);
  add_global(&wl_output_interface, 4);
  add_global(&wl_seat_interface, o.seat_version);
  add_global(&wl_data_device_manager_interface, 3);
  add_global(&wp_viewporter_interface, 1);
  add_global(&wp_fractional_scale_manager_v1_interface, 1);
  add_global(&wp_cursor_shape_manager_v1_interface, 1);
  add_global(&zxdg_decoration_manager_v1_interface, 1);
  add_global(&zwp_text_input_manager_v3_interface, 1);
  add_global(&xdg_toplevel_icon_manager_v1_interface, 1);
  if (o.dmabuf_version > 0)
    add_global(&zwp_linux_dmabuf_v1_interface, o.dmabuf_version);
  CHECK(socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, fds) == 0);
  c.client = wl_client_create(c.display, fds[0]);
  gone_listener.notify = client_gone;
  wl_client_add_destroy_listener(c.client, &gone_listener);
  snprintf(number, sizeof(number), "%d", fds[1]);
  setenv("WAYLAND_SOCKET", number, 1);
  client_view = view;
  client_user = user;
  client_result = -100;
  pthread_create(&thread, NULL, run_client, &client_result);
  while (!c.gone && !(c.window && c.window->commits > 0))
    pump();
  if (!c.fractional && o.compositor_version >= 6)
    wl_surface_send_preferred_buffer_scale(c.window->resource, (o.scale120 + 119) / 120);
  else if (!c.fractional)
    wl_surface_send_enter(c.window->resource, c.output);
  configure(0, 0, "");
  settle();
  send_keymap();
  settle();
  CHECK(!c.gone && c.window->image && c.acked == c.sent_configure);
  check_picture();
}

static void stop(void) {
  if (!c.gone)
    xdg_toplevel_send_close(c.toplevel);
  for (int i = 0; i < 100 && !c.gone; ++i)
    pump();
  CHECK(c.gone);
  pthread_join(thread, NULL);
  CHECK(client_result == 0);
  while (c.held)
    release(c.held);
  wl_display_destroy_clients(c.display);
  wl_display_destroy(c.display);
}

/* ---- Input ---- */

static surface *under; /* the pointer */

static void frame(void) {
  if (wl_resource_get_version(c.pointer) >= 5)
    wl_pointer_send_frame(c.pointer);
}

/* A position in pixels of the surface. */
static wl_fixed_t to_fixed(int px) { return wl_fixed_from_double((px + 0.5) * 120 / c.o.scale120); }

static void point_at(surface *s, int x, int y) {
  if (s != under) {
    if (under)
      wl_pointer_send_leave(c.pointer, next_serial(), under->resource);
    wl_pointer_send_enter(c.pointer, next_serial(), s->resource, to_fixed(x), to_fixed(y));
    under = s;
  } else {
    wl_pointer_send_motion(c.pointer, 0u, to_fixed(x), to_fixed(y));
  }
  frame();
}

static void button(bool down) {
  wl_pointer_send_button(c.pointer, next_serial(), 0u, 0x110u, down);
  frame();
}

static void click_at(surface *s, int x, int y) {
  point_at(s, x, y);
  button(true);
  button(false);
  settle();
}

static void click(rw_rect r) { /* logical pixels, at scale 1 */
  atomic_fetch_add(&fake_ms, 1000u);
  click_at(c.window, r.x + r.w / 2, r.y + r.h / 2);
}

enum { K_A = 30, K_B = 48, K_C = 46, K_V = 47, K_X = 45, K_LEFT = 105, K_BACKSPACE = 14 };

static void send_key(uint32_t code, bool down) {
  wl_keyboard_send_key(c.keyboard, next_serial(), 0u, code, down);
}

static void tap(uint32_t code) {
  send_key(code, true);
  send_key(code, false);
  settle();
}

static void modifiers(uint32_t depressed, uint32_t group) {
  wl_keyboard_send_modifiers(c.keyboard, next_serial(), depressed, 0u, 0u, group);
}

/* ---- Tests ---- */

typedef struct form {
  char name[64], notes[600], secret[32];
  int clicks, contexts;
  rw_rect r_name, r_notes, r_secret, r_button;
} form;

static void form_view(rw_ui *ui, void *user) {
  form *m = user;
  rw_input(ui, "Name", m->name, sizeof(m->name));
  m->r_name = rw_last_rect(ui);
  rw_input_ex(ui, "Secret", m->secret, sizeof(m->secret), (rw_input_opts){.password = true});
  m->r_secret = rw_last_rect(ui);
  m->clicks += rw_button(ui, "Button");
  m->r_button = rw_last_rect(ui);
  m->contexts += rw_context_clicked(ui);
  rw_input_ex(ui, "Notes", m->notes, sizeof(m->notes), (rw_input_opts){.lines = 4});
  m->r_notes = rw_last_rect(ui);
}

static const options modern = {"modern", NULL, 8, 6, 2, 0, 120};

static void test_input(void) {
  form m = {0};
  under = NULL;
  start(modern, form_view, &m);
  CHECK(strcmp(c.title, "Test \xe6\xb5\x8b\xe8\xaf\x95") == 0);
  CHECK(c.window->w == 400 && c.window->h == 300 && c.min_w == 320 && c.min_h == 240);

  click(m.r_button);
  CHECK(m.clicks == 1 && c.shape == 4); /* a hand */
  wl_pointer_send_button(c.pointer, next_serial(), 0u, 0x111u, 1u);
  frame();
  settle();
  CHECK(m.contexts == 1);

  click(m.r_name);
  CHECK(c.shape == 9);
  tap(K_A);
  modifiers(1u, 0u);
  tap(K_B);
  modifiers(0u, 0u);
  CHECK(strcmp(m.name, "aB") == 0);
  send_key(K_C, true); /* held: once, and then again and again */
  settle();
  CHECK(strcmp(m.name, "aBc") == 0);
  pass_ms(599);
  CHECK(strcmp(m.name, "aBc") == 0);
  pass_ms(1);
  pass_ms(40);
  CHECK(strcmp(m.name, "aBccc") == 0);
  send_key(K_C, false);
  settle();
  pass_ms(500);
  CHECK(strcmp(m.name, "aBccc") == 0);
  check_picture();

  modifiers(0u, 1u); /* Cyrillic letters, but the shortcuts stay where they are */
  tap(K_A);
  CHECK(strcmp(m.name, "aBccc\xd1\x84") == 0);
  modifiers(4u, 1u);
  tap(K_A);
  tap(K_X);
  CHECK(strcmp(m.name, "") == 0);
  CHECK(c.source != NULL);
  tap(K_V);
  CHECK(strcmp(m.name, "aBccc\xd1\x84") == 0);
  modifiers(0u, 0u);
  stop();
}

/* ---- Held keys, all buttons, and other threads ---- */

typedef struct controls {
  bool held, sliding;
  int button, contexts, releases, x, wheel;
  unsigned mods, wheel_mods;
  rw_rect r;
  atomic_int progress; /* of the worker */
  int shown;
  rw_ui *ui;
} controls;

static void controls_view(rw_ui *ui, void *user) {
  controls *m = user;
  rw_interaction it;
  m->ui = ui;
  m->shown = atomic_load(&m->progress);
  m->held = rw_key_held(ui, 'A');
  m->releases += rw_key_released(ui, 'A');
  m->mods = rw_mods(ui);
  m->r = rw_layout(ui, RW_FILL, 200);
  it = rw_interact(ui, rw_make_id(ui, "area"), m->r, RW_WHEEL | RW_ANY_BUTTON | RW_DRAGGABLE);
  m->button = it.held ? (int)it.button : -1;
  m->sliding = it.held && it.moved;
  m->x = it.mouse_x;
  m->wheel += it.wheel_y;
  if (it.wheel_y)
    m->wheel_mods = rw_mods(ui);
  m->contexts += rw_context_clicked(ui);
  rw_draw_rect(ui, m->r, it.held ? 0xffff0000u : 0xff00ff00u);
  rw_textf(ui, "%d", m->shown);
}

static void any_button(uint32_t code, bool down) {
  wl_pointer_send_button(c.pointer, next_serial(), 0u, code, down);
  frame();
  settle();
}

static void *work(void *user) {
  controls *m = user;
  for (int i = 0; i < 1000; ++i) {
    atomic_fetch_add(&m->progress, 1);
    rw_wake(m->ui);
  }
  return NULL;
}

static void test_controls(void) {
  static controls m;
  pthread_t workers[4];
  under = NULL;
  start(modern, controls_view, &m);

  modifiers(1u, 0u);
  settle();
  CHECK(m.mods == RW_MOD_SHIFT && !m.held);
  send_key(K_A, true);
  modifiers(0u, 1u); /* another layout before it goes up */
  settle();
  CHECK(m.held && m.mods == 0u);
  pass_ms(700); /* repeats */
  CHECK(m.held && m.releases == 0);
  send_key(K_A, false);
  settle();
  CHECK(!m.held && m.releases == 1);
  send_key(K_A, true); /* Cyrillic: the key is where it always is */
  settle();
  CHECK(m.held);
  modifiers(4u, 1u);
  wl_keyboard_send_leave(c.keyboard, next_serial(), c.window->resource);
  settle();
  CHECK(!m.held && m.releases == 2 && m.mods == 0u);

  point_at(c.window, 50, 50);
  any_button(0x111u, true);
  CHECK(m.button == RW_BUTTON_RIGHT && !m.sliding && m.contexts == 0);
  point_at(c.window, 90, 50);
  settle();
  CHECK(m.sliding && m.x == 90);
  any_button(0x111u, false);
  CHECK(m.button == -1 && m.contexts == 0);
  any_button(0x111u, true);
  any_button(0x111u, false);
  CHECK(m.contexts == 1);
  any_button(0x112u, true);
  CHECK(m.button == RW_BUTTON_MIDDLE);
  check_picture();
  any_button(0x112u, false);
  modifiers(4u, 0u);
  wl_pointer_send_axis_source(c.pointer, 0u);
  wl_pointer_send_axis_value120(c.pointer, 0u, 120);
  wl_pointer_send_axis(c.pointer, 0u, 0u, wl_fixed_from_int(15));
  frame();
  settle();
  CHECK(m.wheel == RW_WHEEL_NOTCH && m.wheel_mods == RW_MOD_CTRL);

  /* Nothing else happens, and time stands still. */
  for (int i = 0; i < 4; ++i)
    pthread_create(&workers[i], NULL, work, &m);
  for (int i = 0; i < 4; ++i)
    pthread_join(workers[i], NULL);
  settle();
  CHECK(m.shown == 4000);
  check_picture();
  stop();
}

static void test_clipboard(void) {
  form m = {0};
  char got[64] = "";
  int ends[2];
  under = NULL;
  strcpy(m.name, "\xe4\xbd\xa0\xe5\xa5\xbd");
  start(modern, form_view, &m);
  click(m.r_name);
  modifiers(4u, 0u);
  tap(K_A);
  tap(K_C);
  CHECK(c.source != NULL);
  CHECK(pipe(ends) == 0); /* another program asks */
  wl_data_source_send_send(c.source, "text/plain", ends[1]);
  close(ends[1]);
  settle();
  CHECK(read(ends[0], got, sizeof(got) - 1u) == 6 && strcmp(got, m.name) == 0);
  close(ends[0]);

  /* Another program has the clipboard now. */
  wl_data_source_send_cancelled(c.source);
  c.offered = "from elsewhere";
  c.offer = wl_resource_create(c.client, &wl_data_offer_interface, 3, 0u);
  wl_resource_set_dispatcher(c.offer, on_request, NULL, NULL, NULL);
  wl_data_device_send_data_offer(c.data_device, c.offer);
  wl_data_offer_send_offer(c.offer, "image/png");
  wl_data_offer_send_offer(c.offer, "text/plain");
  wl_data_offer_send_offer(c.offer, "text/plain;charset=utf-8");
  wl_data_device_send_selection(c.data_device, c.offer);
  tap(K_V);
  CHECK(strcmp(m.name, "from elsewhere") == 0);
  wl_data_device_send_selection(c.data_device, NULL);
  settle();
  CHECK(c.offer == NULL);
  tap(K_V);
  CHECK(strcmp(m.name, "from elsewhere") == 0);
  modifiers(0u, 0u);
  check_picture();
  stop();
}

/* ---- Dragging ---- */

typedef struct drops {
  char files[256], text[64];
  int over_files, moved;
  rw_rect r_files, r_text, r_source, r_target;
} drops;

static void drops_view(rw_ui *ui, void *user) {
  drops *m = user;
  rw_drop d;
  const char *name = NULL;
  rw_button(ui, "Files");
  m->r_files = rw_last_rect(ui);
  d = rw_drop_target(ui, RW_DRAG_FILES);
  m->over_files = d.over;
  if (d.dropped) {
    m->files[0] = '\0';
    while ((name = rw_drop_file(&d, name)) != NULL) {
      strcat(m->files, name);
      strcat(m->files, "|");
    }
  }
  rw_button(ui, "Text");
  m->r_text = rw_last_rect(ui);
  d = rw_drop_target(ui, RW_DRAG_TEXT);
  if (d.dropped)
    snprintf(m->text, sizeof(m->text), "%s", (const char *)d.data);
  rw_button(ui, "Source");
  m->r_source = rw_last_rect(ui);
  rw_drag_source(ui, "thing", "x", 2u);
  rw_button(ui, "Target");
  m->r_target = rw_last_rect(ui);
  m->moved += rw_drop_target(ui, "thing").dropped;
}

static void drag_offer(const char *const *types) {
  c.offer = wl_resource_create(c.client, &wl_data_offer_interface, 3, 0u);
  wl_resource_set_dispatcher(c.offer, on_request, NULL, NULL, NULL);
  c.accepted[0] = '\0';
  c.actions = 0;
  wl_data_device_send_data_offer(c.data_device, c.offer);
  for (; *types; ++types)
    wl_data_offer_send_offer(c.offer, *types);
  wl_data_offer_send_source_actions(c.offer, 3u);
}

static void drag_enter(rw_rect r) {
  c.serial_of_drag = next_serial();
  wl_data_device_send_enter(c.data_device, c.serial_of_drag, c.window->resource,
                            to_fixed(r.x + r.w / 2), to_fixed(r.y + r.h / 2), c.offer);
  settle();
}

static void drag_to(rw_rect r) {
  wl_data_device_send_motion(c.data_device, 0u, to_fixed(r.x + r.w / 2), to_fixed(r.y + r.h / 2));
  settle();
}

static void test_drag(void) {
  static const char *const files[] = {"text/plain", "text/uri-list", NULL};
  static const char *const text[] = {"text/plain;charset=utf-8", NULL};
  static const char *const picture[] = {"image/png", NULL};
  drops m = {0};
  under = NULL;
  start(modern, drops_view, &m);

  c.offered = "# a remark\r\nfile:///tmp/a%20b.txt\r\nhttp://example.org/c\r\n"
              "file://host/%E4%BD%A0%zz%\r\n";
  drag_offer(files);
  drag_enter(m.r_text); /* takes no files */
  CHECK(c.accepted[0] == '\0' && c.actions == 0 && !m.over_files);
  drag_to(m.r_files);
  CHECK(strcmp(c.accepted, "text/uri-list") == 0 && c.actions == 1 && m.over_files);
  check_picture();
  drag_to(m.r_text);
  CHECK(c.accepted[0] == '\0' && c.actions == 0);
  drag_to(m.r_files);
  wl_data_device_send_drop(c.data_device);
  settle();
  CHECK(strcmp(m.files, "/tmp/a b.txt|/\xe4\xbd\xa0%zz%|") == 0);
  CHECK(c.finished == 1 && c.offer == NULL && !m.over_files);
  wl_data_device_send_leave(c.data_device); /* some send this as well */
  settle();
  check_picture();

  c.offered = "some text";
  drag_offer(text);
  drag_enter(m.r_text);
  CHECK(strcmp(c.accepted, "text/plain;charset=utf-8") == 0);
  wl_data_device_send_drop(c.data_device);
  settle();
  CHECK(strcmp(m.text, "some text") == 0 && c.finished == 2);

  drag_offer(files); /* given up */
  drag_enter(m.r_files);
  CHECK(m.over_files);
  wl_data_device_send_leave(c.data_device);
  settle();
  CHECK(!m.over_files && c.offer == NULL && c.finished == 2);

  drag_offer(picture); /* of no use */
  drag_enter(m.r_files);
  CHECK(c.accepted[0] == '\0' && !m.over_files);
  wl_data_device_send_drop(c.data_device);
  settle();
  CHECK(c.offer == NULL && c.finished == 2);
  c.accepted[0] = '\0';

  /* Inside of the window, with the cursors for it. */
  point_at(c.window, m.r_source.x + 5, m.r_source.y + 5);
  button(true);
  point_at(c.window, m.r_text.x + 5, m.r_text.y + 5);
  settle();
  CHECK(c.shape == 15); /* not here */
  point_at(c.window, m.r_target.x + 5, m.r_target.y + 5);
  settle();
  CHECK(c.shape == 17);
  check_picture();
  button(false);
  settle();
  CHECK(m.moved == 1);
  pass_ms(500);
  check_picture();
  stop();
}

static void text_done(const char *preedit, int cursor, const char *result) {
  if (preedit)
    zwp_text_input_v3_send_preedit_string(c.text, preedit, cursor, cursor);
  if (result)
    zwp_text_input_v3_send_commit_string(c.text, result);
  zwp_text_input_v3_send_done(c.text, (uint32_t)c.text_commits);
  settle();
}

static void test_input_method(void) {
  form m = {0};
  int x;
  under = NULL;
  start(modern, form_view, &m);
  zwp_text_input_v3_send_enter(c.text, c.window->resource);
  settle();
  CHECK(!c.text_enabled);
  click(m.r_name);
  CHECK(c.text_enabled && c.text_purpose == 0 && c.text_hint == 0);
  CHECK(rw_contains(m.r_name, c.text_rect.x, c.text_rect.y) &&
        c.text_rect.h == rw_font_text_height(NULL) + 4);
  x = c.text_rect.x;
  text_done("ni'hao", 6, NULL);
  check_picture();
  CHECK(strcmp(m.name, "") == 0 && c.text_rect.x > x);
  CHECK(strcmp(c.around, "") == 0);
  text_done(NULL, 0, "\xe4\xbd\xa0\xe5\xa5\xbd");
  check_picture();
  CHECK(strcmp(m.name, "\xe4\xbd\xa0\xe5\xa5\xbd") == 0);
  CHECK(strcmp(c.around, m.name) == 0 && c.around_caret == 6 && c.around_anchor == 6);
  zwp_text_input_v3_send_delete_surrounding_text(c.text, 3u, 0u);
  text_done("ma", 2, "\xe5\x97\xa8");
  CHECK(strcmp(m.name, "\xe4\xbd\xa0\xe5\x97\xa8") == 0);
  CHECK(strcmp(rw_get_composition(client_ui, NULL), "ma") == 0);

  click(m.r_secret);
  CHECK(c.text_enabled && c.text_purpose == 8 && c.text_hint == 0xc0);
  CHECK(strcmp(rw_get_composition(client_ui, NULL), "") == 0);
  click(m.r_notes);
  CHECK(c.text_enabled && c.text_purpose == 0 && c.text_hint == 0x200);
  text_done("x", 1, NULL);
  zwp_text_input_v3_send_leave(c.text, c.window->resource); /* another window */
  settle();
  CHECK(strcmp(rw_get_composition(client_ui, NULL), "") == 0);
  zwp_text_input_v3_send_enter(c.text, c.window->resource);
  settle();
  CHECK(c.text_enabled);
  click(m.r_button);
  CHECK(!c.text_enabled);
  check_picture();
  stop();
}

/* Without decorations of the compositor. */
static surface *bar(void) {
  for (surface *s = c.surfaces; s; s = s->next) {
    if (s->subsurface && s->y == -28 && s->x == 0)
      return s;
  }
  return NULL;
}

static void test_frame(const char *directory) {
  options o = modern;
  form m = {0};
  surface *edge = NULL;
  int edges = 0;
  under = NULL;
  o.name = "without decorations";
  o.missing = "zxdg_decoration_manager_v1";
  start(o, form_view, &m);
  CHECK(bar() && bar()->w == 400 && bar()->h == 28);
  if (!bar())
    return;
  CHECK(c.geometry.y == -28 && c.geometry.h == 328 && c.min_h == 268);
  for (surface *s = c.surfaces; s; s = s->next) {
    edges += s->subsurface && s->w == 1 && s->dest_w > 0;
    if (s->subsurface && s->w == 1 && s->x == 400)
      edge = s;
  }
  CHECK(edges == 4 && edge);
  if (directory) {
    char path[512];
    FILE *f;
    snprintf(path, sizeof(path), "%s/wayland_frame.ppm", directory);
    f = fopen(path, "wb");
    if (f) {
      fprintf(f, "P6 %d %d 255\n", 400, 328);
      for (int i = 0; i < 400 * 328; ++i) {
        uint32_t p = i < 400 * 28 ? bar()->image[i] : c.window->image[i - 400 * 28];
        fputc((int)(p >> 16 & 255u), f);
        fputc((int)(p >> 8 & 255u), f);
        fputc((int)(p & 255u), f);
      }
      fclose(f);
    }
  }
  point_at(bar(), 50, 14);
  button(true);
  settle();
  CHECK(strcmp(c.request, "move") == 0);
  pass_ms(100);
  button(true); /* the second click of a double click */
  settle();
  CHECK(strcmp(c.request, "set_maximized") == 0);
  configure(800, 628, "14");
  settle();
  CHECK(c.window->w == 800 && c.window->h == 600 && bar()->w == 800);
  check_picture();
  edges = 0;
  for (surface *s = c.surfaces; s; s = s->next)
    edges += s->subsurface && s->w == 1;
  CHECK(edges == 0); /* nothing to pull at */
  click_at(bar(), 800 - 36 - 18, 14);
  CHECK(strcmp(c.request, "unset_maximized") == 0);
  configure(0, 0, "4");
  settle();
  CHECK(c.window->w == 400 && c.window->h == 300);
  click_at(bar(), 400 - 72 - 18, 14);
  CHECK(strcmp(c.request, "set_minimized") == 0);
  configure(1000, 700, "24"); /* fullscreen */
  settle();
  CHECK(c.window->h == 700 && c.geometry.y == 0 && bar()->image == NULL);
  configure(0, 0, "4");
  settle();
  point_at(edge, 2, 5);
  button(true);
  settle();
  CHECK(strcmp(c.request, "resize 9") == 0 && c.shape == 28); /* top right */
  click_at(bar(), 390, 14);                                   /* close */
  stop();
}

/* A window that cannot be seen: the view goes on slowly, and nothing is painted. */
static void counting_view(rw_ui *ui, void *user) {
  int *n = user;
  char text[32];
  snprintf(text, sizeof(text), "%d", ++*n);
  rw_text(ui, text);
  rw_wake_after(ui, 10);
}

static void test_hidden(void) {
  int n = 0, before, commits;
  under = NULL;
  start(modern, counting_view, &n);
  pass_ms(10);
  before = n;
  c.freeze_frames = true;
  pass_ms(10);
  CHECK(n > before);
  before = n;
  commits = c.window->commits;
  for (int i = 0; i < 9; ++i)
    pass_ms(10);
  CHECK(n == before);
  pass_ms(10);
  CHECK(n > before && c.window->commits == commits);
  c.freeze_frames = false;
  send_frames(c.window);
  settle();
  CHECK(c.window->commits > commits);
  check_picture();
  stop();
}

static void test_scales(void) {
  static const struct {
    const char *missing;
    int version, scale120, w;
  } cases[] = {{NULL, 6, 150, 500},
               {NULL, 6, 180, 600},
               {NULL, 6, 240, 800},
               {"wp_fractional_scale_manager_v1", 6, 240, 800},
               {"wp_fractional_scale_manager_v1 wp_viewporter", 4, 240, 800}};
  for (size_t i = 0u; i < sizeof(cases) / sizeof(cases[0]); ++i) {
    form m = {0};
    options o = {"scaled", cases[i].missing, 8, cases[i].version, 2, 0, cases[i].scale120};
    under = NULL;
    start(o, form_view, &m);
    CHECK(c.window->w == cases[i].w && c.window->h == cases[i].w * 3 / 4);
    if (cases[i].version == 6 && i < 3)
      CHECK(c.window->dest_w == 400 && c.window->dest_h == 300 && c.window->buffer_scale == 1);
    else
      CHECK(c.window->buffer_scale == 2);
    click_at(c.window, c.window->w / 4, (m.r_button.y + 5) * (cases[i].scale120 >= 174 ? 2 : 1));
    check_picture();
    stop();
  }
}

/* ---- OpenGL ---- */

typedef struct glowing {
  rw_gl gl;
  float red;
  rw_rect r;
} glowing;

static void glow(const rw_gl_frame *f, void *user) { /* and green at the lower left */
  void (*color)(float, float, float, float), (*clear)(unsigned);
  void (*enable)(unsigned), (*disable)(unsigned), (*scissor)(int, int, int, int);
  *(void **)&color = f->function("glClearColor");
  *(void **)&clear = f->function("glClear");
  *(void **)&enable = f->function("glEnable");
  *(void **)&disable = f->function("glDisable");
  *(void **)&scissor = f->function("glScissor");
  disable(0x0c11u);
  color(((glowing *)user)->red, 0.0f, 0.2f, 0.0f);
  clear(0x4000u);
  enable(0x0c11u);
  scissor(0, 0, f->w / 4, f->h / 4);
  color(0.0f, 1.0f, 0.0f, 1.0f);
  clear(0x4000u);
}

static void glowing_view(rw_ui *ui, void *user) {
  glowing *g = user;
  g->red = g->red > 0.0f ? 0.0f : 1.0f;
  rw_gl_changed(&g->gl);
  rw_wake_after(ui, 50);
  rw_gl_show(ui, "glowing", &g->gl, 200, 120, 0u);
  g->r = rw_last_rect(ui);
  rw_draw_rect(ui, (rw_rect){g->r.x + 80, g->r.y + 40, 20, 20}, RW_RGB(1, 2, 3)); /* above it */
}

static void check_glowing(const glowing *g) {
  const surface *s = c.window;
  const uint32_t mask = 0xffffffu, *at = s->image + g->r.y * s->w + g->r.x;
  CHECK((at[0] & mask) == (g->red > 0.0f ? 0xff0033u : 0x000033u));
  CHECK((at[119 * s->w] & mask) == 0x00ff00u && (at[89 * s->w] & mask) != 0x00ff00u);
  CHECK((at[45 * s->w + 85] & mask) == 0x010203u);
  CHECK((at[-1] & mask) == (rw_theme_dark.background & mask));
}

/* A GPU that can be used with the number of its file, and a way in which it arranges pixels. */
static bool find_gpu(void) {
  for (int i = 128; i < 136 && !gpu.context.context; ++i) {
    char path[32];
    struct stat info;
    void *display;
    snprintf(path, sizeof(path), "/dev/dri/renderD%d", i);
    gpu.device = stat(path, &info) == 0 ? (uint64_t)info.st_rdev : 0u;
    display = gpu.device ? rwi_gl_display_of(gpu.device) : NULL;
    if (display)
      rwi_gl_open(&gpu.context, display);
  }
  return gpu.context.context && rwi_gl_enter(&gpu.context);
}

static bool find_modifier(void) {
  void (*gen)(int, unsigned *), (*bind)(unsigned, unsigned);
  rwi_dmabuf m = {0};
  unsigned texture;
  void *image;
  bool ok;
  *(void **)&gen = rwi_gl_function("glGenTextures");
  *(void **)&bind = rwi_gl_function("glBindTexture");
  gen(1, &texture);
  bind(0x0de1u, texture);
  image = rwi_gl_image(&gpu.context, texture, 400, 300, true);
  ok = image && rwi_gl_export(&gpu.context, image, &m);
  for (int i = 0; ok && i < m.planes; ++i)
    close(m.fd[i]);
  gpu.modifier = m.modifier;
  return ok;
}

/* The GPU stops working whenever `breaks` is set. */
typedef struct fragile {
  bool breaks;
  int number;
  bool gpu, off;
} fragile;

static void paint_fragile(rw_canvas *cv, rw_rect r, const void *data) {
  const fragile *f = *(fragile *const *)data;
  void (*enable)(unsigned);
  rw_canvas_rect(cv, r, RW_RGB(200, 100, 0));
  *(void **)&enable = rwi_gl_function("glEnable");
  if (f->breaks)
    enable(0xdeadu); /* no such thing: an error */
}

static void fragile_view(rw_ui *ui, void *user) {
  fragile *f = user;
  const struct {
    fragile *f;
    uint64_t number;
  } data = {f, (uint64_t)++f->number};
  rw_ui_set_gpu(ui, !f->off);
  f->gpu = rw_ui_uses_gpu(ui);
  rw_text(ui, "Text");
  rw_draw_custom(ui, (rw_rect){20, 60, 90, 40}, paint_fragile, &data, sizeof(data));
  rw_wake_after(ui, 50);
}

static void step_fragile(fragile *f, bool breaks, bool off, bool on_gpu) {
  f->breaks = breaks;
  f->off = off;
  pass_ms(50);
  for (int i = 0; i < 100 && on_gpu && !c.window->on_screen; ++i) /* it takes a while to start */
    settle();
  check_picture();
  CHECK((c.window->on_screen != NULL) == on_gpu);
}

static void test_loss(options o) {
  fragile f = {0};
  under = NULL;
  start(o, fragile_view, &f);
  pass_ms(50);
  step_fragile(&f, false, false, true);
  step_fragile(&f, true, false, false); /* once can happen */
  step_fragile(&f, false, false, false);
  CHECK(!f.gpu);
  pass_ms(1000);
  step_fragile(&f, false, false, true);
  step_fragile(&f, false, false, true);
  CHECK(f.gpu);
  step_fragile(&f, true, false, false);
  pass_ms(1000);
  step_fragile(&f, false, false, false); /* twice is enough */
  step_fragile(&f, false, false, false);
  CHECK(!f.gpu);
  step_fragile(&f, false, true, false);
  step_fragile(&f, false, false, true); /* asked for again */
  step_fragile(&f, false, true, false);
  step_fragile(&f, false, true, false);
  stop();
}

static void test_windows(options o);
static void random_walk(options o, rw_view_fn view, void *user, int steps);

static void test_gpu(void) {
  static const options all[] = {{"takes dmabufs", NULL, 8, 6, 2, 0, 120, 4, false},
                                {"does not tell its GPU", NULL, 8, 6, 2, 0, 120, 3, false},
                                {"refuses dmabufs", NULL, 8, 6, 2, 0, 120, 4, true},
                                {"has no dmabufs", NULL, 8, 6, 2, 1, 120, 0, false}};
  if (!find_gpu() || !find_modifier()) {
    puts("no GPU");
    return;
  }
  for (size_t i = 0u; i < sizeof(all) / sizeof(all[0]); ++i) {
    glowing g = {.gl = {.draw = glow, .user = &g, .samples = 4}};
    const bool direct = all[i].dmabuf_version >= 4 && !all[i].refuses;
    under = NULL;
    start(all[i], glowing_view, &g);
    for (int k = 0; k < 12; ++k) {
      if (k == 5) {
        configure(500, 350, "4");
        settle();
        CHECK(c.window->w == 500 && c.window->h == 350);
      }
      pass_ms(50);
      check_glowing(&g);
      CHECK((c.window->on_screen != NULL) == direct);
    }
    CHECK(direct ? c.gpu_commits > 10 : c.gpu_commits == 0);
    stop();
    rw_gl_free(&g.gl);
  }
  test_loss(all[0]);
  test_windows(all[0]);
  random_walk(all[0], gallery_view, &gallery_state, 150);
  random_walk(all[0], workbench_view, &workbench_state, 150);
  random_walk(all[0], board_view, &board_state, 150);
  rwi_gl_close(&gpu.context);
}

/* Random events on real interfaces, with compositors of all kinds. */
static void random_walk(options o, rw_view_fn view, void *user, int steps) {
  under = NULL;
  start(o, view, user);
  srand(7);
  for (int i = 0; i < steps && !c.gone; ++i) {
    int x = rand() % c.window->w, y = rand() % c.window->h;
    switch (rand() % 12) {
    case 0:
    case 1:
    case 2:
      point_at(c.window, x, y);
      break;
    case 3:
    case 4:
      atomic_fetch_add(&fake_ms, (unsigned long long)(rand() % 600));
      point_at(c.window, x, y);
      button(true);
      if (rand() % 3 == 0)
        point_at(c.window, rand() % c.window->w, rand() % c.window->h);
      button(false);
      break;
    case 5:
      if (under) {
        int version = wl_resource_get_version(c.pointer);
        if (version >= 5)
          wl_pointer_send_axis_source(c.pointer, (uint32_t)(rand() % 3));
        if (version >= 8)
          wl_pointer_send_axis_value120(c.pointer, 0u, rand() % 2 ? 60 : -120);
        wl_pointer_send_axis(c.pointer, 0u, 0u, wl_fixed_from_int(rand() % 60 - 25));
        frame();
      }
      break;
    case 6:
      send_key((uint32_t)(rand() % 100 + 2), true);
      if (rand() % 2)
        settle();
      atomic_fetch_add(&fake_ms, (unsigned long long)(rand() % 700));
      settle();
      send_key((uint32_t)(rand() % 100 + 2), false);
      break;
    case 7:
      configure(330 + rand() % 500, 250 + rand() % 400, rand() % 2 ? "4" : "14");
      break;
    case 8:
      pass_ms(rand() % 300);
      break;
    case 9:
      wl_touch_send_down(c.touch, next_serial(), 0u, c.window->resource, 1, to_fixed(x),
                         to_fixed(y));
      wl_touch_send_motion(c.touch, 0u, 1, to_fixed(x + rand() % 40), to_fixed(y + rand() % 40));
      wl_touch_send_up(c.touch, next_serial(), 0u, 1);
      wl_touch_send_frame(c.touch);
      break;
    case 10:
      if (c.fractional) {
        c.o.scale120 = 120 + rand() % 5 * 30;
        wp_fractional_scale_v1_send_preferred_scale(c.fractional, (uint32_t)c.o.scale120);
      }
      break;
    default:
      c.freeze_frames = !c.freeze_frames;
      if (!c.freeze_frames)
        send_frames(c.window);
      break;
    }
    if (rand() % 4 == 0) {
      c.freeze_frames = false;
      send_frames(c.window);
      settle();
      check_picture();
    }
  }
  if (c.gone)
    printf("%s: the application closed itself\n", o.name);
  stop();
}

/* ---- Several windows ---- */

typedef struct pair {
  bool open, modal, fullscreen;
  int clicks, child_clicks;
  char text[32];
  const rw_image *icon;
  rw_rect r_button, r_text, r_child;
  rw_ui *child;
} pair;

static void pair_child_view(rw_ui *ui, void *user) {
  pair *m = user;
  m->child = ui;
  if (rw_button(ui, "Child"))
    ++m->child_clicks;
  m->r_child = rw_last_rect(ui);
  rw_input(ui, "Text", m->text, sizeof(m->text));
  m->r_text = rw_item_rect(ui);
}

static void pair_view(rw_ui *ui, void *user) {
  pair *m = user;
  if (rw_button(ui, "Main"))
    ++m->clicks;
  m->r_button = rw_last_rect(ui);
  rw_textf(ui, "%d %s", m->child_clicks, m->text);
  if (rw_shortcut(ui, 0u, RW_KEY_F1 + 10))
    rw_set_fullscreen(ui, !rw_is_fullscreen(ui));
  if (rw_shortcut(ui, 0u, RW_KEY_F1))
    m->open = true;
  m->fullscreen = rw_is_fullscreen(ui);
  rw_set_icon(ui, m->icon);
  rw_set_title(ui, m->clicks ? "Clicked" : "New");
  rw_window(ui, "child", &m->open,
            (rw_window_opts){.title = "Child",
                             .width = 200,
                             .height = 150,
                             .modal = m->modal,
                             .view = pair_child_view,
                             .user = user});
}

static void test_windows(options o) {
  enum { K_F1 = 59, K_F11 = 87 };
  static const uint32_t half_red[1] = {0x80ff0000u};
  static const rw_image icon = {half_red, 1, 1, 0u};
  pair m = {.icon = &icon};
  surface *first;
  struct wl_resource *first_toplevel;
  rw_ui *first_ui;

  under = NULL;
  start(o, pair_view, &m);
  first = c.window;
  first_toplevel = c.toplevel;
  first_ui = client_ui;
  CHECK(strcmp(c.title, "New") == 0);
  CHECK(c.icon_size == 128 && c.icon == 0x80800000u); /* premultiplied */
  click(m.r_button);
  CHECK(m.clicks == 1 && strcmp(c.title, "Clicked") == 0);

  wl_keyboard_send_enter(c.keyboard, next_serial(), first->resource, &(struct wl_array){0});
  tap(K_F11);
  CHECK(strcmp(c.request, "set_fullscreen") == 0 && !m.fullscreen);
  configure(800, 600, "2");
  settle();
  CHECK(m.fullscreen && c.window->w == 800);
  tap(K_F11);
  CHECK(strcmp(c.request, "unset_fullscreen") == 0);
  configure(0, 0, "");
  settle();
  CHECK(!m.fullscreen && c.window->w == 400);
  check_picture();

  for (int round = 0; round < 3; ++round) { /* the numbers of objects are used again */
    const int before = m.child_clicks;
    m.modal = round == 1;
    m.text[0] = '\0';
    c.parent = NULL;
    tap(K_F1);
    CHECK(m.open && c.window != first && c.parent == (m.modal ? first_toplevel : NULL));
    CHECK(strcmp(c.title, "Child") == 0);
    if (c.window == first)
      break;
    configure(0, 0, "4");
    settle();
    for (int i = 0; i < 100 && !c.window->image; ++i) /* a GPU takes a while to start */
      settle();
    client_ui = m.child;
    CHECK(c.window->image && c.window->w == 200 && c.window->h == 150);
    check_picture();

    click(m.r_child);
    CHECK(m.child_clicks == before + 1 && m.clicks == 1);
    click(m.r_text);
    wl_keyboard_send_leave(c.keyboard, next_serial(), first->resource);
    wl_keyboard_send_enter(c.keyboard, next_serial(), c.window->resource, &(struct wl_array){0});
    tap(K_A);
    CHECK(strcmp(m.text, "a") == 0);
    check_picture();

    /* What the other window shows of it, and whether it can be used. */
    click_at(first, m.r_button.x + 5, m.r_button.y + 5);
    CHECK(m.clicks == (m.modal ? 1 : 2));
    m.clicks = 1;
    {
      surface *child = c.window;
      c.window = first;
      client_ui = first_ui;
      rw_ui_invalidate(first_ui);
      check_picture();
      c.window = child;
    }

    if (round == 2) /* closing the first one closes both */
      break;
    xdg_toplevel_send_close(c.toplevel);
    under = NULL;
    wl_pointer_send_leave(c.pointer, next_serial(), first->resource);
    settle();
    CHECK(!m.open && c.window == first && c.toplevel == first_toplevel);
    client_ui = first_ui;
    check_picture();
    wl_keyboard_send_enter(c.keyboard, next_serial(), first->resource, &(struct wl_array){0});
  }
  xdg_toplevel_send_close(first_toplevel);
  stop();
}

int main(int argc, char **argv) {
  static const options all[] = {
      {"modern", NULL, 8, 6, 2, 0, 120},
      {"holds one buffer", NULL, 8, 6, 2, 1, 150},
      {"holds two buffers", "zxdg_decoration_manager_v1", 7, 6, 2, 2, 120},
      {"old",
       "wp_ zxdg_decoration_manager_v1 zwp_text_input_manager_v3 wp_viewporter "
       "wp_fractional_scale_manager_v1 wp_cursor_shape_manager_v1",
       1, 4, 1, 1, 240}};
  const char *part = argc > 1 ? argv[1] : "";
  int only = part[0] >= '0' && part[0] <= '3' ? part[0] - '0' : -1; /* one of the walks */
  if (strcmp(part, "gpu") == 0 || !part[0])
    test_gpu();
  if (only < 0 && strcmp(part, "gpu") != 0) {
    test_input();
    test_controls();
    test_clipboard();
    test_drag();
    test_input_method();
    test_frame(argc > 2 ? argv[2] : NULL);
    test_hidden();
    test_scales();
    test_windows(modern);
    test_windows((options){"holds buffers", "zxdg_decoration_manager_v1", 7, 6, 2, 2, 120});
    test_windows((options){"old", "wp_viewporter wp_fractional_scale_manager_v1", 5, 4, 2, 0, 120});
  }
  for (size_t i = 0u; i < sizeof(all) / sizeof(all[0]); ++i) {
    if (part[0] && only != (int)i)
      continue;
    random_walk(all[i], gallery_view, &gallery_state, 400);
    random_walk(all[i], workbench_view, &workbench_state, 400);
    random_walk(all[i], board_view, &board_state, 400);
  }
  printf("%d checks, %d failed\n", checks, failures);
  return failures ? 1 : 0;
}
