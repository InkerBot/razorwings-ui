/* Single-line text fields and the multi-line editor. */
#include "input.h"
#include "edit.h"
#include "undo.h"

#include <stdlib.h>
#include <string.h>

#define PAD 8
#define BLINK_MS 530
/* For taking back changes. */
#define UNDO_LINE 4096
#define UNDO_LINES 65536

/* Persistent state of a field: selection, horizontal scroll, time of the last caret movement. */
enum { ST_CARET, ST_ANCHOR, ST_OFFSET, ST_ACTIVE_AT, ST_MODE, ST_COMPOSED };
/* ST_MODE. After a double click the pointer does not change the selection until released. */
enum { MODE_IDLE, MODE_EDITING, MODE_WORD_SELECTED };

typedef struct field {
  rw_ui *ui;
  rw_id id;
  rwi_edit e;
  int *st;
  rw_rect area; /* text origin and visible size */
  bool multiline, password, read_only;
  const char *composition; /* of an input method, "" if none */
  int composition_cursor;

  /* What is shown differs from what is edited while composing, and for passwords. */
  const rw_text_layout *t;
  int caret, anchor, composed, composed_end; /* positions in it */
} field;

/* ---- What is shown ---- */

/* How many characters there are before a position. */
static int count_chars(const char *text, int len, int pos) {
  int n = 0;
  for (int i = 0; i < pos; i = rw_char_next(text, len, i))
    ++n;
  return n;
}

static void show(field *f) {
  int inserted = (int)strlen(f->composition), len = f->e.len + inserted;
  bool copied = inserted > 0 || f->password;
  char *copy = copied ? malloc((size_t)len + 1u) : NULL; /* the layout makes its own */
  if (copied && !copy)
    abort(); /* like the rest of the library */
  f->caret = f->e.caret;
  f->anchor = f->e.anchor;
  f->composed = f->composed_end = f->caret;
  if (copy) {
    memcpy(copy, f->e.text, (size_t)f->caret);
    memcpy(copy + f->caret, f->composition, (size_t)inserted);
    memcpy(copy + f->caret + inserted, f->e.text + f->caret, (size_t)(f->e.len - f->caret));
    copy[len] = '\0';
  }
  if (inserted > 0) {
    f->composed_end += inserted;
    f->caret += f->composition_cursor >= 0 ? f->composition_cursor : inserted;
    f->anchor = f->caret;
  }
  if (f->password) {
    int *const positions[] = {&f->caret, &f->anchor, &f->composed, &f->composed_end};
    for (int i = 0; i < 4; ++i)
      *positions[i] = count_chars(copy, len, *positions[i]);
    len = count_chars(copy, len, len);
    memset(copy, '*', (size_t)len);
  }
  f->t = rw_layout_text(f->ui, f->id, copy ? copy : f->e.text, (size_t)len,
                        (rw_text_opts){.w = f->multiline ? f->area.w : RW_ONE_LINE});
  free(copy);
}

/* From a position in what is shown to one in what is edited. */
static int edited(const field *f, int pos) {
  int real = 0;
  pos -= rwi_clampi(pos - f->composed, 0, f->composed_end - f->composed);
  if (!f->password)
    return pos;
  while (pos-- > 0)
    real = rwi_edit_next(&f->e, real, false);
  return real;
}

/* A single line of Arabic or Hebrew stands on the right. */
static int first_offset(const field *f) {
  const bool rtl = !f->multiline && f->t->row_count > 0 && f->t->rows[0].rtl;
  return rtl ? f->t->w + 2 - f->area.w : 0;
}

/* The place `lines` below the text cursor. */
static int vertically(const field *f, int lines) {
  rw_rect caret = rw_text_caret(f->t, f->caret);
  return edited(f, rw_text_at(f->t, caret.x, caret.y + lines * f->t->line_h));
}

/* ---- Editing ---- */

