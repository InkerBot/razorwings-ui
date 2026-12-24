/* What Unicode says about characters: the data comes from tools/rw_unicode.py. */
#ifndef RWI_UNICODE_H
#define RWI_UNICODE_H

#include "scripts.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* The lists in tools/rw_unicode.py have the same order. */
typedef enum rwi_bidi_class {
  RWI_BIDI_L,
  RWI_BIDI_R,
  RWI_BIDI_AL,
  RWI_BIDI_EN,
  RWI_BIDI_ES,
  RWI_BIDI_ET,
  RWI_BIDI_AN,
  RWI_BIDI_CS,
  RWI_BIDI_NSM,
  RWI_BIDI_BN,
  RWI_BIDI_B,
  RWI_BIDI_S,
  RWI_BIDI_WS,
  RWI_BIDI_ON,
  RWI_BIDI_LRE,
  RWI_BIDI_LRO,
  RWI_BIDI_RLE,
  RWI_BIDI_RLO,
  RWI_BIDI_PDF,
  RWI_BIDI_LRI,
  RWI_BIDI_RLI,
  RWI_BIDI_FSI,
  RWI_BIDI_PDI
} rwi_bidi_class;

typedef enum rwi_grapheme {
  RWI_GRAPHEME_OTHER,
  RWI_GRAPHEME_CR,
  RWI_GRAPHEME_LF,
  RWI_GRAPHEME_CONTROL,
  RWI_GRAPHEME_EXTEND,
  RWI_GRAPHEME_ZWJ,
  RWI_GRAPHEME_REGIONAL,
  RWI_GRAPHEME_PREPEND,
  RWI_GRAPHEME_SPACING,
  RWI_GRAPHEME_L,
  RWI_GRAPHEME_V,
  RWI_GRAPHEME_T,
  RWI_GRAPHEME_LV,
  RWI_GRAPHEME_LVT
} rwi_grapheme;

typedef enum rwi_joining {
  RWI_JOINING_NONE,
  RWI_JOINING_RIGHT,
  RWI_JOINING_LEFT,
  RWI_JOINING_DUAL,
  RWI_JOINING_CAUSING,
  RWI_JOINING_TRANSPARENT
} rwi_joining;

typedef enum rwi_syllabic {
  RWI_SYL_OTHER,
  RWI_SYL_BINDU,
  RWI_SYL_VISARGA,
  RWI_SYL_AVAGRAHA,
  RWI_SYL_NUKTA,
  RWI_SYL_VIRAMA,
  RWI_SYL_PURE_KILLER,
  RWI_SYL_INVISIBLE_STACKER,
  RWI_SYL_VOWEL_INDEPENDENT,
  RWI_SYL_VOWEL_DEPENDENT,
  RWI_SYL_VOWEL,
  RWI_SYL_PLACEHOLDER,
  RWI_SYL_CONSONANT,
  RWI_SYL_CONSONANT_DEAD,
  RWI_SYL_CONSONANT_WITH_STACKER,
  RWI_SYL_CONSONANT_PREFIXED,
  RWI_SYL_CONSONANT_PRECEDING_REPHA,
  RWI_SYL_CONSONANT_INITIAL_POSTFIXED,
  RWI_SYL_CONSONANT_SUCCEEDING_REPHA,
  RWI_SYL_CONSONANT_SUBJOINED,
  RWI_SYL_CONSONANT_MEDIAL,
  RWI_SYL_CONSONANT_FINAL,
  RWI_SYL_CONSONANT_HEAD_LETTER,
  RWI_SYL_MODIFYING_LETTER,
  RWI_SYL_TONE_LETTER,
  RWI_SYL_TONE_MARK,
  RWI_SYL_GEMINATION_MARK,
  RWI_SYL_CANTILLATION_MARK,
  RWI_SYL_REGISTER_SHIFTER,
  RWI_SYL_SYLLABLE_MODIFIER,
  RWI_SYL_CONSONANT_KILLER,
  RWI_SYL_NON_JOINER,
  RWI_SYL_JOINER,
  RWI_SYL_NUMBER_JOINER,
  RWI_SYL_NUMBER,
  RWI_SYL_BRAHMI_JOINING_NUMBER,
  RWI_SYL_REORDERING_KILLER
} rwi_syllabic;

