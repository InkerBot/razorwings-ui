/* Scroll regions, and content that is only built while it is visible. */
#include "internal.h"

#define SCROLLBAR_SPACE 10
#define SCROLLBAR_W 5
#define SCROLLBAR_MIN 24
/* Lazy parts are built this far outside the visible area, so that Tab reaches them. */
#define LAZY_MARGIN 64

/* ---- Scroll regions ---- */

/* Height of the region, for the container about to be opened. */
static void choose_height(rwi_next *n, const rwi_box *parent, const int *s, int height) {
  if (height > 0) {
    n->h = height;
  } else if (n->h == 0 && n->flex == 0) {
    if (n->max_h > 0) {
      int bar = s[RWI_AXIS_X * RWI_SCROLL_AXIS + RWI_SCROLL_MAX] > 0 ? SCROLLBAR_SPACE : 0;
      n->h = rwi_max(s[RWI_CONTENT_H] + bar, 1); /* the limits still apply */
    } else if (parent->flow == RWI_FLOW_COL && parent->definite) {
      n->flex = 1;
    }
  }
}

void rw_scroll_begin_ex(rw_ui *ui, const char *id, rw_scroll_opts opts) {
  rwi_box *p = rwi_current(ui), *b;
  rw_id scroll_id = rw_child_id(rw_make_id(ui, id), "scroll");
  int *s = rw_state(ui, scroll_id), *x = s + RWI_AXIS_X * RWI_SCROLL_AXIS;
  rwi_region *region;
  /* The bar goes into the padding of the surrounding column if there is enough of it. */
  bool outside =
      p->flow == RWI_FLOW_COL && p->outer.x + p->outer.w - p->x - p->w >= SCROLLBAR_SPACE;
  int content_w = opts.content_w == RW_FIT ? s[RWI_CONTENT_W] : opts.content_w;

  choose_height(&ui->next, p, s, opts.height);
  b = rwi_open(ui, RWI_SCROLL, RWI_FLOW_COL, rwi_plain(ui));
  *RWI_PUSH(ui->ids) = scroll_id;
  b->fit_content = opts.content_w == RW_FIT;
  b->follow_end = opts.follow_end;
  b->view = b->outer;
  if (!b->fixed_h) /* as high as the content: nothing to scroll */
    return;

  b->scroll = s;
  b->definite = false;
  if (!outside && s[RWI_SCROLL_MAX] > 0)
    b->w -= rwi_min(SCROLLBAR_SPACE, b->w);
  b->view.w = b->w;
  rwi_remember(ui, &x[RWI_SCROLL_MAX], rwi_max(content_w - b->w, 0));
  x[RWI_SCROLL_POS] = rwi_clamp(x[RWI_SCROLL_POS], 0, x[RWI_SCROLL_MAX]);
  if (x[RWI_SCROLL_MAX] > 0) {
    b->w = content_w;
    b->view.h = rwi_max(b->view.h - SCROLLBAR_SPACE, 0);
  }
  b->x = b->cx = b->outer.x - x[RWI_SCROLL_POS];
  b->y = b->cy = b->bottom = b->outer.y - s[RWI_SCROLL_POS];

  ui->clip = rw_intersect(ui->clip, (rw_rect){b->outer.x, b->outer.y, b->outer.w, b->view.h});
  if (ui->inert)
    return;
  region = RWI_PUSH(ui->regions);
  region->rect = ui->clip;
  region->layer = ui->layer;
  region->state = s;
}

void rw_scroll_begin(rw_ui *ui, const char *id, int height) {
  rw_scroll_opts opts = {0};
  opts.height = height;
  rw_scroll_begin_ex(ui, id, opts);
}

