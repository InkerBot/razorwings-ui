/* The single-line editor inside of other fields. */
#ifndef RWI_WIDGETS_INPUT_H
#define RWI_WIDGETS_INPUT_H

#include "common.h"

typedef struct rwi_line {
  rw_id id;
  rw_rect frame;
  int left, right; /* parts of it that are used for something else */
  const char *placeholder;
  bool password, read_only, wrong;
} rwi_line;

/* Draws the frame and the text, and edits it. True if the user has changed it. */
bool rwi_line_edit(rw_ui *ui, const rwi_line *line, char *buf, size_t cap);
/* Selects all of the text, or puts the text cursor at its end. */
void rwi_line_select(rw_ui *ui, rw_id id, const char *text, bool all);

#endif /* RWI_WIDGETS_INPUT_H */
