/* Text in both directions, after Unicode Standard Annex #9. The names of the rules are in the
 * comments. */
#include "unicode.h"

#include <razorwings/canvas.h>

#include <stdlib.h>
#include <string.h>

#define MAX_DEPTH 125
#define MAX_BRACKETS 63

typedef struct paragraph {
  const uint32_t *text;
  uint8_t *classes; /* change while the rules are applied */
  const uint8_t *original;
  uint8_t *levels;
  int *run; /* the characters of one isolating run sequence, in order */
  int count, base;
} paragraph;

static bool is_isolate(int c) {
  return c == RWI_BIDI_LRI || c == RWI_BIDI_RLI || c == RWI_BIDI_FSI;
}
static bool is_removed(int c) { /* X9 */
  return c == RWI_BIDI_BN || (c >= RWI_BIDI_LRE && c <= RWI_BIDI_PDF);
}
static bool is_neutral(int c) {
  return c == RWI_BIDI_B || c == RWI_BIDI_S || c == RWI_BIDI_WS || c == RWI_BIDI_ON ||
         is_isolate(c) || c == RWI_BIDI_PDI;
}
/* For neutrals, numbers count as right to left. */
static int strong_of(int c) {
  return c == RWI_BIDI_L                                                               ? RWI_BIDI_L
         : c == RWI_BIDI_R || c == RWI_BIDI_AL || c == RWI_BIDI_EN || c == RWI_BIDI_AN ? RWI_BIDI_R
                                                                                       : -1;
}
static int direction_of(int level) { return level & 1 ? RWI_BIDI_R : RWI_BIDI_L; }

/* P2 and P3: the direction of the first letter from `i` on that is not isolated, up to the end of
 * the isolate if that is what is asked for. */
static int first_strong(const uint8_t *classes, int count, int i, bool isolate) {
  int depth = 0;
  for (; i < count; ++i) {
    int c = classes[i];
    if (is_isolate(c))
      ++depth;
    else if (c == RWI_BIDI_PDI && depth > 0)
      --depth;
    else if (c == RWI_BIDI_PDI && isolate)
      break;
    else if (depth == 0 && (c == RWI_BIDI_L || c == RWI_BIDI_R || c == RWI_BIDI_AL))
      return c != RWI_BIDI_L;
  }
  return 0;
}

/* X1 to X8 */
static void explicit_levels(paragraph *p) {
  struct {
    uint8_t level;
    int8_t override; /* a class, or -1 */
    bool isolate;
  } stack[MAX_DEPTH + 2];
  int top = 0, extra_isolates = 0, extra_embeddings = 0, isolates = 0;
  stack[0].level = (uint8_t)p->base;
  stack[0].override = -1;
  stack[0].isolate = false;
  for (int i = 0; i < p->count; ++i) {
    int c = p->original[i];
    p->levels[i] = stack[top].level;
    if (is_isolate(c) || c == RWI_BIDI_RLE || c == RWI_BIDI_LRE || c == RWI_BIDI_RLO ||
        c == RWI_BIDI_LRO) {
      bool isolate = is_isolate(c);
      bool rtl = c == RWI_BIDI_RLE || c == RWI_BIDI_RLO || c == RWI_BIDI_RLI ||
                 (c == RWI_BIDI_FSI && first_strong(p->original, p->count, i + 1, true));
      int level = rtl ? (stack[top].level + 1) | 1 : (stack[top].level + 2) & ~1;
      if (isolate && stack[top].override >= 0)
        p->classes[i] = (uint8_t)stack[top].override;
      if (level <= MAX_DEPTH && extra_isolates == 0 && extra_embeddings == 0) {
        isolates += isolate;
        ++top;
        stack[top].level = (uint8_t)level;
        stack[top].override = c == RWI_BIDI_RLO ? RWI_BIDI_R : c == RWI_BIDI_LRO ? RWI_BIDI_L : -1;
        stack[top].isolate = isolate;
      } else if (isolate) {
        ++extra_isolates;
      } else if (extra_isolates == 0) {
        ++extra_embeddings;
      }
    } else if (c == RWI_BIDI_PDI) {
      if (extra_isolates > 0) {
        --extra_isolates;
      } else if (isolates > 0) {
        extra_embeddings = 0;
        while (!stack[top].isolate)
          --top;
        --top;
        --isolates;
      }
      p->levels[i] = stack[top].level;
      if (stack[top].override >= 0)
        p->classes[i] = (uint8_t)stack[top].override;
    } else if (c == RWI_BIDI_PDF) {
      if (extra_isolates == 0) {
        if (extra_embeddings > 0)
          --extra_embeddings;
        else if (!stack[top].isolate && top > 0)
          --top;
      }
    } else if (c == RWI_BIDI_B) {
      p->levels[i] = (uint8_t)p->base;
    } else if (c != RWI_BIDI_BN && stack[top].override >= 0) {
      p->classes[i] = (uint8_t)stack[top].override;
    }
  }
}

