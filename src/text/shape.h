/* From characters to glyphs and where they are: ligatures, letters that join, marks above and
 * below, and the scripts of India and Southeast Asia. */
#ifndef RWI_SHAPE_H
#define RWI_SHAPE_H

#include "face.h"
#include "unicode.h"

enum { /* rwi_item.flags */
       RWI_ITEM_SUBSTITUTED = 1,
       RWI_ITEM_LIGATED = 2,
       RWI_ITEM_MULTIPLIED = 4,
       RWI_ITEM_IGNORABLE = 8 /* only there to influence its neighbours */
};
enum { RWI_CLASS_BASE = 1, RWI_CLASS_LIGATURE = 2, RWI_CLASS_MARK = 4 }; /* rwi_item.kind */

#define RWI_NO_GLYPH 0xffffffffu /* nothing to see and no width */

typedef struct rwi_item {
  uint32_t codepoint;
  uint32_t glyph;
  uint32_t mask; /* which features apply */
  int cluster;   /* the place in the text that it belongs to */
  uint8_t kind, mark_class;
  uint8_t flags;
  uint8_t ligature;  /* marks have the same number as the ligature they are on; 0 = none */
  uint8_t component; /* the part of a ligature a mark is on; of one that became several, which */
  uint8_t parts;     /* of a ligature */
  uint8_t syllable, category, position; /* see shape.c and syllables.c */
  uint8_t combining;
  bool cursive;      /* attached to its neighbour, not to a letter below */
  int16_t attached;  /* distance to what it is attached to, or 0 */
  int advance, x, y; /* units of the font; y upwards */
} rwi_item;

typedef struct rwi_glyphs {
  rwi_item *items;
  int count, room;
  bool rtl;
  bool failed; /* no memory */
  uint8_t ligatures, syllables;
  int limit, budget; /* of its length and of time, against fonts that never come to an end */
} rwi_glyphs;

/* Shapes text of one script and direction. `clusters` tells for each character what it belongs to.
 * `before` and `after` are the characters around it, or 0: letters join with them. The result is in
 * the order of the text, except where the script demands another one; from right to left, the last
 * item is the leftmost. */
void rwi_shape(rwi_face *f, rwi_script script, bool rtl, const uint32_t *text, const int *clusters,
               int count, uint32_t before, uint32_t after, rwi_glyphs *out);
void rwi_glyphs_free(rwi_glyphs *b);

/* ---- Between the files ---- */

rwi_item *rwi_glyphs_insert(rwi_glyphs *b, int at); /* a copy of what is there; NULL if it failed */
void rwi_glyphs_remove(rwi_glyphs *b, int at);
void rwi_glyphs_move(rwi_glyphs *b, int from, int to);
/* Items from `from` to before `to` belong together now. */
void rwi_glyphs_merge(rwi_glyphs *b, int from, int to);

/* Features: what a font does in a script, in steps that follow each other. */
typedef struct rwi_feature {
  char tag[5];
  uint8_t stage;
  uint8_t flags;
  uint32_t mask; /* 0 = everywhere */
} rwi_feature;
enum { RWI_MANUAL_ZWNJ = 1, RWI_MANUAL_ZWJ = 2, RWI_MANUAL = 3, RWI_PER_SYLLABLE = 4 };
#define RWI_EVERYWHERE 1u /* a bit that all masks have */
#define RWI_MAX_STAGES 20

typedef struct rwi_lookup_use {
  uint16_t lookup;
  uint8_t stage, flags;
  uint32_t mask;
} rwi_lookup_use;

/* What there is to do for one script. Kept with the face. */
typedef struct rwi_plan {
  rwi_script script;
  bool rtl;
  bool old_spec; /* the font only knows the first specification for its Indic script */
  rwi_lookup_use *substitutions, *positions;
  int substitution_count, position_count;
  uint32_t masks; /* of features that the font has */
  bool has_kern, has_mark, has_cursive;
  struct rwi_plan *next;
} rwi_plan;

rwi_plan *rwi_plan_make(const rwi_face *f, rwi_script script, bool rtl, const rwi_feature *features,
                        int count);
void rwi_plan_free(rwi_plan *p);

/* Classes of the glyphs, from the font or from what Unicode says. */
void rwi_classify(const rwi_face *f, rwi_glyphs *b);
void rwi_substitute(const rwi_face *f, const rwi_plan *p, int stage, rwi_glyphs *b);
void rwi_position(const rwi_face *f, const rwi_plan *p, rwi_glyphs *b);
/* Whether a feature would turn exactly these glyphs into something else. */
bool rwi_would_substitute(const rwi_face *f, const rwi_plan *p, uint32_t mask,
                          const uint32_t *glyphs, int count, bool without_context);

/* syllables.c: scripts where the order of the glyphs is not that of the characters. */
typedef struct rwi_shaper {
  const rwi_feature *features;
  int count;
  int stages;
  /* Runs before a stage; NULL if there is nothing to do. */
  void (*before_stage)(const rwi_face *f, const rwi_plan *p, int stage, rwi_glyphs *b);
  bool decomposes;         /* vowels with several parts are taken apart */
  bool zeroes_marks_first; /* marks have no width even before they are positioned */
} rwi_shaper;
const rwi_shaper *rwi_shaper_of(rwi_script script); /* NULL for all others */

#endif /* RWI_SHAPE_H */
