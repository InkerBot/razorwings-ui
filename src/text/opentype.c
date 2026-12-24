/* What OpenType fonts say about substituting (GSUB) and positioning (GPOS) glyphs. */
#include "shape.h"

#include <stdlib.h>
#include <string.h>

#define MAX_NESTING 8
#define MAX_INPUT 64
#define MAX_LOOKUPS 4000 /* for one script */

enum { IGNORE_BASES = 2, IGNORE_LIGATURES = 4, IGNORE_MARKS = 8, USE_MARK_SET = 16 };

/* ---- Buffers ---- */

static bool reserve(rwi_glyphs *b, int count) {
  int room = b->room ? b->room : 32;
  void *grown;
  if (count <= b->room)
    return true;
  while (room < count)
    room *= 2;
  grown = realloc(b->items, (size_t)room * sizeof(*b->items));
  if (!grown) {
    b->failed = true;
    return false;
  }
  b->items = grown;
  b->room = room;
  return true;
}

rwi_item *rwi_glyphs_insert(rwi_glyphs *b, int at) {
  if (b->count >= b->limit || !reserve(b, b->count + 1))
    return NULL;
  if (at < b->count)
    memmove(b->items + at + 1, b->items + at, (size_t)(b->count - at) * sizeof(*b->items));
  else
    memset(b->items + at, 0, sizeof(*b->items));
  ++b->count;
  return &b->items[at];
}

void rwi_glyphs_remove(rwi_glyphs *b, int at) {
  memmove(b->items + at, b->items + at + 1, (size_t)(b->count - at - 1) * sizeof(*b->items));
  --b->count;
}

void rwi_glyphs_move(rwi_glyphs *b, int from, int to) {
  rwi_item moved = b->items[from];
  if (from < to)
    memmove(b->items + from, b->items + from + 1, (size_t)(to - from) * sizeof(moved));
  else
    memmove(b->items + to + 1, b->items + to, (size_t)(from - to) * sizeof(moved));
  b->items[to] = moved;
}

void rwi_glyphs_merge(rwi_glyphs *b, int from, int to) {
  int least;
  if (to - from < 2)
    return;
  least = b->items[from].cluster;
  for (int i = from + 1; i < to; ++i)
    least = b->items[i].cluster < least ? b->items[i].cluster : least;
  while (to < b->count && b->items[to].cluster == b->items[to - 1].cluster)
    ++to;
  while (from > 0 && b->items[from - 1].cluster == b->items[from].cluster)
    --from;
  for (int i = from; i < to; ++i)
    b->items[i].cluster = least;
}

void rwi_glyphs_free(rwi_glyphs *b) {
  free(b->items);
  memset(b, 0, sizeof(*b));
}

/* ---- Coverage and classes ---- */

/* The place of a glyph in the list, or -1. */
static int covered(rwi_bytes c, uint32_t glyph) {
  int lo = 0, hi = (int)rwi_u16(c, 2u) - 1;
  uint32_t format = rwi_u16(c, 0u);
  while (lo <= hi) {
    uint32_t mid = (uint32_t)(lo + hi) / 2u;
    if (format == 1u) {
      uint32_t at = rwi_u16(c, 4u + 2u * mid);
      if (at == glyph)
        return (int)mid;
      if (at < glyph)
        lo = (int)mid + 1;
      else
        hi = (int)mid - 1;
    } else if (format == 2u) {
      uint32_t first = rwi_u16(c, 4u + 6u * mid);
      if (glyph < first)
        hi = (int)mid - 1;
      else if (glyph > rwi_u16(c, 6u + 6u * mid))
        lo = (int)mid + 1;
      else
        return (int)(rwi_u16(c, 8u + 6u * mid) + glyph - first);
    } else {
      break;
    }
  }
  return -1;
}

static uint32_t class_of(rwi_bytes c, uint32_t glyph) {
  uint32_t format = rwi_u16(c, 0u), first = rwi_u16(c, 2u);
  int lo = 0, hi = (int)first - 1;
  if (format == 1u)
    return glyph >= first && glyph - first < rwi_u16(c, 4u) ? rwi_u16(c, 6u + 2u * (glyph - first))
                                                            : 0u;
  while (format == 2u && lo <= hi) {
    uint32_t mid = (uint32_t)(lo + hi) / 2u;
    if (glyph < rwi_u16(c, 4u + 6u * mid))
      hi = (int)mid - 1;
    else if (glyph > rwi_u16(c, 6u + 6u * mid))
      lo = (int)mid + 1;
    else
      return rwi_u16(c, 8u + 6u * mid);
  }
  return 0u;
}

static void classify(const rwi_face *f, rwi_item *i) {
  static const uint8_t kinds[] = {0u, RWI_CLASS_BASE, RWI_CLASS_LIGATURE, RWI_CLASS_MARK, 0u};
  rwi_bytes classes = rwi_at16(f->gdef, 4u);
  uint32_t c;
  if (!classes.size) {
    const rwi_char_info *info = rwi_char(i->codepoint);
    i->kind = (info->flags & RWI_CHAR_MARK) && info->grapheme != RWI_GRAPHEME_SPACING &&
                      !(info->flags & RWI_CHAR_IGNORABLE)
                  ? RWI_CLASS_MARK
                  : RWI_CLASS_BASE;
    return;
  }
  c = class_of(classes, i->glyph);
  i->kind = c < sizeof(kinds) ? kinds[c] : 0u;
  i->mark_class =
      i->kind == RWI_CLASS_MARK ? (uint8_t)class_of(rwi_at16(f->gdef, 10u), i->glyph) : 0u;
}

void rwi_classify(const rwi_face *f, rwi_glyphs *b) {
  for (int i = 0; i < b->count; ++i)
    classify(f, &b->items[i]);
}

/* ---- Matching ---- */

typedef struct machine {
  const rwi_face *face;
  rwi_glyphs *b;
  rwi_bytes table;
  bool positioning;
  uint32_t mask;
  uint32_t ignore;   /* of the lookup */
  uint32_t mark_set; /* the only marks that are not ignored */
  uint8_t flags;     /* of the feature */
  int nesting;
} machine;

