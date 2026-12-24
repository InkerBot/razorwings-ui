/* Single-pass flow layout.
 *
 * Widths are known when a container opens, heights when it closes. Whatever depends on content
 * that comes later (shares, centering, stretching, fitting) uses the measurements of the previous
 * pass; if these turn out to be stale, the view simply runs again before anything is painted.
 *
 * For this to settle, a measurement must never depend on the result it leads to: containers
 * report the width their content would like to have, not the one it was given. */
#include "internal.h"

#include <string.h>

/* Asks for more than there is, until the content has been measured. */
#define UNMEASURED 0xffffff
/* Limited items per container whose unused or missing space is passed on to the others. */
#define MAX_LIMITED 16
#define FOLD_MS 140

rwi_box *rwi_current(rw_ui *ui) { return &ui->boxes[ui->depth - 1]; }

static rwi_next take_next(rw_ui *ui) {
  rwi_next n = ui->next;
  memset(&ui->next, 0, sizeof(ui->next));
  return n;
}

static int limit(int v, int lo, int hi) {
  if (hi > 0 && v > hi)
    v = hi;
  return rwi_max(v, lo);
}

/* ---- Shares ---- */

/* Size of an item with a share of `extent`, `used` of which is taken by the items before it. */
static int take_share(const rwi_box *b, rwi_slot *s, int weight, int lo, int hi, int extent,
                      int used) {
  const int64_t total = b->prev[RWI_FLEX];
  int64_t rest = (int64_t)extent - b->prev[RWI_FIXED] - b->gap * (b->prev[RWI_COUNT] - 1);

  s->weight = weight;
  s->lo = lo;
  s->hi = hi > 0 ? rwi_max(hi, lo) : 0;
  s->limited = (lo > 0 || hi > 0) && b->limited < MAX_LIMITED;
  if (s->limited)
    s->stop = (rwi_stop)(((unsigned)b->prev[RWI_STOPS] >> (2 * b->limited)) & 3u);
  if (s->stop)
    return s->stop == RWI_STOP_MIN ? s->lo : s->hi;
  if (total < b->flex + weight) /* not measured yet */
    return limit(rwi_max(extent - used, 0), lo, hi);
  rest = rest > 0 ? rest : 0;
  /* Cumulative rounding: the shares add up to exactly `rest`. */
  return limit((int)(rest * (b->flex + weight) / total - rest * b->flex / total), lo, hi);
}

/* Decides which items are stopped by a limit, so that the others divide what remains. This is how
 * CSS resolves flexible lengths. It depends on nothing but the items and the extent, never on the
 * previous decision, so it cannot flip back and forth. */
static void remember_shares(rw_ui *ui, rwi_box *b) {
  const int *item = ui->tracks.at + b->tracks;
  int64_t rest = (b->flow == RWI_FLOW_ROW ? b->w : b->h) - b->gap * (b->count - 1);
  int64_t fixed = b->fixed, weights = b->weights;
  unsigned stops = 0u;
  bool again = b->limited > 0;

  while (again) {
    unsigned below = 0u, above = 0u;
    int64_t excess = 0, room = rest > fixed ? rest - fixed : 0;
    for (int i = 0; i < b->limited; ++i) {
      int64_t share = room * item[3 * i], lo = item[3 * i + 1] * weights;
      int64_t hi = item[3 * i + 2] * weights;
      if ((stops >> (2 * i)) & 3u)
        continue;
      if (share < lo) {
        below |= (unsigned)RWI_STOP_MIN << (2 * i);
        excess += lo - share;
      } else if (hi > 0 && share > hi) {
        above |= (unsigned)RWI_STOP_MAX << (2 * i);
        excess -= share - hi;
      }
    }
    /* Only one side at a time: stopping those may be what the others needed. */
    below = (excess >= 0 ? below : 0u) | (excess <= 0 ? above : 0u);
    again = below != 0u;
    stops |= below;
    for (int i = 0; i < b->limited; ++i) {
      unsigned stop = (below >> (2 * i)) & 3u;
      if (stop) {
        fixed += item[3 * i + (int)stop];
        weights -= item[3 * i];
      }
    }
  }
  rwi_remember(ui, &b->prev[RWI_FLEX], (int)weights);
  if (b->weights > 0) {
    rwi_remember(ui, &b->prev[RWI_FIXED], (int)fixed);
    rwi_remember(ui, &b->prev[RWI_COUNT], b->count);
    rwi_remember(ui, &b->prev[RWI_STOPS], (int)stops);
  }
}

