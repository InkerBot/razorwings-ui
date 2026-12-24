/* Shaping: which glyphs a run of characters becomes, and where they are. What is particular to
 * scripts whose order of glyphs differs from that of the characters is in syllables.c. */
#include "shape.h"

#include <stdlib.h>
#include <string.h>

/* ---- Features ---- */

enum {
  ISOL = 1u << 1,
  FINA = 1u << 2,
  FIN2 = 1u << 3,
  FIN3 = 1u << 4,
  MEDI = 1u << 5,
  MED2 = 1u << 6,
  INIT = 1u << 7
};

/* For positions the stage does not matter. */
#define COMMON(last)                                                                               \
  {"rlig", last, 0, 0}, {"calt", last, 0, 0}, {"clig", last, 0, 0}, {"liga", last, 0, 0},          \
      {"rclt", last, 0, 0}, {"abvm", last, 0, 0}, {"blwm", last, 0, 0}, {"mark", last, 0, 0},      \
      {"mkmk", last, 0, 0}, {"curs", last, 0, 0}, {"dist", last, 0, 0}, {"kern", last, 0, 0}

static const rwi_feature plain_features[] = {{"ccmp", 0, 0, 0}, {"locl", 0, 0, 0}, COMMON(0)};

static const rwi_feature joining_features[] = {{"ccmp", 0, RWI_MANUAL_ZWJ, 0},
                                               {"locl", 0, RWI_MANUAL_ZWJ, 0},
                                               {"isol", 1, RWI_MANUAL_ZWJ, ISOL},
                                               {"fina", 2, RWI_MANUAL_ZWJ, FINA},
                                               {"fin2", 3, RWI_MANUAL_ZWJ, FIN2},
                                               {"fin3", 4, RWI_MANUAL_ZWJ, FIN3},
                                               {"medi", 5, RWI_MANUAL_ZWJ, MEDI},
                                               {"med2", 6, RWI_MANUAL_ZWJ, MED2},
                                               {"init", 7, RWI_MANUAL_ZWJ, INIT},
                                               {"rlig", 8, RWI_MANUAL_ZWJ, 0},
                                               {"rclt", 9, RWI_MANUAL_ZWJ, 0},
                                               {"calt", 9, RWI_MANUAL_ZWJ, 0},
                                               {"mset", 10, 0, 0},
                                               COMMON(10)};

static bool script_joins(rwi_script s) {
  switch (s) {
  case RWI_SCRIPT_ARABIC:
  case RWI_SCRIPT_SYRIAC:
  case RWI_SCRIPT_NKO:
  case RWI_SCRIPT_MONGOLIAN:
  case RWI_SCRIPT_PHAGS_PA:
  case RWI_SCRIPT_MANDAIC:
  case RWI_SCRIPT_MANICHAEAN:
  case RWI_SCRIPT_PSALTER_PAHLAVI:
  case RWI_SCRIPT_ADLAM:
  case RWI_SCRIPT_HANIFI_ROHINGYA:
  case RWI_SCRIPT_SOGDIAN:
    return true;
  default:
    return false;
  }
}

static const rwi_plan *plan_of(rwi_face *f, rwi_script script, bool rtl) {
  const rwi_shaper *shaper = rwi_shaper_of(script);
  rwi_plan *p = f->plans;
  while (p && (p->script != script || p->rtl != rtl))
    p = p->next;
  if (p)
    return p;
  if (shaper)
    p = rwi_plan_make(f, script, rtl, shaper->features, shaper->count);
  else if (script_joins(script))
    p = rwi_plan_make(f, script, rtl, joining_features,
                      (int)(sizeof(joining_features) / sizeof(joining_features[0])));
  else
    p = rwi_plan_make(f, script, rtl, plain_features,
                      (int)(sizeof(plain_features) / sizeof(plain_features[0])));
  if (p) {
    p->next = f->plans;
    f->plans = p;
  }
  return p;
}

/* ---- Characters ---- */

/* The order of marks. That of Unicode is not useful for Hebrew and Arabic. */
static uint8_t order_of(uint32_t cp) {
  static const uint8_t hebrew[] = {22, 15, 16, 17, 23, 18, 19, 20, 21, 14, 24, 12, 25, 13, 10, 11};
  static const uint8_t arabic[] = {28, 29, 30, 31, 32, 33, 27};
  uint8_t c = rwi_char(cp)->combining;
  if (c >= 10u && c <= 25u)
    return hebrew[c - 10u];
  if (c >= 27u && c <= 33u)
    return arabic[c - 27u];
  if (cp == 0x1a60u || cp == 0x0fc6u)
    return 254u;
  if (cp == 0x0f39u)
    return 127u;
  return c;
}