/* False once a damaged font has had more than its share of the time. */
static bool spend(const machine *m) { return --m->b->budget >= 0; }

/* What has to be at a place: a glyph, a class, or a member of a list. */
typedef struct wanted {
  enum { GLYPHS, CLASSES, LISTS } how;
  rwi_bytes at;      /* one value of 16 bits for each glyph */
  rwi_bytes classes; /* or what the offsets of the lists begin at */
} wanted;

static bool matches(const wanted *w, uint32_t n, uint32_t glyph) {
  uint32_t value = rwi_u16(w->at, 2u * n);
  if (w->how == GLYPHS)
    return value == glyph;
  if (w->how == CLASSES)
    return value == class_of(w->classes, glyph);
  return covered(rwi_from(w->classes, value), glyph) >= 0;
}

static bool is_ignored(const machine *m, const rwi_item *i) {
  if (i->kind & m->ignore)
    return true;
  if (i->kind != RWI_CLASS_MARK)
    return false;
  if (m->ignore & USE_MARK_SET) {
    rwi_bytes sets = rwi_at16(m->face->gdef, 12u);
    return m->mark_set >= rwi_u16(sets, 2u) ||
           covered(rwi_at32(sets, 4u + 4u * m->mark_set), i->glyph) < 0;
  }
  return (m->ignore & 0xff00u) && (m->ignore >> 8) != i->mark_class;
}

/* Lookup flags as a set of kinds. */
static uint32_t ignored_kinds(uint32_t flags) {
  uint32_t kinds = flags & 0xff10u;
  kinds |= flags & IGNORE_BASES ? RWI_CLASS_BASE : 0u;
  kinds |= flags & IGNORE_LIGATURES ? RWI_CLASS_LIGATURE : 0u;
  kinds |= flags & IGNORE_MARKS ? RWI_CLASS_MARK : 0u;
  return kinds;
}

/* The next item in a direction that counts, if it is the one that is wanted; or -1. */
static int next_match(const machine *m, int i, int step, const wanted *w, uint32_t n, bool context,
                      int start) {
  const rwi_glyphs *b = m->b;
  bool skip_zwnj = m->positioning || (context && !(m->flags & RWI_MANUAL_ZWNJ));
  bool skip_zwj = m->positioning || context || !(m->flags & RWI_MANUAL_ZWJ);
  for (i += step; i >= 0 && i < b->count; i += step) {
    const rwi_item *item = &b->items[i];
    bool maybe, other;
    if (is_ignored(m, item))
      continue;
    maybe = (item->flags & (RWI_ITEM_IGNORABLE | RWI_ITEM_SUBSTITUTED)) == RWI_ITEM_IGNORABLE &&
            (skip_zwnj || item->codepoint != 0x200cu) && (skip_zwj || item->codepoint != 0x200du);
    other = (!context && !(item->mask & m->mask)) ||
            ((m->flags & RWI_PER_SYLLABLE) && !m->positioning &&
             item->syllable != b->items[start].syllable);
    if (!other && (w ? matches(w, n, item->glyph) : !maybe))
      return i;
    if (!maybe)
      return -1;
  }
  return -1;
}

/* Marks on different ligatures, or on different parts of one, do not go together. */
static bool same_ligature(const machine *m, int first, int i) {
  const rwi_item *a = &m->b->items[first], *c = &m->b->items[i];
  bool on_part = c->ligature && c->component && c->kind == RWI_CLASS_MARK;
  if (a->ligature && a->component && a->kind == RWI_CLASS_MARK) {
    if (a->ligature == c->ligature && a->component == c->component)
      return true;
    for (int k = first - 1; k >= 0 && m->b->items[k].ligature == a->ligature; --k) {
      if (m->b->items[k].kind != RWI_CLASS_MARK) /* the ligature itself */
        return is_ignored(m, &m->b->items[k]);
    }
    return false;
  }
  return !on_part || c->ligature == a->ligature;
}

/* `count` includes the first item, which has matched already. */
static bool match_input(const machine *m, int i, const wanted *w, int count, int *at) {
  at[0] = i;
  if (count < 1 || count > MAX_INPUT)
    return false;
  for (int k = 1; k < count; ++k) {
    at[k] = next_match(m, at[k - 1], 1, w, (uint32_t)k - 1u, false, i);
    if (at[k] < 0 || !same_ligature(m, i, at[k]))
      return false;
  }
  return true;
}

static bool match_around(const machine *m, int i, int step, const wanted *w, uint32_t count,
                         int start) {
  for (uint32_t k = 0u; k < count && spend(m); ++k) {
    i = next_match(m, i, step, w, k, true, start);
    if (i < 0)
      return false;
  }
  return true;
}

/* ---- Contexts ---- */

/* Where the next thing begins after a lookup has been applied at an item; -1 if it was not. */
static int apply_at(machine *m, uint32_t lookup, int i);

/* Applies other lookups to some of the items. `records`: pairs of a place and a lookup. */
static int apply_nested(machine *m, int *at, int count, rwi_bytes records, uint32_t record_count) {
  rwi_glyphs *b = m->b;
  int end = at[count - 1] + 1;
  for (uint32_t r = 0u; r < record_count && spend(m); ++r) {
    uint32_t place = rwi_u16(records, 4u * r);
    int before = b->count, change;
    if (place >= (uint32_t)count || at[place] >= b->count)
      continue;
    if (apply_at(m, rwi_u16(records, 4u * r + 2u), at[place]) < 0)
      continue;
    change = b->count - before;
    if (change == 0)
      continue;
    end += change;
    if (end < at[place])
      end = at[place];
    if (change > 0) { /* the new ones have places of their own */
      if (count + change > MAX_INPUT)
        break;
      memmove(at + place + 1 + change, at + place + 1,
              (size_t)(count - (int)place - 1) * sizeof(*at));
      for (int k = 0; k < change; ++k)
        at[(int)place + 1 + k] = at[place] + 1 + k;
    } else {
      int gone = -change < count - (int)place - 1 ? -change : count - (int)place - 1;
      memmove(at + place + 1, at + (int)place + 1 + gone,
              (size_t)(count - (int)place - 1 - gone) * sizeof(*at));
      change = -gone;
    }
    count += change;
    for (int k = (int)place + 1 + (change > 0 ? change : 0); k < count; ++k)
      at[k] += b->count - before;
  }
  return end > at[0] ? end : at[0] + 1;
}