/* W1 to W7 for a sequence of `n` characters that begins after `before`. */
static void weak(paragraph *p, int n, int before) {
  uint8_t *c = p->classes;
  const int *run = p->run;
  int last = before, strong = before;
  for (int i = 0; i < n; ++i) { /* W1 */
    int k = run[i], now = c[k];
    if (now == RWI_BIDI_NSM)
      c[k] = (uint8_t)(is_isolate(last) || last == RWI_BIDI_PDI ? RWI_BIDI_ON : last);
    last = i >= 0 && now == RWI_BIDI_NSM ? c[k] : now;
  }
  for (int i = 0; i < n; ++i) { /* W2, W3 */
    int k = run[i];
    if (c[k] == RWI_BIDI_L || c[k] == RWI_BIDI_R || c[k] == RWI_BIDI_AL)
      strong = c[k];
    else if (c[k] == RWI_BIDI_EN && strong == RWI_BIDI_AL)
      c[k] = RWI_BIDI_AN;
  }
  for (int i = 0; i < n; ++i) {
    if (c[run[i]] == RWI_BIDI_AL)
      c[run[i]] = RWI_BIDI_R;
  }
  for (int i = 1; i + 1 < n; ++i) { /* W4 */
    int k = run[i], left = c[run[i - 1]], right = c[run[i + 1]];
    if (left == right && ((c[k] == RWI_BIDI_ES && left == RWI_BIDI_EN) ||
                          (c[k] == RWI_BIDI_CS && (left == RWI_BIDI_EN || left == RWI_BIDI_AN))))
      c[k] = (uint8_t)left;
  }
  for (int i = 0; i < n;) { /* W5 */
    int end = i;
    while (end < n && c[run[end]] == RWI_BIDI_ET)
      ++end;
    if (end > i &&
        ((i > 0 && c[run[i - 1]] == RWI_BIDI_EN) || (end < n && c[run[end]] == RWI_BIDI_EN))) {
      for (int k = i; k < end; ++k)
        c[run[k]] = RWI_BIDI_EN;
    }
    i = end > i ? end : i + 1;
  }
  strong = before;
  for (int i = 0; i < n; ++i) { /* W6, W7 */
    int k = run[i];
    if (c[k] == RWI_BIDI_ES || c[k] == RWI_BIDI_ET || c[k] == RWI_BIDI_CS)
      c[k] = RWI_BIDI_ON;
    if (c[k] == RWI_BIDI_L || c[k] == RWI_BIDI_R)
      strong = c[k];
    else if (c[k] == RWI_BIDI_EN && strong == RWI_BIDI_L)
      c[k] = RWI_BIDI_L;
  }
}

/* Two brackets have the same form in both blocks that have angle brackets. */
static uint32_t canonical(uint32_t bracket) {
  return bracket == 0x2329u ? 0x3008u : bracket == 0x232au ? 0x3009u : bracket;
}

