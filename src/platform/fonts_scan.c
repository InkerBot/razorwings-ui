/* Installed fonts, found by looking into the files: for Windows and Android, and for Linux where
 * fontconfig is missing. */
#include "fonts_scan.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <dirent.h>
#include <sys/stat.h>
#endif

#define MAX_DEPTH 6
#define NAMES 512

typedef struct font_entry {
  char *path;
  char *names; /* of the family in all languages, each followed by a line break */
  int index, weight;
  bool italic, variable, monospaced;
} font_entry;

static struct {
  font_entry *at;
  int count, room;
  bool done;
} fonts;

/* ---- Strings ---- */

static char lower(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }

static bool same_name(const char *a, size_t len, const char *b) {
  for (size_t i = 0u; i < len; ++i) {
    if (!b[i] || lower(a[i]) != lower(b[i]))
      return false;
  }
  return b[len] == '\0';
}

static bool has_name(const font_entry *f, const char *name) {
  for (const char *p = f->names; *p;) {
    size_t len = strcspn(p, "\n");
    if (same_name(p, len, name))
      return true;
    p += len + 1u;
  }
  return false;
}

static char *copy(const char *s) {
  size_t size = strlen(s) + 1u;
  char *c = malloc(size);
  return c ? memcpy(c, s, size) : NULL;
}

/* ---- Looking into files ---- */

static void add_font(const char *path, int index) {
  rwi_face *face = rwi_face_open_file(path, index, 0);
  char names[NAMES] = "", name[128];
  font_entry *f;
  if (!face)
    return;
  for (int which = 0; which < 2; ++which) {
    for (int nth = 0; rwi_face_name(face, which ? 1 : 16, nth, name, sizeof(name)); ++nth) {
      size_t used = strlen(names);
      if (used + strlen(name) + 2u > sizeof(names))
        break;
      (void)snprintf(names + used, sizeof(names) - used, "%s\n", name);
    }
  }
  if (fonts.count == fonts.room) {
    int room = fonts.room ? fonts.room * 2 : 256;
    font_entry *more = realloc(fonts.at, (size_t)room * sizeof(*more));
    if (!more) {
      rwi_face_drop(face);
      return;
    }
    fonts.at = more;
    fonts.room = room;
  }
  f = &fonts.at[fonts.count];
  f->path = copy(path);
  f->names = copy(names);
  f->index = index;
  f->weight = face->weight;
  f->italic = face->italic;
  f->variable = face->axis_count > 0;
  f->monospaced = face->monospaced;
  if (f->path && f->names) {
    ++fonts.count;
  } else {
    free(f->path);
    free(f->names);
  }
  rwi_face_drop(face);
}

static void add_file(const char *path) {
  static const char *const endings[] = {".ttf", ".otf", ".ttc", ".otc"};
  size_t len = strlen(path);
  FILE *file;
  uint8_t head[12];
  int count = 1;
  bool known = false;
  for (size_t i = 0u; i < sizeof(endings) / sizeof(endings[0]); ++i)
    known = known || (len > 4u && same_name(path + len - 4u, 4u, endings[i]));
  if (!known)
    return;
#ifndef _WIN32 /* there the names of files are not UTF-8, and all of them are fonts */
  file = fopen(path, "rb");
  if (!file)
    return;
  if (fread(head, 1u, sizeof(head), file) == sizeof(head)) {
    const rwi_bytes b = {head, sizeof(head)};
    count = memcmp(head, "ttcf", 4u) == 0 ? (int)(rwi_u32(b, 8u) & 0xffu) : 1;
  }
  fclose(file);
#else
  (void)file;
  (void)head;
  count = lower(path[len - 1u]) == 'c' ? 64 : 1; /* until one cannot be opened */
#endif
  for (int i = 0; i < count; ++i) {
    int before = fonts.count;
    add_font(path, i);
    if (fonts.count == before && i > 0)
      break;
  }
}