static int apply_context(machine *m, rwi_bytes t, int i) {
  uint32_t format = rwi_u16(t, 0u), glyph = m->b->items[i].glyph, count, records;
  int at[MAX_INPUT], index = covered(format == 3u ? rwi_at16(t, 6u) : rwi_at16(t, 2u), glyph);
  rwi_bytes set, classes = rwi_at16(t, 4u);
  wanted w = {LISTS, rwi_from(t, 8u), t};
  if (index < 0)
    return -1;
  if (format == 3u) {
    count = rwi_u16(t, 2u);
    records = rwi_u16(t, 4u);
    return match_input(m, i, &w, (int)count, at)
               ? apply_nested(m, at, (int)count, rwi_from(t, 6u + 2u * count), records)
               : -1;
  }
  w.how = format == 1u ? GLYPHS : CLASSES;
  w.classes = classes;
  set = format == 1u   ? rwi_at16(t, 6u + 2u * (uint32_t)index)
        : format == 2u ? rwi_at16(t, 8u + 2u * class_of(classes, glyph))
                       : rwi_part(t, 0u, 0u);
  for (uint32_t r = 0u; r < rwi_u16(set, 0u) && spend(m); ++r) {
    rwi_bytes rule = rwi_at16(set, 2u + 2u * r);
    count = rwi_u16(rule, 0u);
    records = rwi_u16(rule, 2u);
    w.at = rwi_from(rule, 4u);
    if (count > 0u && match_input(m, i, &w, (int)count, at))
      return apply_nested(m, at, (int)count, rwi_from(rule, 2u + 2u * count), records);
  }
  return -1;
}

/* The four lists of a rule with context: what comes before, the input, what comes after, and what
 * to do. `rest`: the input does not list its first glyph. */
typedef struct chain {
  uint32_t before, input, after, records;
  rwi_bytes before_at, input_at, after_at, records_at;
} chain;

static chain read_chain(rwi_bytes b, bool rest) {
  chain c;
  uint32_t at = 2u;
  c.before = rwi_u16(b, 0u);
  c.before_at = rwi_from(b, at);
  at += 2u * c.before;
  c.input = rwi_u16(b, at);
  c.input_at = rwi_from(b, at + 2u);
  at += 2u + 2u * (rest && c.input > 0u ? c.input - 1u : c.input);
  c.after = rwi_u16(b, at);
  c.after_at = rwi_from(b, at + 2u);
  at += 2u + 2u * c.after;
  c.records = rwi_u16(b, at);
  c.records_at = rwi_from(b, at + 2u);
  return c;
}

static int apply_chain(machine *m, int i, const chain *c, int how, const rwi_bytes classes[3]) {
  int at[MAX_INPUT];
  wanted before = {how, c->before_at, classes[0]}, input = {how, c->input_at, classes[1]},
         after = {how, c->after_at, classes[2]};
  if (c->input == 0u || !match_input(m, i, &input, (int)c->input, at) ||
      !match_around(m, at[c->input - 1u], 1, &after, c->after, i) ||
      !match_around(m, i, -1, &before, c->before, i))
    return -1;
  return apply_nested(m, at, (int)c->input, c->records_at, c->records);
}

static int apply_chained(machine *m, rwi_bytes t, int i) {
  uint32_t format = rwi_u16(t, 0u), glyph = m->b->items[i].glyph;
  rwi_bytes sources[3] = {t, t, t}, set;
  int index;
  if (format == 3u) {
    chain c = read_chain(rwi_from(t, 2u), false);
    if (covered(rwi_from(t, rwi_u16(c.input_at, 0u)), glyph) < 0)
      return -1;
    c.input_at = rwi_from(c.input_at, 2u);
    return apply_chain(m, i, &c, LISTS, sources);
  }
  index = covered(rwi_at16(t, 2u), glyph);
  if (index < 0 || format > 2u)
    return -1;
  if (format == 2u) {
    for (uint32_t k = 0u; k < 3u; ++k)
      sources[k] = rwi_at16(t, 4u + 2u * k);
    set = rwi_at16(t, 12u + 2u * class_of(sources[1], glyph));
  } else {
    set = rwi_at16(t, 6u + 2u * (uint32_t)index);
  }
  for (uint32_t r = 0u; r < rwi_u16(set, 0u) && spend(m); ++r) {
    chain c = read_chain(rwi_at16(set, 2u + 2u * r), true);
    int end = apply_chain(m, i, &c, format == 1u ? GLYPHS : CLASSES, sources);
    if (end >= 0)
      return end;
  }
  return -1;
}

/* ---- Substitution ---- */

static void replace(machine *m, rwi_item *i, uint32_t glyph, uint8_t flags) {
  i->glyph = glyph;
  i->flags |= RWI_ITEM_SUBSTITUTED | flags;
  if (rwi_at16(m->face->gdef, 4u).size)
    classify(m->face, i);
  else if (flags & RWI_ITEM_LIGATED)
    i->kind = RWI_CLASS_LIGATURE;
}

static int substitute_several(machine *m, rwi_bytes t, int i) {
  int index = covered(rwi_at16(t, 2u), m->b->items[i].glyph);
  rwi_bytes sequence = index >= 0 ? rwi_at16(t, 6u + 2u * (uint32_t)index) : rwi_part(t, 0u, 0u);
  uint32_t count = rwi_u16(sequence, 0u);
  if (index < 0 || !sequence.size)
    return -1;
  if (count == 0u) {
    if (i > 0)
      rwi_glyphs_merge(m->b, i - 1, i + 1);
    else if (m->b->count > 1)
      rwi_glyphs_merge(m->b, 0, 2);
    rwi_glyphs_remove(m->b, i);
    return i;
  }
  if (count > (uint32_t)(m->b->limit - m->b->count))
    return -1;
  for (uint32_t k = 1u; k < count; ++k) {
    if (!rwi_glyphs_insert(m->b, i))
      return -1;
  }
  for (uint32_t k = 0u; k < count; ++k) {
    rwi_item *item = &m->b->items[(uint32_t)i + k];
    replace(m, item, rwi_u16(sequence, 2u + 2u * k), count > 1u ? RWI_ITEM_MULTIPLIED : 0u);
    if (count > 1u && !item->ligature)
      item->component = (uint8_t)k;
  }
  return i + (int)count;
}