typedef enum rwi_positional {
  RWI_POS_NONE,
  RWI_POS_RIGHT,
  RWI_POS_LEFT,
  RWI_POS_VISUAL_ORDER_LEFT,
  RWI_POS_LEFT_AND_RIGHT,
  RWI_POS_TOP,
  RWI_POS_BOTTOM,
  RWI_POS_TOP_AND_BOTTOM,
  RWI_POS_TOP_AND_RIGHT,
  RWI_POS_TOP_AND_LEFT,
  RWI_POS_TOP_AND_LEFT_AND_RIGHT,
  RWI_POS_BOTTOM_AND_RIGHT,
  RWI_POS_BOTTOM_AND_LEFT,
  RWI_POS_TOP_AND_BOTTOM_AND_RIGHT,
  RWI_POS_TOP_AND_BOTTOM_AND_LEFT,
  RWI_POS_OVERSTRUCK
} rwi_positional;

enum {
  RWI_CHAR_PICTOGRAPH = 1,
  RWI_CHAR_LINKER = 2,    /* between two consonants it makes them one cluster */
  RWI_CHAR_CONSONANT = 4, /* of scripts where that is so */
  RWI_CHAR_MARK = 8,
  RWI_CHAR_IGNORABLE = 16, /* nothing to see, even if the font lacks it */
  RWI_CHAR_COMPOSED = 32   /* rwi_char_decompose takes it apart */
};

typedef struct rwi_char_info {
  uint8_t bidi, grapheme, script, joining;
  uint8_t combining; /* class, 0 = not a combining mark or one that is not reordered */
  uint8_t syllabic, positional, flags;
} rwi_char_info;

const rwi_char_info *rwi_char(uint32_t cp);
extern const char rwi_script_tags[][4]; /* by rwi_script, as OpenType has them */

/* The character that is shown for one like '(' from right to left; itself if there is none. */
uint32_t rwi_mirror(uint32_t cp);
/* 1 for an opening bracket, 2 for a closing one, 0 for anything else; and its counterpart. */
int rwi_bracket(uint32_t cp, uint32_t *other);
/* The single character for a letter and a mark, 0 if there is none. */
uint32_t rwi_char_compose(uint32_t letter, uint32_t mark);
/* The other way round, by one step. False if it has no parts. */
bool rwi_char_decompose(uint32_t cp, uint32_t *letter, uint32_t *mark);

/* Whether anything in a text could be written from right to left. */
bool rwi_has_rtl(const char *text, size_t len);

/* Boundaries of what readers take for one character. */
int rwi_cluster_next(const char *text, int len, int pos);
int rwi_cluster_prev(const char *text, int len, int pos);

/* ---- bidi.c ---- */

/* Embedding levels of the characters of one paragraph, given as code points: odd ones are written
 * from right to left. `base` is the direction of the paragraph: 0, 1 for right to left, or -1 for
 * that of the first letter. Returns the level of the paragraph. */
int rwi_bidi_levels(const uint32_t *text, int count, int base, uint8_t *levels);
/* The same rule for UTF-8, without the levels. */
int rwi_bidi_base(const char *text, size_t len);

/* ---- The data ---- */

typedef struct rwi_mirrored {
  uint32_t from, to : 24, bracket : 8;
} rwi_mirrored;
typedef struct rwi_composed {
  uint16_t letter, mark, whole;
} rwi_composed;
extern const rwi_char_info rwi_char_infos[];
extern const uint8_t rwi_char_pages[], rwi_run_starts[];
extern const uint16_t rwi_page_runs[], rwi_run_infos[];
extern const rwi_mirrored rwi_mirror_pairs[];
extern const int rwi_mirror_count;
extern const rwi_composed rwi_compositions[];
extern const int rwi_composition_count, rwi_decomposition_count;

#endif /* RWI_UNICODE_H */