#ifdef _WIN32
void rwi_scan_directory(const char *directory, int depth) {
  wchar_t pattern[1024];
  char path[1024], name[512];
  WIN32_FIND_DATAW entry;
  HANDLE search;
  (void)snprintf(path, sizeof(path), "%s\\*", directory);
  if (!MultiByteToWideChar(CP_UTF8, 0, path, -1, pattern, 1024))
    return;
  search = FindFirstFileW(pattern, &entry);
  if (search == INVALID_HANDLE_VALUE)
    return;
  do {
    if (entry.cFileName[0] == L'.' ||
        !WideCharToMultiByte(CP_UTF8, 0, entry.cFileName, -1, name, sizeof(name), NULL, NULL))
      continue;
    (void)snprintf(path, sizeof(path), "%s\\%s", directory, name);
    if (!(entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
      add_file(path);
    else if (depth < MAX_DEPTH)
      rwi_scan_directory(path, depth + 1);
  } while (FindNextFileW(search, &entry));
  FindClose(search);
}
#else
void rwi_scan_directory(const char *directory, int depth) {
  DIR *d = opendir(directory);
  struct dirent *entry;
  char path[1024];
  if (!d)
    return;
  while ((entry = readdir(d)) != NULL) {
    struct stat info;
    if (entry->d_name[0] == '.' ||
        snprintf(path, sizeof(path), "%s/%s", directory, entry->d_name) >= (int)sizeof(path) ||
        stat(path, &info) != 0)
      continue;
    if (S_ISREG(info.st_mode))
      add_file(path);
    else if (S_ISDIR(info.st_mode) && depth < MAX_DEPTH)
      rwi_scan_directory(path, depth + 1);
  }
  closedir(d);
}
#endif

/* ---- Choosing ---- */

static bool take(const font_entry *f, int weight, rwi_font_file *out) {
  if (strlen(f->path) >= sizeof(out->path))
    return false;
  memcpy(out->path, f->path, strlen(f->path) + 1u);
  out->index = f->index;
  out->weight = f->variable ? weight : 0;
  return true;
}

static int distance(const font_entry *f, int weight, bool italic) {
  int d = f->variable ? 0 : f->weight > weight ? f->weight - weight : weight - f->weight;
  return d + (f->italic != italic ? 1000 : 0);
}

static const font_entry *find(const char *family, int weight, bool italic) {
  const font_entry *best = NULL;
  for (int i = 0; i < fonts.count; ++i) {
    const font_entry *f = &fonts.at[i];
    if (has_name(f, family) &&
        (!best || distance(f, weight, italic) < distance(best, weight, italic)))
      best = f;
  }
  return best;
}

/* What the general names stand for, and which fonts to ask first for characters that others lack.
 * Chinese characters come from the font for the language, if it is known. */
#if defined(_WIN32)
static const char *const sans[] = {"Segoe UI", "Tahoma", "Arial", NULL};
static const char *const serif[] = {"Georgia", "Times New Roman", NULL};
static const char *const mono[] = {"Cascadia Mono", "Consolas", "Courier New", NULL};
static const char *const more[] = {"Segoe UI",      "Segoe UI Symbol",
                                   "Nirmala UI",    "Leelawadee UI",
                                   "Myanmar Text",  "Microsoft Himalaya",
                                   "Javanese Text", "Ebrima",
                                   "Gadugi",        "Sylfaen",
                                   "Cambria Math",  "Segoe UI Historic",
                                   "SimSun-ExtB",   NULL};
static const char *const han[][3] = {{"zh-hans", "Microsoft YaHei UI", "SimSun"},
                                     {"zh-hant", "Microsoft JhengHei UI", "PMingLiU"},
                                     {"ja", "Yu Gothic UI", "Meiryo UI"},
                                     {"ko", "Malgun Gothic", "Gulim"}};
#elif defined(__ANDROID__)
static const char *const sans[] = {"Roboto", "Noto Sans", NULL};
static const char *const serif[] = {"Noto Serif", NULL};
static const char *const mono[] = {"Droid Sans Mono", "Cutive Mono", NULL};
static const char *const more[] = {"Roboto", "Noto Sans Symbols", "Noto Sans Symbols2", NULL};
static const char *const han[][3] = {{"zh-hans", "Noto Sans CJK SC", "Noto Serif CJK SC"},
                                     {"zh-hant", "Noto Sans CJK TC", "Noto Serif CJK TC"},
                                     {"ja", "Noto Sans CJK JP", "Noto Serif CJK JP"},
                                     {"ko", "Noto Sans CJK KR", "Noto Serif CJK KR"}};
#else
static const char *const sans[] = {"Noto Sans", "DejaVu Sans", "Liberation Sans", NULL};
static const char *const serif[] = {"Noto Serif", "DejaVu Serif", "Liberation Serif", NULL};
static const char *const mono[] = {"Noto Sans Mono", "DejaVu Sans Mono", "Liberation Mono", NULL};
static const char *const more[] = {"Noto Sans", "DejaVu Sans", "Noto Sans Symbols",
                                   "Noto Sans Symbols2", NULL};
static const char *const han[][3] = {{"zh-hans", "Noto Sans CJK SC", "WenQuanYi Micro Hei"},
                                     {"zh-hant", "Noto Sans CJK TC", "WenQuanYi Micro Hei"},
                                     {"ja", "Noto Sans CJK JP", "IPAGothic"},
                                     {"ko", "Noto Sans CJK KR", "NanumGothic"}};
#endif

static bool begins_with(const char *s, const char *start) {
  size_t len = strlen(start);
  for (size_t i = 0u; i < len; ++i) {
    if (lower(s[i]) != start[i])
      return false;
  }
  return true;
}

static int han_for(const char *language) {
  if (begins_with(language, "zh"))
    return strstr(language, "TW") || strstr(language, "HK") || strstr(language, "MO") ||
           strstr(language, "Hant");
  return begins_with(language, "ja") ? 2 : begins_with(language, "ko") ? 3 : 0;
}

static const char *const *general(const char *family) {
  if (strcmp(family, "sans-serif") == 0 || strcmp(family, "system-ui") == 0)
    return sans;
  if (strcmp(family, "serif") == 0)
    return serif;
  return strcmp(family, "monospace") == 0 ? mono : NULL;
}

static void scan(void) {
  if (fonts.done)
    return;
  fonts.done = true;
  rwi_scan_all();
}

bool rwi_scan_font(const char *family, int weight, bool italic, rwi_font_file *out) {
  const char *const *names = general(family);
  const font_entry *f = NULL;
  scan();
  if (!names)
    f = find(family, weight, italic);
  for (; names && *names && !f; ++names)
    f = find(*names, weight, italic);
  return f && take(f, weight, out);
}

static bool offers(const font_entry *f, uint32_t cp) {
  rwi_face *face = f ? rwi_face_open_file(f->path, f->index, 0) : NULL;
  bool has = face && rwi_face_glyph(face, cp) != 0u;
  rwi_face_drop(face);
  return has;
}

bool rwi_scan_fallback(uint32_t cp, int nth, int weight, bool italic, const char *language,
                       rwi_font_file *out) {
  const int first = han_for(language);
  scan();
  for (int i = 0; more[i]; ++i) {
    const font_entry *f = find(more[i], weight, italic);
    if (offers(f, cp) && nth-- == 0)
      return take(f, weight, out);
  }
  for (int i = 0; i < 4; ++i) {
    const int k = i == 0 ? first : i <= first ? i - 1 : i;
    for (int n = 1; n < 3; ++n) {
      const font_entry *f = find(han[k][n], weight, italic);
      if (offers(f, cp) && nth-- == 0)
        return take(f, weight, out);
    }
  }
  for (int i = 0; i < fonts.count; ++i) { /* anything */
    const font_entry *f = &fonts.at[i];
    if (!f->italic && f->weight >= 300 && f->weight <= 500 && offers(f, cp) && nth-- == 0)
      return take(f, weight, out);
  }
  return false;
}
