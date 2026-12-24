/* Options: widgets that the arrow keys go through, as in menus, lists and tabs. One of them is
 * marked. Like all events, the keys are interpreted against the previous picture. */
#include "internal.h"

#include <string.h>

/* ---- Building ---- */

static rwi_group *current_group(rw_ui *ui) {
  return ui->group >= 0 ? &ui->groups.at[ui->group] : NULL;
}

void rwi_group_begin(rw_ui *ui, rw_id id, int columns, bool popup, bool beside) {
  rwi_group *g = RWI_PUSH(ui->groups);
  memset(g, 0, sizeof(*g));
  g->id = id;
  g->state = rw_state(ui, rw_child_id(id, "options"));
  g->layer = ui->layer;
  g->columns = columns;
  g->popup = popup;
  g->beside = beside;
  g->outer = ui->group;
  ui->group = ui->groups.count - 1;
}

/* There has to be a mark once the keyboard is used. */
static void choose_first(rw_ui *ui, const rwi_group *g) {
  int *s = g->state;
  if (s[RWI_FRESH] == RWI_FRESH_KEY && !s[RWI_MARK]) {
    for (int i = 0; i < ui->options.count && !s[RWI_MARK]; ++i) {
      const rwi_option *o = &ui->options.at[i];
      if (o->group == ui->group && !o->off) {
        s[RWI_MARK] = o->index + 1;
        ui->again = true;
      }
    }
  }
  if (g->options > 0)
    s[RWI_FRESH] = 0;
}

void rwi_group_end(rw_ui *ui) {
  const rwi_group *g = current_group(ui);
  if (!g) {
    rwi_misuse("rw_options_end without rw_options_begin");
    return;
  }
  choose_first(ui, g);
  if (g->options > 0 && g->state[RWI_MARK] > g->count) { /* there are fewer than before */
    g->state[RWI_MARK] = g->count;
    ui->again = true;
  }
  ui->group = g->outer;
}

rw_interaction rw_options_begin(rw_ui *ui, rw_id id, int columns) {
  rw_interaction it = {0};
  int *s;
  rwi_group_begin(ui, id, columns, false, false);
  s = ui->groups.at[ui->group].state;
  if (ui->disabled || ui->inert)
    return it;
  if (rwi_focus_stop(ui, id, RW_FOCUSABLE, &it)) {
    s[RWI_REVEAL] = s[RWI_MARK] > 0;
    if (!s[RWI_MARK])
      s[RWI_FRESH] = RWI_FRESH_KEY;
  }
  return it;
}

void rw_options_end(rw_ui *ui) { rwi_group_end(ui); }

/* The part of an option that has to be seen: some are wider than the region they are in. */
static rw_rect part_to_reveal(const rw_ui *ui, rw_rect r) {
  return r.w <= ui->clip.w ? r : (rw_rect){ui->clip.x, r.y, 1, r.h};
}

void rwi_option_add(rw_ui *ui, rw_id id, rw_rect r, unsigned flags, rw_interaction *it) {
  rwi_group *g = current_group(ui);
  const bool off = ui->disabled || ui->inert;
  rw_rect seen = rw_intersect(r, ui->clip);
  rwi_option *o;
  int *s;

  if (!g)
    return;
  s = g->state;
  o = RWI_PUSH(ui->options);
  o->id = id;
  o->flags = flags;
  o->group = ui->group;
  o->index = g->count++;
  o->off = off;
  o->seen = seen.w > 0 && seen.h >= r.h / 2;
  ++g->options;

  if ((flags & RW_CURRENT) && !g->has_current) {
    /* Where the arrow keys start: in a popup that has just opened, or while they are not used. */
    const bool news = s[RWI_CURRENT] != o->index + 1;
    g->has_current = true;
    if (g->popup ? s[RWI_FRESH] != 0 : news || ui->focus != g->id) {
      s[RWI_MARK] = o->index + 1;
      s[RWI_REVEAL] = s[RWI_REVEAL] || g->popup;
    }
    s[RWI_CURRENT] = o->index + 1;
  }
  if (off || s[RWI_MARK] != o->index + 1)
    return;
  it->focused = !g->popup && ui->focus == g->id;
  it->focus_ring = it->focused && ui->focus_ring;
  it->marked = g->popup || it->focused;
  if (s[RWI_REVEAL]) {
    rw_reveal(ui, part_to_reveal(ui, r));
    s[RWI_REVEAL] = 0;
  }
  if (s[RWI_REACHED]) {
    it->reached = true;
    s[RWI_REACHED] = 0;
    ui->again = true;
  }
}

