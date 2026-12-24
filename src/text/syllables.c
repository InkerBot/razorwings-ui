/* Scripts that descend from Brahmi. They are written in syllables: a consonant, others that are
 * reduced to a part of themselves around it, and a vowel that can be on any side. What is written
 * first is not always what is spoken, and typed, first. This follows the specifications for fonts
 * of these scripts, and where they leave something open, what fonts have come to expect. */
#include "shape.h"

#include <string.h>

/* ---- What the characters are ---- */

typedef enum category {
  X, /* does not belong to a syllable */
  CONSONANT,
  VOWEL, /* one that stands alone */
  NUKTA,
  HALANT, /* takes the vowel away and joins consonants */
  NON_JOINER,
  JOINER,
  MATRA, /* a dependent vowel */
  MODIFIER,
  ACCENT,
  PLACEHOLDER,
  REGISTER,
  MATRA_AFTER, /* one that can come after a modifier */
  REPHA,
  RA,
  MEDIAL,
  SYMBOL,
  STACKED,
  /* Khmer */
  VOWEL_ABOVE,
  VOWEL_BELOW,
  VOWEL_BEFORE,
  VOWEL_AFTER,
  ROBATIC,
  X_GROUP,
  Y_GROUP,
  /* Myanmar */
  ASAT,
  DOT_BELOW,
  MEDIAL_HA,
  MEDIAL_LA,
  MEDIAL_RA,
  MEDIAL_WA,
  MEDIAL_YA,
  PWO_TONE,
  VARIATION
} category;

/* Where things go around the consonant that carries the syllable, in this order. */
typedef enum place {
  AT_START,
  REPH_TO_BE,
  PRE_MATRA,
  PRE_CONSONANT,
  BASE,
  AFTER_MAIN,
  ABOVE,
  BEFORE_SUB,
  BELOW,
  AFTER_SUB,
  BEFORE_POST,
  POST,
  AFTER_POST,
  AT_END_OF_SYLLABLE,
  AT_END
} place;

enum {
  RPHF = 1u << 1,
  PREF = 1u << 2,
  BLWF = 1u << 3,
  ABVF = 1u << 4,
  HALF = 1u << 5,
  PSTF = 1u << 6,
  INIT = 1u << 7,
  CFAR = 1u << 8
};

typedef struct range {
  rwi_glyphs *b;
  int start, end;
} range;

static bool is_one_of(const rwi_item *i, uint32_t set) {
  /* Once a halant is part of a ligature it does not count any more. */
  return !(i->flags & RWI_ITEM_LIGATED) && i->category < 32u && (set >> i->category & 1u);
}
static bool has(const rwi_item *i, uint32_t set) {
  return i->category < 32u && (set >> i->category & 1u);
}
#define IS(c) (1u << (c))
#define CONSONANTS (IS(CONSONANT) | IS(STACKED) | IS(RA) | IS(MEDIAL) | IS(VOWEL) | IS(PLACEHOLDER))
#define JOINERS (IS(JOINER) | IS(NON_JOINER))
#define MATRAS (IS(MATRA) | IS(MATRA_AFTER))

static bool is_ligature(const rwi_item *i) {
  return (i->flags & (RWI_ITEM_LIGATED | RWI_ITEM_MULTIPLIED)) == RWI_ITEM_LIGATED;
}

static void reverse(rwi_glyphs *b, int from, int to) {
  for (--to; from < to; ++from, --to) {
    rwi_item t = b->items[from];
    b->items[from] = b->items[to];
    b->items[to] = t;
  }
}

static void sort_places(range r) {
  for (int i = r.start + 1; i < r.end; ++i) {
    int k = i;
    while (k > r.start && r.b->items[k - 1].position > r.b->items[i].position)
      --k;
    if (k < i)
      rwi_glyphs_move(r.b, i, k);
  }
}

/* The next syllable, as numbered before. */
static bool next_syllable(range *r) {
  r->start = r->end;
  if (r->start >= r->b->count)
    return false;
  while (r->end < r->b->count && r->b->items[r->end].syllable == r->b->items[r->start].syllable)
    ++r->end;
  return true;
}

static void number(rwi_glyphs *b, int from, int to) {
  b->syllables = b->syllables == 255u ? 1u : (uint8_t)(b->syllables + 1u);
  for (int i = from; i < to; ++i)
    b->items[i].syllable = b->syllables;
}

/* A pattern to go through items with. */
typedef struct scan {
  const rwi_glyphs *b;
  int at;
} scan;

static bool see(const scan *s, uint32_t set) {
  return s->at < s->b->count && has(&s->b->items[s->at], set);
}
static bool take(scan *s, uint32_t set) {
  if (!see(s, set))
    return false;
  ++s->at;
  return true;
}
static bool see2(const scan *s, category c) {
  return s->at < s->b->count && s->b->items[s->at].category == c;
}
static bool take2(scan *s, category c) {
  if (!see2(s, c))
    return false;
  ++s->at;
  return true;
}

/* ---- India ---- */

typedef struct indic {
  rwi_script script;
  uint32_t virama;
  place reph;
  bool explicit_reph;          /* only with a joiner */
  bool post_only;              /* forms below occur only after the base */
  uint8_t right, above, below; /* where matras go */
} indic;

static const indic *indic_of(rwi_script s) {
  static const indic all[] = {
      {RWI_SCRIPT_DEVANAGARI, 0x094d, BEFORE_POST, false, false, AFTER_SUB, AFTER_SUB, AFTER_SUB},
      {RWI_SCRIPT_BENGALI, 0x09cd, AFTER_SUB, false, false, AFTER_POST, AFTER_SUB, AFTER_SUB},
      {RWI_SCRIPT_GURMUKHI, 0x0a4d, BEFORE_SUB, false, false, AFTER_POST, AFTER_POST, AFTER_POST},
      {RWI_SCRIPT_GUJARATI, 0x0acd, BEFORE_POST, false, false, AFTER_POST, AFTER_SUB, AFTER_POST},
      {RWI_SCRIPT_ORIYA, 0x0b4d, AFTER_MAIN, false, false, AFTER_POST, AFTER_MAIN, AFTER_SUB},
      {RWI_SCRIPT_TAMIL, 0x0bcd, AFTER_POST, false, false, AFTER_POST, AFTER_SUB, AFTER_POST},
      {RWI_SCRIPT_TELUGU, 0x0c4d, AFTER_POST, true, true, BEFORE_SUB, BEFORE_SUB, BEFORE_SUB},
      {RWI_SCRIPT_KANNADA, 0x0ccd, AFTER_POST, false, true, BEFORE_SUB, BEFORE_SUB, BEFORE_SUB},
      {RWI_SCRIPT_MALAYALAM, 0x0d4d, AFTER_MAIN, false, false, AFTER_POST, AFTER_SUB, AFTER_POST}};
  for (size_t i = 0u; i < sizeof(all) / sizeof(all[0]); ++i) {
    if (all[i].script == s)
      return &all[i];
  }
  return NULL;
}

