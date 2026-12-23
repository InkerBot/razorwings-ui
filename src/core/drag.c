/* Dragging things from one place to another.
 *
 * As for clicks, events are interpreted against the previous picture: the last pass has recorded
 * where things can be picked up and where they can be put. */
#include "internal.h"

#include <stdlib.h>
#include <string.h>

/* rwi_drag.source while something of another program is dragged over the window. */
#define FROM_OUTSIDE 1u

static rw_id type_id(const char *name) { return rwi_hash(2u, name, strlen(name)); }

/* ---- Places ---- */

static bool within(rw_rect a, rw_rect b) {
  rw_rect both = rw_intersect(a, b);
  return both.w == a.w && both.h == a.h;
}

/* The one under the pointer that fits, on the layer that would be clicked. The innermost one if
 * they are nested, otherwise the one that is drawn on top. */
static const rwi_spot *spot_at(const rw_ui *ui, const rwi_spot *spots, int count, rw_id type) {
  const int layer = rwi_layer_at(ui, ui->mx, ui->my);
  const rwi_spot *best = NULL;
  for (int i = 0; i < count; ++i) {
    const rwi_spot *s = &spots[i];
    if (s->layer == layer && (!type || s->type == type) && rw_contains(s->seen, ui->mx, ui->my) &&
        (!best || within(s->seen, best->seen) || !within(best->seen, s->seen)))
      best = s;
  }
  return best;
}

/* ---- Events ---- */

void rwi_drag_press(rw_ui *ui) {
  const rwi_spot *s = spot_at(ui, ui->sources.at, ui->sources.count, 0u);
  ui->press_source = s ? *s : (rwi_spot){{0, 0, 0, 0}, {0, 0, 0, 0}, 0u, 0u, 0};
}

static void forget_data(rw_ui *ui) {
  free(ui->drag.data);
  ui->drag.data = NULL;
  ui->drag.size = 0u;
}

static void keep_data(rw_ui *ui, const void *data, size_t size) {
  forget_data(ui);
  ui->drag.data = rwi_alloc(size + 1u); /* text ends with 0 */
  if (size > 0u)
    memcpy(ui->drag.data, data, size);
  ui->drag.size = size;
}

void rwi_drag_begin(rw_ui *ui, bool resting) {
  rwi_drag *d = &ui->drag;
  forget_data(ui);
  d->source = ui->press_source.id;
  d->type = ui->press_source.type;
  d->over = 0u;
  d->rect = ui->press_source.rect;
  d->grab_x = ui->press_x - d->rect.x;
  d->grab_y = ui->press_y - d->rect.y;
  d->wants_data = true;
  d->resting = resting;
  ui->active = 0u; /* what was pressed will not be clicked */
  ui->active_flags = 0u;
  rwi_set_hot(ui, 0u);
  (void)rwi_drag_update(ui);
}

bool rwi_drag_update(rw_ui *ui) {
  const rwi_spot *s = NULL;
  rw_id before = ui->drag.over;
  if (ui->drag.source)
    s = spot_at(ui, ui->targets.at, ui->targets.count, ui->drag.type);
  ui->drag.over = s ? s->id : 0u;
  return ui->drag.over != before;
}

void rwi_drag_end(rw_ui *ui, bool drop) {
  rwi_drag *d = &ui->drag;
  if (drop)
    (void)rwi_drag_update(ui);
  if (drop && d->over)
    ui->in.dropped = d->over;
  d->source = d->over = 0u;
}

bool rwi_drag_outside(rw_ui *ui, const rwi_event *e) {
  rwi_drag *d = &ui->drag;
  bool begins = d->source != FROM_OUTSIDE;
  if (begins && (rwi_drags(ui) || ui->down || e->type == RWI_EV_DRAG_LEAVE))
    return false; /* busy with something of our own */
  if (begins) {
    forget_data(ui);
    memset(d, 0, sizeof(*d));
    d->source = FROM_OUTSIDE;
    rwi_set_hot(ui, 0u);
  }
  if (e->type == RWI_EV_DRAG_LEAVE) {
    rwi_drag_end(ui, false);
    return true;
  }
  d->type = (rw_id)e->key;
  if (e->type == RWI_EV_DRAG_DROP) {
    keep_data(ui, e->long_text, e->size);
    rwi_drag_end(ui, true);
    return true;
  }
  return rwi_drag_update(ui) || begins;
}

static void push_outside(rw_ui *ui, rwi_event_type type, const char *name, int x, int y,
                         const void *data, size_t size) {
  rwi_event *e = rwi_push_event(ui, type, x / ui->scale, y / ui->scale);
  e->key = (int)type_id(name);
  if (type == RWI_EV_DRAG_DROP) {
    e->long_text = rwi_alloc(size + 1u);
    if (size > 0u)
      memcpy(e->long_text, data, size);
    e->size = size;
  }
}