static void scrollbar(rw_ui *ui, const rwi_box *b, rw_id id, int axis) {
  const rw_theme *t = &ui->theme;
  const bool sideways = axis == RWI_AXIS_X;
  int *s = b->scroll + axis * RWI_SCROLL_AXIS;
  int max = s[RWI_SCROLL_MAX], view = sideways ? b->view.w : b->view.h, length, travel, at;
  rw_rect track, thumb, grab;
  rw_interaction it;

  if (max <= 0 || view < SCROLLBAR_MIN * 2)
    return;
  length = rwi_max((int)((int64_t)view * view / (max + view)), SCROLLBAR_MIN);
  travel = view - length;
  at = (int)((int64_t)s[RWI_SCROLL_POS] * travel / max);
  track = sideways ? (rw_rect){b->view.x, b->view.y + b->view.h + 4, view, SCROLLBAR_W}
                   : (rw_rect){b->view.x + b->view.w + 4, b->view.y, SCROLLBAR_W, view};

  grab = rw_inset(track, sideways ? 0 : -4, sideways ? -4 : 0);
  it = rw_interact(ui, id, grab, RW_DRAGGABLE);
  if (it.pressed || it.held) {
    int mouse = sideways ? it.mouse_x - track.x : it.mouse_y - track.y;
    if (it.pressed)
      s[RWI_SCROLL_GRAB] = mouse >= at && mouse < at + length ? mouse - at : length / 2;
    if (it.held && rwi_clamp(mouse - s[RWI_SCROLL_GRAB], 0, travel) != at) {
      at = rwi_clamp(mouse - s[RWI_SCROLL_GRAB], 0, travel);
      rwi_remember(ui, &s[RWI_SCROLL_POS], (int)((int64_t)at * max / travel));
    }
  }
  thumb = sideways ? (rw_rect){track.x + at, track.y, length, track.h}
                   : (rw_rect){track.x, track.y + at, track.w, length};
  rw_draw_panel(ui, track, 2, t->line, 0u);
  rw_draw_panel(ui, thumb, 2,
                it.held      ? t->tone[RW_TONE_ACCENT].fg
                : it.hovered ? t->text_dim
                             : t->text_muted,
                0u);
}

void rw_scroll_end(rw_ui *ui) {
  rwi_box b = *rwi_current(ui);
  rwi_outside last = rwi_save_outside(ui); /* the scroll bars do not count as widgets */

  if (b.kind == RWI_SCROLL && b.scroll) {
    int *s = b.scroll, content_h = b.bottom - b.y, max = rwi_max(content_h - b.view.h, 0);
    rw_id id = ui->ids.at[b.saved_ids];
    bool at_end = s[RWI_SCROLL_POS] >= s[RWI_SCROLL_MAX];
    /* Some content gets higher when it is given more room, so that it needs the bar again as soon
     * as the bar is gone. Then the bar stays, until the content changes. */
    bool kept = s[RWI_SCROLL_MAX] == 1 && s[RWI_CONTENT_H] == content_h;
    if (max == 0 && b.view.w < b.outer.w && (kept || ui->late))
      max = 1;
    if (at_end && (b.follow_end || (b.guessed && s[RWI_SCROLL_MAX] > 0)))
      rwi_remember(ui, &s[RWI_SCROLL_POS], max);
    else
      rwi_remember(ui, &s[RWI_SCROLL_POS], rwi_clamp(s[RWI_SCROLL_POS] + b.shift, 0, max));
    rwi_remember(ui, &s[RWI_SCROLL_MAX], max);
    rwi_remember(ui, &s[RWI_CONTENT_H], content_h);
    if (b.fit_content)
      rwi_remember(ui, &s[RWI_CONTENT_W], b.natural_w);
    ui->clip = b.outside.clip;
    scrollbar(ui, &b, rw_child_id(id, "bar"), RWI_AXIS_Y);
    scrollbar(ui, &b, rw_child_id(id, "bar x"), RWI_AXIS_X);
  }
  rwi_close(ui, RWI_SCROLL);
  ui->last_id = last.last_id;
  ui->last_rect = last.last_rect;
  ui->last_hovered = last.last_hovered;
}

/* Innermost scroll region around the current container, or NULL. */
static rwi_box *enclosing(rw_ui *ui) {
  for (int i = ui->depth - 1; i >= 0; --i) {
    if (ui->boxes[i].scroll)
      return &ui->boxes[i];
    if (ui->boxes[i].detached)
      return NULL;
  }
  return NULL;
}

static void scroll_by(rw_ui *ui, int *axis, int delta) {
  rwi_remember(ui, &axis[RWI_SCROLL_POS],
               rwi_clamp(axis[RWI_SCROLL_POS] + delta, 0, axis[RWI_SCROLL_MAX]));
}

/* How far to scroll so that [at, at + size) lies within [from, from + view). */
static int distance(int at, int size, int from, int view) {
  if (at + size > from + view)
    from = at + size - view;
  return at < from ? at : from;
}