static bool is_ra(uint32_t cp) {
  static const uint16_t ra[] = {0x0930, 0x09b0, 0x09f0, 0x0a30, 0x0ab0,
                                0x0b30, 0x0bb0, 0x0c30, 0x0cb0, 0x0d30};
  for (size_t i = 0u; i < sizeof(ra) / sizeof(ra[0]); ++i) {
    if (ra[i] == cp)
      return true;
  }
  return false;
}

static category indic_category(uint32_t cp) {
  if (is_ra(cp))
    return RA;
  switch (cp) {
  case 0x0953: /* accents that are used like modifiers */
  case 0x0954:
    return MODIFIER;
  case 0x0a40:
    return MATRA_AFTER;
  case 0x0a51:
    return MATRA;
  case 0x25cc:
  case 0x0980:
  case 0x09fc:
  case 0x0c80:
  case 0x2010:
  case 0x2011:
  case 0x00a0:
    return PLACEHOLDER;
  default:
    break;
  }
  switch ((rwi_syllabic)rwi_char(cp)->syllabic) {
  case RWI_SYL_AVAGRAHA:
    return SYMBOL;
  case RWI_SYL_BINDU:
  case RWI_SYL_VISARGA:
  case RWI_SYL_GEMINATION_MARK:
  case RWI_SYL_SYLLABLE_MODIFIER:
    return MODIFIER;
  case RWI_SYL_CANTILLATION_MARK:
    return ACCENT;
  case RWI_SYL_CONSONANT:
  case RWI_SYL_CONSONANT_DEAD:
  case RWI_SYL_CONSONANT_HEAD_LETTER:
  case RWI_SYL_CONSONANT_INITIAL_POSTFIXED:
    return CONSONANT;
  case RWI_SYL_CONSONANT_FINAL:
  case RWI_SYL_CONSONANT_MEDIAL:
  case RWI_SYL_CONSONANT_SUBJOINED:
  case RWI_SYL_CONSONANT_SUCCEEDING_REPHA:
    return MEDIAL;
  case RWI_SYL_CONSONANT_KILLER:
  case RWI_SYL_PURE_KILLER:
  case RWI_SYL_VOWEL_DEPENDENT:
    return MATRA;
  case RWI_SYL_PLACEHOLDER:
  case RWI_SYL_NUMBER:
  case RWI_SYL_NUMBER_JOINER:
  case RWI_SYL_BRAHMI_JOINING_NUMBER:
    return PLACEHOLDER;
  case RWI_SYL_CONSONANT_PRECEDING_REPHA:
    return REPHA;
  case RWI_SYL_CONSONANT_WITH_STACKER:
    return STACKED;
  case RWI_SYL_VIRAMA:
  case RWI_SYL_INVISIBLE_STACKER:
    return HALANT;
  case RWI_SYL_JOINER:
    return JOINER;
  case RWI_SYL_NON_JOINER:
    return NON_JOINER;
  case RWI_SYL_NUKTA:
  case RWI_SYL_TONE_MARK:
    return NUKTA;
  case RWI_SYL_REGISTER_SHIFTER:
    return REGISTER;
  case RWI_SYL_VOWEL:
  case RWI_SYL_VOWEL_INDEPENDENT:
    return VOWEL;
  default:
    return X;
  }
}

static place matra_place(const indic *c, uint32_t cp) {
  switch ((rwi_positional)rwi_char(cp)->positional) {
  case RWI_POS_LEFT:
    return PRE_MATRA;
  case RWI_POS_RIGHT:
  case RWI_POS_BOTTOM_AND_RIGHT:
  case RWI_POS_TOP_AND_RIGHT:
    if (c->script == RWI_SCRIPT_TELUGU)
      return cp <= 0x0c42u ? BEFORE_SUB : AFTER_SUB;
    if (c->script == RWI_SCRIPT_KANNADA)
      return cp < 0x0cc3u || cp > 0x0cd6u ? BEFORE_SUB : AFTER_SUB;
    return (place)c->right;
  case RWI_POS_TOP:
    return (place)c->above;
  case RWI_POS_BOTTOM:
  case RWI_POS_TOP_AND_BOTTOM:
    return (place)c->below;
  default:
    return AFTER_SUB;
  }
}

/* consonant, joiner?, nukta */
static bool take_nukta(scan *s) {
  scan t = *s;
  bool any = false;
  (void)take(&t, IS(NON_JOINER));
  if (take(&t, IS(REGISTER))) {
    *s = t;
    any = true;
  }
  if (take(s, IS(NUKTA))) {
    any = true;
    (void)take(s, IS(NUKTA));
  }
  return any;
}

static bool take_consonant(scan *s) {
  scan t;
  if (!take(s, IS(CONSONANT) | IS(RA)))
    return false;
  t = *s;
  (void)take(&t, IS(JOINER));
  if (take_nukta(&t) || t.at > s->at)
    *s = t;
  return true;
}

static bool take_halant(scan *s) {
  scan t = *s;
  (void)take(&t, JOINERS);
  if (!take(&t, IS(HALANT)))
    return false;
  if (take(&t, IS(JOINER)))
    (void)take(&t, IS(NUKTA));
  *s = t;
  return true;
}

static void take_tail(scan *s) {
  scan t;
  for (;;) { /* consonants that hang on */
    t = *s;
    if (!take_halant(&t) || !take_consonant(&t))
      break;
    *s = t;
  }
  (void)take(s, IS(MEDIAL));
  t = *s;
  if (take(&t, IS(HALANT)) && take(&t, IS(NON_JOINER))) {
    *s = t;
  } else if (!take_halant(s)) {
    for (;;) {
      t = *s;
      while (take(&t, JOINERS)) {
      }
      if (!take(&t, IS(MATRA))) {
        (void)take(&t, IS(MODIFIER));
        if (!take(&t, IS(MATRA_AFTER)))
          break;
      }
      (void)take(&t, IS(NUKTA));
      (void)take(&t, IS(HALANT));
      *s = t;
    }
  }
  t = *s;
  (void)take(&t, JOINERS);
  if (take(&t, IS(MODIFIER))) {
    (void)take(&t, IS(MODIFIER));
    (void)take(&t, IS(NON_JOINER));
    *s = t;
  }
  while (take(s, IS(ACCENT))) {
  }
}

