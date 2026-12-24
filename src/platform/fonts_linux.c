/* Installed fonts on Linux, as fontconfig has them. It is loaded at run time, so that a program
 * starts without it as well. */
#include "fonts_scan.h"

#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct FcPattern FcPattern;
typedef struct FcCharSet FcCharSet;
typedef struct FcConfig FcConfig;
typedef struct FcFontSet {
  int count, room;
  FcPattern **fonts;
} FcFontSet;

enum { MATCH_PATTERN = 0 }; /* FcMatchPattern */
enum { WEIGHT_REGULAR = 80, SLANT_ITALIC = 100 };

#define FUNCTIONS(X)                                                                               \
  X(int, FcInit, (void))                                                                           \
  X(FcPattern *, FcPatternCreate, (void))                                                          \
  X(void, FcPatternDestroy, (FcPattern *))                                                         \
  X(int, FcPatternAddString, (FcPattern *, const char *, const unsigned char *))                   \
  X(int, FcPatternAddInteger, (FcPattern *, const char *, int))                                    \
  X(int, FcPatternAddBool, (FcPattern *, const char *, int))                                       \
  X(int, FcPatternGetString, (const FcPattern *, const char *, int, unsigned char **))             \
  X(int, FcPatternGetInteger, (const FcPattern *, const char *, int, int *))                       \
  X(int, FcPatternGetBool, (const FcPattern *, const char *, int, int *))                          \
  X(int, FcPatternGetCharSet, (const FcPattern *, const char *, int, FcCharSet **))                \
  X(int, FcCharSetHasChar, (const FcCharSet *, uint32_t))                                          \
  X(int, FcConfigSubstitute, (FcConfig *, FcPattern *, int))                                       \
  X(void, FcDefaultSubstitute, (FcPattern *))                                                      \
  X(FcPattern *, FcFontMatch, (FcConfig *, FcPattern *, int *))                                    \
  X(FcFontSet *, FcFontSort, (FcConfig *, FcPattern *, int, FcCharSet **, int *))                  \
  X(void, FcFontSetDestroy, (FcFontSet *))                                                         \
  X(int, FcWeightFromOpenType, (int))

static struct {
#define DECLARE(result, name, arguments) result(*name) arguments;
  FUNCTIONS(DECLARE)
#undef DECLARE
} fc;