/* ---- Grids ---- */

/* Layout of rw_ui.tracks for a container with n columns: n requested widths, n + 1 left edges (the
 * last one is a gap beyond the end), n natural widths. */
static int *grid_edges(const rw_ui *ui, const rwi_box *b) {
  return ui->tracks.at + b->tracks + b->cols;
}
static int *grid_naturals(const rw_ui *ui, const rwi_box *b) {
  return ui->tracks.at + b->tracks + 2 * b->cols + 1;
}

/* Integers remembered for a row or column, several to an entry. */
static int *grid_slot(rw_ui *ui, const rwi_box *b, const char *what, int index) {
  int block = index / RW_STATE_INTS;
  return rw_state(ui, rwi_hash(rw_child_id(b->id, what), &block, sizeof(block))) +
         index % RW_STATE_INTS;
}

static void open_grid(rw_ui *ui, rwi_box *b, const int *widths, int count) {
  int *t;
  b->cols = rwi_max(count, 1);
  RWI_RESERVE(ui->tracks, 3 * b->cols + 1);
  ui->tracks.count += 3 * b->cols + 1;
  t = ui->tracks.at + b->tracks;
  memset(t, 0, (size_t)(3 * b->cols + 1) * sizeof(*t));
  if (widths && count > 0)
    memcpy(t, widths, (size_t)count * sizeof(*t));
}

/* Distributes the width when the first item is placed: the gap may be set until then. */
static void resolve_columns(rw_ui *ui, rwi_box *b) {
  const int *want = ui->tracks.at + b->tracks;
  int *edge = grid_edges(ui, b), *size = grid_naturals(ui, b); /* borrowed until measuring starts */
  int room = b->w - b->gap * (b->cols - 1), shares = 0, before = 0, x = b->x;
  if (b->resolved)
    return;
  b->resolved = true;
  for (int c = 0; c < b->cols; ++c)
    room -= rwi_max(want[c], 0);
  for (int c = 0; c < b->cols; ++c) {
    int fit = want[c] == RW_FIT ? *grid_slot(ui, b, "col", c) : 0;
    size[c] = want[c] > 0 ? want[c] : rwi_clamp(fit, 0, rwi_max(room, 0));
    if (want[c] <= 0)
      room -= size[c];
    if (want[c] <= 0 && size[c] == 0) /* a share, or not measured yet */
      size[c] = -rwi_max(-1 - want[c], 1), shares -= size[c];
  }
  room = rwi_max(room, 0);
  for (int c = 0; c < b->cols; ++c) {
    edge[c] = x;
    if (size[c] < 0) {
      int weight = -size[c];
      size[c] = (int)((int64_t)room * (before + weight) / shares - (int64_t)room * before / shares);
      before += weight;
    }
    x += size[c] + b->gap;
    size[c] = 0;
  }
  edge[b->cols] = x;
}

static int span_of(const rwi_box *b, const rwi_next *n) { return rwi_clamp(n->span, 1, b->cols); }

/* Column in which the next item starts. */
static int next_column(const rwi_box *b, int span) { return b->col + span > b->cols ? 0 : b->col; }

static void end_grid_row(rw_ui *ui, rwi_box *b) {
  if (b->row_h)
    rwi_remember(ui, b->row_h, b->line_h);
}

static void advance_grid(rw_ui *ui, rwi_box *b, int span) {
  resolve_columns(ui, b);
  if (b->row_h && next_column(b, span) == b->col)
    return;
  if (b->row_h) {
    end_grid_row(ui, b);
    b->cy += b->line_h + b->gap;
    b->line_h = 0;
    b->col = 0;
    ++b->row;
  }
  b->row_h = grid_slot(ui, b, "row", b->row);
}