/* ---- Rows that are only built while they can be seen ---- */

int rwi_options_so_far(rw_ui *ui) {
  const rwi_group *g = current_group(ui);
  return g ? g->count : 0;
}

void rwi_options_skip_to(rw_ui *ui, int count) {
  rwi_group *g = current_group(ui);
  if (g)
    g->count = count;
}

/* The row the mark has moved to, or -1. */
int rwi_row_to_reveal(rw_ui *ui, int count) {
  const rwi_group *g = current_group(ui);
  int row = g && g->state[RWI_REVEAL] ? g->state[RWI_MARK] - 1 - g->count : -1;
  return row < count ? row : -1;
}

/* ---- Events ---- */

static const rwi_option *option_at(const rw_ui *ui, const rwi_group *g, int index) {
  const int group = (int)(g - ui->groups.at);
  for (int i = 0; i < ui->options.count; ++i) {
    if (ui->options.at[i].group == group && ui->options.at[i].index == index)
      return &ui->options.at[i];
  }
  return NULL;
}

static const rwi_option *option_of(const rw_ui *ui, rw_id id) {
  for (int i = 0; i < ui->options.count; ++i) {
    if (ui->options.at[i].id == id)
      return &ui->options.at[i];
  }
  return NULL;
}

/* The options that the keyboard belongs to. */
static const rwi_group *target(const rw_ui *ui) {
  const rwi_group *found = NULL;
  rw_id popup = ui->popup_count > 0 ? ui->popups[ui->popup_count - 1] : 0u;
  for (int i = 0; i < ui->groups.count; ++i) {
    const rwi_group *g = &ui->groups.at[i];
    if (g->options > 0 && g->layer >= ui->floor &&
        (g->popup ? g->id == popup : g->id == ui->focus) && (!found || g->layer >= found->layer))
      found = g;
  }
  return found;
}

static void mark(const rwi_group *g, int index) {
  g->state[RWI_MARK] = index + 1;
  g->state[RWI_FRESH] = 0;
}

/* The next one from `at` that can be chosen, or -1. Those that have not been built may be. */
static int next_option(const rw_ui *ui, const rwi_group *g, int at, int way) {
  for (; at >= 0 && at < g->count; at += way) {
    const rwi_option *o = option_at(ui, g, at);
    if (!o || !o->off)
      return at;
  }
  return -1;
}

static int page_of(const rw_ui *ui, const rwi_group *g) {
  int seen = 0;
  for (int i = 0; i < ui->options.count; ++i)
    seen += ui->options.at[i].group == (int)(g - ui->groups.at) && ui->options.at[i].seen;
  return rwi_max(seen - 1, 1);
}

/* How far a key goes, or 0. `*ends`: it is Home or End. */
static int distance(const rw_ui *ui, const rwi_group *g, int key, bool typing, bool *ends) {
  const bool sideways = g->columns == RW_SIDEWAYS;
  const int row = rwi_max(g->columns, 1);
  *ends = false;
  switch (key) {
  case RW_KEY_UP:
    return sideways ? 0 : -row;
  case RW_KEY_DOWN:
    return sideways ? 0 : row;
  case RW_KEY_PAGE_UP:
    return sideways ? 0 : -page_of(ui, g);
  case RW_KEY_PAGE_DOWN:
    return sideways ? 0 : page_of(ui, g);
  case RW_KEY_LEFT:
    return !typing && (sideways || g->columns > 1) ? -1 : 0;
  case RW_KEY_RIGHT:
    return !typing && (sideways || g->columns > 1) ? 1 : 0;
  case RW_KEY_HOME:
  case RW_KEY_END:
    *ends = !typing;
    return typing ? 0 : key == RW_KEY_HOME ? -g->count : g->count;
  default:
    return 0;
  }
}