static void set_character(rwi_item *i, uint32_t cp) {
  const rwi_char_info *info = rwi_char(cp);
  i->codepoint = cp;
  i->combining = order_of(cp);
  i->flags = (uint8_t)((i->flags & ~RWI_ITEM_IGNORABLE) |
                       (info->flags & RWI_CHAR_IGNORABLE ? RWI_ITEM_IGNORABLE : 0));
}

/* Glyphs that can stand in for others. */
static uint32_t glyph_of(const rwi_face *f, uint32_t cp) {
  uint32_t glyph = rwi_face_glyph(f, cp);
  if (glyph)
    return glyph;
  switch (cp) {
  case 0x00a0u:
  case 0x202fu:
  case 0x2009u:
    return rwi_face_glyph(f, ' ');
  case 0x2010u:
    return rwi_face_glyph(f, '-');
  case 0x2011u:
    glyph = rwi_face_glyph(f, 0x2010u);
    return glyph ? glyph : rwi_face_glyph(f, '-');
  default:
    return 0u;
  }
}

/* Takes a character apart if that is wanted, or if the font has only its parts. */
static void decompose(const rwi_face *f, rwi_glyphs *b, bool always) {
  for (int i = 0; i < b->count; ++i) {
    uint32_t letter, mark, inner, ignored;
    while ((always || !glyph_of(f, b->items[i].codepoint)) &&
           rwi_char_decompose(b->items[i].codepoint, &letter, &mark) &&
           (b->items[i].codepoint < 0xac00u || b->items[i].codepoint > 0xd7a3u) &&
           rwi_face_glyph(f, mark) &&
           (rwi_face_glyph(f, letter) || rwi_char_decompose(letter, &inner, &ignored))) {
      if (!rwi_glyphs_insert(b, i))
        return;
      set_character(&b->items[i], letter);
      set_character(&b->items[i + 1], mark);
    }
  }
}

static void sort_marks(rwi_glyphs *b) {
  for (int i = 1; i < b->count; ++i) {
    int k = i;
    while (k > 0 && b->items[i].combining && b->items[k - 1].combining > b->items[i].combining)
      --k;
    if (k < i) {
      rwi_glyphs_merge(b, k, i + 1);
      rwi_glyphs_move(b, i, k);
    }
  }
}

static bool may_compose(rwi_script script, uint32_t letter) {
  return !rwi_shaper_of(script) || !(rwi_char(letter)->flags & RWI_CHAR_MARK);
}

/* Puts letters and marks together where the font has a glyph for both. */
static void compose(const rwi_face *f, rwi_glyphs *b, rwi_script script) {
  for (int starter = 0, i = 1; i < b->count;) {
    const rwi_item *mark = &b->items[i], *last = &b->items[i - 1];
    uint32_t whole = 0u;
    if (last->combining == 0u ? i - 1 == starter : last->combining < mark->combining)
      whole = may_compose(script, b->items[starter].codepoint)
                  ? rwi_char_compose(b->items[starter].codepoint, mark->codepoint)
                  : 0u;
    if (whole && rwi_face_glyph(f, whole)) {
      rwi_glyphs_merge(b, starter, i + 1);
      set_character(&b->items[starter], whole);
      rwi_glyphs_remove(b, i);
      continue;
    }
    if (mark->combining == 0u)
      starter = i;
    ++i;
  }
}

/* Thai and Lao: the vowel "am" is a mark and a letter, and the mark goes below those for tones. */
static void split_am(rwi_glyphs *b) {
  for (int i = 0; i < b->count; ++i) {
    uint32_t cp = b->items[i].codepoint;
    int to = i;
    if (cp != 0x0e33u && cp != 0x0eb3u)
      continue;
    if (!rwi_glyphs_insert(b, i))
      return;
    set_character(&b->items[i], cp == 0x0e33u ? 0x0e4du : 0x0ecdu);
    set_character(&b->items[i + 1], cp - 1u);
    while (to > 0) {
      uint32_t before = b->items[to - 1].codepoint & ~0x80u;
      if (!(before == 0x0e31u || (before >= 0x0e34u && before <= 0x0e37u) ||
            (before >= 0x0e47u && before <= 0x0e4eu) || before == 0x0e3bu))
        break;
      --to;
    }
    if (to < i)
      rwi_glyphs_move(b, i, to);
    rwi_glyphs_merge(b, to > 0 ? to - 1 : to, i + 2);
    ++i;
  }
}

/* ---- Letters that join ---- */

static int joining_of(uint32_t cp) { return cp ? rwi_char(cp)->joining : RWI_JOINING_NONE; }