/* Takes the key with any combination of Shift and Ctrl. */
static bool take(rw_ui *ui, int key, bool *shift, bool *word) {
  unsigned mods = rw_mods(ui);
  if ((mods & RW_MOD_ALT) || !rw_take_key(ui, mods, key))
    return false;
  *shift = (mods & RW_MOD_SHIFT) != 0u;
  *word = (mods & RW_MOD_CTRL) != 0u;
  return true;
}

static void select_all(rwi_edit *e) {
  e->anchor = 0;
  e->caret = e->len;
}

static void copy_selection(field *f) {
  int from, to;
  char *text;
  rwi_edit_range(&f->e, &from, &to);
  if (from == to || f->password)
    return;
  text = malloc((size_t)(to - from) + 1u);
  if (!text)
    return;
  memcpy(text, f->e.text + from, (size_t)(to - from));
  text[to - from] = '\0';
  rw_copy(f->ui, text);
  free(text);
}

static void navigate(field *f) {
  rw_ui *ui = f->ui;
  rwi_edit *e = &f->e;
  const rw_text_row *row = &f->t->rows[rw_text_row_of(f->t, f->caret)];
  bool shift, word;
  const int back = row->rtl ? RW_KEY_RIGHT : RW_KEY_LEFT;
  const int forth = row->rtl ? RW_KEY_LEFT : RW_KEY_RIGHT;
  int from, to;

  rwi_edit_range(e, &from, &to);
  if (rw_take_select(ui, &from, &to))
    rwi_edit_select(e, e->caret + from, e->caret + to);
  else if (take(ui, back, &shift, &word))
    rwi_edit_move(e, !shift && !word && from != to ? from : rwi_edit_prev(e, e->caret, word),
                  shift);
  else if (take(ui, forth, &shift, &word))
    rwi_edit_move(e, !shift && !word && from != to ? to : rwi_edit_next(e, e->caret, word), shift);
  else if (take(ui, RW_KEY_HOME, &shift, &word))
    rwi_edit_move(e, word ? 0 : edited(f, row->start), shift);
  else if (take(ui, RW_KEY_END, &shift, &word))
    rwi_edit_move(e, word ? e->len : edited(f, row->end), shift);
  else if (f->multiline && take(ui, RW_KEY_UP, &shift, &word))
    rwi_edit_move(e, vertically(f, -1), shift);
  else if (f->multiline && take(ui, RW_KEY_DOWN, &shift, &word))
    rwi_edit_move(e, vertically(f, 1), shift);
  else if (rw_take_key(ui, RW_MOD_CTRL, 'A'))
    select_all(e);
  else if (rw_take_key(ui, RW_MOD_CTRL, 'C'))
    copy_selection(f);
}

static bool erase_by_key(field *f, bool forward, bool word) {
  rwi_edit *e = &f->e;
  const bool selection = e->caret != e->anchor;
  rwi_undo_next(e->undo,
                selection || word ? RWI_EDIT_OTHER
                : forward         ? RWI_EDIT_DELETE
                                  : RWI_EDIT_BACKSPACE,
                "");
  if (selection)
    return rwi_edit_erase_selection(e);
  return forward ? rwi_edit_erase(e, e->caret, rwi_edit_next(e, e->caret, word))
                 : rwi_edit_erase(e, rwi_edit_prev(e, e->caret, word), e->caret);
}