/* ---- Placing items ---- */

/* Fills in the width an item gets when it asks for `w`, and its share in a row. */
static void size_item(rw_ui *ui, rwi_box *b, const rwi_next *n, int w, rwi_slot *s) {
  int room = b->w, width;
  if (n->w > 0)
    w = n->w;
  s->span = 1;
  s->natural_w = w > 0 ? limit(w, n->min_w, n->max_w) : n->min_w;
  s->fixed = s->natural_w;
  if (b->flow == RWI_FLOW_ROW && !n->anchored) {
    room = rwi_max(b->x + b->w - b->cx, 0);
    if (n->flex > 0 || w <= 0) {
      width = take_share(b, s, rwi_max(n->flex, 1), n->min_w, n->max_w, b->w, b->cx - b->x);
      s->r.w = rwi_min(width, room);
      return;
    }
  } else if (b->flow == RWI_FLOW_GRID && !n->anchored) {
    int col;
    s->span = span_of(b, n);
    resolve_columns(ui, b);
    col = next_column(b, s->span);
    room = rwi_max(grid_edges(ui, b)[col + s->span] - b->gap - grid_edges(ui, b)[col], 0);
  }
  if (w <= 0 || (b->flow == RWI_FLOW_COL && n->w <= 0 && !n->anchored &&
                 (n->align ? n->align : b->align) == RW_ALIGN_STRETCH))
    w = room;
  s->r.w = rwi_clamp(limit(w, n->min_w, n->max_w), 0, room);
}

static int shift(rw_align align, int room) {
  room = rwi_max(room, 0);
  return align == RW_ALIGN_CENTER ? room / 2 : align == RW_ALIGN_END ? room : 0;
}

/* Height of the current line in the previous pass. */
static int line_height(const rwi_box *b) {
  if (b->flow == RWI_FLOW_GRID)
    return b->row_h ? *b->row_h : 0;
  return b->definite ? b->h : b->prev[RWI_CROSS];
}

static int content_height(const rwi_box *b) {
  if (b->scroll)
    return b->scroll[RWI_CONTENT_H];
  return b->definite ? b->h : rwi_max(b->prev[RWI_HEIGHT] - b->pad_v, 0);
}

/* Finds the position of the next item. `h` is a preliminary height for containers. */
static rwi_slot place(rw_ui *ui, rwi_box *b, const rwi_next *n, int w, int h, rw_align align) {
  rwi_slot s;
  memset(&s, 0, sizeof(s));
  if (b->flow == RWI_FLOW_GRID && !n->anchored)
    advance_grid(ui, b, span_of(b, n));
  size_item(ui, b, n, w, &s);
  s.r.h = s.natural_h = h;
  if (n->anchored) {
    s.anchored = true;
    s.r.x = b->x + shift(n->anchor_h, b->w - s.r.w) + n->dx;
    s.r.y = b->y + shift(n->anchor_v, content_height(b) - h) + n->dy;
    return s;
  }
  switch (b->flow) {
  case RWI_FLOW_COL:
    s.fixed = h;
    if (n->flex > 0 && b->definite)
      s.r.h = take_share(b, &s, n->flex, n->min_h, n->max_h, b->h, b->cy - b->y);
    s.r.x = b->x + shift(align, b->w - s.r.w);
    s.r.y = b->cy;
    break;
  case RWI_FLOW_WRAP:
    if (b->cx > b->x && b->cx + s.r.w > b->x + b->w) {
      b->cy += b->line_h + b->gap;
      b->cx = b->x;
      b->line_h = 0;
    }
    /* fall through */
  case RWI_FLOW_ROW:
    s.r.x = b->cx;
    s.r.y = b->cy + shift(align, line_height(b) - h);
    break;
  case RWI_FLOW_GRID:
    s.r.x = grid_edges(ui, b)[b->col];
    s.r.y = b->cy + shift(align, line_height(b) - h);
    break;
  }
  return s;
}