static bool move_mark(rw_ui *ui, const rwi_group *g, int key, bool typing) {
  const int from = g->state[RWI_MARK] - 1;
  bool ends;
  int by = distance(ui, g, key, typing, &ends), way = by < 0 ? -1 : 1, to;
  if (!by)
    return false;
  if (from < 0) {
    to = next_option(ui, g, by < 0 && (g->popup || ends) ? g->count - 1 : 0, by < 0 ? -1 : 1);
    if (ends)
      to = next_option(ui, g, by < 0 ? 0 : g->count - 1, -way);
  } else {
    to = from + by;
    if (g->columns > 1 && !ends && (to < 0 || to >= g->count))
      to = from; /* the last row can be shorter */
    if (to < 0 || to >= g->count) {
      /* A single step goes around in popups; others stop at the end. */
      const bool around = g->popup && (key == RW_KEY_UP || key == RW_KEY_DOWN);
      to = (to < 0) != around ? 0 : g->count - 1;
      way = around ? way : -way;
    }
    to = next_option(ui, g, to, way);
    if (to < 0)
      to = from;
  }
  if (to < 0)
    return true;
  mark(g, to);
  g->state[RWI_REVEAL] = 1;
  g->state[RWI_REACHED] = to != from;
  if (!g->popup)
    ui->focus_ring = true;
  return true;
}

bool rwi_options_key(rw_ui *ui, int key, unsigned mods) {
  const rwi_group *g = target(ui);
  const bool typing = (ui->focus_flags & RW_TEXT_INPUT) && !(ui->focus_flags & RW_ALL_KEYS);
  const rwi_option *o;
  if (!g || (g->popup ? mods != 0u : (mods & RW_MOD_ALT) != 0u))
    return false;
  /* A widget in the popup has been reached with Tab. */
  if (g->popup && ui->focus && ui->focus_layer >= g->layer && !typing)
    return false;

  o = option_at(ui, g, g->state[RWI_MARK] - 1);
  if (key == RW_KEY_LEFT && g->beside && !typing) {
    --ui->popup_count; /* back to the menu it belongs to */
  } else if ((key == RW_KEY_RIGHT && o && (o->flags & RW_OPENS) && !typing) ||
             ((key == RW_KEY_ENTER || (key == RW_KEY_SPACE && !typing)) &&
              (mods == 0u || (!g->popup && mods == RW_MOD_CTRL)))) {
    if (!o && (typing || g->state[RWI_MARK] == 0))
      return !typing && g->popup; /* what is below the popup does not get it */
    if (o && !o->off) {
      ui->in.clicked = o->id;
      ui->in.by_key = true;
    } else {
      g->state[RWI_REVEAL] = 1; /* it has been scrolled away */
    }
  } else if (!move_mark(ui, g, key, typing)) {
    return false;
  }
  if (g->popup) { /* the pointer means nothing until it moves again */
    ui->pointer_rests = true;
    rwi_set_hot(ui, 0u);
  }
  return true;
}

void rwi_option_pressed(rw_ui *ui, rw_id id) {
  const rwi_option *o = option_of(ui, id);
  const rwi_group *g = o ? &ui->groups.at[o->group] : NULL;
  if (g && !g->popup) {
    mark(g, o->index);
    rwi_set_focus(ui, g->id, RW_FOCUSABLE, false);
  }
}

void rwi_option_hot(rw_ui *ui, rw_id id) {
  const rwi_option *o = ui->popup_count > 0 ? option_of(ui, id) : NULL;
  if (o && ui->groups.at[o->group].popup)
    mark(&ui->groups.at[o->group], o->index);
}

void rwi_options_fresh(rw_ui *ui, rw_id popup) {
  int *s = rw_state(ui, rw_child_id(popup, "options"));
  memset(s, 0, RW_STATE_INTS * sizeof(*s));
  s[RWI_FRESH] = ui->in.by_key || ui->in.key ? RWI_FRESH_KEY : RWI_FRESH_POINTER;
}

void rw_options_mark(rw_ui *ui, rw_id id, int index) {
  int *s = rw_state(ui, rw_child_id(id, "options"));
  if (s[RWI_MARK] != index + 1) {
    s[RWI_MARK] = rwi_max(index + 1, 0);
    s[RWI_REVEAL] = index >= 0;
    ui->again = true;
  }
}

int rw_options_marked(rw_ui *ui, rw_id id) {
  return rw_state(ui, rw_child_id(id, "options"))[RWI_MARK] - 1;
}