void rw_reveal(rw_ui *ui, rw_rect r) {
  rwi_box *b = enclosing(ui);
  int top;
  if (!b)
    return;
  top = b->view.y + b->sticky;
  scroll_by(ui, b->scroll, distance(r.y, r.h, top, rwi_max(b->view.h - b->sticky, 1)) - top);
  scroll_by(ui, b->scroll + RWI_AXIS_X * RWI_SCROLL_AXIS,
            distance(r.x, r.w, b->view.x, b->view.w) - b->view.x);
}

rw_rect rw_sticky(rw_ui *ui, int height) {
  rwi_box *b = rwi_current(ui);
  rw_rect r = rw_layout(ui, RW_FILL, height);
  if (b->kind != RWI_SCROLL)
    return r;
  if (b->scroll)
    r.y = b->view.y;
  b->sticky = height;
  return r;
}

void rw_scroll_to(rw_ui *ui, int y) {
  rwi_box *b = enclosing(ui);
  if (b)
    rwi_remember(ui, &b->scroll[RWI_SCROLL_POS], rwi_clamp(y, 0, b->scroll[RWI_SCROLL_MAX]));
}

/* ---- Rows of equal height ---- */

rw_list rw_list_begin(rw_ui *ui, int count, int row_h) {
  rwi_box *b = rwi_current(ui);
  rw_list l = {0};
  int marked;
  l.count = rwi_max(count, 0);
  l.row_h = rwi_max(row_h, 1);
  l.top = b->cy;
  l.base = b->count;
  l.options = rwi_options_so_far(ui);
  marked = rwi_row_to_reveal(ui, l.count);
  if (marked >= 0)
    rw_reveal(ui, (rw_rect){ui->clip.x, l.top + marked * l.row_h, 1, l.row_h});
  l.index = rwi_clamp((ui->clip.y - l.top) / l.row_h, 0, l.count) - 1;
  l.last = rwi_clamp((ui->clip.y + ui->clip.h - l.top) / l.row_h, -1, l.count - 1);
  return l;
}

bool rw_list_next(rw_ui *ui, rw_list *l) {
  rwi_box *b = rwi_current(ui);
  if (l->open)
    rw_pop_id(ui);
  l->open = l->index < l->last;
  if (l->open) {
    ++l->index;
    b->cy = l->top + l->index * l->row_h;
    rwi_options_skip_to(ui, l->options + l->index);
    rw_push_id_int(ui, l->index);
  } else {
    b->cy = l->top + l->count * l->row_h;
    rwi_options_skip_to(ui, l->options + l->count);
    b->count = l->base + l->count;
    b->bottom = rwi_max(b->bottom, b->cy - b->gap);
  }
  return l->open;
}

/* ---- Parts of any height ---- */

bool rw_lazy_begin(rw_ui *ui, int estimate) {
  rwi_box *p = rwi_current(ui), *b;
  rw_id id = rwi_box_id(ui, RWI_LAZY);
  const int *prev = rwi_box_state(ui, id);
  int h = prev[RWI_HEIGHT] > 0 ? prev[RWI_HEIGHT] : rwi_max(estimate, 1);

  if (p->flow == RWI_FLOW_COL && !ui->next.anchored &&
      (p->cy + h < ui->clip.y - LAZY_MARGIN || p->cy > ui->clip.y + ui->clip.h + LAZY_MARGIN)) {
    rwi_skip(ui, h);
    return false;
  }
  b = rwi_open_id(ui, RWI_LAZY, RWI_FLOW_COL, id, rwi_plain(ui));
  b->estimate = prev[RWI_HEIGHT] > 0 ? 0 : h;
  return true;
}

void rw_lazy_end(rw_ui *ui) {
  const rwi_box *b = rwi_current(ui);
  const int *prev = b->prev;
  int estimate = b->kind == RWI_LAZY ? b->estimate : 0, top = b->outer.y;
  rwi_close(ui, RWI_LAZY);
  if (estimate) {
    rwi_box *scroll = enclosing(ui);
    if (scroll) {
      scroll->guessed = true;
      /* Coming from below, what is visible must not jump because the estimate was wrong. */
      if (top < ui->clip.y && scroll->scroll[RWI_SCROLL_POS] > 0)
        scroll->shift += prev[RWI_HEIGHT] - estimate;
    }
  }
}