static bool modify(field *f) {
  rw_ui *ui = f->ui;
  rwi_edit *e = &f->e;
  const char *typed = rw_take_text(ui);
  bool shift, word, changed;
  int before, after;

  rwi_undo_next(e->undo, RWI_EDIT_TYPE, typed);
  changed = rwi_edit_insert(e, typed, false);
  if (f->composition[0]) /* it takes the place of the selection */
    changed = rwi_edit_erase_selection(e) || changed;
  if (rw_take_erase(ui, &before, &after))
    return rwi_edit_erase_around(e, before, after) || changed;
  if (rw_take_key(ui, RW_MOD_CTRL, 'Z'))
    return rwi_undo_step(e->undo, e, false) || changed;
  if (rw_take_key(ui, RW_MOD_CTRL | RW_MOD_SHIFT, 'Z') || rw_take_key(ui, RW_MOD_CTRL, 'Y'))
    return rwi_undo_step(e->undo, e, true) || changed;
  if (take(ui, RW_KEY_BACKSPACE, &shift, &word))
    return erase_by_key(f, false, word) || changed;
  if (take(ui, RW_KEY_DELETE, &shift, &word))
    return erase_by_key(f, true, word) || changed;

  if (f->multiline && rw_take_key(ui, 0u, RW_KEY_ENTER)) {
    rwi_undo_next(e->undo, RWI_EDIT_OTHER, "");
    return rwi_edit_insert(e, "\n", true) || changed;
  }
  if (rw_take_key(ui, RW_MOD_CTRL, 'V')) {
    rwi_undo_next(e->undo, RWI_EDIT_OTHER, "");
    return rwi_edit_insert(e, rw_paste(ui), f->multiline) || changed;
  }
  if (rw_take_key(ui, RW_MOD_CTRL, 'X')) {
    copy_selection(f);
    rwi_undo_next(e->undo, RWI_EDIT_OTHER, "");
    return (!f->password && rwi_edit_erase_selection(e)) || changed;
  }
  return changed;
}

/* So that changes can be taken back. What had been typed as a password is not kept around. */
static rwi_undo *open_undo(field *f) {
  const size_t size = f->password ? sizeof(rwi_undo) : f->multiline ? UNDO_LINES : UNDO_LINE;
  return rwi_undo_open(rw_state_data(f->ui, f->id, size), size);
}

static void point(field *f, rw_interaction it) {
  int pos;
  if (!it.held) {
    f->st[ST_MODE] = MODE_EDITING;
    return;
  }
  pos = edited(f, rw_text_at(f->t, it.mouse_x - f->area.x + f->st[ST_OFFSET],
                             f->multiline ? it.mouse_y - f->area.y : 0));
  if (it.pressed)
    f->st[ST_MODE] = it.click_count >= 2 ? MODE_WORD_SELECTED : MODE_EDITING;
  if (it.click_count == 2)
    rwi_edit_select_word(&f->e, pos);
  else if (it.click_count > 2)
    select_all(&f->e);
  else if (f->st[ST_MODE] == MODE_EDITING)
    rwi_edit_move(&f->e, pos, !it.pressed);
}

/* ---- One pass ---- */

static void draw(field *f, rw_rect hit, bool focused, bool caret_on, const char *placeholder) {
  const rw_theme *t = rw_get_theme(f->ui);
  const rw_swatch *accent = &t->tone[RW_TONE_ACCENT];
  int x = f->area.x - f->st[ST_OFFSET], y = f->area.y;

  if (f->t->len == 0 && placeholder && !focused)
    rw_draw_text_fit(f->ui, f->area.x, y, f->area.w, t->text_muted, placeholder,
                     strlen(placeholder));
  /* A single line is only cut off at the sides: accents may reach above the field. */
  rw_clip_push(f->ui,
               f->multiline ? hit : (rw_rect){f->area.x - 1, hit.y - 4, f->area.w + 2, hit.h + 8});
  if (focused)
    rw_draw_text_range(f->ui, x, y, accent->bg, f->t, rwi_mini(f->caret, f->anchor),
                       rwi_maxi(f->caret, f->anchor), false);
  rw_draw_text_layout(f->ui, x, y, t->text, f->t);
  rw_draw_text_range(f->ui, x, y, accent->fg, f->t, f->composed, f->composed_end, true);
  if (focused && !f->read_only) {
    rw_rect caret = rw_text_caret(f->t, f->caret);
    caret.x += x;
    caret.y += y;
    rw_set_caret(f->ui, caret);
    if (caret_on && (!f->composition[0] || f->composition_cursor >= 0))
      rw_draw_rect(f->ui, caret, accent->fg);
  }
  rw_clip_pop(f->ui);
}

