#include "edit.h"
#include "undo.h"

#include <razorwings/text.h>

#include <string.h>

static bool is_continuation(char c) { return ((unsigned char)c & 0xc0u) == 0x80u; }

/* Neighbouring characters of the same class form a word. Chinese has no spaces: without a
 * dictionary, what stands between two punctuation marks is the best guess. */
typedef enum char_class { CLASS_NONE, CLASS_LETTER, CLASS_HAN, CLASS_KANA } char_class;

static char_class class_of(uint32_t c) {
  if (c < 0x80u)
    return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_'
               ? CLASS_LETTER
               : CLASS_NONE;
  if (c < 0xc0u) /* signs of Latin-1, but not ª, µ and º */
    return c == 0xaau || c == 0xb5u || c == 0xbau ? CLASS_LETTER : CLASS_NONE;
  if (c == 0xd7u || c == 0xf7u || (c >= 0x2000u && c <= 0x2bffu)) /* punctuation and symbols */
    return CLASS_NONE;
  if (c >= 0x3040u && c <= 0x30ffu)
    return c == 0x30fbu ? CLASS_NONE : CLASS_KANA;
  if ((c >= 0x3005u && c <= 0x3007u) || (c >= 0x2e80u && c <= 0x2fdfu) ||
      (c >= 0x3400u && c <= 0x9fffu) || (c >= 0xf900u && c <= 0xfaffu) ||
      (c >= 0x20000u && c <= 0x3fffdu))
    return CLASS_HAN;
  if ((c >= 0xff10u && c <= 0xff19u) || (c >= 0xff21u && c <= 0xff3au) ||
      (c >= 0xff41u && c <= 0xff5au)) /* fullwidth letters */
    return CLASS_LETTER;
  if ((c >= 0x3000u && c <= 0x303fu) || (c >= 0xfe30u && c <= 0xfe6fu) ||
      (c >= 0xff00u && c <= 0xff65u) || (c >= 0xffe0u && c <= 0xffefu) || c == 0xfffdu ||
      (c >= 0x1f000u && c <= 0x1faffu))
    return CLASS_NONE;
  return CLASS_LETTER;
}

static int snap(const rwi_edit *e, int pos) {
  pos = pos < 0 ? 0 : pos > e->len ? e->len : pos;
  while (pos > 0 && is_continuation(e->text[pos]))
    --pos;
  return pos;
}

static uint32_t char_at(const rwi_edit *e, int pos) {
  const char *p = e->text + pos;
  return pos < e->len ? rw_utf8_next(&p, e->text + e->len) : 0u;
}

static char_class class_at(const rwi_edit *e, int pos) { return class_of(char_at(e, pos)); }

rwi_edit rwi_edit_make(char *text, size_t cap, int caret, int anchor) {
  rwi_edit e = {0};
  const char *nul = memchr(text, '\0', cap);
  e.text = text;
  e.cap = (int)cap;
  if (!nul && cap > 0u) { /* unterminated: keep what fits */
    text[cap - 1u] = '\0';
    nul = text + cap - 1u;
  }
  e.len = nul ? (int)(nul - text) : 0;
  e.caret = snap(&e, caret);
  e.anchor = snap(&e, anchor);
  return e;
}

int rwi_edit_prev(const rwi_edit *e, int pos, bool word) {
  int before = rw_char_prev(e->text, e->len, pos);
  if (word) {
    char_class c;
    while (pos > 0 && class_at(e, before) == CLASS_NONE)
      pos = before, before = rwi_edit_prev(e, pos, false);
    c = class_at(e, before);
    while (pos > 0 && class_at(e, before) == c)
      pos = before, before = rwi_edit_prev(e, pos, false);
    return pos;
  }
  return before;
}

int rwi_edit_next(const rwi_edit *e, int pos, bool word) {
  if (word) {
    char_class c;
    while (pos < e->len && class_at(e, pos) == CLASS_NONE)
      pos = rwi_edit_next(e, pos, false);
    c = class_at(e, pos);
    while (pos < e->len && class_at(e, pos) == c)
      pos = rwi_edit_next(e, pos, false);
    return pos;
  }
  return rw_char_next(e->text, e->len, pos);
}

