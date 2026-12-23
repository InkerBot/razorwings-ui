/* Buffers in the memory of the GPU, for a window that it draws: see src/gpu/display.h.
 *
 * They are only right for the GPU that they have been made with, and the compositor may refuse one
 * in a way that ends the connection. So we ask first: which GPU it uses, which formats it takes,
 * and whether it really can use a buffer of ours. */
#include "client.h"

#include "../../gpu/display.h"

#include <sys/types.h>
#include <unistd.h>

#define FOURCC(a, b, c, d) ((uint32_t)(a) | (b) << 8 | (c) << 16 | (uint32_t)(d) << 24)
#define WITH_ALPHA FOURCC('A', 'B', '2', '4')
#define WITHOUT_ALPHA FOURCC('X', 'B', '2', '4') /* the same, but nobody looks at the alpha */

/* ---- Asking ---- */

void rwi_dmabuf_event(wayland *x) {
  rwi_wl *w = &x->wl;
  switch (w->event) {
  case ON_DMABUF_MODIFIER: {
    uint32_t format = rwi_wl_uint(w);
    uint64_t high = rwi_wl_uint(w), modifier = high << 32 | rwi_wl_uint(w);
    if (format == WITHOUT_ALPHA && x->modifier_count < MODIFIERS)
      x->modifiers[x->modifier_count++] = modifier;
    break;
  }
  case ON_FEEDBACK_DEVICE: {
    int count;
    const uint32_t *number = rwi_wl_array(w, &count);
    dev_t device = 0;
    if ((size_t)count * 4u == sizeof(device))
      memcpy(&device, number, sizeof(device));
    x->gpu_device = (uint64_t)device;
    break;
  }
  case ON_PARAMS_CREATED: /* the buffer has a number of the compositor */
    x->dmabuf_works = true;
    rwi_wl_destroy(w, rwi_wl_uint(w), 0);
    break;
  default:
    break;
  }
}

/* Version 3 tells the formats in a simple way, but only version 4 tells the GPU. */
static bool ask(wayland *x) {
  rwi_wl *w = &x->wl;
  uint32_t newer, feedback;
  if (x->dmabuf_version < 4u)
    return false;
  x->dmabuf = rwi_bind(x, x->dmabuf_name, "zwp_linux_dmabuf_v1", 3u, WL_DMABUF);
  newer = rwi_bind(x, x->dmabuf_name, "zwp_linux_dmabuf_v1", 4u, WL_DMABUF);
  feedback = rwi_wl_new(w, WL_DMABUF_FEEDBACK);
  rwi_wl_send(w, newer, WL_DMABUF_GET_DEFAULT_FEEDBACK, "u", feedback);
  rwi_round_trip(x);
  rwi_wl_destroy(w, feedback, 0);
  rwi_wl_destroy(w, newer, 0);
  return x->gpu_device != 0u;
}

/* ---- Buffers ---- */

/* Gives the target another size. Returns the object that describes it to the compositor, 0 if that
 * is not possible. */
static uint32_t describe(wayland *x, int target, int width, int height) {
  const rwi_display_functions *gpu = rwi_display_functions_of(x->shell.ui);
  rwi_wl *w = &x->wl;
  rwi_dmabuf m = {0};
  bool ok = false;
  uint32_t id = 0u;

  for (int i = 0; i < RWI_PLANES; ++i)
    m.fd[i] = -1;
  if (gpu->export(x->shell.display, target, width, height, &m) &&
      (m.format == WITH_ALPHA || m.format == WITHOUT_ALPHA)) {
    for (int i = 0; i < x->modifier_count; ++i)
      ok = ok || x->modifiers[i] == m.modifier;
  }
  if (ok) {
    id = rwi_wl_new(w, WL_DMABUF_PARAMS);
    rwi_wl_send(w, x->dmabuf, WL_DMABUF_CREATE_PARAMS, "u", id);
  }
  for (int i = 0; i < RWI_PLANES; ++i) {
    if (ok && i < m.planes)
      rwi_wl_send(w, id, WL_PARAMS_ADD, "huuuuu", m.fd[i], i, m.offset[i], m.stride[i],
                  (uint32_t)(m.modifier >> 32), (uint32_t)m.modifier);
    if (m.fd[i] >= 0)
      close(m.fd[i]);
  }
  return id;
}

static bool works(wayland *x, int width, int height) {
  uint32_t params = describe(x, 0, width, height);
  if (!params)
    return false;
  rwi_wl_send(&x->wl, params, WL_PARAMS_CREATE, "uuuu", width, height, WITHOUT_ALPHA, 0u);
  rwi_round_trip(x);
  rwi_wl_destroy(&x->wl, params, 0);
  return x->dmabuf_works;
}

bool rwi_dmabuf_start(wayland *x) {
  rwi_native native = {NULL, 0u, 0u, 0u};
  if (x->shell.display || x->shell.no_gpu || !rwi_display_functions_of(x->shell.ui))
    return false;
  x->shell.no_gpu = !ask(x);
  native.device = x->gpu_device;
  if (rwi_shell_use_gpu(&x->shell, &native) &&
      !works(x, to_pixels(x, x->width), to_pixels(x, x->height)))
    rwi_shell_lose_gpu(&x->shell);
  return true;
}

bool rwi_dmabuf_paint(wayland *x, buffer *b, int width, int height) {
  const int target = (int)(b - x->buffers);
  if (b->pixels || !b->id || b->width != width || b->height != height) {
    uint32_t params = describe(x, target, width, height);
    if (!params) {
      rwi_shell_lose_gpu(&x->shell);
      return false;
    }
    rwi_buffer_free(x, b);
    b->id = rwi_wl_new(&x->wl, WL_BUFFER);
    b->width = width;
    b->height = height;
    rwi_wl_send(&x->wl, params, WL_PARAMS_CREATE_IMMED, "uuuuu", b->id, width, height,
                WITHOUT_ALPHA, 0u);
    rwi_wl_destroy(&x->wl, params, 0);
  }
  return rwi_shell_show(&x->shell, target, width, height);
}