/* Syllables without a consonant are shown as they are. */
static bool find_indic(rwi_glyphs *b, int start, int *end) {
  scan s = {b, start}, t;
  bool ra_halant;
  if (take(&s, IS(SYMBOL))) {
    (void)take(&s, IS(NUKTA));
    take_tail(&s);
    *end = s.at;
    return false;
  }
  t = s;
  ra_halant = take(&t, IS(RA)) && take(&t, IS(HALANT));
  if (ra_halant && see(&t, IS(VOWEL) | IS(PLACEHOLDER)))
    s = t;
  else if (see(&s, IS(REPHA) | IS(STACKED)))
    ++s.at;
  if (take(&s, IS(VOWEL) | IS(PLACEHOLDER))) {
    (void)take_nukta(&s);
    t = s;
    if (take(&t, IS(JOINER)) && !see(&t, IS(HALANT) | MATRAS | IS(MODIFIER)))
      s = t;
    else
      take_tail(&s);
    *end = s.at;
    return true;
  }
  if (take_consonant(&s)) {
    take_tail(&s);
    *end = s.at;
    return true;
  }
  take_tail(&s);
  *end = s.at > start ? s.at : start + 1;
  return s.at > start && s.b->items[start].category != X;
}

static void prepare_indic(const rwi_plan *p, rwi_glyphs *b) {
  const indic *c = indic_of(p->script);
  for (int i = 0; i < b->count; ++i) {
    rwi_item *item = &b->items[i];
    item->category = (uint8_t)indic_category(item->codepoint);
    item->position = AT_END;
    if (has(item, CONSONANTS))
      item->position = BASE;
    else if (has(item, MATRAS))
      item->position = (uint8_t)matra_place(c, item->codepoint);
    else if (has(item, IS(MODIFIER) | IS(ACCENT) | IS(SYMBOL)))
      item->position = item->codepoint == 0x0b01u ? BEFORE_SUB : AT_END_OF_SYLLABLE;
    if (item->codepoint == 0x0a51u)
      item->position = BELOW;
  }
  for (int i = 0, end; i < b->count; i = end) {
    (void)find_indic(b, i, &end);
    number(b, i, end);
  }
}

/* Whether a consonant has a form below or after others in this font. */
static place consonant_place(const rwi_face *f, const rwi_plan *p, uint32_t consonant,
                             uint32_t virama, bool without_context) {
  const uint32_t around[3] = {virama, consonant, virama};
  for (int i = 0; i < 2; ++i) {
    if (rwi_would_substitute(f, p, BLWF, around + i, 2, without_context))
      return BELOW;
  }
  for (int i = 0; i < 2; ++i) {
    if (rwi_would_substitute(f, p, PSTF, around + i, 2, without_context) ||
        rwi_would_substitute(f, p, PREF, around + i, 2, without_context))
      return POST;
  }
  return BASE;
}

/* The consonant that all others are arranged around: the last one that has no form below or after
 * others. */
static int find_base(const range *r, int limit) {
  const rwi_item *items = r->b->items;
  bool below = false;
  int base = r->end;
  for (int i = r->end - 1; i >= limit; --i) {
    if (has(&items[i], CONSONANTS)) {
      base = i;
      if (items[i].position != BELOW && (items[i].position != POST || below))
        break;
      below = below || items[i].position == BELOW;
    } else if (i > r->start && has(&items[i], IS(JOINER)) && has(&items[i - 1], IS(HALANT))) {
      break; /* asks for a half form */
    }
  }
  return base;
}

static void arrange_indic(const rwi_face *f, const rwi_plan *p, const indic *c, range r) {
  rwi_item *items = r.b->items;
  const int start = r.start, end = r.end;
  bool without_context = !p->old_spec && c->script != RWI_SCRIPT_MALAYALAM, reph = false;
  int limit = start, base, last;
  uint32_t mask;

  if ((p->masks & RPHF) && start + 3 <= end && has(&items[start], IS(RA)) &&
      has(&items[start + 1], IS(HALANT)) &&
      (c->explicit_reph ? has(&items[start + 2], IS(JOINER)) : !has(&items[start + 2], JOINERS))) {
    const uint32_t glyphs[3] = {items[start].glyph, items[start + 1].glyph, items[start + 2].glyph};
    if (rwi_would_substitute(f, p, RPHF, glyphs, 2, without_context) ||
        (c->explicit_reph && rwi_would_substitute(f, p, RPHF, glyphs, 3, without_context))) {
      limit += 2;
      while (limit < end && has(&items[limit], JOINERS))
        ++limit;
      reph = true;
    }
  } else if (has(&items[start], IS(REPHA))) {
    ++limit;
    while (limit < end && has(&items[limit], JOINERS))
      ++limit;
    reph = true;
  }
  base = find_base(&r, limit);
  if (base == end && reph)
    base = start;
  if (reph && base == start && limit - base <= 2) /* the only consonant */
    reph = false;

  for (int i = start; i < base; ++i)
    items[i].position = items[i].position < PRE_CONSONANT ? items[i].position : PRE_CONSONANT;
  if (base < end)
    items[base].position = BASE;
  if (reph)
    items[start].position = REPH_TO_BE;

  if (p->old_spec) { /* there, the halant comes after the consonants it joins */
    for (int i = base + 1; i < end; ++i) {
      int k = end - 1;
      if (!has(&items[i], IS(HALANT)))
        continue;
      while (k > i && !has(&items[k], CONSONANTS) &&
             !(c->script == RWI_SCRIPT_KANNADA && has(&items[k], IS(HALANT))))
        --k;
      if (k > i && !has(&items[k], IS(HALANT)))
        rwi_glyphs_move(r.b, i, k);
      break;
    }
  }

  /* Small things go with what they come after. */
  for (int i = start, at = AT_START; i < end; ++i) {
    if (has(&items[i], JOINERS | IS(NUKTA) | IS(REGISTER) | IS(MEDIAL) | IS(HALANT))) {
      items[i].position = (uint8_t)at;
      if (has(&items[i], IS(HALANT)) && at == PRE_MATRA) {
        for (int k = i; k > start; --k) {
          if (items[k - 1].position != PRE_MATRA) {
            items[i].position = items[k - 1].position;
            break;
          }
        }
      }
    } else if (items[i].position != AT_END_OF_SYLLABLE) {
      if (has(&items[i], IS(MATRA_AFTER)) && i > start && has(&items[i - 1], IS(MODIFIER)))
        items[i - 1].position = items[i].position;
      at = items[i].position;
    }
  }
  /* Consonants after the base own what is between them and the one before. */
  last = base;
  for (int i = base + 1; i < end; ++i) {
    if (has(&items[i], CONSONANTS)) {
      for (int k = last + 1; k < i; ++k) {
        if (items[k].position < AT_END_OF_SYLLABLE)
          items[k].position = items[i].position;
      }
      last = i;
    } else if (has(&items[i], MATRAS)) {
      last = i;
    }
  }

  rwi_glyphs_merge(r.b, start, end);
  sort_places(r);
  { /* several matras before the base are in the order of the sounds, from the base outwards */
    int first = end, final = end;
    base = end;
    for (int i = start; i < end; ++i) {
      if (items[i].position == BASE) {
        base = i;
        break;
      }
      if (items[i].position == PRE_MATRA) {
        first = first == end ? i : first;
        final = i;
      }
    }
    if (first < final) {
      reverse(r.b, first, final + 1);
      for (int i = first, k = first; k <= final; ++k) {
        if (has(&items[k], MATRAS)) {
          reverse(r.b, i, k + 1);
          i = k + 1;
        }
      }
    }
  }

  for (int i = start; i < end && items[i].position == REPH_TO_BE; ++i)
    items[i].mask |= RPHF;
  mask = HALF | (!p->old_spec && !c->post_only ? BLWF : 0u);
  for (int i = start; i < base; ++i)
    items[i].mask |= mask;
  for (int i = base + 1; i < end; ++i)
    items[i].mask |= BLWF | ABVF | PSTF;
  if (p->old_spec && c->script == RWI_SCRIPT_DEVANAGARI) { /* the "eyelash" */
    for (int i = start; i + 1 < base; ++i) {
      if (has(&items[i], IS(RA)) && has(&items[i + 1], IS(HALANT)) &&
          (i + 2 == base || !has(&items[i + 2], IS(JOINER)))) {
        items[i].mask |= BLWF;
        items[i + 1].mask |= BLWF;
      }
    }
  }
  for (int i = base + 1; (p->masks & PREF) && i + 1 < end; ++i) {
    const uint32_t glyphs[2] = {items[i].glyph, items[i + 1].glyph};
    if (rwi_would_substitute(f, p, PREF, glyphs, 2, without_context)) {
      items[i].mask |= PREF;
      items[i + 1].mask |= PREF;
      break;
    }
  }
  for (int i = start + 1; i < end; ++i) {
    for (int k = i - 1; has(&items[i], IS(NON_JOINER)) && k >= start; --k) {
      items[k].mask &= ~(uint32_t)HALF;
      if (has(&items[k], CONSONANTS))
        break;
    }
  }
}