/* Accounts for a placed item. */
static void commit(rw_ui *ui, rwi_box *b, const rwi_slot *s) {
  if (s->anchored)
    return;
  ++b->count;
  b->last_weight = s->weight;
  b->cross = rwi_max(b->cross, s->natural_h);
  b->line_h = rwi_max(b->line_h, s->natural_h);
  if (s->weight > 0) {
    b->weights += s->weight;
    b->flex += s->stop ? 0 : s->weight;
  } else {
    b->fixed += s->fixed;
  }
  if (s->limited) {
    ++b->limited;
    *RWI_PUSH(ui->tracks) = s->weight;
    *RWI_PUSH(ui->tracks) = s->lo;
    *RWI_PUSH(ui->tracks) = s->hi;
  }
  switch (b->flow) {
  case RWI_FLOW_COL:
    b->natural_w = rwi_max(b->natural_w, s->natural_w);
    b->cy = s->r.y + s->r.h + b->gap;
    b->bottom = rwi_max(b->bottom, s->r.y + s->r.h);
    break;
  case RWI_FLOW_ROW:
  case RWI_FLOW_WRAP:
    b->natural_w += s->natural_w;
    b->cx = s->r.x + s->r.w + b->gap;
    b->bottom = b->cy + b->line_h;
    break;
  case RWI_FLOW_GRID: {
    int *natural = grid_naturals(ui, b) + b->col;
    if (s->span == 1)
      *natural = rwi_max(*natural, s->natural_w);
    b->col += s->span;
    b->bottom = b->cy + b->line_h;
    break;
  }
  }
}

static rw_rect moved(const rwi_next *n, rw_rect r) {
  return (rw_rect){r.x + n->move_x, r.y + n->move_y, r.w, r.h};
}

/* The alignment that applies to an item; `usual` is the default in rows and grids. */
static rw_align alignment(const rwi_box *b, const rwi_next *n, rw_align usual) {
  rw_align a = n->align ? n->align : b->align;
  return a ? a : b->flow == RWI_FLOW_COL ? RW_ALIGN_START : usual;
}

rw_rect rw_layout(rw_ui *ui, int w, int h) {
  rwi_box *b = rwi_current(ui);
  rwi_next n = take_next(ui);
  bool uniform_grid = b->kind == RWI_GRID;
  rw_align align = alignment(b, &n, uniform_grid ? RW_ALIGN_START : RW_ALIGN_CENTER);
  int natural_h = limit(n.h > 0 ? n.h : h, n.min_h, n.max_h), line_h;
  rwi_slot s = place(ui, b, &n, w, natural_h, align);

  if (b->flow != RWI_FLOW_COL && !n.anchored) {
    line_h = line_height(b);
    if (align == RW_ALIGN_STRETCH ? line_h > natural_h
                                  : natural_h <= 0 && b->flow == RWI_FLOW_ROW) {
      s.r.y = b->cy;
      s.r.h = line_h;
    }
  }
  commit(ui, b, &s);
  b->placed = true;
  b->item = moved(&n, s.r);
  return b->item;
}

int rw_layout_width(rw_ui *ui, int w) {
  rwi_slot s;
  memset(&s, 0, sizeof(s));
  size_item(ui, rwi_current(ui), &ui->next, w, &s);
  return s.r.w;
}

int rw_avail_width(rw_ui *ui) { return rw_layout_width(ui, RW_FILL); }

/* ---- Containers ---- */

rwi_outside rwi_save_outside(const rw_ui *ui) {
  return (rwi_outside){ui->clip,  ui->layer,   ui->opacity,   ui->popup_depth,
                       ui->group, ui->last_id, ui->last_rect, ui->last_hovered};
}

void rwi_restore_outside(rw_ui *ui, const rwi_outside *o) {
  ui->clip = o->clip;
  ui->layer = o->layer;
  ui->opacity = o->opacity;
  ui->popup_depth = o->popup_depth;
  ui->group = o->group;
  ui->last_id = o->last_id;
  ui->last_rect = o->last_rect;
  ui->last_hovered = o->last_hovered;
}