static void join_letters(rwi_glyphs *b, uint32_t before, uint32_t after) {
  int last = -1, type = joining_of(before);
  bool open = type == RWI_JOINING_DUAL || type == RWI_JOINING_LEFT || type == RWI_JOINING_CAUSING;
  for (int i = 0; i <= b->count; ++i) {
    int now = i < b->count ? joining_of(b->items[i].codepoint) : joining_of(after);
    bool joins;
    if (now == RWI_JOINING_TRANSPARENT)
      continue;
    joins =
        open && (now == RWI_JOINING_DUAL || now == RWI_JOINING_RIGHT || now == RWI_JOINING_CAUSING);
    if (joins && last >= 0) /* the one before continues as well */
      b->items[last].mask =
          (b->items[last].mask & ~(uint32_t)(ISOL | FINA)) | (b->items[last].mask & FINA   ? MEDI
                                                              : b->items[last].mask & ISOL ? INIT
                                                                                           : 0u);
    if (i == b->count)
      break;
    if (now != RWI_JOINING_NONE)
      b->items[i].mask |= joins ? FINA : ISOL;
    open = now == RWI_JOINING_DUAL || now == RWI_JOINING_LEFT || now == RWI_JOINING_CAUSING;
    last = i;
  }
}

/* ---- Positions without help from GPOS ---- */

static bool is_hidden(const rwi_item *i) {
  return (i->flags & (RWI_ITEM_IGNORABLE | RWI_ITEM_SUBSTITUTED)) == RWI_ITEM_IGNORABLE;
}

/* Pairs of the old table for kerning. */
static int kerning(const rwi_face *f, uint32_t left, uint32_t right) {
  uint32_t at = 4u, sum = 0u, pair = left << 16 | right;
  for (uint32_t t = 0u; t < rwi_u16(f->kern, 2u) && t < 16u; ++t) {
    uint32_t coverage = rwi_u16(f->kern, at + 4u), lo = 0u, hi = rwi_u16(f->kern, at + 6u);
    if (coverage >> 8 == 0u && (coverage & 7u) == 1u) {
      while (lo < hi) {
        uint32_t mid = (lo + hi) / 2u, v = rwi_u32(f->kern, at + 14u + 6u * mid);
        if (v == pair) {
          sum += (uint32_t)rwi_i16(f->kern, at + 18u + 6u * mid);
          break;
        }
        if (v < pair)
          lo = mid + 1u;
        else
          hi = mid;
      }
    }
    at += rwi_u16(f->kern, at + 2u);
  }
  return (int)sum;
}

static void kern_pairs(const rwi_face *f, rwi_glyphs *b) {
  int last = -1;
  if (!f->kern.size || rwi_u16(f->kern, 0u) != 0u)
    return;
  for (int i = 0; i < b->count; ++i) {
    if (b->items[i].kind == RWI_CLASS_MARK || is_hidden(&b->items[i]))
      continue;
    if (last >= 0) {
      int left = b->rtl ? i : last, right = b->rtl ? last : i;
      b->items[left].advance += kerning(f, b->items[left].glyph, b->items[right].glyph);
    }
    last = i;
  }
}

typedef struct box {
  float x0, y0, x1, y1;
} box;

static bool box_of(const rwi_face *f, uint32_t glyph, box *b) {
  rwi_outline o = {0};
  bool ink = rwi_face_outline(f, glyph, &o);
  *b = (box){1e9f, 1e9f, -1e9f, -1e9f};
  for (int i = 0; ink && i < o.point_count; ++i) {
    float x = o.points[2 * i], y = o.points[2 * i + 1];
    b->x0 = x < b->x0 ? x : b->x0;
    b->x1 = x > b->x1 ? x : b->x1;
    b->y0 = y < b->y0 ? y : b->y0;
    b->y1 = y > b->y1 ? y : b->y1;
  }
  rwi_outline_free(&o);
  return ink;
}

/* Puts marks above or below their letter, going by what their outlines cover. */
static void place_marks(const rwi_face *f, rwi_glyphs *b) {
  box letter = {0.0f, 0.0f, 0.0f, 0.0f}, mark;
  const float gap = (float)f->units / 16.0f;
  bool known = false;
  int base = -1;
  for (int i = 0; i < b->count; ++i) {
    rwi_item *item = &b->items[i];
    if (item->kind != RWI_CLASS_MARK) {
      base = i;
      known = box_of(f, item->glyph, &letter);
      if (!known) {
        letter = (box){0.0f, 0.0f, (float)item->advance, (float)f->x_height};
        known = item->advance > 0;
      }
      continue;
    }
    if (base < 0 || !known || item->attached || !box_of(f, item->glyph, &mark))
      continue;
    item->x = (int)((letter.x0 + letter.x1 - mark.x0 - mark.x1) / 2.0f);
    if (item->combining >= 200u && item->combining <= 222u) {
      item->y = (int)(letter.y0 - gap - mark.y1);
      item->y = item->y < 0 ? item->y : 0;
      letter.y0 = mark.y0 + (float)item->y;
    } else if (item->combining >= 224u) {
      item->y = (int)(letter.y1 + gap - mark.y0);
      item->y = item->y > 0 || mark.y0 > letter.y1 + 4.0f * gap ? item->y : 0;
      letter.y1 = mark.y1 + (float)item->y;
    }
    item->attached = (int16_t)(base - i);
  }
}