static int parts_of(const rwi_item *i) {
  return i->kind == RWI_CLASS_LIGATURE && i->ligature && i->parts > 0u ? i->parts : 1;
}

/* Puts one glyph in the place of several. Marks between them stay, and remember on which part of
 * the ligature they are. */
static void ligate(machine *m, const int *at, int count, uint32_t glyph) {
  rwi_glyphs *b = m->b;
  rwi_item *first = &b->items[at[0]];
  bool marks = first->kind == RWI_CLASS_MARK, base = first->kind == RWI_CLASS_BASE, whole;
  uint8_t id = 0u, last_id = first->ligature;
  int last_parts = parts_of(first), so_far = last_parts, total = 0;
  for (int k = 0; k < count; ++k) {
    total += parts_of(&b->items[at[k]]);
    if (k > 0 && b->items[at[k]].kind != RWI_CLASS_MARK)
      base = marks = false;
  }
  whole = !base && !marks; /* otherwise it is still a letter with marks, or a mark */
  rwi_glyphs_merge(b, at[0], at[count - 1] + 1);
  if (whole) {
    id = b->ligatures = b->ligatures == 255u ? 1u : (uint8_t)(b->ligatures + 1u);
    first->ligature = id;
    first->component = 0u;
    first->parts = (uint8_t)(total < 255 ? total : 255);
  }
  replace(m, first, glyph, RWI_ITEM_LIGATED);
  first->flags &= (uint8_t)~RWI_ITEM_MULTIPLIED;
  for (int k = 1, gone = 0, from = at[0] + 1; k < count; ++k) {
    int to = at[k] - gone;
    for (int i = from; i < to && whole; ++i) {
      int part = b->items[i].component ? b->items[i].component : last_parts;
      part = so_far - last_parts + (part < last_parts ? part : last_parts);
      b->items[i].ligature = id;
      b->items[i].component = (uint8_t)part;
    }
    last_id = b->items[to].ligature;
    last_parts = parts_of(&b->items[to]);
    so_far += last_parts;
    rwi_glyphs_remove(b, to);
    ++gone;
    from = to;
    if (k == count - 1 && !marks && last_id) { /* marks that were on the last one */
      for (int i = from; i < b->count && b->items[i].ligature == last_id; ++i) {
        int part = b->items[i].component;
        if (!part)
          break;
        part = so_far - last_parts + (part < last_parts ? part : last_parts);
        b->items[i].ligature = id;
        b->items[i].component = (uint8_t)part;
      }
    }
  }
}

static int substitute_ligature(machine *m, rwi_bytes t, int i) {
  int index = covered(rwi_at16(t, 2u), m->b->items[i].glyph), at[MAX_INPUT];
  rwi_bytes set = index >= 0 ? rwi_at16(t, 6u + 2u * (uint32_t)index) : rwi_part(t, 0u, 0u);
  for (uint32_t k = 0u; k < rwi_u16(set, 0u) && spend(m); ++k) {
    rwi_bytes ligature = rwi_at16(set, 2u + 2u * k);
    int count = (int)rwi_u16(ligature, 2u);
    wanted w = {GLYPHS, rwi_from(ligature, 4u), ligature};
    if (count == 1) {
      replace(m, &m->b->items[i], rwi_u16(ligature, 0u), 0u);
      return i + 1;
    }
    if (count > 1 && match_input(m, i, &w, count, at)) {
      ligate(m, at, count, rwi_u16(ligature, 0u));
      return i + 1;
    }
  }
  return -1;
}

static int substitute_backwards(machine *m, rwi_bytes t, int i) {
  int index = covered(rwi_at16(t, 2u), m->b->items[i].glyph);
  uint32_t before = rwi_u16(t, 4u), after = rwi_u16(t, 6u + 2u * before);
  uint32_t glyphs = 8u + 2u * (before + after);
  wanted w = {LISTS, rwi_from(t, 6u), t};
  if (index < 0 || (uint32_t)index >= rwi_u16(t, glyphs) || !match_around(m, i, -1, &w, before, i))
    return -1;
  w.at = rwi_from(t, 8u + 2u * before);
  if (!match_around(m, i, 1, &w, after, i))
    return -1;
  replace(m, &m->b->items[i], rwi_u16(t, glyphs + 2u + 2u * (uint32_t)index), 0u);
  return i + 1;
}

static int substitute(machine *m, uint32_t type, rwi_bytes t, int i) {
  rwi_item *item = &m->b->items[i];
  int index;
  switch (type) {
  case 1:
    index = covered(rwi_at16(t, 2u), item->glyph);
    if (index < 0)
      return -1;
    if (rwi_u16(t, 0u) == 1u)
      replace(m, item, (item->glyph + rwi_u16(t, 4u)) & 0xffffu, 0u);
    else if ((uint32_t)index < rwi_u16(t, 4u))
      replace(m, item, rwi_u16(t, 6u + 2u * (uint32_t)index), 0u);
    else
      return -1;
    return i + 1;
  case 2:
    return substitute_several(m, t, i);
  case 3: { /* the first of the alternatives */
    rwi_bytes set;
    index = covered(rwi_at16(t, 2u), item->glyph);
    set = index >= 0 ? rwi_at16(t, 6u + 2u * (uint32_t)index) : rwi_part(t, 0u, 0u);
    if (rwi_u16(set, 0u) == 0u)
      return -1;
    replace(m, item, rwi_u16(set, 2u), 0u);
    return i + 1;
  }
  case 4:
    return substitute_ligature(m, t, i);
  case 5:
    return apply_context(m, t, i);
  case 6:
    return apply_chained(m, t, i);
  case 8:
    return substitute_backwards(m, t, i);
  default:
    return -1;
  }
}

/* ---- Positioning ---- */