static rwi_box *push_box(rw_ui *ui, rwi_kind kind, rwi_flow flow, rw_id id, rw_rect outer,
                         rw_box_opts o) {
  rwi_box *b;
  if (ui->depth >= RWI_MAX_DEPTH) {
    rwi_misuse("containers are nested too deeply");
    --ui->depth;
  }
  b = &ui->boxes[ui->depth++];
  memset(b, 0, sizeof(*b));
  b->kind = kind;
  b->flow = flow;
  b->id = id;
  b->prev = rwi_box_state(ui, id);
  b->outer = outer;
  b->pad_h = o.pad_l + o.pad_r;
  b->pad_v = o.pad_t + o.pad_b;
  b->pad_b = o.pad_b;
  b->x = b->cx = outer.x + o.pad_l;
  b->y = b->cy = b->bottom = outer.y + o.pad_t;
  b->w = rwi_max(outer.w - b->pad_h, 0);
  b->gap = o.gap;
  b->outside = rwi_save_outside(ui);
  b->saved_ids = ui->ids.count;
  b->tracks = ui->tracks.count;
  return b;
}

static void set_definite(rwi_box *b) {
  b->fixed_h = b->definite = true;
  b->h = rwi_max(b->outer.h - b->pad_v, 0);
}

/* The ids pushed around a container count, so its measurements follow it when items move. */
rw_id rwi_box_id(rw_ui *ui, rwi_kind kind) {
  const rw_id key[2] = {(rw_id)kind, rwi_scope(ui)};
  return rwi_unique(ui, rwi_hash(rwi_current(ui)->id, key, sizeof(key)));
}

rwi_box *rwi_open(rw_ui *ui, rwi_kind kind, rwi_flow flow, rw_box_opts o) {
  return rwi_open_id(ui, kind, flow, rwi_box_id(ui, kind), o);
}

rwi_box *rwi_open_id(rw_ui *ui, rwi_kind kind, rwi_flow flow, rw_id id, rw_box_opts o) {
  rwi_box *p = rwi_current(ui), *b;
  rwi_next n = take_next(ui);
  const int *prev = rwi_box_state(ui, id);
  rw_align align = alignment(p, &n, p->flow == RWI_FLOW_WRAP ? RW_ALIGN_START : RW_ALIGN_STRETCH);
  bool stretch = align == RW_ALIGN_STRETCH && p->flow != RWI_FLOW_COL && !n.anchored;
  bool fit = n.w == RW_FIT || (n.anchored && n.w <= 0), known = n.h > 0;
  int h = known ? limit(n.h, n.min_h, n.max_h) : 0, min_h = n.min_h;
  rwi_slot s;

  if (fit)
    n.w = prev[RWI_WIDTH] > 0 ? prev[RWI_WIDTH] : UNMEASURED;
  if (!known && stretch && p->flow == RWI_FLOW_ROW && p->definite) {
    known = true;
    h = p->h;
  }
  if (!known && !stretch)
    h = rwi_max(prev[RWI_HEIGHT], min_h); /* to align it */
  s = place(ui, p, &n, RW_FILL, h, align);
  if (p->flow == RWI_FLOW_COL && p->definite && n.flex > 0 && !n.anchored)
    known = true;
  if (stretch && p->flow != RWI_FLOW_WRAP)
    min_h = rwi_max(min_h, line_height(p));

  b = push_box(ui, kind, flow, id, moved(&n, s.r), o);
  b->slot = s;
  b->fit = fit;
  b->own_w = n.w > 0;
  b->min_w = n.min_w;
  b->max_w = n.max_w;
  b->min_h = min_h;
  if (known)
    set_definite(b);
  else
    b->outer.h = rwi_max(prev[RWI_HEIGHT], min_h);
  return b;
}

