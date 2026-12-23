/* Identity of widgets, and the state kept for them between passes. */
#include "internal.h"

#include <stdlib.h>
#include <string.h>

/* Widget state is dropped after the view has run this often without using it. */
#define STATE_MAX_AGE 4096u

/* ---- Hashing ---- */

/* FNV-1a. Never returns 0, which means "none". */
rw_id rwi_hash(rw_id seed, const void *bytes, size_t len) {
  const unsigned char *p = bytes;
  rw_id h = seed ^ 2166136261u;
  for (size_t i = 0u; i < len; ++i)
    h = (h ^ p[i]) * 16777619u;
  return h ? h : 1u;
}

/* Eight bytes at a time. */
uint64_t rwi_hash64(uint64_t seed, const void *bytes, size_t len) {
  const uint64_t k = 0x9e3779b97f4a7c15u;
  const unsigned char *p = bytes;
  uint64_t h = seed ^ (len * k), word;
  for (; len >= sizeof(word); p += sizeof(word), len -= sizeof(word)) {
    memcpy(&word, p, sizeof(word));
    h = (h ^ word) * k;
    h ^= h >> 29;
  }
  word = 0u;
  memcpy(&word, p, len);
  h = (h ^ word) * k;
  return h ^ (h >> 32);
}

/* ---- Identity ---- */

rw_id rwi_scope(const rw_ui *ui) { return ui->ids.count > 0 ? ui->ids.at[ui->ids.count - 1] : 0u; }

static rwi_seen *seen_slot(rw_ui *ui, rw_id id) {
  uint32_t mask = (uint32_t)ui->seen.cap - 1u, i = id & mask;
  while (ui->seen.at[i].pass == ui->pass && ui->seen.at[i].id != id)
    i = (i + 1u) & mask;
  return &ui->seen.at[i];
}

/* How often `id` has been used in this pass, before this call. */
static int count_use(rw_ui *ui, rw_id id) {
  rwi_seen *s;
  if (ui->seen.count * 2 >= ui->seen.cap) {
    rwi_seen *old = ui->seen.at;
    int old_cap = ui->seen.cap;
    ui->seen.cap = old_cap ? old_cap * 2 : 256;
    ui->seen.at = rwi_alloc((size_t)ui->seen.cap * sizeof(*old));
    for (int i = 0; i < old_cap; ++i) {
      if (old[i].pass == ui->pass)
        *seen_slot(ui, old[i].id) = old[i];
    }
    free(old);
  }
  s = seen_slot(ui, id);
  if (s->pass != ui->pass) {
    s->pass = ui->pass;
    s->id = id;
    s->count = 0;
    ++ui->seen.count;
  }
  return s->count++;
}

rw_id rwi_unique(rw_ui *ui, rw_id id) {
  int n = count_use(ui, id);
  return n > 0 ? rwi_hash(id, &n, sizeof(n)) : id;
}

rw_id rw_child_id(rw_id parent, const char *name) { return rwi_hash(parent, name, strlen(name)); }

rw_id rw_make_id(rw_ui *ui, const char *label) {
  const char *stable = strstr(label, "###");
  return rwi_unique(ui, rw_child_id(rwi_scope(ui), stable ? stable : label));
}

size_t rw_label_len(const char *label) {
  const char *hidden = strstr(label, "##");
  return hidden ? (size_t)(hidden - label) : strlen(label);
}

void rw_push_id(rw_ui *ui, const char *id) {
  rw_id parent = rwi_scope(ui);
  *RWI_PUSH(ui->ids) = rw_child_id(parent, id);
}

void rw_push_id_int(rw_ui *ui, int id) {
  rw_id parent = rwi_scope(ui);
  *RWI_PUSH(ui->ids) = rwi_hash(parent ^ 0x9e3779b9u, &id, sizeof(id));
}

void rw_pop_id(rw_ui *ui) {
  if (ui->ids.count > ui->boxes[ui->depth - 1].saved_ids)
    --ui->ids.count;
  else
    rwi_misuse("rw_pop_id without rw_push_id");
}

/* ---- State. Entries never move, so that pointers to them can be kept. ---- */

static rwi_state **bucket(rw_ui *ui, rw_id id) {
  return &ui->states.at[(id ^ (id >> 16)) & ((uint32_t)ui->states.cap - 1u)];
}

static void grow_states(rw_ui *ui) {
  rwi_state **old = ui->states.at;
  int old_cap = ui->states.cap;
  ui->states.cap = old_cap ? old_cap * 2 : 256;
  ui->states.at = rwi_alloc((size_t)ui->states.cap * sizeof(*old));
  for (int i = 0; i < old_cap; ++i) {
    for (rwi_state *s = old[i], *next; s; s = next) {
      rwi_state **b = bucket(ui, s->id);
      next = s->next;
      s->next = *b;
      *b = s;
    }
  }
  free(old);
}

static rwi_state *state_of(rw_ui *ui, rw_id id) {
  rwi_state *s = ui->states.cap ? *bucket(ui, id) : NULL;
  while (s && s->id != id)
    s = s->next;
  if (!s) {
    rwi_state **b;
    if (ui->states.count >= ui->states.cap)
      grow_states(ui);
    b = bucket(ui, id);
    s = rwi_alloc(sizeof(*s));
    s->id = id;
    s->next = *b;
    *b = s;
    ++ui->states.count;
  }
  s->used = ui->generation;
  return s;
}

int *rw_state(rw_ui *ui, rw_id id) { return state_of(ui, id)->v; }
int *rwi_box_state(rw_ui *ui, rw_id id) { return rw_state(ui, id ^ 0x27d4eb2fu); }

void *rw_state_data(rw_ui *ui, rw_id id, size_t size) {
  rwi_state *s = state_of(ui, rw_child_id(id, "data"));
  size_t before;
  memcpy(&before, s->v, sizeof(before));
  if (!s->data || before != size) {
    free(s->data);
    s->data = rwi_alloc(size ? size : 1u);
    memcpy(s->v, &size, sizeof(size));
  }
  return s->data;
}

void **rwi_state_block(rw_ui *ui, rw_id id) { return &state_of(ui, id)->data; }

static void free_state(rwi_state *s) {
  free(s->data);
  free(s);
}

void rwi_remember(rw_ui *ui, int *slot, int value) {
  if (*slot != value) {
    *slot = value;
    ui->again = true;
  }
}

/* Called right after the view has run: what is on the screen has just been used, so the pointers
 * in rw_ui.regions stay valid. */
void rwi_drop_stale_states(rw_ui *ui) {
  if (ui->generation % STATE_MAX_AGE != 0u)
    return;
  for (int i = 0; i < ui->states.cap; ++i) {
    for (rwi_state **link = &ui->states.at[i]; *link;) {
      rwi_state *s = *link;
      const int *drag = ui->drag_scroll, *glide = ui->glide;
      bool dragged = drag && drag >= s->v && drag < s->v + RW_STATE_INTS;
      bool glides = glide && glide >= s->v && glide < s->v + RW_STATE_INTS;
      if (ui->generation - s->used > STATE_MAX_AGE && !dragged && !glides) {
        *link = s->next;
        free_state(s);
        --ui->states.count;
      } else {
        link = &s->next;
      }
    }
  }
}

void rwi_free_states(rw_ui *ui) {
  for (int i = 0; i < ui->states.cap; ++i) {
    for (rwi_state *s = ui->states.at[i], *next; s; s = next) {
      next = s->next;
      free_state(s);
    }
  }
  free(ui->states.at);
}