/* The change of a value in a variable font. */
static int variation(const machine *m, rwi_bytes base, uint32_t at) {
  rwi_bytes device = rwi_at16(base, at);
  float v;
  if (!m->face->varied || rwi_u16(device, 4u) != 0x8000u || rwi_u16(m->face->gdef, 2u) < 3u)
    return 0;
  v = rwi_variation_delta(m->face, rwi_at32(m->face->gdef, 14u), rwi_u16(device, 0u),
                          rwi_u16(device, 2u));
  return (int)(v < 0.0f ? v - 0.5f : v + 0.5f);
}

/* A value record; `base` is what its offsets begin at. */
static void adjust(const machine *m, rwi_item *item, rwi_bytes base, rwi_bytes t, uint32_t at,
                   uint32_t format) {
  int values[4] = {0, 0, 0, 0};
  for (uint32_t k = 0u; k < 4u; ++k) {
    if (format & (1u << k)) {
      values[k] = rwi_i16(t, at);
      at += 2u;
    }
  }
  for (uint32_t k = 0u; k < 4u; ++k) {
    if (format & (16u << k)) {
      rwi_bytes offset = {base.at, base.size};
      uint32_t device = rwi_u16(t, at);
      if (device && m->face->varied) {
        rwi_bytes d = rwi_from(offset, device);
        if (rwi_u16(d, 4u) == 0x8000u && rwi_u16(m->face->gdef, 2u) >= 3u) {
          float v = rwi_variation_delta(m->face, rwi_at32(m->face->gdef, 14u), rwi_u16(d, 0u),
                                        rwi_u16(d, 2u));
          values[k] += (int)(v < 0.0f ? v - 0.5f : v + 0.5f);
        }
      }
      at += 2u;
    }
  }
  item->x += values[0];
  item->y += values[1];
  item->advance += values[2];
}

static uint32_t value_size(uint32_t format) {
  uint32_t n = 0u;
  for (; format; format &= format - 1u)
    n += 2u;
  return n;
}

static void anchor(const machine *m, rwi_bytes a, int *x, int *y) {
  *x = rwi_i16(a, 2u);
  *y = rwi_i16(a, 4u);
  if (rwi_u16(a, 0u) == 3u) {
    *x += variation(m, a, 6u);
    *y += variation(m, a, 8u);
  }
}

static int position_pair(machine *m, rwi_bytes t, int i) {
  rwi_item *items = m->b->items;
  int index = covered(rwi_at16(t, 2u), items[i].glyph), next;
  uint32_t first = rwi_u16(t, 4u), second = rwi_u16(t, 6u), glyph;
  uint32_t size = value_size(first), both = size + value_size(second);
  if (index < 0)
    return -1;
  next = next_match(m, i, 1, NULL, 0u, false, i);
  if (next < 0)
    return -1;
  glyph = items[next].glyph;
  if (rwi_u16(t, 0u) == 1u) {
    rwi_bytes set = rwi_at16(t, 10u + 2u * (uint32_t)index);
    uint32_t lo = 0u, hi = (uint32_t)index < rwi_u16(t, 8u) ? rwi_u16(set, 0u) : 0u;
    while (lo < hi) {
      uint32_t mid = (lo + hi) / 2u, at = 2u + mid * (2u + both), g = rwi_u16(set, at);
      if (g == glyph) {
        adjust(m, &items[i], set, set, at + 2u, first);
        adjust(m, &items[next], set, set, at + 2u + size, second);
        return second ? next + 1 : next;
      }
      if (g < glyph)
        lo = mid + 1u;
      else
        hi = mid;
    }
    return -1;
  }
  if (rwi_u16(t, 0u) == 2u) {
    uint32_t a = class_of(rwi_at16(t, 8u), items[i].glyph), b = class_of(rwi_at16(t, 10u), glyph);
    uint32_t at = 16u + (a * rwi_u16(t, 14u) + b) * both;
    if (a >= rwi_u16(t, 12u) || b >= rwi_u16(t, 14u))
      return -1;
    adjust(m, &items[i], t, t, at, first);
    adjust(m, &items[next], t, t, at + size, second);
    return second ? next + 1 : next;
  }
  return -1;
}

static void attach(rwi_glyphs *b, int mark, int base, bool cursive) {
  int distance = base - mark;
  b->items[mark].attached = (int16_t)(distance > -32768 && distance < 32768 ? distance : 0);
  b->items[mark].cursive = cursive;
}

/* What an item was attached to is attached to the item from now on, and so on. */
static void turn_around(rwi_glyphs *b, int i, int parent) {
  int distance = b->items[i].attached, next = i + distance;
  if (!distance || !b->items[i].cursive)
    return;
  b->items[i].attached = 0;
  if (next == parent || next < 0 || next >= b->count)
    return;
  turn_around(b, next, parent);
  b->items[next].y = -b->items[i].y;
  b->items[next].attached = (int16_t)-distance;
  b->items[next].cursive = true;
}

/* Letters whose strokes run into each other. */
static int position_cursive(machine *m, rwi_bytes t, int i, bool from_right) {
  rwi_item *items = m->b->items;
  int now = covered(rwi_at16(t, 2u), items[i].glyph), then, before, child = i, parent;
  int exit_x, exit_y, entry_x, entry_y, y, d;
  rwi_bytes entry = now >= 0 ? rwi_at16(t, 6u + 4u * (uint32_t)now) : rwi_part(t, 0u, 0u), exit;
  if (!entry.size)
    return -1;
  before = next_match(m, i, -1, NULL, 0u, false, i);
  if (before < 0)
    return -1;
  then = covered(rwi_at16(t, 2u), items[before].glyph);
  exit = then >= 0 ? rwi_at16(t, 8u + 4u * (uint32_t)then) : rwi_part(t, 0u, 0u);
  if (!exit.size)
    return -1;
  anchor(m, exit, &exit_x, &exit_y);
  anchor(m, entry, &entry_x, &entry_y);
  if (m->b->rtl) {
    d = exit_x + items[before].x;
    items[before].advance -= d;
    items[before].x -= d;
    items[i].advance = entry_x + items[i].x;
  } else {
    items[before].advance = exit_x + items[before].x;
    d = entry_x + items[i].x;
    items[i].advance -= d;
    items[i].x -= d;
  }
  /* One of them moves up or down to where the other one is. */
  parent = i;
  child = before;
  y = entry_y - exit_y;
  if (!from_right) {
    child = i;
    parent = before;
    y = -y;
  }
  turn_around(m->b, child, parent);
  attach(m->b, child, parent, true);
  items[child].y = y;
  if (items[parent].attached == -items[child].attached)
    items[parent].attached = 0;
  return i + 1;
}