/* Where the base is now that features have been applied. */
static int base_after(const indic *c, range r, bool *pref) {
  rwi_item *items = r.b->items;
  int base;
  for (base = r.start; base < r.end; ++base) {
    if (items[base].position < BASE)
      continue;
    if (*pref) {
      for (int i = base + 1; i < r.end; ++i) {
        if (!(items[i].mask & PREF))
          continue;
        if (!is_ligature(&items[i])) { /* it had no special form, and is the base itself */
          base = i;
          while (base < r.end && is_one_of(&items[base], IS(HALANT)))
            ++base;
          if (base < r.end)
            items[base].position = BASE;
          *pref = false;
        }
        break;
      }
      if (base == r.end)
        break;
    }
    if (c->script == RWI_SCRIPT_MALAYALAM) {
      for (int i = base + 1; i < r.end; ++i) {
        while (i < r.end && is_one_of(&items[i], JOINERS))
          ++i;
        if (i == r.end || !is_one_of(&items[i], IS(HALANT)))
          break;
        ++i;
        while (i < r.end && is_one_of(&items[i], JOINERS))
          ++i;
        if (i < r.end && is_one_of(&items[i], CONSONANTS) && items[i].position == BELOW) {
          base = i;
          items[base].position = BASE;
        }
      }
    }
    if (r.start < base && items[base].position > BASE)
      --base;
    break;
  }
  if (base == r.end && r.start < base && is_one_of(&items[base - 1], IS(JOINER)))
    --base;
  while (base < r.end && r.start < base && is_one_of(&items[base], IS(NUKTA) | IS(HALANT)))
    --base;
  return base;
}

/* The place after the last halant that can be seen before the base, for matras. */
static int place_of_matra(const indic *c, range r, int base) {
  const rwi_item *items = r.b->items;
  int to = base == r.end ? base - 2 : base - 1;
  if (c->script == RWI_SCRIPT_MALAYALAM || c->script == RWI_SCRIPT_TAMIL)
    return to;
  for (;;) {
    while (to > r.start && !is_one_of(&items[to], MATRAS | IS(HALANT)))
      --to;
    if (!is_one_of(&items[to], IS(HALANT)) || items[to].position == PRE_MATRA)
      return r.start;
    if (to + 1 < r.end && has(&items[to + 1], IS(JOINER)) && to > r.start) {
      --to;
      continue;
    }
    return to;
  }
}

static int place_of_reph(const indic *c, range r, int base) {
  const rwi_item *items = r.b->items;
  int to;
  if (c->reph != AFTER_POST) {
    to = r.start + 1;
    while (to < base && !is_one_of(&items[to], IS(HALANT)))
      ++to;
    if (to < base)
      return to + 1 < base && is_one_of(&items[to + 1], JOINERS) ? to + 1 : to;
    if (c->reph == AFTER_MAIN) {
      to = base;
      while (to + 1 < r.end && items[to + 1].position <= AFTER_MAIN)
        ++to;
      if (to < r.end)
        return to;
    }
    if (c->reph == AFTER_SUB) {
      to = base;
      while (to + 1 < r.end && items[to + 1].position != POST &&
             items[to + 1].position != AFTER_POST && items[to + 1].position != AT_END_OF_SYLLABLE)
        ++to;
      if (to < r.end)
        return to;
    }
  }
  to = r.start + 1;
  while (to < base && !is_one_of(&items[to], IS(HALANT)))
    ++to;
  if (to < base)
    return to + 1 < base && is_one_of(&items[to + 1], JOINERS) ? to + 1 : to;
  to = r.end - 1;
  while (to > r.start && items[to].position == AT_END_OF_SYLLABLE)
    --to;
  if (is_one_of(&items[to], IS(HALANT))) {
    for (int i = base + 1; i < to; ++i) {
      if (has(&items[i], MATRAS)) {
        --to;
        break;
      }
    }
  }
  return to;
}

static bool in_word(uint32_t cp) {
  const rwi_char_info *c = rwi_char(cp);
  return (c->flags & (RWI_CHAR_MARK | RWI_CHAR_IGNORABLE)) ||
         (c->syllabic != RWI_SYL_OTHER && c->syllabic != RWI_SYL_NUMBER);
}

