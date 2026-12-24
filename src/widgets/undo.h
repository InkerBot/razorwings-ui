/* What has been changed in a text field, to take it back: a log of a fixed size, which forgets the
 * oldest changes first. */
#ifndef RWI_UNDO_H
#define RWI_UNDO_H

#include "edit.h"

#include <stdint.h>

typedef struct rwi_undo {
  int room;     /* for the log */
  int used, at; /* all records, and those that have not been taken back */
  int group;    /* changes of the same group are taken back together */
  int lost;     /* group that was too large to be kept, or 0 */
  int kind, last_kind, last_caret;
  bool checked; /* the text is still the one that the log is about */
  bool started; /* the group for the next change has been chosen */
  int len;
  uint64_t hash; /* of the text after the last change */
  int32_t log[]; /* see undo.c */
} rwi_undo;

/* Changes of the same kind that follow each other form a group, except for RWI_EDIT_OTHER. */
enum { RWI_EDIT_OTHER, RWI_EDIT_TYPE, RWI_EDIT_BACKSPACE, RWI_EDIT_DELETE };

/* `block` has `size` bytes, which are zero at first. Called once before the changes of a pass. */
rwi_undo *rwi_undo_open(void *block, size_t size);
/* What the next change is. `typed` is the text to be inserted, or "". */
void rwi_undo_next(rwi_undo *u, int kind, const char *typed);
/* Called when the changes of a pass have been made. */
void rwi_undo_close(rwi_undo *u, const rwi_edit *e);
/* Takes back the last group of changes, or makes them again. False if there is none. */
bool rwi_undo_step(rwi_undo *u, rwi_edit *e, bool redo);

/* For edit.c: before anything is changed, and about each change. */
void rwi_undo_check(rwi_undo *u, const rwi_edit *e);
void rwi_undo_note(rwi_undo *u, const rwi_edit *e, bool inserted, int pos, int len);

#endif /* RWI_UNDO_H */