/* What is attached goes along with what it is attached to. */
static void follow(rwi_glyphs *b, int i, int depth) {
  rwi_item *item = &b->items[i];
  int to = i + item->attached;
  if (!item->attached)
    return;
  item->attached = 0;
  if (to < 0 || to >= b->count || depth > 64)
    return;
  follow(b, to, depth + 1);
  item->y += b->items[to].y;
  if (item->cursive)
    return;
  item->x += b->items[to].x;
  if (b->rtl) {
    for (int k = to + 1; k <= i; ++k)
      item->x += b->items[k].advance;
  } else {
    for (int k = to; k < i; ++k)
      item->x -= b->items[k].advance;
  }
}

/* ---- All of it ---- */

void rwi_shape(rwi_face *f, rwi_script script, bool rtl, const uint32_t *text, const int *clusters,
               int count, uint32_t before, uint32_t after, rwi_glyphs *b) {
  const rwi_plan *plan = plan_of(f, script, rtl);
  const rwi_shaper *shaper = rwi_shaper_of(script);
  int stages = shaper ? shaper->stages : script_joins(script) ? 11 : 1;
  b->count = 0;
  b->rtl = rtl;
  b->failed = false;
  b->ligatures = b->syllables = 0u;
  b->limit = 256 + 16 * count;
  b->budget = 200000 + 5000 * count;
  for (int i = 0; i < count; ++i) {
    rwi_item *item = rwi_glyphs_insert(b, i);
    if (!item)
      return;
    item->cluster = clusters[i];
    item->mask = RWI_EVERYWHERE;
    set_character(item, rtl ? rwi_mirror(text[i]) : text[i]);
    if (rtl && !rwi_face_glyph(f, item->codepoint))
      set_character(item, text[i]);
  }
  if (!plan)
    return;
  if (script == RWI_SCRIPT_THAI || script == RWI_SCRIPT_LAO)
    split_am(b);
  decompose(f, b, shaper && shaper->decomposes);
  sort_marks(b);
  compose(f, b, script);
  for (int i = 0; i < b->count; ++i)
    b->items[i].glyph = glyph_of(f, b->items[i].codepoint);
  rwi_classify(f, b);
  if (script_joins(script))
    join_letters(b, before, after);
  for (int stage = 0; stage < stages; ++stage) {
    if (shaper && shaper->before_stage)
      shaper->before_stage(f, plan, stage, b);
    rwi_substitute(f, plan, stage, b);
  }
  for (int i = 0; i < b->count; ++i) {
    rwi_item *item = &b->items[i];
    item->x = item->y = 0;
    item->attached = 0;
    item->advance = is_hidden(item) ? 0 : (int)(rwi_face_advance(f, item->glyph) + 0.5f);
    if (shaper && shaper->zeroes_marks_first && item->kind == RWI_CLASS_MARK)
      item->advance = 0;
  }
  if (!plan->has_mark && !shaper) { /* fonts without positions often do not say what is a mark */
    for (int i = 0; i < b->count; ++i) {
      const rwi_char_info *info = rwi_char(b->items[i].codepoint);
      if ((info->flags & RWI_CHAR_MARK) && info->grapheme == RWI_GRAPHEME_EXTEND &&
          !b->items[i].kind)
        b->items[i].kind = RWI_CLASS_MARK;
    }
  }
  rwi_position(f, plan, b);
  for (int i = 0; i < b->count; ++i) {
    if (!shaper && b->items[i].kind == RWI_CLASS_MARK)
      b->items[i].advance = 0;
  }
  if (!plan->has_kern && !shaper)
    kern_pairs(f, b);
  /* Thai marks have their place in the outline, for lack of better means when it was invented. */
  if (!plan->has_mark && !shaper && script != RWI_SCRIPT_THAI && script != RWI_SCRIPT_LAO)
    place_marks(f, b);
  for (int i = 0; i < b->count; ++i)
    follow(b, i, 0);
  for (int i = 0; i < b->count; ++i) {
    if (is_hidden(&b->items[i])) {
      b->items[i].glyph = RWI_NO_GLYPH;
      b->items[i].x = b->items[i].y = b->items[i].advance = 0;
    }
  }
}