static int attach_mark(machine *m, rwi_bytes marks, uint32_t mark, rwi_bytes to, int i, int base) {
  int bx, by, mx, my;
  anchor(m, to, &bx, &by);
  anchor(m, rwi_at16(marks, 4u + 4u * mark), &mx, &my);
  m->b->items[i].x = bx - mx;
  m->b->items[i].y = by - my;
  attach(m->b, i, base, false);
  return i + 1;
}

/* Marks on letters, on ligatures, and on other marks. */
static int position_mark(machine *m, uint32_t type, rwi_bytes t, int i) {
  const rwi_item *items = m->b->items;
  int mark = covered(rwi_at16(t, 2u), items[i].glyph), base = i, on;
  uint32_t classes = rwi_u16(t, 6u), c, ignore = m->ignore;
  rwi_bytes marks = rwi_at16(t, 8u), bases = rwi_at16(t, 10u), to;
  if (mark < 0 || (uint32_t)mark >= rwi_u16(marks, 0u))
    return -1;
  c = rwi_u16(marks, 2u + 4u * (uint32_t)mark);
  if (type == 6u)
    m->ignore &= ~(uint32_t)(RWI_CLASS_BASE | RWI_CLASS_LIGATURE | RWI_CLASS_MARK);
  else
    m->ignore = RWI_CLASS_MARK;
  for (;;) {
    base = next_match(m, base, -1, NULL, 0u, true, i);
    /* Of a glyph that became several, marks go on the first one, unless there are marks between. */
    if (base > 0 && type == 4u && (items[base].flags & RWI_ITEM_MULTIPLIED) &&
        items[base].component > 0u && !items[base].ligature &&
        items[base - 1].kind != RWI_CLASS_MARK && (items[base - 1].flags & RWI_ITEM_MULTIPLIED) &&
        items[base - 1].component + 1 == items[base].component &&
        covered(rwi_at16(t, 4u), items[base].glyph) < 0)
      continue;
    break;
  }
  m->ignore = ignore;
  if (base < 0)
    return -1;
  on = covered(rwi_at16(t, 4u), items[base].glyph);
  if (on < 0 || (uint32_t)on >= rwi_u16(bases, 0u) || c >= classes)
    return -1;
  if (type == 5u) {
    rwi_bytes ligature = rwi_at16(bases, 2u + 2u * (uint32_t)on);
    uint32_t parts = rwi_u16(ligature, 0u), part = items[i].component;
    if (parts == 0u)
      return -1;
    if (!items[base].ligature || items[base].ligature != items[i].ligature || part == 0u ||
        part > parts)
      part = parts;
    to = rwi_at16(ligature, 2u + 2u * ((part - 1u) * classes + c));
  } else {
    if (type == 6u) {
      const rwi_item *a = &items[i], *b = &items[base];
      bool same = a->ligature == b->ligature
                      ? !a->ligature || a->component == b->component
                      : (a->ligature && !a->component) || (b->ligature && !b->component);
      if (b->kind != RWI_CLASS_MARK || !same)
        return -1;
    }
    to = rwi_at16(bases, 2u + 2u * ((uint32_t)on * classes + c));
  }
  return to.size ? attach_mark(m, marks, (uint32_t)mark, to, i, base) : -1;
}

static int position(machine *m, uint32_t type, rwi_bytes t, int i, bool from_right) {
  rwi_item *item = &m->b->items[i];
  switch (type) {
  case 1: {
    int index = covered(rwi_at16(t, 2u), item->glyph);
    uint32_t format = rwi_u16(t, 4u), at = 6u;
    if (index < 0)
      return -1;
    if (rwi_u16(t, 0u) == 2u) {
      if ((uint32_t)index >= rwi_u16(t, 6u))
        return -1;
      at = 8u + (uint32_t)index * value_size(format);
    }
    adjust(m, item, t, t, at, format);
    return i + 1;
  }
  case 2:
    return position_pair(m, t, i);
  case 3:
    return position_cursive(m, t, i, from_right);
  case 4:
  case 5:
  case 6:
    return position_mark(m, type, t, i);
  case 7:
    return apply_context(m, t, i);
  case 8:
    return apply_chained(m, t, i);
  default:
    return -1;
  }
}

/* ---- Lookups ---- */

static rwi_bytes lookup_at(rwi_bytes table, uint32_t index) {
  rwi_bytes list = rwi_at16(table, 8u);
  return index < rwi_u16(list, 0u) ? rwi_at16(list, 2u + 2u * index) : rwi_part(table, 0u, 0u);
}

/* The type of a lookup, and its parts, which may be further away than usual. */
static uint32_t real_type(rwi_bytes lookup, bool positioning, bool *far) {
  uint32_t type = rwi_u16(lookup, 0u);
  *far = type == (positioning ? 9u : 7u);
  return *far ? rwi_u16(rwi_at16(lookup, 6u), 2u) : type;
}

static rwi_bytes subtable(rwi_bytes lookup, uint32_t k, bool far) {
  rwi_bytes t = rwi_at16(lookup, 6u + 2u * k);
  return far ? rwi_at32(t, 4u) : t;
}

static void enter(machine *m, rwi_bytes lookup) {
  uint32_t flags = rwi_u16(lookup, 2u);
  m->ignore = ignored_kinds(flags);
  m->mark_set = flags & USE_MARK_SET ? rwi_u16(lookup, 6u + 2u * rwi_u16(lookup, 4u)) : 0u;
}

static int apply_lookup(machine *m, rwi_bytes lookup, uint32_t type, bool far, int i) {
  bool from_right = rwi_u16(lookup, 2u) & 1u;
  for (uint32_t k = 0u; k < rwi_u16(lookup, 4u) && spend(m); ++k) {
    rwi_bytes t = subtable(lookup, k, far);
    int end = m->positioning ? position(m, type, t, i, from_right) : substitute(m, type, t, i);
    if (end >= 0)
      return end;
  }
  return -1;
}

