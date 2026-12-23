/* Input methods: text that is still being composed, and what they may know about a text field. */
#include "internal.h"

#include <stdlib.h>
#include <string.h>

/* Bytes given to input methods before and after the text cursor, and of a selection. */
#define CONTEXT 1000

static bool is_continuation(char c) { return ((unsigned char)c & 0xc0u) == 0x80u; }

/* ---- Composition ---- */

static bool set_composition(rw_ui *ui, char *text, int cursor) {
  bool changed = strcmp(text ? text : "", ui->composition ? ui->composition : "") != 0 ||
                 (text && cursor != ui->composition_cursor);
  free(ui->composition);
  ui->composition = text;
  ui->composition_cursor = cursor;
  return changed;
}

bool rwi_compose(rw_ui *ui, rwi_event *e) {
  char *text = e->long_text;
  int len = text ? (int)strlen(text) : 0, cursor = rwi_min(e->x, len);
  if (!(ui->focus_flags & RW_TEXT_INPUT))
    return false; /* the event is freed with its text */
  while (cursor > 0 && is_continuation(text[cursor]))
    --cursor;
  e->long_text = NULL;
  return set_composition(ui, text, cursor);
}

bool rwi_drop_composition(rw_ui *ui) { return set_composition(ui, NULL, 0); }

void rwi_new_text_session(rw_ui *ui) {
  rwi_drop_composition(ui);
  ui->text_session = 0u;
  if (ui->focus_flags & RW_TEXT_INPUT) {
    ui->text_sessions = ui->text_sessions == UINT32_MAX ? 1u : ui->text_sessions + 1u;
    ui->text_session = ui->text_sessions;
  }
}

const char *rw_get_composition(const rw_ui *ui, int *cursor) {
  if (cursor)
    *cursor = ui->composition ? ui->composition_cursor : -1;
  return ui->composition ? ui->composition : "";
}

/* ---- Text around the cursor ---- */

static int clip_to_char(const char *text, int len, int pos) {
  pos = rwi_clamp(pos, 0, len);
  while (pos > 0 && pos < len && is_continuation(text[pos]))
    --pos;
  return pos;
}

void rw_set_surrounding(rw_ui *ui, const char *text, size_t len, int caret, int anchor) {
  int n = (int)len, from, to;
  caret = clip_to_char(text, n, caret);
  anchor = clip_to_char(text, n, anchor);
  from = clip_to_char(text, n, rwi_min(caret, rwi_max(anchor, caret - CONTEXT)) - CONTEXT);
  to = clip_to_char(text, n, rwi_max(caret, rwi_min(anchor, caret + CONTEXT)) + CONTEXT);
  ui->around.count = 0;
  RWI_RESERVE(ui->around, to - from + 1);
  memcpy(ui->around.at, text + from, (size_t)(to - from));
  ui->around.at[to - from] = '\0';
  ui->around.count = to - from;
  ui->around_caret = caret - from;
  ui->around_anchor = rwi_clamp(anchor, from, to) - from;
}

const char *rw_ui_get_surrounding(const rw_ui *ui, int *caret, int *anchor) {
  *caret = ui->around.count ? ui->around_caret : 0;
  *anchor = ui->around.count ? ui->around_anchor : 0;
  return ui->around.count ? ui->around.at : "";
}

bool rw_take_erase(rw_ui *ui, int *before, int *after) {
  *before = ui->in.erase_before;
  *after = ui->in.erase_after;
  if (*before <= 0 && *after <= 0)
    return false;
  ui->in.erase_before = ui->in.erase_after = 0;
  ui->again = true;
  return true;
}

bool rw_take_select(rw_ui *ui, int *anchor, int *caret) {
  if (!ui->in.select)
    return false;
  *anchor = ui->in.select_anchor;
  *caret = ui->in.select_caret;
  ui->in.select = false;
  ui->again = true;
  return true;
}

/* ---- For the window ---- */

uint32_t rw_ui_text_session(const rw_ui *ui) { return ui->text_session; }

unsigned rw_ui_text_flags(const rw_ui *ui) {
  const unsigned about_text = RW_TEXT_INPUT | RW_TEXT_LINES | RW_TEXT_SECRET;
  return (ui->focus_flags & RW_TEXT_INPUT) ? ui->focus_flags & about_text : 0u;
}

bool rw_ui_wants_text(const rw_ui *ui) { return ui->text_session != 0u; }