static void finish_indic(const rwi_face *f, const rwi_plan *p, const indic *c, range r) {
  rwi_item *items = r.b->items;
  const int start = r.start, end = r.end;
  uint32_t virama = rwi_face_glyph(f, c->virama);
  bool pref = (p->masks & PREF) != 0u, reph;
  int base;
  for (int i = start; i < end; ++i) { /* taken together and apart again it is one after all */
    if (virama && items[i].glyph == virama && (items[i].flags & RWI_ITEM_LIGATED) &&
        (items[i].flags & RWI_ITEM_MULTIPLIED)) {
      items[i].category = HALANT;
      items[i].flags &= (uint8_t)~(RWI_ITEM_LIGATED | RWI_ITEM_MULTIPLIED);
    }
  }
  base = base_after(c, r, &pref);

  if (start + 1 < end && start < base) { /* matras before the base */
    int to = place_of_matra(c, r, base);
    if (start < to && items[to].position != PRE_MATRA) {
      for (int i = to; i > start; --i) {
        if (items[i - 1].position != PRE_MATRA)
          continue;
        if (i - 1 < base && base <= to)
          --base;
        rwi_glyphs_move(r.b, i - 1, to);
        --to;
      }
    }
  }
  reph = start + 1 < end && items[start].position == REPH_TO_BE &&
         has(&items[start], IS(REPHA)) != is_ligature(&items[start]);
  if (reph) {
    int to = place_of_reph(c, r, base);
    rwi_glyphs_move(r.b, start, to);
    if (start < base && base <= to)
      --base;
  }
  for (int i = base + 1; pref && i < end; ++i) { /* a Ra that goes before the base */
    int to = base;
    if (!(items[i].mask & PREF))
      continue;
    if (is_ligature(&items[i])) {
      if (c->script != RWI_SCRIPT_MALAYALAM && c->script != RWI_SCRIPT_TAMIL) {
        while (to > start && !is_one_of(&items[to - 1], MATRAS | IS(HALANT)))
          --to;
      }
      if (to > start && is_one_of(&items[to - 1], IS(HALANT)) && to < end &&
          is_one_of(&items[to], JOINERS))
        ++to;
      rwi_glyphs_move(r.b, i, to);
    }
    break;
  }
  if (items[start].position == PRE_MATRA && (start == 0 || !in_word(items[start - 1].codepoint)))
    items[start].mask |= INIT;
}

static void before_indic(const rwi_face *f, const rwi_plan *p, int stage, rwi_glyphs *b) {
  const indic *c = indic_of(p->script);
  range r = {b, 0, 0};
  if (stage == 0)
    prepare_indic(p, b);
  if (stage == 1) {
    uint32_t virama = rwi_face_glyph(f, c->virama);
    for (int i = 0; i < b->count && virama; ++i) {
      if (b->items[i].position == BASE)
        b->items[i].position = (uint8_t)consonant_place(
            f, p, b->items[i].glyph, virama, !p->old_spec && c->script != RWI_SCRIPT_MALAYALAM);
    }
    while (next_syllable(&r)) {
      if (has(&b->items[r.start], ~(IS(X) | IS(SYMBOL))))
        arrange_indic(f, p, c, r);
    }
  }
  if (stage == 12) {
    while (next_syllable(&r)) {
      if (has(&b->items[r.start], ~(IS(X) | IS(SYMBOL))))
        finish_indic(f, p, c, r);
    }
  }
}

/* ---- Cambodia ---- */

static category khmer_category(uint32_t cp) {
  if (cp == 0x17d2u)
    return HALANT;
  if (cp == 0x179au)
    return RA;
  if (cp >= 0x1780u && cp <= 0x17a2u)
    return CONSONANT;
  if (cp >= 0x17a3u && cp <= 0x17b3u)
    return VOWEL;
  if (cp >= 0x17c1u && cp <= 0x17c3u)
    return VOWEL_BEFORE;
  if ((cp >= 0x17b7u && cp <= 0x17bau) || cp == 0x17beu)
    return VOWEL_ABOVE;
  if (cp >= 0x17bbu && cp <= 0x17bdu)
    return VOWEL_BELOW;
  if (cp == 0x17b6u || cp == 0x17bfu || cp == 0x17c0u || cp == 0x17c4u || cp == 0x17c5u)
    return VOWEL_AFTER;
  if (cp == 0x17c9u || cp == 0x17cau || cp == 0x17ccu)
    return ROBATIC;
  if (cp == 0x17c6u || cp == 0x17cbu || (cp >= 0x17cdu && cp <= 0x17d1u))
    return X_GROUP;
  if (cp == 0x17c7u || cp == 0x17c8u || cp == 0x17d3u || cp == 0x17ddu)
    return Y_GROUP;
  if (cp == 0x200du)
    return JOINER;
  if (cp == 0x200cu)
    return NON_JOINER;
  if ((cp >= 0x17e0u && cp <= 0x17e9u) || cp == 0x25ccu || cp == 0x00a0u)
    return PLACEHOLDER;
  return X;
}

static void prepare_khmer(rwi_glyphs *b) {
  for (int i = 0; i < b->count; ++i) {
    uint32_t cp = b->items[i].codepoint;
    /* Vowels around the consonant are two glyphs. */
    if (cp == 0x17beu || cp == 0x17bfu || cp == 0x17c0u || cp == 0x17c4u || cp == 0x17c5u) {
      if (!rwi_glyphs_insert(b, i))
        return;
      b->items[i].codepoint = 0x17c1u;
      b->items[i].category = VOWEL_BEFORE;
      ++i;
    }
    b->items[i].category = (uint8_t)khmer_category(cp);
  }
  for (int i = 0; i < b->count;) {
    scan s = {b, i}, t;
    if (take(&s, IS(CONSONANT) | IS(RA) | IS(VOWEL) | IS(PLACEHOLDER))) {
      t = s;
      (void)take(&t, JOINERS);
      if (take2(&t, ROBATIC))
        s = t;
    } else {
      (void)take2(&s, ROBATIC);
    }
    for (;;) {
      t = s;
      if (!take(&t, IS(HALANT)) || !take(&t, IS(CONSONANT) | IS(RA) | IS(VOWEL)))
        break;
      s = t;
      (void)take(&t, JOINERS);
      if (take2(&t, ROBATIC))
        s = t;
    }
    for (;;) { /* vowels and signs, in whatever order they come */
      t = s;
      (void)take(&t, JOINERS);
      if (!(take2(&t, VOWEL_BEFORE) || take2(&t, VOWEL_BELOW) || take2(&t, VOWEL_ABOVE) ||
            take2(&t, VOWEL_AFTER) || take2(&t, X_GROUP) || take2(&t, Y_GROUP)))
        break;
      s = t;
    }
    t = s;
    if (take(&t, IS(HALANT)) && take(&t, IS(CONSONANT) | IS(RA) | IS(VOWEL)))
      s = t;
    else
      (void)take(&s, IS(HALANT));
    while (take2(&s, Y_GROUP)) {
    }
    s.at = s.at > i ? s.at : i + 1;
    number(b, i, s.at);
    i = s.at;
  }
}