void rwi_skip(rw_ui *ui, int h) {
  rwi_box *p = rwi_current(ui);
  rwi_next n = take_next(ui);
  rwi_slot s = place(ui, p, &n, RW_FILL, h, RW_ALIGN_START);
  commit(ui, p, &s);
  p->placed = true;
  p->item = moved(&n, s.r);
}

rwi_box *rwi_open_detached(rw_ui *ui, rwi_kind kind, rw_id id, rw_rect r, rw_box_opts o,
                           const rwi_outside *outside) {
  rwi_box *b = push_box(ui, kind, RWI_FLOW_COL, id, r, o);
  b->detached = true;
  b->outside = *outside;
  ui->clip = (rw_rect){0, 0, ui->w, ui->h};
  *RWI_PUSH(ui->ids) = id;
  return b;
}

/* Keeps the measurements for the next pass, and asks for one if they have changed. */
static void remember_flow(rw_ui *ui, rwi_box *b) {
  if (b->flow == RWI_FLOW_GRID) {
    const int *want = ui->tracks.at + b->tracks;
    end_grid_row(ui, b);
    for (int c = 0; b->resolved && c < b->cols; ++c) {
      if (want[c] == RW_FIT)
        rwi_remember(ui, grid_slot(ui, b, "col", c), grid_naturals(ui, b)[c]);
    }
  }
  if (b->flow == RWI_FLOW_ROW || b->flow == RWI_FLOW_WRAP)
    rwi_remember(ui, &b->prev[RWI_CROSS], b->cross);
  remember_shares(ui, b);
}

/* Width at which nothing in the container would have to shrink or wrap; 0 if it has no opinion. */
static int natural_width(const rw_ui *ui, const rwi_box *b) {
  int w = b->natural_w;
  if (b->kind == RWI_COLUMNS) {
    w = 0;
    for (int c = 0; c < b->cols; ++c)
      w += rwi_max(ui->tracks.at[b->tracks + c], grid_naturals(ui, b)[c]);
    w += b->gap * (b->cols - 1);
  } else if (w > 0 && b->flow != RWI_FLOW_COL && b->flow != RWI_FLOW_GRID) {
    w += b->gap * (b->count - 1);
  }
  return w > 0 ? w + b->pad_h : 0;
}

void rwi_close(rw_ui *ui, rwi_kind kind) {
  rwi_box *b = rwi_current(ui), *p = b - 1;
  int natural_h, natural_w;

  if (b->kind != kind || ui->depth <= 1) {
    rwi_misuse("rw_*_end does not match the innermost rw_*_begin");
    return;
  }
  remember_flow(ui, b);
  natural_h = b->fixed_h ? b->outer.h : b->bottom + b->pad_b - b->outer.y;
  if (b->kind == RWI_FOLD && b->level < 1.0f && !b->fixed_h)
    natural_h = (int)((float)(natural_h - b->min_h) * b->level + 0.5f) + b->min_h;
  natural_w = natural_width(ui, b);
  b->outer.h = b->fixed_h ? natural_h : rwi_max(natural_h, b->min_h);
  rwi_remember(ui, &b->prev[RWI_HEIGHT], b->outer.h);
  if (b->fit)
    rwi_remember(ui, &b->prev[RWI_WIDTH], natural_w);

  if (b->detached) { /* "the last widget" is again the one before the overlay */
    rwi_restore_outside(ui, &b->outside);
  } else {
    ui->clip = b->outside.clip;
    ui->layer = b->outside.layer;
  }
  ui->ids.count = b->saved_ids;
  ui->tracks.count = b->tracks;
  memset(&ui->next, 0, sizeof(ui->next));
  --ui->depth;
  if (!b->detached) {
    rwi_slot s = b->slot;
    s.r.h = b->outer.h;
    s.natural_h = natural_h;
    if (b->fit || !b->own_w)
      s.natural_w = limit(natural_w, b->min_w, b->max_w);
    s.fixed = p->flow == RWI_FLOW_COL ? natural_h : s.natural_w;
    commit(ui, p, &s);
    p->placed = true;
    p->item = b->outer;
  }
}