static int apply_at(machine *m, uint32_t index, int i) {
  rwi_bytes lookup = lookup_at(m->table, index);
  uint32_t ignore = m->ignore, set = m->mark_set;
  bool far;
  uint32_t type = real_type(lookup, m->positioning, &far);
  int end = -1;
  if (m->nesting >= MAX_NESTING || !lookup.size)
    return -1;
  ++m->nesting;
  enter(m, lookup);
  if (!is_ignored(m, &m->b->items[i]))
    end = apply_lookup(m, lookup, type, far, i);
  --m->nesting;
  m->ignore = ignore;
  m->mark_set = set;
  return end;
}

static void apply_everywhere(machine *m, const rwi_lookup_use *use) {
  rwi_bytes lookup = lookup_at(m->table, use->lookup);
  rwi_glyphs *b = m->b;
  bool far, backwards;
  uint32_t type = real_type(lookup, m->positioning, &far);
  m->mask = use->mask;
  m->flags = use->flags;
  m->nesting = 0;
  enter(m, lookup);
  backwards = !m->positioning && type == 8u;
  for (int i = backwards ? b->count - 1 : 0; i >= 0 && i < b->count && !b->failed;) {
    int end = -1;
    if ((b->items[i].mask & use->mask) && !is_ignored(m, &b->items[i]))
      end = apply_lookup(m, lookup, type, far, i);
    if (backwards)
      --i;
    else
      i = end >= 0 ? end : i + 1;
    if (b->budget < 0)
      break;
  }
}

void rwi_substitute(const rwi_face *f, const rwi_plan *p, int stage, rwi_glyphs *b) {
  machine m = {0};
  m.face = f;
  m.b = b;
  m.table = f->gsub;
  for (int i = 0; i < p->substitution_count; ++i) {
    if (p->substitutions[i].stage == stage)
      apply_everywhere(&m, &p->substitutions[i]);
  }
}

void rwi_position(const rwi_face *f, const rwi_plan *p, rwi_glyphs *b) {
  machine m = {0};
  m.face = f;
  m.b = b;
  m.table = f->gpos;
  m.positioning = true;
  for (int i = 0; i < p->position_count; ++i)
    apply_everywhere(&m, &p->positions[i]);
}

/* ---- Would it apply? ---- */

#define MAX_RULES 2000u /* that are looked at for a question */

static uint32_t at_most(uint32_t count) { return count < MAX_RULES ? count : MAX_RULES; }

static bool would_match(const wanted *w, const uint32_t *glyphs, int count, uint32_t input) {
  if (input != (uint32_t)count)
    return false;
  for (int k = 1; k < count; ++k) {
    if (!matches(w, (uint32_t)k - 1u, glyphs[k]))
      return false;
  }
  return true;
}

static bool would_apply(rwi_bytes t, uint32_t type, const uint32_t *glyphs, int count,
                        bool without_context) {
  uint32_t format = rwi_u16(t, 0u);
  bool chained = type == 6u;
  int index = type == 6u && format == 3u ? 0 : covered(rwi_at16(t, 2u), glyphs[0]);
  if (type == 5u && format == 3u)
    index = covered(rwi_at16(t, 6u), glyphs[0]);
  if (index < 0)
    return false;
  if (type <= 3u)
    return count == 1;
  if (type == 4u) {
    rwi_bytes set = rwi_at16(t, 6u + 2u * (uint32_t)index);
    for (uint32_t k = 0u; k < at_most(rwi_u16(set, 0u)); ++k) {
      rwi_bytes ligature = rwi_at16(set, 2u + 2u * k);
      wanted w = {GLYPHS, rwi_from(ligature, 4u), ligature};
      if (would_match(&w, glyphs, count, rwi_u16(ligature, 2u)))
        return true;
    }
    return false;
  }
  if (type != 5u && type != 6u)
    return false;
  if (format == 3u) {
    chain c = {0};
    wanted w = {LISTS, rwi_from(t, 8u), t};
    if (!chained)
      return would_match(&w, glyphs, count, rwi_u16(t, 2u));
    c = read_chain(rwi_from(t, 2u), false);
    w.at = rwi_from(c.input_at, 2u);
    return covered(rwi_from(t, rwi_u16(c.input_at, 0u)), glyphs[0]) >= 0 &&
           (!without_context || (c.before == 0u && c.after == 0u)) &&
           would_match(&w, glyphs, count, c.input);
  }
  {
    rwi_bytes classes = chained ? rwi_at16(t, 6u) : rwi_at16(t, 4u);
    uint32_t c = format == 2u ? class_of(classes, glyphs[0]) : (uint32_t)index;
    rwi_bytes set = rwi_at16(t, (format == 1u ? 6u : chained ? 12u : 8u) + 2u * c);
    for (uint32_t k = 0u; k < at_most(rwi_u16(set, 0u)); ++k) {
      rwi_bytes rule = rwi_at16(set, 2u + 2u * k);
      wanted w = {format == 1u ? GLYPHS : CLASSES, rwi_from(rule, 4u), classes};
      chain ch = {0};
      if (chained) {
        ch = read_chain(rule, true);
        w.at = ch.input_at;
      }
      if ((!without_context || (ch.before == 0u && ch.after == 0u)) &&
          would_match(&w, glyphs, count, chained ? ch.input : rwi_u16(rule, 0u)))
        return true;
    }
  }
  return false;
}

bool rwi_would_substitute(const rwi_face *f, const rwi_plan *p, uint32_t mask,
                          const uint32_t *glyphs, int count, bool without_context) {
  for (int i = 0; i < p->substitution_count; ++i) {
    rwi_bytes lookup;
    uint32_t type;
    bool far;
    if (p->substitutions[i].mask != mask)
      continue;
    lookup = lookup_at(f->gsub, p->substitutions[i].lookup);
    type = real_type(lookup, false, &far);
    for (uint32_t k = 0u; k < at_most(rwi_u16(lookup, 4u)); ++k) {
      if (would_apply(subtable(lookup, k, far), type, glyphs, count, without_context))
        return true;
    }
  }
  return false;
}