static bool loaded(void) {
  static int state; /* 1 = yes, -1 = no */
  if (state == 0) {
    void *library = dlopen("libfontconfig.so.1", RTLD_LAZY | RTLD_LOCAL);
    state = library ? 1 : -1;
#define LOAD(result, name, arguments)                                                              \
  if (state > 0) {                                                                                 \
    *(void **)(&fc.name) = dlsym(library, #name);                                                  \
    state = fc.name ? 1 : -1;                                                                      \
  }
    FUNCTIONS(LOAD)
#undef LOAD
    if (state > 0 && !fc.FcInit())
      state = -1;
  }
  return state > 0;
}

static FcPattern *pattern_of(const char *family, int weight, bool italic, const char *language) {
  FcPattern *p = fc.FcPatternCreate();
  if (!p)
    return NULL;
  if (family)
    fc.FcPatternAddString(p, "family", (const unsigned char *)family);
  if (language)
    fc.FcPatternAddString(p, "lang", (const unsigned char *)language);
  fc.FcPatternAddInteger(p, "weight", fc.FcWeightFromOpenType(weight));
  fc.FcPatternAddInteger(p, "slant", italic ? SLANT_ITALIC : 0);
  fc.FcPatternAddBool(p, "scalable", 1);
  fc.FcPatternAddBool(p, "color", 0);
  fc.FcConfigSubstitute(NULL, p, MATCH_PATTERN);
  fc.FcDefaultSubstitute(p);
  return p;
}

/* Whether it is one that can be read, and where it is. */
static bool take(const FcPattern *p, int weight, rwi_font_file *out) {
  unsigned char *file, *format;
  int index = 0, flag = 0;
  if (fc.FcPatternGetString(p, "file", 0, &file) != 0 ||
      strlen((const char *)file) >= sizeof(out->path))
    return false;
  if (fc.FcPatternGetBool(p, "color", 0, &flag) == 0 && flag)
    return false;
  if (fc.FcPatternGetString(p, "fontformat", 0, &format) == 0 &&
      strcmp((const char *)format, "TrueType") != 0 && strcmp((const char *)format, "CFF") != 0)
    return false;
  (void)fc.FcPatternGetInteger(p, "index", 0, &index);
  flag = 0;
  (void)fc.FcPatternGetBool(p, "variable", 0, &flag);
  memcpy(out->path, file, strlen((const char *)file) + 1u);
  out->index = index & 0xffff;
  out->weight = flag || index >> 16 ? weight : 0; /* the upper half names one of a variable font */
  return true;
}

static bool is_general(const char *family) {
  static const char *const names[] = {"sans-serif", "serif", "monospace", "system-ui"};
  for (size_t i = 0u; i < sizeof(names) / sizeof(names[0]); ++i) {
    if (strcmp(family, names[i]) == 0)
      return true;
  }
  return false;
}

static bool same(const char *a, const char *b) {
  for (; *a && *b; ++a, ++b) {
    const char x = *a >= 'A' && *a <= 'Z' ? (char)(*a + 32) : *a;
    const char y = *b >= 'A' && *b <= 'Z' ? (char)(*b + 32) : *b;
    if (x != y)
      return false;
  }
  return *a == *b;
}

bool rwi_system_font(const char *family, int weight, bool italic, const char *language,
                     rwi_font_file *out) {
  FcPattern *p, *match;
  bool found = false;
  int result;
  if (!loaded())
    return rwi_scan_font(family, weight, italic, out);
  p = pattern_of(family, weight, italic, language);
  match = p ? fc.FcFontMatch(NULL, p, &result) : NULL;
  if (match) {
    unsigned char *name;
    found = is_general(family); /* otherwise it has to be this one, and not the next best */
    for (int i = 0; !found && fc.FcPatternGetString(match, "family", i, &name) == 0; ++i)
      found = same(family, (const char *)name);
    found = found && take(match, weight, out);
    fc.FcPatternDestroy(match);
  }
  if (p)
    fc.FcPatternDestroy(p);
  return found;
}

/* All fonts, in the order in which they should be asked for a character. That takes a while, so the
 * last ones are kept. */
typedef struct sorted {
  char key[256];
  FcFontSet *set;
} sorted;

static const FcFontSet *sort_for(const char *family, int weight, bool italic,
                                 const char *language) {
  static sorted lists[4];
  static int next;
  char key[256];
  FcPattern *p;
  sorted *s;
  int result;
  (void)snprintf(key, sizeof(key), "%d%d %s %s", weight, italic, language ? language : "",
                 family ? family : "");
  for (int i = 0; i < 4; ++i) {
    if (lists[i].set && strcmp(lists[i].key, key) == 0)
      return lists[i].set;
  }
  s = &lists[next++ % 4];
  if (s->set)
    fc.FcFontSetDestroy(s->set);
  s->set = NULL;
  p = pattern_of(family, weight, italic, language);
  if (!p)
    return NULL;
  s->set = fc.FcFontSort(NULL, p, 1, NULL, &result);
  memcpy(s->key, key, sizeof(key));
  fc.FcPatternDestroy(p);
  return s->set;
}

bool rwi_system_fallback(uint32_t cp, int nth, const char *family, int weight, bool italic,
                         const char *language, rwi_font_file *out) {
  const FcFontSet *set;
  if (!loaded()) {
    const char *l = language ? language : getenv("LANG");
    return rwi_scan_fallback(cp, nth, weight, italic, l ? l : "", out);
  }
  set = sort_for(family ? family : "sans-serif", weight, italic, language);
  for (int i = 0; set && i < set->count; ++i) {
    FcCharSet *characters;
    if (fc.FcPatternGetCharSet(set->fonts[i], "charset", 0, &characters) == 0 &&
        fc.FcCharSetHasChar(characters, cp) && take(set->fonts[i], weight, out) && nth-- == 0)
      return true;
  }
  return false;
}

void rwi_scan_all(void) {
  const char *home = getenv("HOME");
  char path[1024];
  if (home) {
    (void)snprintf(path, sizeof(path), "%s/.local/share/fonts", home);
    rwi_scan_directory(path, 0);
    (void)snprintf(path, sizeof(path), "%s/.fonts", home);
    rwi_scan_directory(path, 0);
  }
  rwi_scan_directory("/usr/local/share/fonts", 0);
  rwi_scan_directory("/usr/share/fonts", 0);
}
