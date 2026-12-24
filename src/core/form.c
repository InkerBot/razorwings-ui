/* Forms: which fields are not filled in correctly, and when to say so. */
#include "internal.h"

/* What a form remembers: whether all errors are shown, and about the current pass, how many there
 * have been and the first field that has one. */
enum { FORM_SHOWS, FORM_ERRORS, FORM_FIRST };
/* What a field remembers. */
enum { FIELD_NEW, FIELD_ENTERED, FIELD_LEFT };

void rw_form_begin(rw_ui *ui, const char *id) {
  int *s;
  ui->form = rw_child_id(rw_make_id(ui, id), "form");
  s = rw_state(ui, ui->form);
  s[FORM_ERRORS] = s[FORM_FIRST] = 0;
}

void rw_form_end(rw_ui *ui) { ui->form = 0u; }

void rw_check(rw_ui *ui, bool ok, const char *message) {
  if (!ok && !ui->next_error)
    ui->next_error = message;
}

const char *rw_take_error(rw_ui *ui, rw_id field) {
  const char *error = ui->next_error;
  int *visited = rw_state(ui, rw_child_id(field, "visited"));
  int *form = ui->form ? rw_state(ui, ui->form) : NULL;
  ui->next_error = NULL;
  if (ui->focus == field)
    visited[0] = visited[0] == FIELD_NEW ? FIELD_ENTERED : visited[0];
  else if (visited[0] == FIELD_ENTERED)
    visited[0] = FIELD_LEFT;
  if (!error || ui->disabled)
    return NULL;
  if (form && form[FORM_ERRORS]++ == 0)
    form[FORM_FIRST] = (int)field;
  return visited[0] == FIELD_LEFT || (form && form[FORM_SHOWS]) ? error : NULL;
}

bool rw_form_valid(rw_ui *ui) {
  int *form;
  if (!ui->form) {
    rwi_misuse("rw_form_valid outside of a form");
    return true;
  }
  form = rw_state(ui, ui->form);
  rwi_remember(ui, &form[FORM_SHOWS], form[FORM_ERRORS] > 0);
  if (form[FORM_ERRORS] > 0)
    rw_focus(ui, (rw_id)form[FORM_FIRST]);
  return form[FORM_ERRORS] == 0;
}

void rw_form_reset(rw_ui *ui) {
  if (ui->form)
    rwi_remember(ui, &rw_state(ui, ui->form)[FORM_SHOWS], 0);
}