static void arrange_khmer(range r) {
  rwi_item *items = r.b->items;
  int subscripts = 0;
  rwi_glyphs_merge(r.b, r.start, r.end);
  for (int i = r.start + 1; i < r.end; ++i)
    items[i].mask |= BLWF | ABVF | PSTF;
  for (int i = r.start + 1; i < r.end; ++i) {
    if (has(&items[i], IS(HALANT)) && subscripts <= 2 && i + 1 < r.end) {
      ++subscripts;
      if (!has(&items[i + 1], IS(RA)))
        continue;
      items[i].mask |= PREF;
      items[i + 1].mask |= PREF;
      rwi_glyphs_move(r.b, i, r.start);
      rwi_glyphs_move(r.b, i + 1, r.start + 1);
      for (int k = i + 2; k < r.end; ++k)
        items[k].mask |= CFAR;
      subscripts = 2;
    } else if (items[i].category == VOWEL_BEFORE) {
      rwi_glyphs_move(r.b, i, r.start);
    }
  }
}

static void before_khmer(const rwi_face *f, const rwi_plan *p, int stage, rwi_glyphs *b) {
  range r = {b, 0, 0};
  (void)p;
  if (stage == 0) {
    prepare_khmer(b);
    for (int i = 0; i < b->count; ++i)
      b->items[i].glyph = rwi_face_glyph(f, b->items[i].codepoint);
    rwi_classify(f, b);
  }
  if (stage == 1) {
    while (next_syllable(&r)) {
      if (has(&b->items[r.start], IS(CONSONANT) | IS(RA) | IS(VOWEL) | IS(PLACEHOLDER)))
        arrange_khmer(r);
    }
  }
}

/* ---- Myanmar ---- */

static category myanmar_category(uint32_t cp) {
  switch (cp) {
  case 0x1004:
  case 0x101b:
  case 0x105a:
    return RA;
  case 0x102d:
  case 0x102e:
  case 0x1033:
  case 0x1034:
  case 0x1035:
  case 0x1071:
  case 0x1072:
  case 0x1073:
  case 0x1074:
  case 0x1085:
  case 0x1086:
  case 0x109d:
    return VOWEL_ABOVE;
  case 0x102f:
  case 0x1030:
    return VOWEL_BELOW;
  case 0x1031:
  case 0x1084:
    return VOWEL_BEFORE;
  case 0x102b:
  case 0x102c:
  case 0x1056:
  case 0x1057:
  case 0x1062:
  case 0x1067:
  case 0x1068:
  case 0x1083:
    return VOWEL_AFTER;
  case 0x1032:
  case 0x1036:
    return ACCENT;
  case 0x1037:
    return DOT_BELOW;
  case 0x1038:
    return MODIFIER;
  case 0x1039:
    return HALANT;
  case 0x103a:
    return ASAT;
  case 0x103b:
  case 0x105e:
  case 0x105f:
    return MEDIAL_YA;
  case 0x103c:
    return MEDIAL_RA;
  case 0x103d:
  case 0x1082:
    return MEDIAL_WA;
  case 0x103e:
    return MEDIAL_HA;
  case 0x1060:
    return MEDIAL_LA;
  case 0x25cc:
  case 0x00a0:
    return PLACEHOLDER;
  case 0x200d:
    return JOINER;
  case 0x200c:
    return NON_JOINER;
  default:
    break;
  }
  if (cp >= 0xfe00u && cp <= 0xfe0fu)
    return VARIATION;
  if ((cp >= 0x1063u && cp <= 0x1064u) || (cp >= 0x1069u && cp <= 0x106du) || cp == 0xaa7bu)
    return PWO_TONE;
  switch ((rwi_syllabic)rwi_char(cp)->syllabic) {
  case RWI_SYL_CONSONANT:
    return CONSONANT;
  case RWI_SYL_VOWEL_INDEPENDENT:
  case RWI_SYL_VOWEL:
    return VOWEL;
  case RWI_SYL_PLACEHOLDER:
  case RWI_SYL_NUMBER:
    return PLACEHOLDER;
  case RWI_SYL_TONE_MARK:
  case RWI_SYL_VISARGA:
    return MODIFIER;
  case RWI_SYL_VOWEL_DEPENDENT:
    return VOWEL_ABOVE;
  default:
    return X;
  }
}

/* Three letters that become a sign above the next one. */
static bool take_kinzi(scan *s) {
  scan t = *s;
  if (!take(&t, IS(RA)) || !take2(&t, ASAT) || !take(&t, IS(HALANT)))
    return false;
  *s = t;
  return true;
}

static void prepare_myanmar(rwi_glyphs *b) {
  const uint32_t letters = IS(CONSONANT) | IS(RA) | IS(VOWEL) | IS(PLACEHOLDER);
  for (int i = 0; i < b->count; ++i)
    b->items[i].category = (uint8_t)myanmar_category(b->items[i].codepoint);
  for (int i = 0; i < b->count;) {
    scan s = {b, i}, t;
    (void)take_kinzi(&s);
    if (take(&s, letters))
      (void)take2(&s, VARIATION);
    for (;;) {
      t = s;
      if (!take(&t, IS(HALANT)) || !take(&t, IS(CONSONANT) | IS(RA) | IS(VOWEL)))
        break;
      (void)take2(&t, VARIATION);
      s = t;
    }
    while (s.at < b->count && s.at > i) {
      const rwi_item *item = &b->items[s.at];
      if (has(item, letters | IS(X)))
        break;
      ++s.at;
      if (has(item, JOINERS))
        break;
    }
    s.at = s.at > i ? s.at : i + 1;
    number(b, i, s.at);
    i = s.at;
  }
}

