/* RazorWings-UI: dragging things from one place to another.
 *
 * Say what can be picked up and where it can be put, right after the widget or container that is
 * meant, or at the beginning of a container:
 *
 *   rw_item(ui, files[i].name, NULL, 0, false);
 *   rw_drag_source(ui, "file", &i, sizeof(i));
 *   ...
 *   RW_CARD(ui) {
 *     rw_drop drop = rw_drop_target(ui, "file");
 *     rw_text(ui, drop.over ? "Let go!" : "Trash");
 *     if (drop.dropped) delete_file(*(const int *)drop.data);
 *   }
 *
 * The mouse picks things up as soon as it moves, a finger after resting for a moment: otherwise it
 * scrolls. Escape cancels. Near the edge of a scroll region, that region scrolls. */
#ifndef RAZORWINGS_DRAG_H
#define RAZORWINGS_DRAG_H

#include <razorwings/component.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Makes it possible to pick up the widget or container. `type` is any name that sources and targets
 * agree on. The data is copied when dragging begins. Returns true while it is being dragged. When
 * the order of things can change, scope them with rw_push_id. */
bool rw_drag_source(rw_ui *ui, const char *type, const void *data, size_t size);

typedef struct rw_drop {
  bool over;        /* it would be put here */
  bool dropped;     /* now, once */
  rw_rect rect;     /* this target */
  rw_rect dragged;  /* where the dragged thing is; without a size if it is from another program */
  const void *data; /* aligned for any type; NULL if nothing suitable is being dragged */
  size_t size;
} rw_drop;
/* Lets things of this type be put onto the widget or container. If there are several below the
 * pointer, the innermost one gets it. */
rw_drop rw_drop_target(rw_ui *ui, const char *type);
/* The same, but takes everything that no other target takes, wherever it is let go. */
rw_drop rw_drop_anywhere(rw_ui *ui, const char *type);

/* The data while something of this type is being dragged, or NULL: to show where it can go. */
const void *rw_dragged(const rw_ui *ui, const char *type);
/* What is shown at the pointer. Build it anywhere in the view and call the end function only if
 * this did not return NULL; it is as wide as the source unless you call rw_width before. Without
 * it, a plain frame is shown.
 *   const int *i = rw_dragged_begin(ui, "file");
 *   if (i) { rw_badge(ui, RW_TONE_ACCENT, files[*i].name); rw_dragged_end(ui); }  */
const void *rw_dragged_begin(rw_ui *ui, const char *type);
void rw_dragged_end(rw_ui *ui);

/* ---- From other programs: files and text are dropped like any other thing ---- */
#define RW_DRAG_FILES "files" /* UTF-8 paths, see rw_drop_file */
#define RW_DRAG_TEXT "text"   /* UTF-8, terminated with 0 */
/* While they are over the window, `data` is still empty. The dropped files, one after the other:
 *   for (const char *f = NULL; (f = rw_drop_file(&drop, f)) != NULL;) open_file(f);  */
const char *rw_drop_file(const rw_drop *drop, const char *previous);

/* ---- Lists in an order of the user's choice ----
 *
 *   rw_sort sort = rw_sort_begin(ui, "tasks", count);
 *   while (rw_sort_next(ui, &sort)) rw_item(ui, tasks[sort.index].name, NULL, 0, false);
 *   if (rw_sort_end(ui, &sort)) rw_sort_apply(&sort, tasks, sizeof(tasks[0]));
 *
 * In a column or a row. Each index gets exactly one widget or container. */
typedef struct rw_sort {
  int index;
  int from, to; /* when rw_sort_end returned true */
  /* private */
  int count, at, length, breadth, shift, end;
  bool sideways, dragging, dropped, open, floating, settled;
  rw_id id, row;
  char type[24];
} rw_sort;
rw_sort rw_sort_begin(rw_ui *ui, const char *id, int count);
bool rw_sort_next(rw_ui *ui, rw_sort *sort);
/* True if the user has moved something: put the item at `from` to where it has the index `to`. */
bool rw_sort_end(rw_ui *ui, rw_sort *sort);
/* Does that to an array. */
void rw_sort_apply(const rw_sort *sort, void *array, size_t element);

#ifdef __cplusplus
}
#endif

#endif /* RAZORWINGS_DRAG_H */