/* A pair of brackets takes a direction, and marks after them take it as well. */
static void set_bracket(paragraph *p, int n, int at, int direction) {
  p->classes[p->run[at]] = (uint8_t)direction;
  for (int i = at + 1; i < n && p->original[p->run[i]] == RWI_BIDI_NSM; ++i)
    p->classes[p->run[i]] = (uint8_t)direction;
}

/* N0 */
static void brackets(paragraph *p, int n, int before, int embedding) {
  struct {
    uint32_t closing;
    int at;
  } open[MAX_BRACKETS];
  int depth = 0, *pair = malloc((size_t)n * sizeof(*pair)); /* the closing one, by the opening */
  if (!pair)
    return;
  for (int i = 0; i < n; ++i)
    pair[i] = -1;
  for (int i = 0; i < n; ++i) {
    uint32_t cp = p->text[p->run[i]], other;
    int kind = p->classes[p->run[i]] == RWI_BIDI_ON ? rwi_bracket(cp, &other) : 0;
    if (kind == 1) {
      if (depth == MAX_BRACKETS)
        break;
      open[depth].closing = canonical(other);
      open[depth++].at = i;
    } else if (kind == 2) {
      for (int k = depth - 1; k >= 0; --k) {
        if (open[k].closing == canonical(cp)) {
          pair[open[k].at] = i;
          depth = k;
          break;
        }
      }
    }
  }
  for (int i = 0, context = before; i < n; ++i) { /* context: the last letter before */
    bool same = false, opposite = false;
    int strong = strong_of(p->classes[p->run[i]]);
    if (pair[i] >= 0) {
      for (int k = i + 1; k < pair[i] && !same; ++k) {
        int inside = strong_of(p->classes[p->run[k]]);
        same = inside == embedding;
        opposite = opposite || (inside >= 0 && inside != embedding);
      }
      if (same || opposite) {
        int direction = same || strong_of(context) == embedding ? embedding
                        : embedding == RWI_BIDI_L               ? RWI_BIDI_R
                                                                : RWI_BIDI_L;
        set_bracket(p, n, i, direction);
        set_bracket(p, n, pair[i], direction);
        strong = direction;
      }
    }
    if (strong >= 0)
      context = strong;
  }
  free(pair);
}

/* N1, N2, I1 and I2 */
static void neutrals(paragraph *p, int n, int before, int after, int embedding) {
  uint8_t *c = p->classes;
  for (int i = 0; i < n;) {
    int end = i, left, right;
    while (end < n && is_neutral(c[p->run[end]]))
      ++end;
    if (end == i) {
      ++i;
      continue;
    }
    left = i > 0 ? strong_of(c[p->run[i - 1]]) : before;
    right = end < n ? strong_of(c[p->run[end]]) : after;
    for (; i < end; ++i)
      c[p->run[i]] = (uint8_t)(left == right ? left : embedding);
  }
  for (int i = 0; i < n; ++i) {
    int k = p->run[i], level = p->levels[k];
    if (level & 1)
      level += c[k] == RWI_BIDI_L || c[k] == RWI_BIDI_EN || c[k] == RWI_BIDI_AN;
    else
      level += c[k] == RWI_BIDI_R ? 1 : c[k] == RWI_BIDI_AN || c[k] == RWI_BIDI_EN ? 2 : 0;
    p->levels[k] = (uint8_t)level;
  }
}

/* The next character that counts, or `count`. */
static int next_kept(const paragraph *p, int i) {
  while (i < p->count && is_removed(p->original[i]))
    ++i;
  return i;
}

