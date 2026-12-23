/* Lists whose items can be dragged into another order. */
#include "common.h"

#include <stdio.h>

#define SHIFT_MS 130
#define SETTLE_MS 150

/* Kept for the list. */
enum {
  ST_DRAGGED, /* index + 1 while it is being dragged */
  ST_AT,      /* where it was last */
  ST_GAP,     /* between two items */
  ST_SETTLES, /* index + 1 of what was let go and moves from ST_AT into its place */
  ST_BACK     /* the others are on their way as well: nothing has been moved */
};

/* Kept for each place in it, along the list, without what an animation adds. */
enum { ROW_AT, ROW_LENGTH };

static int nearest(float v) { return (int)(v < 0.0f ? v - 0.5f : v + 0.5f); }

rw_sort rw_sort_begin(rw_ui *ui, const char *label, int count) {
  rw_sort s = {0};
  rw_drop drop;
  int *st;

  s.id = rw_child_id(rw_make_id(ui, label), "sort");
  s.index = -1;
  s.count = count;
  s.sideways = rw_in_row(ui);
  (void)snprintf(s.type, sizeof(s.type), "sort %08x", (unsigned)s.id);
  rw_push_id(ui, label);

  st = rw_state(ui, s.id);
  drop = rw_drop_anywhere(ui, s.type);
  s.from = drop.data ? *(const int *)drop.data : count;
  s.to = s.from;
  s.dragging = s.from < count;
  s.dropped = s.dragging && drop.dropped;
  s.at = s.sideways ? drop.dragged.x : drop.dragged.y;
  s.length = s.sideways ? drop.dragged.w : drop.dragged.h;
  s.breadth = s.sideways ? drop.dragged.h : drop.dragged.w;
  if (s.dragging) {
    st[ST_DRAGGED] = s.from + 1;
    st[ST_AT] = s.at;
    st[ST_SETTLES] = 0;
  } else if (st[ST_DRAGGED]) { /* the user has thought better of it */
    st[ST_SETTLES] = st[ST_DRAGGED];
    st[ST_BACK] = true;
    st[ST_DRAGGED] = 0;
  }
  return s;
}

/* How far an item has to move to make room for the dragged one. */
static int make_room(rw_sort *s, const int *row, int gap) {
  int middle = row[ROW_AT] + row[ROW_LENGTH] / 2;
  if (s->index < s->from && s->at < middle) {
    s->to = rwi_mini(s->to, s->index);
    return s->length + gap;
  }
  if (s->index > s->from && s->at + s->length > middle) {
    s->to = s->index;
    return -(s->length + gap);
  }
  return 0;
}

static int shift_of(rw_ui *ui, rw_sort *s, const int *row) {
  int *st = rw_state(ui, s->id);
  if (s->dragging)
    return nearest(rw_animate(ui, s->row, (float)make_room(s, row, st[ST_GAP]), SHIFT_MS));
  if (st[ST_SETTLES] == s->index + 1) {
    rw_motion m = {0};
    int left;
    m.ms = SETTLE_MS;
    left = nearest(
        rw_animate_ex(ui, rw_child_id(s->id, "settle"), (float)(st[ST_AT] - row[ROW_AT]), 0.0f, m));
    s->settled = left == 0;
    return left;
  }
  return st[ST_SETTLES] && st[ST_BACK] ? nearest(rw_animate(ui, s->row, 0.0f, SHIFT_MS)) : 0;
}

/* The item has been built. */
static void finish(rw_ui *ui, rw_sort *s) {
  int *st = rw_state(ui, s->id), *row = rw_state(ui, s->row), at, length;
  rw_rect r;
  if (s->floating)
    rw_dragged_end(ui);
  r = rw_item_rect(ui);
  at = (s->sideways ? r.x : r.y) - s->shift;
  length = s->sideways ? r.w : r.h;
  if ((row[ROW_AT] != at || row[ROW_LENGTH] != length) && (s->dragging || st[ST_SETTLES]))
    rw_again(ui);
  row[ROW_AT] = at;
  row[ROW_LENGTH] = length;
  if (s->index > 0)
    st[ST_GAP] = at - s->end;
  s->end = at + length;
  (void)rw_drag_source(ui, s->type, &s->index, sizeof(s->index));
  rw_pop_id(ui);
  s->open = s->floating = false;
}

bool rw_sort_next(rw_ui *ui, rw_sort *s) {
  if (s->open)
    finish(ui, s);
  if (s->index + 1 >= s->count)
    return false;
  ++s->index;
  s->open = true;
  rw_push_id_int(ui, s->index);
  s->row = rw_child_id(rw_make_id(ui, "row"), "sort");
  s->shift = 0;
  if (s->dragging && s->index == s->from && !s->dropped) {
    /* Its place stays empty while it is shown at the pointer. */
    if (s->sideways)
      rw_layout(ui, s->length, s->breadth);
    else
      rw_layout(ui, s->breadth, s->length);
    s->floating = rw_dragged_begin(ui, s->type) != NULL;
  } else {
    s->shift = shift_of(ui, s, rw_state(ui, s->row));
    rw_offset(ui, s->sideways ? s->shift : 0, s->sideways ? 0 : s->shift);
  }
  return true;
}

bool rw_sort_end(rw_ui *ui, rw_sort *s) {
  int *st = rw_state(ui, s->id);
  if (s->open)
    finish(ui, s);
  rw_pop_id(ui);
  if (s->dropped) {
    st[ST_DRAGGED] = 0;
    st[ST_SETTLES] = s->to + 1;
    st[ST_BACK] = s->to == s->from;
  } else if (s->settled) {
    st[ST_SETTLES] = 0;
  }
  return s->dropped && s->to != s->from;
}

void rw_sort_apply(const rw_sort *s, void *array, size_t element) {
  char *bytes = array;
  const int step = s->to < s->from ? -1 : 1;
  for (int i = s->from; i != s->to; i += step) { /* swaps it with its neighbour until it is there */
    char *a = bytes + (size_t)i * element, *b = bytes + (size_t)(i + step) * element;
    for (size_t k = 0u; k < element; ++k) {
      char kept = a[k];
      a[k] = b[k];
      b[k] = kept;
    }
  }
}