static void arrange_myanmar(range r) {
  rwi_item *items = r.b->items;
  scan s = {r.b, r.start};
  bool kinzi = r.start + 3 <= r.end && take_kinzi(&s);
  int base = r.end, i = r.start, at = AFTER_MAIN;
  for (int k = kinzi ? r.start + 3 : r.start; k < r.end; ++k) {
    if (has(&items[k], IS(CONSONANT) | IS(RA) | IS(VOWEL) | IS(PLACEHOLDER))) {
      base = k;
      break;
    }
  }
  if (base == r.end)
    return;
  rwi_glyphs_merge(r.b, r.start, r.end);
  for (; kinzi && i < r.start + 3; ++i)
    items[i].position = AFTER_MAIN;
  for (; i < base; ++i)
    items[i].position = PRE_CONSONANT;
  items[i++].position = BASE;
  for (; i < r.end; ++i) {
    category c = (category)items[i].category;
    if (c == MEDIAL_RA) {
      items[i].position = PRE_CONSONANT;
      continue;
    }
    if (c == VOWEL_BEFORE) {
      items[i].position = PRE_MATRA;
      continue;
    }
    if (c == VARIATION) {
      items[i].position = items[i - 1].position;
      continue;
    }
    if (at == AFTER_MAIN && c == VOWEL_BELOW)
      at = BELOW;
    else if (at == BELOW && c == ACCENT) {
      items[i].position = BEFORE_SUB;
      continue;
    } else if (at == BELOW && c != VOWEL_BELOW)
      at = AFTER_SUB;
    items[i].position = (uint8_t)at;
  }
  sort_places(r);
}

static void before_myanmar(const rwi_face *f, const rwi_plan *p, int stage, rwi_glyphs *b) {
  range r = {b, 0, 0};
  (void)f;
  (void)p;
  if (stage == 0)
    prepare_myanmar(b);
  if (stage == 1) {
    while (next_syllable(&r))
      arrange_myanmar(r);
  }
}

/* ---- Others: Sinhala, Tibetan, Javanese, Balinese ---- */

static category other_category(uint32_t cp) {
  const rwi_char_info *info = rwi_char(cp);
  if (cp == 0x25ccu || cp == 0x00a0u)
    return PLACEHOLDER;
  switch ((rwi_syllabic)info->syllabic) {
  case RWI_SYL_CONSONANT:
  case RWI_SYL_CONSONANT_HEAD_LETTER:
  case RWI_SYL_CONSONANT_DEAD:
  case RWI_SYL_VOWEL_INDEPENDENT:
  case RWI_SYL_VOWEL:
    return cp == 0x0dbbu ? RA : CONSONANT;
  case RWI_SYL_PLACEHOLDER:
  case RWI_SYL_NUMBER:
    return PLACEHOLDER;
  case RWI_SYL_VIRAMA:
  case RWI_SYL_INVISIBLE_STACKER:
    return HALANT;
  case RWI_SYL_JOINER:
    return JOINER;
  case RWI_SYL_NON_JOINER:
    return NON_JOINER;
  case RWI_SYL_CONSONANT_PRECEDING_REPHA:
    return REPHA;
  case RWI_SYL_VOWEL_DEPENDENT:
  case RWI_SYL_CONSONANT_MEDIAL:
    switch ((rwi_positional)info->positional) {
    case RWI_POS_LEFT:
    case RWI_POS_TOP_AND_LEFT:
      return VOWEL_BEFORE;
    case RWI_POS_RIGHT:
      return VOWEL_AFTER;
    case RWI_POS_TOP:
      return VOWEL_ABOVE;
    default:
      return VOWEL_BELOW;
    }
  case RWI_SYL_OTHER:
    return info->flags & RWI_CHAR_MARK ? MEDIAL : X;
  default:
    return MEDIAL; /* some sign */
  }
}

static void prepare_other(rwi_glyphs *b) {
  const uint32_t letters = IS(CONSONANT) | IS(RA) | IS(PLACEHOLDER);
  for (int i = 0; i < b->count; ++i)
    b->items[i].category = (uint8_t)other_category(b->items[i].codepoint);
  for (int i = 0; i < b->count;) {
    int end = i + 1;
    while (end < b->count && b->items[end].category != X) {
      const rwi_item *before = &b->items[end - 1];
      bool joined = has(before, IS(HALANT)) || (has(before, IS(JOINER)) && end - 2 >= i &&
                                                has(&b->items[end - 2], IS(HALANT)));
      if (has(&b->items[end], letters) && !joined && !has(before, IS(REPHA)))
        break;
      ++end;
    }
    number(b, i, end);
    if (end - i >= 3 && has(&b->items[i], IS(RA)) && has(&b->items[i + 1], IS(HALANT)) &&
        has(&b->items[i + 2], IS(JOINER))) {
      for (int k = i; k < i + 3; ++k)
        b->items[k].mask |= RPHF;
    }
    i = end;
  }
}

static void arrange_other(range r) {
  rwi_item *items = r.b->items;
  bool reph = (items[r.start].mask & RPHF) && is_ligature(&items[r.start]);
  if ((reph || has(&items[r.start], IS(REPHA))) && r.end - r.start > 1) {
    for (int i = r.start + 1; i < r.end; ++i) { /* before what comes after the base */
      bool post = is_one_of(&items[i], IS(HALANT)) || items[i].category == VOWEL_ABOVE ||
                  items[i].category == VOWEL_BELOW || items[i].category == VOWEL_AFTER ||
                  items[i].category == VOWEL_BEFORE || items[i].category == MEDIAL;
      if (!post && i < r.end - 1)
        continue;
      rwi_glyphs_merge(r.b, r.start, r.end);
      rwi_glyphs_move(r.b, r.start, post ? i - 1 : i);
      break;
    }
  }
  for (int i = r.start, to = r.start; i < r.end; ++i) {
    if (is_one_of(&items[i], IS(HALANT))) {
      to = i + 1;
    } else if (items[i].category == VOWEL_BEFORE && items[i].component == 0u && to < i) {
      rwi_glyphs_merge(r.b, to, i + 1);
      rwi_glyphs_move(r.b, i, to);
    }
  }
}

static void before_other(const rwi_face *f, const rwi_plan *p, int stage, rwi_glyphs *b) {
  range r = {b, 0, 0};
  (void)f;
  (void)p;
  if (stage == 0)
    prepare_other(b);
  if (stage == 4) {
    while (next_syllable(&r))
      arrange_other(r);
  }
}

/* ---- Features ---- */

#define BASIC (RWI_MANUAL | RWI_PER_SYLLABLE)
#define POSITIONS                                                                                  \
  {"abvm", 0, 0, 0}, {"blwm", 0, 0, 0}, {"mark", 0, 0, 0}, {"mkmk", 0, 0, 0}, {"curs", 0, 0, 0},   \
      {"dist", 0, 0, 0}, {"kern", 0, 0, 0}