/* X10: puts the runs together that isolates have torn apart, and resolves them. */
static void sequences(paragraph *p, uint8_t *done, const uint8_t *embedded) {
  for (int first = next_kept(p, 0); first < p->count; first = next_kept(p, first + 1)) {
    int level = embedded[first], n = 0, i = first, before = -1, after = p->count;
    int left, right, open = 0;
    if (done[first])
      continue;
    for (int k = first - 1; k >= 0 && before < 0; --k)
      before = is_removed(p->original[k]) ? -1 : k;
    for (;;) {
      int end = i, last = i;
      while (end < p->count && (is_removed(p->original[end]) || embedded[end] == level)) {
        if (!is_removed(p->original[end])) {
          done[end] = 1u;
          p->run[n++] = end;
          last = end;
        }
        ++end;
      }
      after = end;
      if (!is_isolate(p->original[last]))
        break;
      /* It goes on at the end of the isolate, if there is one. */
      open = 1;
      for (i = last + 1; i < p->count && open > 0; ++i)
        open += is_isolate(p->original[i]) ? 1 : p->original[i] == RWI_BIDI_PDI ? -1 : 0;
      after = p->count;
      if (open > 0)
        break;
      --i;
      if (embedded[i] != level || done[i])
        break;
    }
    left = before >= 0 ? embedded[before] : p->base;
    right = after < p->count ? embedded[after] : p->base;
    left = direction_of(left > level ? left : level);
    right = direction_of(right > level ? right : level);
    weak(p, n, left);
    brackets(p, n, left, direction_of(level));
    neutrals(p, n, left, right, direction_of(level));
  }
}

/* L1: what separates, and white space before it or at the end, has the level of the paragraph. */
static void reset_spaces(paragraph *p) {
  bool reset = true;
  for (int i = p->count - 1; i >= 0; --i) {
    int c = p->original[i];
    if (c == RWI_BIDI_B || c == RWI_BIDI_S)
      reset = true;
    else if (c != RWI_BIDI_WS && !is_isolate(c) && c != RWI_BIDI_PDI && !is_removed(c))
      reset = false;
    if (reset)
      p->levels[i] = (uint8_t)p->base;
  }
}

int rwi_bidi_levels(const uint32_t *text, int count, int base, uint8_t *levels) {
  size_t n = (size_t)(count > 0 ? count : 0);
  uint8_t *memory = malloc(n * 4u + 1u);
  int *run = malloc((n + 1u) * sizeof(*run));
  paragraph p = {0};
  if (!memory || !run) {
    free(memory);
    free(run);
    memset(levels, 0, n);
    return 0;
  }
  p.text = text;
  p.count = count;
  p.levels = levels;
  p.run = run;
  p.classes = memory;
  p.original = memory + n;
  for (int i = 0; i < count; ++i)
    memory[i] = memory[n + (size_t)i] = rwi_char(text[i])->bidi;
  p.base = base >= 0 ? base : first_strong(p.original, count, 0, false);
  explicit_levels(&p);
  memcpy(memory + 3u * n, levels, n);
  memset(memory + 2u * n, 0, n);
  sequences(&p, memory + 2u * n, memory + 3u * n);
  for (int i = 0; i < count; ++i) { /* what has been left out is like what comes before */
    if (is_removed(p.original[i]))
      levels[i] = i > 0 ? levels[i - 1] : (uint8_t)p.base;
  }
  reset_spaces(&p);
  free(memory);
  free(run);
  return p.base;
}

int rwi_bidi_base(const char *text, size_t len) {
  int depth = 0;
  if (len > 0u && ((text[0] >= 'a' && text[0] <= 'z') || (text[0] >= 'A' && text[0] <= 'Z')))
    return 0; /* most of the time */
  for (const char *p = text, *end = text + len; p < end;) {
    int c = rwi_char(rw_utf8_next(&p, end))->bidi;
    if (is_isolate(c))
      ++depth;
    else if (c == RWI_BIDI_PDI && depth > 0)
      --depth;
    else if (depth == 0 && (c == RWI_BIDI_L || c == RWI_BIDI_R || c == RWI_BIDI_AL))
      return c != RWI_BIDI_L;
    else if (c == RWI_BIDI_B)
      break;
  }
  return 0;
}
