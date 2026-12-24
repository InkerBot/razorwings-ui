#include "display.h"

#include "painter.h"

#include <stdlib.h>
#include <string.h>

/* The screen sets the pace of an animation, with rwi_gl_swap or with what the system says. This is
 * only the limit for the case that nothing makes us wait. */
#define PACED_GAP_MS 4
#define HISTORY 4 /* pictures of which it is known what has changed in them */

typedef struct target {
  unsigned texture, frame;
  void *image;
  unsigned drawn; /* number of the picture that is in it; 0 = none */
} target;

typedef struct change { /* from the last picture to this one */
  unsigned number;
  rw_rect all; /* one rectangle around it */
} change;

struct rwi_display {
  rw_ui *ui;
  rwi_gl_context context;
  bool on_window;
  rwi_gl_api gl;
  rwi_painter *painter;
  bool waits;                  /* until a target is finished */
  bool exposed;                /* all of the window has to be shown again */
  target targets[RWI_TARGETS]; /* if there is no window */
  unsigned number;             /* of the picture */
  change changes[HISTORY];
};

/* ---- Opening ---- */

bool rwi_display_wanted(const rw_ui *ui) {
  const char *env = getenv("RW_UI_GPU"); /* 0: never, 1: even if it is software */
  return ui->gpu_wanted && !(env && env[0] == '0');
}

static bool open_context(rwi_display *d, const rwi_native *native) {
  void *display = NULL;
  if (!rwi_display_wanted(d->ui))
    return false;
  if (native->device && !(display = rwi_gl_display_of(native->device)))
    return false;
  if (!(d->on_window
            ? rwi_gl_open_window(&d->context, native->x11_display, native->window, native->visual)
            : rwi_gl_open(&d->context, display)) ||
      !rwi_gl_enter(&d->context) || !rwi_gl_load(&d->gl) ||
      (!getenv("RW_UI_GPU") && rwi_gl_is_software(d->gl.GetString(GL_RENDERER))))
    return false;
  d->waits = strstr(d->gl.GetString(GL_VENDOR), "NVIDIA") != NULL;
  d->painter = rwi_painter_open(d->ui, &d->context, &d->gl);
  return d->painter && rwi_painter_works(d->painter, &d->gl);
}

void rwi_display_close(rwi_display *d) {
  if (d->context.display)
    rwi_scenes_close(d->context.display);
  for (int i = 0; i < RWI_TARGETS; ++i)
    rwi_gl_image_free(&d->context, d->targets[i].image);
  if (d->on_window)
    rwi_gl_close_window(&d->context);
  else
    rwi_gl_close(&d->context);
  rwi_painter_close(d->painter);
  d->ui->gl_display = NULL;
  d->ui->shown_valid = false; /* paint everything again */
  d->ui->frame_gap = RWI_FRAME_MS;
  free(d);
}

rwi_display *rwi_display_open(rw_ui *ui, const rwi_native *native) {
  rwi_display *d = rwi_alloc(sizeof(*d));
  d->ui = ui;
  d->on_window = native->window != 0u;
  if (!open_context(d, native)) {
    rwi_display_close(d);
    return NULL;
  }
  ui->gl_display = d->context.display;
  ui->shown_valid = false;
  ui->frame_gap = PACED_GAP_MS;
  return d;
}

/* ---- Showing ---- */

bool rwi_display_export(rwi_display *d, int index, int w, int h, rwi_dmabuf *out) {
  const rwi_gl_api *gl = &d->gl;
  target *t = &d->targets[index];
  if (!rwi_gl_enter(&d->context))
    return false;
  rwi_gl_image_free(&d->context, t->image);
  if (t->texture)
    gl->DeleteTextures(1, &t->texture);
  else
    gl->GenFramebuffers(1, &t->frame);
  gl->GenTextures(1, &t->texture);
  gl->ActiveTexture(GL_TEXTURE0);
  gl->BindTexture(RWI_GL_TEXTURE, t->texture);
  t->image = rwi_gl_image(&d->context, t->texture, w, h, true);
  t->drawn = 0u;
  gl->BindFramebuffer(GL_FRAMEBUFFER, t->frame);
  gl->FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, RWI_GL_TEXTURE, t->texture, 0);
  out->w = w;
  out->h = h;
  return t->image && rwi_gl_export(&d->context, t->image, out);
}

