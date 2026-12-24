#include "undo.h"

#include <string.h>

/* A record: its size, group * 2 + (inserted), position and length of the change, text cursor and
 * anchor before it, the bytes, and its size again. All sizes are in units of the log. */
enum { R_SIZE, R_GROUP, R_POS, R_LEN, R_CARET, R_ANCHOR, R_TEXT };

static int size_for(int len) { return R_TEXT + (len + 3) / 4 + 1; }

static uint64_t hash_of(const char *text, int len) {
  const uint64_t k = 0x9e3779b97f4a7c15u;
  uint64_t h = (uint64_t)len * k, word;
  for (; len >= 8; text += 8, len -= 8) {
    memcpy(&word, text, 8u);
    h = (h ^ word) * k;
    h ^= h >> 29;
  }
  word = 0u;
  memcpy(&word, text, (size_t)len);
  h = (h ^ word) * k;
  return h ^ (h >> 32);
}

rwi_undo *rwi_undo_open(void *block, size_t size) {
  rwi_undo *u = block;
  u->room = (int)((size - sizeof(*u)) / sizeof(u->log[0]));
  u->checked = u->started = false;
  u->kind = RWI_EDIT_OTHER;
  return u;
}

void rwi_undo_next(rwi_undo *u, int kind, const char *typed) {
  /* Whole words are taken back, but no more than that. Input methods give several letters. */
  const bool single = typed[0] && !typed[1];
  if (typed[0] && (!single || typed[0] == ' '))
    u->last_kind = RWI_EDIT_OTHER;
  u->kind = kind;
  u->started = false;
}

void rwi_undo_check(rwi_undo *u, const rwi_edit *e) {
  if (!u->checked && (u->len != e->len || u->hash != hash_of(e->text, e->len)))
    u->used = u->at = u->last_kind = 0; /* the app has changed the text */
  u->checked = true;
}

void rwi_undo_close(rwi_undo *u, const rwi_edit *e) {
  u->len = e->len;
  u->hash = hash_of(e->text, e->len);
  u->last_caret = e->caret;
}

/* Makes room by forgetting the oldest groups. */
static void forget(rwi_undo *u, int needed) {
  int gone = 0;
  while (gone < u->used && u->used - gone + needed > u->room) {
    const int group = u->log[gone + R_GROUP] >> 1;
    while (gone < u->used && u->log[gone + R_GROUP] >> 1 == group)
      gone += u->log[gone + R_SIZE];
  }
  memmove(u->log, u->log + gone, (size_t)(u->used - gone) * sizeof(u->log[0]));
  u->used -= gone;
}

void rwi_undo_note(rwi_undo *u, const rwi_edit *e, bool inserted, int pos, int len) {
  const int size = size_for(len);
  int32_t *r;
  if (!u->started) {
    if (u->kind == RWI_EDIT_OTHER || u->kind != u->last_kind || e->caret != u->last_caret ||
        e->anchor != e->caret || u->at != u->used)
      ++u->group;
    u->started = true;
    u->last_kind = u->kind;
  }
  if (u->lost == u->group)
    return;
  u->used = u->at; /* what has been taken back cannot be made again now */
  if (size > u->room) {
    u->used = u->at = 0;
    u->lost = u->group;
    return;
  }
  forget(u, size);
  r = u->log + u->used;
  r[R_SIZE] = r[size - 1] = size;
  r[R_GROUP] = u->group * 2 + inserted;
  r[R_POS] = pos;
  r[R_LEN] = len;
  r[R_CARET] = e->caret;
  r[R_ANCHOR] = e->anchor;
  memcpy(r + R_TEXT, e->text + pos, (size_t)len);
  u->used += size;
  u->at = u->used;
}

/* Puts the bytes of a record into the text, or removes them. */
static void apply(rwi_edit *e, const int32_t *r, bool insert) {
  const int pos = r[R_POS], len = r[R_LEN];
  if (insert) {
    memmove(e->text + pos + len, e->text + pos, (size_t)(e->len - pos) + 1u);
    memcpy(e->text + pos, r + R_TEXT, (size_t)len);
    e->len += len;
    e->caret = e->anchor = pos + len;
  } else {
    memmove(e->text + pos, e->text + pos + len, (size_t)(e->len - pos - len) + 1u);
    e->len -= len;
    e->caret = e->anchor = pos;
  }
}

bool rwi_undo_step(rwi_undo *u, rwi_edit *e, bool redo) {
  int group = 0;
  rwi_undo_check(u, e);
  while (redo ? u->at < u->used : u->at > 0) {
    const int32_t *r = u->log + (redo ? u->at : u->at - u->log[u->at - 1]);
    const bool inserted = (r[R_GROUP] & 1) != 0;
    if (group && r[R_GROUP] >> 1 != group)
      break;
    group = r[R_GROUP] >> 1;
    /* A buffer that has become smaller cannot take it. */
    if (inserted == redo && e->len + r[R_LEN] >= e->cap) {
      u->used = u->at = 0;
      break;
    }
    apply(e, r, inserted == redo);
    if (!redo) {
      e->caret = r[R_CARET];
      e->anchor = r[R_ANCHOR];
    }
    u->at += redo ? r[R_SIZE] : -r[R_SIZE];
  }
  u->last_kind = RWI_EDIT_OTHER;
  return group != 0;
}