/* Handles input and draws the text into f->area. `hit` reacts to the mouse. */
static bool run_field(field *f, rw_rect hit, const char *placeholder) {
  rw_ui *ui = f->ui;
  int *st = f->st;
  unsigned about_text = (f->read_only ? 0u : RW_TEXT_INPUT) | (f->multiline ? RW_TEXT_LINES : 0u) |
                        (f->password ? RW_TEXT_SECRET : 0u);
  rw_interaction it = rw_interact(ui, f->id, hit, RW_FOCUSABLE | RW_DRAGGABLE | about_text);
  bool changed = false, caret_on = true, entered = st[ST_MODE] == MODE_IDLE;
  int before_caret = f->e.caret, before_anchor = f->e.anchor;
  int composed =
      f->composition[0] ? (int)rw_child_id((rw_id)(f->composition_cursor + 2), f->composition) : 0;

  if (it.hovered)
    rw_set_cursor(ui, RW_CURSOR_TEXT);
  if (it.focused) {
    if (entered && it.focus_ring)
      select_all(&f->e); /* reached with Tab */
    point(f, it);
    if (!f->read_only) {
      f->e.undo = open_undo(f);
      changed = modify(f);
      if (changed) {
        rwi_undo_close(f->e.undo, &f->e);
        show(f);
      }
    }
    navigate(f);
    if (changed || f->e.caret != before_caret || f->e.anchor != before_anchor)
      show(f);
  }
  if (it.focused) {
    unsigned idle;
    if (changed || entered || f->e.caret != before_caret || f->e.anchor != before_anchor ||
        composed != st[ST_COMPOSED]) {
      rw_rect caret = rw_text_caret(f->t, f->caret);
      st[ST_ACTIVE_AT] = (int)(unsigned)rw_time_ms(ui);
      if (f->multiline)
        rw_reveal(ui, (rw_rect){f->area.x, f->area.y + caret.y - 4, 1, f->t->line_h + 4});
      else
        st[ST_OFFSET] = f->t->w + 2 <= f->area.w
                            ? first_offset(f)
                            : rwi_clampi(rwi_clampi(st[ST_OFFSET], 0, f->t->w + 2 - f->area.w),
                                         caret.x + 2 - f->area.w, caret.x);
      rw_again(ui);
    }
    idle = (unsigned)rw_time_ms(ui) - (unsigned)st[ST_ACTIVE_AT];
    caret_on = idle / BLINK_MS % 2u == 0u;
    rw_wake_after(ui, BLINK_MS - (int)(idle % BLINK_MS));
  } else {
    st[ST_MODE] = MODE_IDLE;
    st[ST_OFFSET] = first_offset(f);
  }
  st[ST_CARET] = f->e.caret;
  st[ST_ANCHOR] = f->e.anchor;
  st[ST_COMPOSED] = composed;
  if (it.focused && !f->read_only && !f->password)
    rw_set_surrounding(ui, f->e.text, (size_t)f->e.len, f->e.caret, f->e.anchor);
  draw(f, hit, it.focused, caret_on, placeholder);
  if (changed)
    rw_again(ui);
  return changed;
}

/* ---- Public ---- */

static field make_field(rw_ui *ui, rw_id id, char *buf, size_t cap, bool read_only) {
  field f = {0};
  f.ui = ui;
  f.id = id;
  f.st = rw_state(ui, id);
  f.e = rwi_edit_make(buf, cap, f.st[ST_CARET], f.st[ST_ANCHOR]);
  f.read_only = read_only;
  f.composition = "";
  if (rw_has_focus(ui, id) && !read_only)
    f.composition = rw_get_composition(ui, &f.composition_cursor);
  return f;
}