static const rwi_feature indic_features[] = {{"locl", 0, RWI_PER_SYLLABLE, 0},
                                             {"ccmp", 0, RWI_PER_SYLLABLE, 0},
                                             {"nukt", 1, BASIC, 0},
                                             {"akhn", 2, BASIC, 0},
                                             {"rphf", 3, BASIC, RPHF},
                                             {"rkrf", 4, BASIC, 0},
                                             {"pref", 5, BASIC, PREF},
                                             {"blwf", 6, BASIC, BLWF},
                                             {"abvf", 7, BASIC, ABVF},
                                             {"half", 8, BASIC, HALF},
                                             {"pstf", 9, BASIC, PSTF},
                                             {"vatu", 10, BASIC, 0},
                                             {"cjct", 11, BASIC, 0},
                                             {"init", 12, BASIC, INIT},
                                             {"pres", 12, BASIC, 0},
                                             {"abvs", 12, BASIC, 0},
                                             {"blws", 12, BASIC, 0},
                                             {"psts", 12, BASIC, 0},
                                             {"haln", 12, BASIC, 0},
                                             {"calt", 12, 0, 0},
                                             {"clig", 12, 0, 0},
                                             {"rlig", 12, 0, 0},
                                             {"rclt", 12, 0, 0},
                                             POSITIONS};

static const rwi_feature khmer_features[] = {{"locl", 0, RWI_PER_SYLLABLE, 0},
                                             {"ccmp", 0, RWI_PER_SYLLABLE, 0},
                                             {"pref", 1, BASIC, PREF},
                                             {"blwf", 1, BASIC, BLWF},
                                             {"abvf", 1, BASIC, ABVF},
                                             {"pstf", 1, BASIC, PSTF},
                                             {"cfar", 1, BASIC, CFAR},
                                             {"pres", 2, RWI_MANUAL, 0},
                                             {"abvs", 2, RWI_MANUAL, 0},
                                             {"blws", 2, RWI_MANUAL, 0},
                                             {"psts", 2, RWI_MANUAL, 0},
                                             {"calt", 2, 0, 0},
                                             {"clig", 2, 0, 0},
                                             {"rlig", 2, 0, 0},
                                             {"rclt", 2, 0, 0},
                                             POSITIONS};

static const rwi_feature myanmar_features[] = {{"locl", 0, RWI_PER_SYLLABLE, 0},
                                               {"ccmp", 0, RWI_PER_SYLLABLE, 0},
                                               {"rphf", 1, RWI_MANUAL_ZWJ | RWI_PER_SYLLABLE, 0},
                                               {"pref", 2, RWI_MANUAL_ZWJ | RWI_PER_SYLLABLE, 0},
                                               {"blwf", 3, RWI_MANUAL_ZWJ | RWI_PER_SYLLABLE, 0},
                                               {"pstf", 4, RWI_MANUAL_ZWJ | RWI_PER_SYLLABLE, 0},
                                               {"pres", 5, RWI_MANUAL_ZWJ, 0},
                                               {"abvs", 5, RWI_MANUAL_ZWJ, 0},
                                               {"blws", 5, RWI_MANUAL_ZWJ, 0},
                                               {"psts", 5, RWI_MANUAL_ZWJ, 0},
                                               {"calt", 5, 0, 0},
                                               {"clig", 5, 0, 0},
                                               {"liga", 5, 0, 0},
                                               {"rlig", 5, 0, 0},
                                               {"rclt", 5, 0, 0},
                                               POSITIONS};

static const rwi_feature other_features[] = {{"locl", 0, RWI_PER_SYLLABLE, 0},
                                             {"ccmp", 0, RWI_PER_SYLLABLE, 0},
                                             {"nukt", 0, RWI_PER_SYLLABLE, 0},
                                             {"akhn", 0, RWI_MANUAL_ZWJ | RWI_PER_SYLLABLE, 0},
                                             {"rphf", 1, RWI_MANUAL_ZWJ | RWI_PER_SYLLABLE, RPHF},
                                             {"pref", 2, RWI_MANUAL_ZWJ | RWI_PER_SYLLABLE, 0},
                                             {"rkrf", 3, RWI_MANUAL_ZWJ | RWI_PER_SYLLABLE, 0},
                                             {"abvf", 3, RWI_MANUAL_ZWJ | RWI_PER_SYLLABLE, 0},
                                             {"blwf", 3, RWI_MANUAL_ZWJ | RWI_PER_SYLLABLE, 0},
                                             {"half", 3, RWI_MANUAL_ZWJ | RWI_PER_SYLLABLE, 0},
                                             {"pstf", 3, RWI_MANUAL_ZWJ | RWI_PER_SYLLABLE, 0},
                                             {"vatu", 3, RWI_MANUAL_ZWJ | RWI_PER_SYLLABLE, 0},
                                             {"cjct", 3, RWI_MANUAL_ZWJ | RWI_PER_SYLLABLE, 0},
                                             {"abvs", 4, RWI_MANUAL_ZWJ, 0},
                                             {"blws", 4, RWI_MANUAL_ZWJ, 0},
                                             {"haln", 4, RWI_MANUAL_ZWJ, 0},
                                             {"pres", 4, RWI_MANUAL_ZWJ, 0},
                                             {"psts", 4, RWI_MANUAL_ZWJ, 0},
                                             {"calt", 4, 0, 0},
                                             {"clig", 4, 0, 0},
                                             {"liga", 4, 0, 0},
                                             {"rlig", 4, 0, 0},
                                             {"rclt", 4, 0, 0},
                                             POSITIONS};

#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))

const rwi_shaper *rwi_shaper_of(rwi_script script) {
  static const rwi_shaper india = {indic_features, COUNT(indic_features), 13, before_indic, true,
                                   false};
  static const rwi_shaper khmer = {khmer_features, COUNT(khmer_features), 3, before_khmer, false,
                                   false};
  static const rwi_shaper myanmar = {
      myanmar_features, COUNT(myanmar_features), 6, before_myanmar, false, true};
  static const rwi_shaper other = {
      other_features, COUNT(other_features), 5, before_other, true, true};
  switch (script) {
  case RWI_SCRIPT_DEVANAGARI:
  case RWI_SCRIPT_BENGALI:
  case RWI_SCRIPT_GURMUKHI:
  case RWI_SCRIPT_GUJARATI:
  case RWI_SCRIPT_ORIYA:
  case RWI_SCRIPT_TAMIL:
  case RWI_SCRIPT_TELUGU:
  case RWI_SCRIPT_KANNADA:
  case RWI_SCRIPT_MALAYALAM:
    return &india;
  case RWI_SCRIPT_KHMER:
    return &khmer;
  case RWI_SCRIPT_MYANMAR:
    return &myanmar;
  case RWI_SCRIPT_SINHALA:
  case RWI_SCRIPT_TIBETAN:
  case RWI_SCRIPT_JAVANESE:
  case RWI_SCRIPT_BALINESE:
    return &other;
  default:
    return NULL;
  }
}