void rwi_root_begin(rw_ui *ui) {
  int s = ui->scale;
  int l = (ui->inset_l + s - 1) / s, t = (ui->inset_t + s - 1) / s;
  int r = (ui->inset_r + s - 1) / s, b = (ui->inset_b + s - 1) / s;
  int pad = ui->theme.pad;
  rw_rect area = {l, t, rwi_max(ui->w - l - r, 1), rwi_max(ui->h - t - b, 1)};
  ui->depth = 0;
  ui->clip = (rw_rect){0, 0, ui->w, ui->h};
  memset(&ui->next, 0, sizeof(ui->next));
  set_definite(push_box(ui, RWI_ROOT, RWI_FLOW_COL, rwi_hash(0u, "root", 4u), area,
                        (rw_box_opts){pad, pad, pad, pad, ui->theme.gap}));
}

void rwi_root_end(rw_ui *ui) {
  if (ui->depth > 1)
    rwi_misuse("a container was not closed: missing rw_*_end");
  while (ui->depth > 1)
    rwi_close(ui, rwi_current(ui)->kind);
  remember_flow(ui, rwi_current(ui));
}

/* ---- Public containers ---- */

rw_box_opts rwi_plain(const rw_ui *ui) {
  rw_box_opts o = {0};
  o.gap = ui->theme.gap;
  return o;
}

void rw_row_begin(rw_ui *ui) { rwi_open(ui, RWI_ROW, RWI_FLOW_ROW, rwi_plain(ui)); }
void rw_row_end(rw_ui *ui) { rwi_close(ui, RWI_ROW); }
void rw_col_begin(rw_ui *ui) { rwi_open(ui, RWI_COL, RWI_FLOW_COL, rwi_plain(ui)); }
void rw_col_end(rw_ui *ui) { rwi_close(ui, RWI_COL); }
void rw_wrap_begin(rw_ui *ui) { rwi_open(ui, RWI_WRAP, RWI_FLOW_WRAP, rwi_plain(ui)); }
void rw_wrap_end(rw_ui *ui) { rwi_close(ui, RWI_WRAP); }

void rw_grid_begin(rw_ui *ui, int min_cell_w) {
  rwi_box *b = rwi_open(ui, RWI_GRID, RWI_FLOW_GRID, rwi_plain(ui));
  open_grid(ui, b, NULL, (b->w + b->gap) / rwi_max(min_cell_w + b->gap, 1));
  b->natural_w = min_cell_w;
}
void rw_grid_end(rw_ui *ui) { rwi_close(ui, RWI_GRID); }

void rw_columns_begin(rw_ui *ui, const int *widths, int count) {
  open_grid(ui, rwi_open(ui, RWI_COLUMNS, RWI_FLOW_GRID, rwi_plain(ui)), widths, count);
}
void rw_columns_end(rw_ui *ui) { rwi_close(ui, RWI_COLUMNS); }

rw_rect rw_box_begin(rw_ui *ui, rw_box_opts opts) {
  return rwi_open(ui, RWI_BOX, RWI_FLOW_COL, opts)->outer;
}
void rw_box_end(rw_ui *ui) { rwi_close(ui, RWI_BOX); }

/* ---- Folding and floating ---- */

bool rw_fold_begin(rw_ui *ui, bool open) {
  const rwi_box *p = rwi_current(ui);
  const int gap = p->flow == RWI_FLOW_COL && !ui->next.anchored ? p->gap : 0;
  rw_id id = rwi_box_id(ui, RWI_FOLD);
  float level = rw_animate(ui, rw_child_id(id, "level"), open ? 1.0f : 0.0f, FOLD_MS);
  rwi_box *b;
  if (level <= 0.0f) {
    memset(&ui->next, 0, sizeof(ui->next));
    return false;
  }
  b = rwi_open_id(ui, RWI_FOLD, RWI_FLOW_COL, id, rwi_plain(ui));
  b->level = level;
  if (level < 1.0f && !b->fixed_h) {
    b->min_h = -gap; /* so that not even the gap to its neighbour jumps */
    b->outer.h = rwi_max(b->prev[RWI_HEIGHT], 0);
    /* Things may reach a little beyond the sides, such as the shadows of letters. */
    ui->clip = rw_intersect(ui->clip, rw_inset(b->outer, -p->gap, 0));
  }
  return true;
}
void rw_fold_end(rw_ui *ui) { rwi_close(ui, RWI_FOLD); }