void rwi_edit_range(const rwi_edit *e, int *from, int *to) {
  *from = e->caret < e->anchor ? e->caret : e->anchor;
  *to = e->caret < e->anchor ? e->anchor : e->caret;
}

void rwi_edit_move(rwi_edit *e, int pos, bool select) {
  e->caret = snap(e, pos);
  if (!select)
    e->anchor = e->caret;
}

void rwi_edit_select_word(rwi_edit *e, int pos) {
  /* At the end of a word, take the one before. */
  int before = rwi_edit_prev(e, pos, false), from = pos, to = pos;
  char_class c = class_at(e, pos);
  if (c == CLASS_NONE && pos > 0)
    c = class_at(e, before);
  if (c == CLASS_NONE) {
    to = rwi_edit_next(e, pos, false); /* a punctuation mark */
  } else {
    while (from > 0 && class_at(e, before) == c)
      from = before, before = rwi_edit_prev(e, from, false);
    while (to < e->len && class_at(e, to) == c)
      to = rwi_edit_next(e, to, false);
  }
  e->anchor = from;
  e->caret = to;
}

void rwi_edit_select(rwi_edit *e, int anchor, int caret) {
  e->anchor = snap(e, anchor);
  e->caret = snap(e, caret);
}

bool rwi_edit_erase(rwi_edit *e, int from, int to) {
  if (from >= to)
    return false;
  if (e->undo) {
    rwi_undo_check(e->undo, e);
    rwi_undo_note(e->undo, e, false, from, to - from);
  }
  memmove(e->text + from, e->text + to, (size_t)(e->len - to) + 1u);
  e->len -= to - from;
  e->caret = e->anchor = from;
  return true;
}

bool rwi_edit_erase_selection(rwi_edit *e) {
  int from, to;
  rwi_edit_range(e, &from, &to);
  return rwi_edit_erase(e, from, to);
}

bool rwi_edit_erase_around(rwi_edit *e, int before, int after) {
  int from, to, start, end, caret = e->caret, anchor = e->anchor;
  bool changed;
  rwi_edit_range(e, &from, &to);
  start = snap(e, from - before);
  end = after < e->len - to ? to + after : e->len;
  while (end < e->len && is_continuation(e->text[end]))
    ++end;
  changed = rwi_edit_erase(e, to, end);
  changed = rwi_edit_erase(e, start, from) || changed;
  e->caret = caret - (from - start);
  e->anchor = anchor - (from - start);
  return changed;
}

/* Character to store for `c`, or 0 to leave it out. Bytes of longer characters pass. */
static char filter(char c, bool multiline) {
  if (c == '\n')
    return multiline ? '\n' : ' ';
  if (c == '\t')
    return ' ';
  return (unsigned char)c < 32u || c == 127 ? '\0' : c;
}

/* Copies the characters of `s` that fit into `room` bytes to `out`, if given. Returns the size. */
static int copy_filtered(char *out, int room, const char *s, bool multiline) {
  int used = 0;
  while (*s) {
    char first = filter(*s, multiline);
    int n = 1;
    while (is_continuation(s[n]))
      ++n;
    if (first) {
      if (used + n > room)
        break;
      if (out) {
        memcpy(out + used, s, (size_t)n);
        out[used] = first;
      }
      used += n;
    }
    s += n;
  }
  return used;
}

bool rwi_edit_insert(rwi_edit *e, const char *s, bool multiline) {
  bool changed;
  int room, n;
  if (!s[0])
    return false;
  if (e->undo)
    rwi_undo_check(e->undo, e);
  changed = rwi_edit_erase_selection(e);
  room = e->cap - 1 - e->len;
  n = copy_filtered(NULL, room, s, multiline);
  if (n == 0)
    return changed;
  memmove(e->text + e->caret + n, e->text + e->caret, (size_t)(e->len - e->caret) + 1u);
  copy_filtered(e->text + e->caret, room, s, multiline);
  if (e->undo)
    rwi_undo_note(e->undo, e, true, e->caret, n);
  e->len += n;
  e->caret = e->anchor = e->caret + n;
  return true;
}