static rw_rect around(rw_rect a, rw_rect b) {
  const int x1 = rwi_max(a.x + a.w, b.x + b.w), y1 = rwi_max(a.y + a.h, b.y + b.h);
  if (a.w <= 0 || b.w <= 0)
    return a.w <= 0 ? b : a;
  a.x = rwi_min(a.x, b.x);
  a.y = rwi_min(a.y, b.y);
  return (rw_rect){a.x, a.y, x1 - a.x, y1 - a.y};
}

/* What is different now from the picture that was shown `age` pictures ago; 0 = nobody knows. */
static rw_rect changed_since(const rwi_display *d, unsigned age, rw_rect whole) {
  rw_rect r = {0, 0, 0, 0};
  if (age == 0u || age > HISTORY || age > d->number)
    return whole;
  for (unsigned i = 0u; i < age; ++i) {
    const change *c = &d->changes[(d->number - i) % HISTORY];
    if (c->number != d->number - i)
      return whole;
    r = around(r, c->all);
  }
  return rw_intersect(r, whole);
}

void rwi_display_expose(rwi_display *d) { d->exposed = true; }

/* Shows the window, in which `r` has changed. */
static bool swap(rwi_display *d, rw_rect r, int height) {
  const int changed[4] = {r.x, height - r.y - r.h, r.w, r.h};
  const bool all = d->exposed || r.w <= 0;
  bool slow = false;
  d->exposed = false;
  if (!rwi_gl_swap(&d->context, all ? NULL : changed, &slow))
    return false;
  if (slow)
    d->ui->frame_gap = RWI_FRAME_MS;
  return true;
}

bool rwi_display_draw(rwi_display *d, int index, const rw_rect **dirty, int *count) {
  const rwi_gl_api *gl = &d->gl;
  target *t = &d->targets[index];
  const rwi_picture *p;
  rw_rect all = {0, 0, 0, 0}, r;
  int w, h, from, to, height = 0;

  if (!rwi_gl_enter(&d->context) || !(p = rwi_painter_paint(d->painter, dirty, count)))
    return false;
  w = p->w;
  h = p->h;
  for (int i = 0; i < *count; ++i)
    all = around(all, (*dirty)[i]);
  ++d->number;
  d->changes[d->number % HISTORY] = (change){d->number, all};
  r = changed_since(d,
                    d->on_window ? rwi_gl_age(&d->context)
                    : t->drawn   ? d->number - t->drawn
                                 : 0u,
                    (rw_rect){0, 0, w, h});
  t->drawn = d->number;
  from = r.y;
  to = r.y + r.h;
  if (d->on_window) { /* it begins at the bottom, and may have another size already */
    height = rwi_gl_window_height(&d->context);
    from = height - from;
    to = height - to;
  }
  gl->BindFramebuffer(GL_READ_FRAMEBUFFER, p->frame);
  gl->BindFramebuffer(GL_DRAW_FRAMEBUFFER, d->on_window ? 0u : t->frame);
  if (r.w > 0)
    gl->BlitFramebuffer(r.x, r.y, r.x + r.w, r.y + r.h, r.x, from, r.x + r.w, to,
                        GL_COLOR_BUFFER_BIT, GL_NEAREST);
  if (!rwi_gl_ok(gl))
    return false;
  if (d->on_window)
    return swap(d, all, height);
  if (d->waits) /* the driver does not let others wait by themselves */
    gl->Finish();
  else
    gl->Flush();
  return true;
}