void rwi_open_float(rw_ui *ui, int layer, rw_id id, int x, int y, int w) {
  rwi_outside outside = rwi_save_outside(ui);
  const int *prev = rwi_box_state(ui, id);
  bool fit = w <= 0;
  rwi_box *b;
  if (fit)
    w = prev[RWI_WIDTH] > 0 ? prev[RWI_WIDTH] : ui->w;
  ui->layer = layer;
  ui->opacity = RWI_OPAQUE;
  b = rwi_open_detached(ui, RWI_FLOAT, id, (rw_rect){x, y, w, prev[RWI_HEIGHT]}, rwi_plain(ui),
                        &outside);
  b->fit = fit;
}

rw_rect rw_float_begin(rw_ui *ui, rw_id id, int x, int y) {
  rwi_next n = take_next(ui);
  rwi_open_float(ui, rwi_min(ui->layer + 1, RWI_LAYER_TOOLTIP - 1), rw_child_id(id, "float"), x, y,
                 n.w);
  return rwi_current(ui)->outer;
}
void rw_float_end(rw_ui *ui) { rwi_close(ui, RWI_FLOAT); }

rw_rect rw_item_rect(const rw_ui *ui) {
  const rwi_box *b = &ui->boxes[ui->depth - 1];
  return b->placed ? b->item : b->outer;
}

bool rw_in_row(const rw_ui *ui) { return ui->boxes[ui->depth - 1].flow == RWI_FLOW_ROW; }
bool rw_after_flex(const rw_ui *ui) { return ui->boxes[ui->depth - 1].last_weight > 0; }

/* ---- Modifiers and small items ---- */

void rw_width(rw_ui *ui, int w) { ui->next.w = w; }
void rw_height(rw_ui *ui, int h) { ui->next.h = h; }
void rw_flex(rw_ui *ui, int weight) { ui->next.flex = weight; }
void rw_min_width(rw_ui *ui, int w) { ui->next.min_w = w; }
void rw_max_width(rw_ui *ui, int w) { ui->next.max_w = w; }
void rw_min_height(rw_ui *ui, int h) { ui->next.min_h = h; }
void rw_max_height(rw_ui *ui, int h) { ui->next.max_h = h; }
void rw_span(rw_ui *ui, int columns) { ui->next.span = columns; }
void rw_align_self(rw_ui *ui, rw_align align) { ui->next.align = align; }

void rw_anchor(rw_ui *ui, rw_align h, rw_align v, int dx, int dy) {
  ui->next.anchored = true;
  ui->next.anchor_h = h;
  ui->next.anchor_v = v;
  ui->next.dx = dx;
  ui->next.dy = dy;
}

void rw_offset(rw_ui *ui, int dx, int dy) {
  ui->next.move_x = dx;
  ui->next.move_y = dy;
}

void rw_set_gap(rw_ui *ui, int gap) { rwi_current(ui)->gap = gap; }
void rw_set_align(rw_ui *ui, rw_align align) { rwi_current(ui)->align = align; }

void rw_space(rw_ui *ui, int size) {
  rwi_box *b = rwi_current(ui);
  b->fixed += size;
  if (b->flow == RWI_FLOW_COL) {
    b->cy += size;
    b->bottom = rwi_max(b->bottom, b->cy - (b->count > 0 ? b->gap : 0));
  } else {
    b->cx += size;
    b->natural_w += size;
  }
}

void rw_spacer(rw_ui *ui) {
  if (ui->next.flex <= 0)
    ui->next.flex = 1;
  rw_layout(ui, 0, 0);
}