bool rwi_line_edit(rw_ui *ui, const rwi_line *l, char *buf, size_t cap) {
  const rw_theme *t = rw_get_theme(ui);
  const rw_rect r = l->frame;
  const int left = PAD + l->left, right = l->right ? l->right : PAD, h = rw_get_text_h(ui);
  field f = make_field(ui, l->id, buf, cap, l->read_only);
  f.password = l->password;
  rw_draw_panel(ui, r, t->control_radius, t->field, rwi_field_border(ui, l->id, l->wrong));
  f.area = (rw_rect){r.x + left, r.y + (r.h - h) / 2, rwi_maxi(r.w - left - right, 1), h};
  show(&f);
  return run_field(&f, (rw_rect){r.x + l->left, r.y, r.w - l->left - l->right, r.h},
                   l->placeholder);
}

void rwi_line_select(rw_ui *ui, rw_id id, const char *text, bool all) {
  int *st = rw_state(ui, id);
  st[ST_CARET] = (int)strlen(text);
  st[ST_ANCHOR] = all ? 0 : st[ST_CARET];
}

static bool several_lines(rw_ui *ui, rw_id id, const char *label, char *buf, size_t cap,
                          rw_input_opts opts) {
  const rw_theme *t = rw_get_theme(ui);
  const rw_box_opts frame = {PAD, 4, 10, 4, 0};
  const int view_h = opts.lines * rw_get_line_h(ui);
  const char *error = rw_take_error(ui, id);
  field f = make_field(ui, id, buf, cap, opts.read_only);
  rw_rect r, text;
  bool changed;
  f.multiline = true;
  rw_col_begin(ui);
  rw_set_gap(ui, rwi_label_h(ui) - rw_get_text_h(ui));
  if (rw_label_len(label) > 0u) {
    r = rw_layout(ui, RW_FILL, rw_get_text_h(ui));
    rwi_label(ui, r, 0, t->text_dim, label);
  }
  r = rw_box_begin(ui, frame);
  rw_draw_panel(ui, r, t->control_radius, t->field, rwi_field_border(ui, id, error != NULL));
  rw_push_id(ui, label);
  rw_scroll_begin(ui, "text", view_h);
  f.area.w = rwi_maxi(rw_layout_width(ui, RW_FILL) - 2, 1);
  show(&f);
  text = rw_layout(ui, RW_FILL, rwi_maxi(f.t->h + 4, view_h));
  f.area = (rw_rect){text.x, text.y + 2, f.area.w, view_h};
  changed = run_field(&f, text, opts.placeholder);
  rw_scroll_end(ui);
  rw_pop_id(ui);
  rw_box_end(ui);
  if (error) {
    r = rw_layout(ui, RW_FILL, rw_get_text_h(ui));
    rwi_error(ui, r.x, r.y, r.w, error);
  }
  rw_col_end(ui);
  return changed;
}

bool rw_input_ex(rw_ui *ui, const char *label, char *buf, size_t cap, rw_input_opts opts) {
  rwi_line line = {.id = rw_make_id(ui, label),
                   .placeholder = opts.placeholder,
                   .password = opts.password,
                   .read_only = opts.read_only};
  if (opts.lines > 1)
    return several_lines(ui, line.id, label, buf, cap, opts);
  line.frame = rwi_field(ui, line.id, label, NULL, rw_get_control_h(ui), &line.wrong);
  return rwi_line_edit(ui, &line, buf, cap);
}

bool rw_input(rw_ui *ui, const char *label, char *buf, size_t cap) {
  rw_input_opts opts = {0};
  return rw_input_ex(ui, label, buf, cap, opts);
}

bool rw_submitted(rw_ui *ui) { return rw_focused(ui) && rw_take_key(ui, 0u, RW_KEY_ENTER); }
