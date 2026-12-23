/* Shared memory, and the surfaces it is shown on.
 *
 * The compositor may still be reading the buffer that was shown last, so there are several. Each
 * remembers what has changed since it was painted. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE 1
#endif

#include "client.h"

#include <sys/mman.h>
#include <unistd.h>

void rwi_buffer_stale(buffer *b, rw_rect r) {
  if (b->stale_count < STALE) {
    b->stale[b->stale_count++] = r;
  } else {
    b->stale[0] = (rw_rect){0, 0, b->width, b->height};
    b->stale_count = 1;
  }
}

void rwi_buffer_free(wayland *x, buffer *b) {
  rwi_wl_destroy(&x->wl, b->id, 0);
  rwi_wl_destroy(&x->wl, b->pool, WL_SHM_POOL_DESTROY);
  if (b->pixels)
    munmap(b->pixels, b->size);
  memset(b, 0, sizeof(*b));
}

bool rwi_buffer_resize(wayland *x, buffer *b, int width, int height, bool translucent) {
  size_t need = (size_t)width * (size_t)height * 4u;
  if (b->pixels && b->id && b->width == width && b->height == height)
    return true;
  if (width <= 0 || height <= 0 || need > 0x7fffffffu)
    return false;
  if (need > b->size) {
    int fd = memfd_create("razorwings-ui", MFD_CLOEXEC);
    void *pixels = MAP_FAILED;
    rwi_buffer_free(x, b);
    if (fd >= 0 && ftruncate(fd, (off_t)need) == 0)
      pixels = mmap(NULL, need, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (pixels == MAP_FAILED) {
      if (fd >= 0)
        close(fd);
      return false;
    }
    b->pixels = pixels;
    b->size = need;
    b->pool = rwi_wl_new(&x->wl, WL_SHM_POOL);
    rwi_wl_send(&x->wl, x->shm, WL_SHM_CREATE_POOL, "uhu", b->pool, fd, (uint32_t)need);
    close(fd);
  }
  rwi_wl_destroy(&x->wl, b->id, 0);
  b->id = rwi_wl_new(&x->wl, WL_BUFFER);
  rwi_wl_send(&x->wl, b->pool, WL_SHM_POOL_CREATE_BUFFER, "uuuuuu", b->id, 0u, width, height,
              width * 4, translucent ? 0u : 1u);
  b->width = width;
  b->height = height;
  b->stale_count = 0;
  rwi_buffer_stale(b, (rw_rect){0, 0, width, height});
  return true;
}

buffer *rwi_buffer_find(buffer *buffers, int count, int width, int height) {
  buffer *best = NULL;
  int best_cost = 0;
  for (int i = 0; i < count; ++i) {
    buffer *b = &buffers[i];
    int cost = !b->id ? 1000 : b->width != width || b->height != height ? 100 : b->stale_count;
    if (!b->busy && (!best || cost < best_cost)) {
      best = b;
      best_cost = cost;
    }
  }
  return best;
}

void rwi_surface_attach(wayland *x, uint32_t surface, buffer *b) {
  rwi_wl_send(&x->wl, surface, WL_SURFACE_ATTACH, "uuu", b ? b->id : 0u, 0u, 0u);
  if (b)
    b->busy = true;
}

void rwi_surface_damage(wayland *x, uint32_t surface, rw_rect r) {
  rwi_wl_send(&x->wl, surface, WL_SURFACE_DAMAGE_BUFFER, "uuuu", r.x, r.y, r.w, r.h);
}

void rwi_surface_commit(wayland *x, uint32_t surface) {
  rwi_wl_send(&x->wl, surface, WL_SURFACE_COMMIT, "");
}

void rwi_viewport_set_size(wayland *x, uint32_t viewport, int width, int height) {
  rwi_wl_send(&x->wl, viewport, VIEWPORT_SET_DESTINATION, "uu", width, height);
}

uint32_t rwi_surface_create(wayland *x) {
  uint32_t id = rwi_wl_new(&x->wl, WL_SURFACE);
  rwi_wl_send(&x->wl, x->compositor, WL_COMPOSITOR_CREATE_SURFACE, "u", id);
  return id;
}

uint32_t rwi_surface_attach_viewport(wayland *x, uint32_t surface) {
  uint32_t id;
  if (!x->viewporter)
    return 0u;
  id = rwi_wl_new(&x->wl, VIEWPORT);
  rwi_wl_send(&x->wl, x->viewporter, VIEWPORTER_GET_VIEWPORT, "uu", id, surface);
  return id;
}