void rw_ui_drag_over(rw_ui *ui, const char *type, int x, int y) {
  push_outside(ui, RWI_EV_DRAG_OVER, type, x, y, NULL, 0u);
}
void rw_ui_drag_drop(rw_ui *ui, const char *type, int x, int y, const void *data, size_t size) {
  push_outside(ui, RWI_EV_DRAG_DROP, type, x, y, data, size);
}
void rw_ui_drag_leave(rw_ui *ui) { rwi_push_event(ui, RWI_EV_DRAG_LEAVE, 0, 0); }
bool rw_ui_drag_accepted(const rw_ui *ui) {
  return ui->drag.source == FROM_OUTSIDE && ui->drag.over != 0u;
}

/* ---- For the view ---- */

bool rw_drag_source(rw_ui *ui, const char *type, const void *data, size_t size) {
  rwi_drag *d = &ui->drag;
  rw_id id = rwi_box_id(ui, RWI_DRAG_SOURCE);
  rw_rect r = rw_item_rect(ui), seen = rw_intersect(r, ui->clip);
  if (ui->disabled || ui->inert)
    return false;
  if (seen.w > 0 && seen.h > 0)
    *RWI_PUSH(ui->sources) = (rwi_spot){r, seen, id, type_id(type), ui->layer};
  if (d->source != id)
    return false;
  if (d->wants_data) {
    d->wants_data = false;
    keep_data(ui, data, size);
    ui->again = true; /* what was built before this needs it as well */
  }
  return true;
}

static rw_drop drop_target(rw_ui *ui, const char *type, rw_rect r, rw_rect seen) {
  rwi_drag *d = &ui->drag;
  rw_id id = rwi_box_id(ui, RWI_DROP_TARGET), wanted = type_id(type);
  bool dropped = ui->in.dropped == id;
  rw_drop drop = {0};
  drop.rect = r;
  if (ui->disabled || ui->inert)
    return drop;
  if (seen.w > 0 && seen.h > 0)
    *RWI_PUSH(ui->targets) = (rwi_spot){r, seen, id, wanted, ui->layer};
  if (d->type != wanted || !(dropped || (d->source && !d->wants_data)))
    return drop;
  drop.over = dropped || d->over == id;
  drop.dropped = dropped;
  drop.dragged = (rw_rect){ui->mx - d->grab_x, ui->my - d->grab_y, d->rect.w, d->rect.h};
  drop.data = d->data;
  drop.size = d->size;
  if (dropped)
    ui->again = true; /* the view will change its state */
  return drop;
}

rw_drop rw_drop_target(rw_ui *ui, const char *type) {
  rw_rect r = rw_item_rect(ui);
  return drop_target(ui, type, r, rw_intersect(r, ui->clip));
}

rw_drop rw_drop_anywhere(rw_ui *ui, const char *type) {
  const rw_rect everything = {-(1 << 29), -(1 << 29), 1 << 30, 1 << 30};
  return drop_target(ui, type, rw_item_rect(ui), everything);
}

const char *rw_drop_file(const rw_drop *drop, const char *previous) {
  const char *data = drop->data, *next = previous ? previous + strlen(previous) + 1u : data;
  return drop->dropped && data && next < data + drop->size ? next : NULL;
}

const void *rw_dragged(const rw_ui *ui, const char *type) {
  const rwi_drag *d = &ui->drag;
  if (!d->source || d->wants_data || d->type != type_id(type))
    return NULL;
  return d->data ? d->data : "";
}

const void *rw_dragged_begin(rw_ui *ui, const char *type) {
  const rwi_drag *d = &ui->drag;
  const void *data = rw_dragged(ui, type);
  int w = ui->next.w ? ui->next.w : d->rect.w;
  memset(&ui->next, 0, sizeof(ui->next));
  if (!data || d->source == FROM_OUTSIDE || d->drawn)
    return NULL;
  ui->drag.drawn = true;
  rwi_open_float(ui, RWI_LAYER_TOOLTIP, rwi_box_id(ui, RWI_FLOAT), ui->mx - d->grab_x,
                 ui->my - d->grab_y, w);
  ui->inert = true; /* the pointer sees what is below */
  ui->opacity = RWI_OPAQUE * 7 / 8;
  return data;
}

void rw_dragged_end(rw_ui *ui) {
  ui->inert = false;
  rwi_close(ui, RWI_FLOAT);
}

/* ---- At the end of a pass ---- */

void rwi_drag_draw(rw_ui *ui) {
  const rwi_drag *d = &ui->drag;
  const rw_swatch *c = &ui->theme.tone[RW_TONE_ACCENT];
  if (d->source && d->wants_data) { /* it is no longer there */
    rwi_drag_end(ui, false);
    ui->drag.wants_data = false;
    ui->again = true;
  }
  if (!rwi_drags(ui))
    return;
  ui->cursor = d->over ? RW_CURSOR_GRABBING : RW_CURSOR_FORBIDDEN;
  if (d->drawn)
    return;
  ui->layer = RWI_LAYER_TOOLTIP;
  ui->clip = (rw_rect){0, 0, ui->w, ui->h};
  rw_draw_panel(ui, (rw_rect){ui->mx - d->grab_x, ui->my - d->grab_y, d->rect.w, d->rect.h},
                ui->theme.radius, (c->bg & 0xffffffu) | 0xa0000000u, c->border);
  ui->layer = 0;
}
