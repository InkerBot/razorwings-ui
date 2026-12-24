/* Text editing on a caller-owned buffer: no UI, positions are byte offsets. */
#ifndef RWI_EDIT_H
#define RWI_EDIT_H

#include <stdbool.h>
#include <stddef.h>

typedef struct rwi_edit {
  char *text; /* NUL-terminated */
  int cap;    /* including the NUL */
  int len;
  int caret, anchor;     /* the selection lies between them */
  struct rwi_undo *undo; /* hears about every change, can be NULL */
} rwi_edit;

/* Wraps `text`; caret and anchor are moved to valid positions if necessary. */
rwi_edit rwi_edit_make(char *text, size_t cap, int caret, int anchor);

/* Previous or next character, or word, boundary. Characters that only affect their neighbour
 * belong to it. */
int rwi_edit_prev(const rwi_edit *e, int pos, bool word);
int rwi_edit_next(const rwi_edit *e, int pos, bool word);

/* Selection as an ordered range. */
void rwi_edit_range(const rwi_edit *e, int *from, int *to);

void rwi_edit_move(rwi_edit *e, int pos, bool select);
void rwi_edit_select_word(rwi_edit *e, int pos);

/* All return whether the text changed. Insert replaces the selection and drops what does not fit;
 * without `multiline`, line breaks become spaces. */
bool rwi_edit_insert(rwi_edit *e, const char *s, bool multiline);
bool rwi_edit_erase(rwi_edit *e, int from, int to);
bool rwi_edit_erase_selection(rwi_edit *e);
/* Deletes bytes before and after the selection, which stays. */
void rwi_edit_select(rwi_edit *e, int anchor, int caret); /* within characters is fine */
bool rwi_edit_erase_around(rwi_edit *e, int before, int after);

#endif /* RWI_EDIT_H */