/* ---- Plans ---- */

static rwi_bytes find_tag(rwi_bytes list, uint32_t head, const char *tag) {
  uint32_t count = rwi_u16(list, head);
  for (uint32_t i = 0u; i < count; ++i) {
    uint32_t at = head + 2u + 6u * i;
    if (at + 6u <= list.size && memcmp(list.at + at, tag, 4u) == 0)
      return rwi_at16(list, at + 4u);
  }
  return rwi_part(list, 0u, 0u);
}

/* What a table has for a script: that of the newest specification first. */
static rwi_bytes find_script(rwi_bytes table, rwi_script script, bool *old_spec) {
  static const struct {
    rwi_script script;
    char tags[2][5];
  } newer[] = {{RWI_SCRIPT_DEVANAGARI, {"dev3", "dev2"}}, {RWI_SCRIPT_BENGALI, {"bng3", "bng2"}},
               {RWI_SCRIPT_GURMUKHI, {"gur3", "gur2"}},   {RWI_SCRIPT_GUJARATI, {"gjr3", "gjr2"}},
               {RWI_SCRIPT_ORIYA, {"ory3", "ory2"}},      {RWI_SCRIPT_TAMIL, {"tml3", "tml2"}},
               {RWI_SCRIPT_TELUGU, {"tel3", "tel2"}},     {RWI_SCRIPT_KANNADA, {"knd3", "knd2"}},
               {RWI_SCRIPT_MALAYALAM, {"mlm3", "mlm2"}},  {RWI_SCRIPT_MYANMAR, {"mym2", "mym2"}}};
  rwi_bytes list = rwi_at16(table, 4u), found = rwi_part(list, 0u, 0u);
  *old_spec = false;
  for (size_t i = 0u; i < sizeof(newer) / sizeof(newer[0]); ++i) {
    if (newer[i].script == script) {
      /* The third specification is the second one but for its order of features. */
      found = find_tag(list, 0u, newer[i].tags[1]);
      *old_spec = !found.size;
    }
  }
  if (!found.size)
    found = find_tag(list, 0u, rwi_script_tags[script]);
  if (!found.size)
    found = find_tag(list, 0u, "DFLT");
  if (!found.size)
    found = find_tag(list, 0u, "dflt");
  if (!found.size)
    found = find_tag(list, 0u, "latn");
  return rwi_at16(found, 0u); /* its default language */
}

static int by_place(const void *a, const void *b) {
  const rwi_lookup_use *x = a, *y = b;
  if (x->stage != y->stage)
    return x->stage < y->stage ? -1 : 1;
  return (x->lookup > y->lookup) - (x->lookup < y->lookup);
}

/* Collects the lookups of a feature. */
static void add_feature(rwi_plan *p, rwi_bytes feature, const rwi_feature *f, rwi_lookup_use **list,
                        int *count) {
  uint32_t n = rwi_u16(feature, 2u);
  void *grown;
  if (*count + (int)n > MAX_LOOKUPS)
    return;
  grown = realloc(*list, ((size_t)*count + n + 1u) * sizeof(**list));
  if (!grown)
    return;
  *list = grown;
  for (uint32_t i = 0u; i < n; ++i) {
    rwi_lookup_use *use = &(*list)[(*count)++];
    use->lookup = (uint16_t)rwi_u16(feature, 4u + 2u * i);
    use->stage = f->stage;
    use->flags = f->flags;
    use->mask = f->mask ? f->mask : RWI_EVERYWHERE;
  }
  p->masks |= f->mask;
}

static void read_table(rwi_plan *p, rwi_bytes table, const rwi_feature *features, int count,
                       rwi_lookup_use **list, int *used, bool positioning) {
  bool old_spec;
  rwi_bytes system = find_script(table, p->script, &old_spec), all = rwi_at16(table, 6u);
  uint32_t required = rwi_u16(system, 2u);
  int kept = 0;
  if (!system.size)
    return;
  if (!positioning)
    p->old_spec = old_spec;
  if (required != 0xffffu && required < rwi_u16(all, 0u)) {
    static const rwi_feature first = {"", 0, 0, 0};
    add_feature(p, rwi_at16(all, 6u + 6u * required), &first, list, used);
  }
  for (uint32_t i = 0u; i < rwi_u16(system, 4u); ++i) {
    uint32_t at = 2u + 6u * rwi_u16(system, 6u + 2u * i);
    if (rwi_u16(system, 6u + 2u * i) >= rwi_u16(all, 0u) || at + 6u > all.size)
      continue;
    for (int k = 0; k < count; ++k) {
      if (memcmp(all.at + at, features[k].tag, 4u) != 0)
        continue;
      add_feature(p, rwi_at16(all, at + 4u), &features[k], list, used);
      p->has_kern = p->has_kern || (positioning && strcmp(features[k].tag, "kern") == 0);
      p->has_mark = p->has_mark || (positioning && strcmp(features[k].tag, "mark") == 0);
      break;
    }
  }
  if (*used > 0)
    qsort(*list, (size_t)*used, sizeof(**list), by_place);
  for (int i = 0; i < *used; ++i) { /* each lookup once in a stage, for all who want it */
    rwi_lookup_use *use = &(*list)[i], *last = kept > 0 ? &(*list)[kept - 1] : NULL;
    if (last && last->stage == use->stage && last->lookup == use->lookup) {
      last->mask |= use->mask;
      last->flags &= use->flags;
    } else {
      (*list)[kept++] = *use;
    }
  }
  *used = kept;
}

rwi_plan *rwi_plan_make(const rwi_face *f, rwi_script script, bool rtl, const rwi_feature *features,
                        int count) {
  rwi_plan *p = calloc(1u, sizeof(*p));
  if (!p)
    return NULL;
  p->script = script;
  p->rtl = rtl;
  read_table(p, f->gsub, features, count, &p->substitutions, &p->substitution_count, false);
  read_table(p, f->gpos, features, count, &p->positions, &p->position_count, true);
  return p;
}

void rwi_plan_free(rwi_plan *p) {
  if (!p)
    return;
  free(p->substitutions);
  free(p->positions);
  free(p);
}
