/* Fonts: finding a glyph for every character, words, and what has been drawn before. */
#include "fonts.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

extern const rw_font_data rwi_font_block; /* font_block.c */

#define DEFAULT_SIZE 14.0f
#define PIXEL_SIZE 16.0f /* what the pixel font goes well with */
#define PIXEL_TEXT_H 16
#define PIXEL_LINE_H 18
#define PIXEL_BASELINE 14
#define PIXEL_SPACING 2
#define MAX_WORDS 6000
#define MAX_GLYPHS 12000
#define MAX_GLYPH_BYTES (6u << 20)

static void *allocate(size_t size) {
  void *p = calloc(1u, size);
  if (!p)
    abort(); /* like everywhere in the library */
  return p;
}

static uint64_t hash(uint64_t h, const void *bytes, size_t len) {
  const uint8_t *p = bytes;
  h ^= len * 0x9e3779b97f4a7c15u;
  while (len > 0u) {
    uint64_t v = 0u;
    size_t n = len < 8u ? len : 8u;
    memcpy(&v, p, n);
    h = (h ^ v) * 0xff51afd7ed558ccdu;
    h ^= h >> 32;
    p += n;
    len -= n;
  }
  return h;
}

/* ---- Files ---- */

#ifdef _WIN32
static void unmap(void *memory, size_t size) {
  (void)size;
  UnmapViewOfFile(memory);
}

static void *map(const char *path, size_t *size) {
  wchar_t wide[1024];
  HANDLE file, mapping = NULL;
  LARGE_INTEGER length;
  void *memory = NULL;
  if (!MultiByteToWideChar(CP_UTF8, 0, path, -1, wide, 1024))
    return NULL;
  file = CreateFileW(wide, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
  if (file == INVALID_HANDLE_VALUE)
    return NULL;
  if (GetFileSizeEx(file, &length) && length.QuadPart > 0)
    mapping = CreateFileMappingW(file, NULL, PAGE_READONLY, 0, 0, NULL);
  if (mapping) {
    memory = MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0);
    *size = (size_t)length.QuadPart;
    CloseHandle(mapping);
  }
  CloseHandle(file);
  return memory;
}
#else
static void unmap(void *memory, size_t size) { munmap(memory, size); }

static void *map(const char *path, size_t *size) {
  struct stat info;
  void *memory = MAP_FAILED;
  int file = open(path, O_RDONLY | O_CLOEXEC);
  if (file < 0)
    return NULL;
  if (fstat(file, &info) == 0 && S_ISREG(info.st_mode) && info.st_size > 0) {
    *size = (size_t)info.st_size;
    memory = mmap(NULL, *size, PROT_READ, MAP_PRIVATE, file, 0);
  }
  close(file);
  return memory == MAP_FAILED ? NULL : memory;
}
#endif

rwi_face *rwi_face_open_file(const char *path, int index, int weight) {
  size_t size = 0u;
  void *memory = map(path, &size);
  return memory ? rwi_face_open(memory, size, index, weight, unmap) : NULL;
}

/* ---- Where glyphs come from ---- */

static uint32_t family_of(const rwi_face *f) {
  char name[128];
  if (rwi_face_name(f, 16, 0, name, sizeof(name)) || rwi_face_name(f, 1, 0, name, sizeof(name)))
    return (uint32_t)hash(1u, name, strlen(name)) | 1u;
  return 0u;
}

/* Returns its number, or -1. */
static int add_source(rwi_family *m, rwi_face *face, uint64_t key) {
  rwi_source *s;
  if (!face || m->source_count >= (int)RWI_NO_FACE) {
    rwi_face_drop(face);
    return -1;
  }
  s = &m->sources[m->source_count];
  memset(s, 0, sizeof(*s));
  s->face = face;
  s->version_of = -1;
  s->weight = face->weight;
  s->italic = face->italic;
  s->key = key;
  s->family = family_of(face);
  return m->source_count++;
}

static int add_data(rwi_family *m, const rw_font_data *data) {
  int first = -1;
  for (; data; data = data->next) {
    int i = add_source(m, rwi_face_open(data->bytes, data->size, 0, 0, NULL), 0u);
    first = first < 0 ? i : first;
  }
  return first;
}

static int add_file(rwi_family *m, const rwi_font_file *file) {
  uint64_t key =
      hash((uint64_t)(file->index * 1000 + file->weight) + 1u, file->path, strlen(file->path)) | 1u;
  for (int i = 0; i < m->source_count; ++i) {
    if (m->sources[i].key == key)
      return i;
  }
  return add_source(m, rwi_face_open_file(file->path, file->index, file->weight), key);
}

static int distance(const rwi_face *f, int weight, bool italic) {
  int d = f->weight - weight;
  return (d < 0 ? -d : d) + (f->italic != italic ? 1000 : 0);
}

/* The version of a source that is closest to the style. */
static int in_style(rwi_family *m, int source, int weight, bool italic) {
  const rwi_source *s = &m->sources[source];
  int best = source;
  if (s->face->kind == RWI_FACE_BITMAP || distance(s->face, weight, italic) == 0)
    return source;
  for (int i = 0; i < m->source_count; ++i) {
    const rwi_source *v = &m->sources[i];
    if (v->version_of == source && v->weight == weight && v->italic == italic)
      return i;
    if (i < m->own_count && s->family && v->family == s->family &&
        distance(v->face, weight, italic) < distance(m->sources[best].face, weight, italic))
      best = i;
  }
  if (source == 0 && m->name) {
    rwi_font_file file;
    if (rwi_system_font(m->name, weight, italic, m->language, &file)) {
      int i = add_file(m, &file);
      if (i > 0 && m->sources[i].version_of < 0) {
        m->sources[i].version_of = 0;
        m->sources[i].weight = weight;
        m->sources[i].italic = italic;
      }
      best = i >= 0 ? i : best;
    }
  }
  if (m->sources[best].face->axis_count > 0 && m->sources[best].face->weight != weight) {
    const rwi_face *f = m->sources[best].face; /* the same file once more */
    for (int index = 0; index < 64; ++index) {
      rwi_face *other = rwi_face_open(f->memory, f->memory_size, index, weight, NULL);
      int i;
      if (!other)
        break;
      if (other->hmtx.at != f->hmtx.at || other->cmap.at != f->cmap.at) {
        rwi_face_drop(other);
        continue;
      }
      i = add_source(m, other, 0u);
      if (i < 0)
        break;
      m->sources[i].version_of = source;
      m->sources[i].weight = weight;
      m->sources[i].italic = italic;
      return i;
    }
  }
  return best;
}

static int ask_system(rw_font *f, uint32_t cp) {
  rwi_family *m = f->family;
  rwi_font_file file;
  for (int nth = 0;
       nth < 8 && rwi_system_fallback(cp, nth, m->name, f->weight, f->italic, m->language, &file);
       ++nth) {
    int i = add_file(m, &file);
    if (i >= 0 && rwi_face_glyph(m->sources[i].face, cp))
      return i;
  }
  return -1;
}

static bool is_private(uint32_t cp) {
  return cp < 0x20u || (cp >= 0x7fu && cp < 0xa0u) || (cp >= 0xe000u && cp <= 0xf8ffu) ||
         cp >= 0xe0000u;
}

/* The source that has a character, or RWI_NO_FACE. */
static uint8_t source_of(rw_font *f, uint32_t cp) {
  rwi_family *m = f->family;
  const uint32_t slot = (cp ^ cp >> 8) & 255u;
  int found = -1;
  if (f->found[slot].codepoint == cp + 1u)
    return f->found[slot].source;
  for (int i = 0; i < m->own_count && found < 0; ++i) {
    if (rwi_face_glyph(m->sources[i].face, cp))
      found = i;
  }
  if (found >= 0) {
    int styled = in_style(m, found, f->weight, f->italic);
    found = rwi_face_glyph(m->sources[styled].face, cp) ? styled : found;
  }
  /* What has been needed before is likely to be needed again. */
  for (int i = m->own_count; i < m->source_count && found < 0; ++i) {
    if (m->sources[i].weight == f->weight && m->sources[i].italic == f->italic && !rw_is_wide(cp) &&
        rwi_face_glyph(m->sources[i].face, cp))
      found = i;
  }
  if (found < 0 && m->system && !is_private(cp))
    found = ask_system(f, cp);
  f->found[slot].codepoint = cp + 1u;
  f->found[slot].source = found >= 0 ? (uint8_t)found : (uint8_t)RWI_NO_FACE;
  return f->found[slot].source;
}

/* Typographic characters that have a good enough ASCII equivalent. */
static uint32_t ascii_equivalent(uint32_t cp) {
  switch (cp) {
  case 0x00a0:
  case 0x202f:
  case 0x2009:
    return ' ';
  case 0x2010:
  case 0x2011:
  case 0x2012:
  case 0x2013:
  case 0x2014:
  case 0x2212:
    return '-';
  case 0x2018:
  case 0x2019:
    return '\'';
  case 0x201c:
  case 0x201d:
    return '"';
  case 0x00b7:
  case 0x2022:
    return '*';
  case 0x00d7:
    return 'x';
  default:
    return 0u;
  }
}

/* ---- Making fonts ---- */

static int round_int(float v) { return (int)(v < 0.0f ? v - 0.5f : v + 0.5f); }

static void measure(rw_font *f) {
  rwi_family *m = f->family;
  if (m->pixel) {
    const rwi_face *block = m->sources[0].face;
    f->zoom = round_int(m->size * f->scale / PIXEL_SIZE);
    f->zoom = f->zoom > 1 ? f->zoom : 1;
    f->em = PIXEL_SIZE * (float)f->zoom;
    f->text_h = PIXEL_TEXT_H * f->zoom;
    f->line_h = PIXEL_LINE_H * f->zoom;
    f->baseline = PIXEL_BASELINE * f->zoom;
    f->spacing = PIXEL_SPACING * f->zoom;
    for (uint32_t c = 0u; c < 95u; ++c) {
      rwi_bitmap_glyph g = rwi_bitmap_glyph_at(block, rwi_bitmap_find(block, ' ' + c));
      int w = (g.w > 0 ? g.w + (f->weight >= 600) : g.advance) * block->pixel * f->zoom;
      f->ascii[c] = (uint16_t)((w + f->spacing) * RWI_ONE);
    }
    f->space = f->ascii[0];
    return;
  }
  {
    const rwi_face *face = m->sources[in_style(m, 0, f->weight, f->italic)].face;
    uint32_t space = rwi_face_glyph(face, ' ');
    f->em = m->size * f->scale;
    f->zoom = round_int(f->em / PIXEL_SIZE);
    f->zoom = f->zoom > 1 ? f->zoom : 1;
    /* The same proportions for all fonts, so that a layout does not depend on which one is there:
     * what they say about themselves differs widely. Capitals are in the middle. */
    f->text_h = round_int(f->em * 1.15f);
    f->line_h = round_int(f->em * 1.3f);
    f->baseline =
        round_int(((float)f->text_h + f->em * (float)face->cap_height / (float)face->units) / 2.0f);
    f->space =
        space
            ? round_int(rwi_face_advance(face, space) * f->em * (float)RWI_ONE / (float)face->units)
            : round_int(f->em * 16.0f);
  }
}

static rw_font *add_version(rwi_family *m, float scale, int weight, bool italic) {
  rw_font *f = allocate(sizeof(*f));
  f->family = m;
  f->scale = scale;
  f->weight = weight;
  f->italic = italic;
  measure(f);
  f->next = m->versions;
  m->versions = f;
  return f;
}

static char *copy_string(const char *s) {
  char *copy = s ? allocate(strlen(s) + 1u) : NULL;
  if (copy)
    memcpy(copy, s, strlen(s) + 1u);
  return copy;
}

static void forget_words(rw_font *f) {
  for (int i = 0; i < f->word_room; ++i) {
    if (f->words[i].key)
      free((void *)(uintptr_t)f->words[i].word.glyphs);
  }
  free(f->words);
  f->words = NULL;
  f->word_count = f->word_room = 0;
}

static void forget_glyphs(rwi_family *m) {
  for (int i = 0; i < m->glyph_room; ++i)
    free(m->glyphs[i].coverage.pixels);
  free(m->glyphs);
  m->glyphs = NULL;
  m->glyph_count = m->glyph_room = 0;
  m->glyph_bytes = 0u;
}

static void free_family(rwi_family *m) {
  while (m->versions) {
    rw_font *next = m->versions->next;
    forget_words(m->versions);
    free(m->versions);
    m->versions = next;
  }
  forget_glyphs(m);
  for (int i = m->source_count - 1; i >= 0; --i) /* versions borrow from those before them */
    rwi_face_drop(m->sources[i].face);
  rwi_glyphs_free(&m->buffer);
  free(m->units);
  free(m->codepoints);
  free(m->levels);
  free(m->name);
  free(m->language);
  free(m);
}

/* The first one of a list like "Inter, Noto Sans" that is there. */
static int add_family(rwi_family *m, const char *names, int weight, bool italic) {
  while (*names) {
    const size_t len = strcspn(names, ",");
    size_t from = strspn(names, " "), to = len;
    rwi_font_file file;
    while (to > from && names[to - 1u] == ' ')
      --to;
    free(m->name);
    m->name = NULL;
    if (from < to) {
      m->name = allocate(to - from + 1u);
      memcpy(m->name, names + from, to - from);
      if (rwi_system_font(m->name, weight, italic, m->language, &file)) {
        int i = add_file(m, &file);
        if (i >= 0)
          return i;
      }
    }
    names += len + (names[len] == ',');
  }
  return -1;
}

rw_font *rw_font_create(const rw_font_desc *desc) {
  static const rw_font_desc none = {0};
  const rw_font_desc *d = desc ? desc : &none;
  rwi_family *m = allocate(sizeof(*m));
  int weight = d->weight > 0 ? d->weight : 400, first = 0;
  bool asked = d->data || d->path || d->family;
  static uint64_t serials;
  m->serial = ++serials;
  m->language = copy_string(d->language);
  m->system = !d->no_system_fonts;
  if (d->data) {
    first = add_data(m, d->data);
  } else if (d->path) {
    first = add_source(m, rwi_face_open_file(d->path, 0, 0), 0u);
  } else if (d->family) {
    first = add_family(m, d->family, weight, d->italic);
  }
  if (first < 0) {
    free_family(m);
    return NULL;
  }
  if (!asked || m->sources[0].face->kind == RWI_FACE_BITMAP) {
    int block =
        add_source(m, rwi_face_open(rwi_font_block.bytes, rwi_font_block.size, 0, 0, NULL), 0u);
    rwi_source t = m->sources[block];
    if (block < 0)
      abort();
    memmove(m->sources + 1, m->sources, (size_t)block * sizeof(t));
    m->sources[0] = t;
    m->pixel = true;
  }
  (void)add_data(m, d->fallback);
  m->own_count = m->source_count;
  m->size = d->size > 0.0f ? (d->size < 512.0f ? d->size : 512.0f)
            : m->pixel     ? PIXEL_SIZE
                           : DEFAULT_SIZE;
  return add_version(m, 1.0f, weight, d->italic);
}

void rw_font_free(rw_font *font) {
  if (font)
    free_family(font->family);
}

rw_font *rwi_font(const rw_font *font) {
  static rw_font *built_in; /* only for functions that are used without a rw_ui */
  if (font)
    return (rw_font *)(uintptr_t)font; /* what it remembers does not count as a change */
  if (!built_in) {
    static const rw_font_desc d = {.no_system_fonts = true};
    built_in = rw_font_create(&d);
  }
  return built_in;
}

const rw_font *rw_font_variant(const rw_font *font, float scale, int weight, bool italic) {
  rw_font *f = rwi_font(font);
  scale = scale > 0.0f ? f->scale * scale : f->scale;
  weight = weight > 0 ? weight : f->weight;
  italic = italic || f->italic;
  for (rw_font *v = f->family->versions; v; v = v->next) {
    if (v->scale == scale && v->weight == weight && v->italic == italic)
      return v;
  }
  return add_version(f->family, scale, weight, italic);
}

int rw_font_text_height(const rw_font *font) { return rwi_font(font)->text_h; }
int rw_font_line_height(const rw_font *font) { return rwi_font(font)->line_h; }

bool rw_font_has(const rw_font *font, uint32_t cp) {
  return source_of(rwi_font(font), cp) != RWI_NO_FACE;
}

/* ---- Words ---- */

typedef struct builder {
  rw_font *f;
  rwi_glyph glyphs[RWI_MAX_UNIT * 4];
  int count;
  int pen; /* 1/64 */
  int len;
  bool rtl;
  uint32_t cps[RWI_MAX_UNIT];
  int clusters[RWI_MAX_UNIT];
  uint8_t sources[RWI_MAX_UNIT], scripts[RWI_MAX_UNIT];
} builder;

static rwi_glyph *add_glyph(builder *b) {
  rwi_glyph *g = &b->glyphs[b->count];
  if (b->count == (int)(sizeof(b->glyphs) / sizeof(b->glyphs[0])))
    return NULL;
  memset(g, 0, sizeof(*g));
  ++b->count;
  return g;
}

static bool is_ignorable(uint32_t cp) {
  return cp == '\r' || (rwi_char(cp)->flags & RWI_CHAR_IGNORABLE);
}

static bool in_source(const builder *b, int from, int to, uint8_t source) {
  const rwi_face *face;
  if (source == RWI_NO_FACE)
    return false;
  face = b->f->family->sources[source].face;
  for (int i = from; i < to; ++i) {
    uint32_t whole;
    if (is_ignorable(b->cps[i]) || rwi_face_glyph(face, b->cps[i]))
      continue;
    whole = i > from ? rwi_char_compose(b->cps[from], b->cps[i]) : 0u;
    if (!whole || !rwi_face_glyph(face, whole))
      return false;
  }
  return true;
}

/* One source for a letter and all that belongs to it. */
static void choose_sources(builder *b) {
  rwi_family *m = b->f->family;
  for (int i = 0, end; i < b->len; i = end) {
    uint8_t source;
    int k = i;
    end = i + 1;
    while (end < b->len && b->clusters[end] == b->clusters[i])
      ++end;
    while (k + 1 < end && is_ignorable(b->cps[k]))
      ++k;
    if (is_ignorable(b->cps[k])) { /* nothing but such */
      source = i > 0 ? b->sources[i - 1] : 0u;
    } else {
      uint32_t other = ascii_equivalent(b->cps[k]);
      const bool dash_or_quote = other == '-' || other == '\'' || other == '"' || other == ' ';
      source = source_of(b->f, b->cps[k]);
      /* The pixel font has its own look, so that comes first where the difference is small. */
      if (other && (source == RWI_NO_FACE || (m->pixel && dash_or_quote))) {
        b->cps[k] = other;
        source = source_of(b->f, other);
      } else if (source == RWI_NO_FACE && rwi_mirror(b->cps[k]) != b->cps[k]) {
        source = source_of(b->f, rwi_mirror(b->cps[k]));
      }
    }
    if (end - i > 1 && !in_source(b, i, end, source)) {
      for (int s = 0; s < m->source_count; ++s) {
        if (in_source(b, i, end, (uint8_t)s)) {
          source = (uint8_t)s;
          break;
        }
      }
      for (int c = k + 1; c < end && !in_source(b, i, end, source); ++c) {
        uint8_t s = is_ignorable(b->cps[c]) ? source : source_of(b->f, b->cps[c]);
        source = in_source(b, i, end, s) ? s : source;
      }
    }
    for (; i < end; ++i)
      b->sources[i] = source;
  }
}

/* Characters that several scripts use belong to that of their neighbours. */
static void choose_scripts(builder *b) {
  uint8_t last = RWI_SCRIPT_COMMON;
  for (int i = 0; i < b->len; ++i) {
    uint8_t s = rwi_char(b->cps[i])->script;
    if (s > RWI_SCRIPT_UNKNOWN)
      last = s;
    b->scripts[i] = last;
  }
  for (int i = b->len - 1; i >= 0; --i) {
    if (b->scripts[i] > RWI_SCRIPT_UNKNOWN)
      last = b->scripts[i];
    else
      b->scripts[i] = last;
  }
}

static bool is_latin(rwi_script s) {
  return s == RWI_SCRIPT_LATIN || s == RWI_SCRIPT_GREEK || s == RWI_SCRIPT_CYRILLIC ||
         s == RWI_SCRIPT_COMMON;
}

static void add_shaped(builder *b, int from, int to) {
  rw_font *f = b->f;
  rwi_glyphs *items = &f->family->buffer;
  rwi_face *face = f->family->sources[b->sources[from]].face;
  const float scale = f->em * (float)RWI_ONE / (float)face->units;
  float pen = 0.0f;
  int start = b->pen;
  rwi_shape(face, (rwi_script)b->scripts[from], b->rtl, b->cps + from, b->clusters + from,
            to - from, from > 0 ? b->cps[from - 1] : 0u, to < b->len ? b->cps[to] : 0u, items);
  for (int n = 0; n < items->count; ++n) {
    const rwi_item *item = &items->items[b->rtl ? items->count - 1 - n : n];
    rwi_glyph *g = add_glyph(b);
    int at = start + round_int(pen);
    if (!g)
      break;
    g->glyph = item->glyph;
    g->x = at + round_int((float)item->x * scale);
    g->y = round_int((float)item->y * scale);
    g->cluster = (uint16_t)item->cluster;
    g->face = b->sources[from];
    g->fit = is_latin((rwi_script)b->scripts[from]);
    pen += (float)item->advance * scale;
    g->advance = start + round_int(pen) - at;
    b->pen = start + round_int(pen);
  }
}

/* A letter of a bitmap font, or a box if there is none. */
static void add_bitmap(builder *b, int from, int to) {
  rw_font *f = b->f;
  const uint8_t source = b->sources[from];
  const rwi_face *face = source == RWI_NO_FACE ? NULL : f->family->sources[source].face;
  const int start = b->pen;
  uint32_t cp = b->cps[from];
  rwi_glyph *g;
  if (!face) {
    int w = rw_is_wide(cp) ? 16 : f->family->pixel ? 8 : 9;
    if (is_ignorable(cp))
      return;
    g = add_glyph(b);
    if (!g)
      return;
    g->face = RWI_NO_FACE;
    g->cluster = (uint16_t)b->clusters[from];
    g->x = start;
    g->advance = (int)((float)w * f->em * (float)RWI_ONE / 16.0f) + f->spacing * RWI_ONE;
    b->pen += g->advance;
    return;
  }
  while (from + 1 < to && rwi_char_compose(cp, b->cps[from + 1]) &&
         rwi_face_glyph(face, rwi_char_compose(cp, b->cps[from + 1])))
    cp = rwi_char_compose(cp, b->cps[++from]);
  for (int i = from; i < to; ++i, cp = i < to ? b->cps[i] : 0u) {
    rwi_bitmap_glyph shape;
    const int unit = face->pixel * f->zoom * RWI_ONE;
    bool own_width; /* letters are as wide as their ink, others as their cell */
    if (is_ignorable(cp) || !(g = add_glyph(b)))
      continue;
    if (b->rtl)
      cp = rwi_face_glyph(face, rwi_mirror(cp)) ? rwi_mirror(cp) : cp;
    g->glyph = rwi_face_glyph(face, cp);
    g->face = source;
    g->cluster = (uint16_t)b->clusters[from];
    shape = rwi_bitmap_glyph_at(face, g->glyph);
    own_width = shape.w > 0 && !rw_is_wide(cp);
    if (i > from && (rwi_char(cp)->flags & RWI_CHAR_MARK)) { /* over the letter */
      const rwi_glyph *letter = g - 1;
      rwi_bitmap_glyph below = rwi_bitmap_glyph_at(face, letter->glyph);
      g->x = letter->x + (below.w - shape.w) / 2 * unit;
      continue;
    }
    g->x = b->pen + (own_width ? 0 : shape.x * unit);
    g->advance =
        ((own_width ? shape.w : shape.advance) + (f->weight >= 600)) * unit + f->spacing * RWI_ONE;
    b->pen += g->advance;
  }
}

static void build(builder *b, const char *text, int len) {
  int next = 0, start = 0;
  bool shaped = false;
  for (const char *p = text, *end = text + len; p < end && b->len < RWI_MAX_UNIT; ++b->len) {
    int at = (int)(p - text);
    if (at >= next) {
      start = next;
      next = rwi_cluster_next(text, len, next);
    }
    b->cps[b->len] = rw_utf8_next(&p, end);
    b->clusters[b->len] = start;
  }
  choose_sources(b);
  choose_scripts(b);
  for (int i = 0, end; i < b->len; i = end) {
    int first = b->count, w = b->pen;
    const uint8_t source = b->sources[i];
    shaped = source != RWI_NO_FACE && b->f->family->sources[source].face->kind != RWI_FACE_BITMAP;
    end = i + 1;
    while (end < b->len && b->sources[end] == source &&
           (shaped ? b->scripts[end] == b->scripts[i] : b->clusters[end] == b->clusters[i]))
      ++end;
    if (shaped)
      add_shaped(b, i, end);
    else
      add_bitmap(b, i, end);
    if (b->rtl && first > 0) { /* what comes later is on the left */
      const int added = b->count - first;
      rwi_glyph moved[sizeof(b->glyphs) / sizeof(b->glyphs[0])];
      const int by = b->pen - w;
      memcpy(moved, b->glyphs, (size_t)first * sizeof(*moved));
      memmove(b->glyphs, b->glyphs + first, (size_t)added * sizeof(*moved));
      memcpy(b->glyphs + added, moved, (size_t)first * sizeof(*moved));
      for (int k = 0; k < b->count; ++k)
        b->glyphs[k].x += k < added ? -w : by;
    }
  }
}

static int find_word(const rw_font *f, uint64_t key) {
  int i = (int)(key >> 32) & (f->word_room - 1);
  while (f->words[i].key && f->words[i].key != key)
    i = (i + 1) & (f->word_room - 1);
  return i;
}

static void grow_words(rw_font *f) {
  rwi_cached_word *old = f->words;
  int room = f->word_room;
  if (f->word_count > MAX_WORDS) {
    forget_words(f);
    old = NULL;
    room = 0;
  }
  f->word_room = room ? room * 2 : 256;
  f->words = allocate((size_t)f->word_room * sizeof(*f->words));
  for (int i = 0; i < room; ++i) {
    if (old[i].key)
      f->words[find_word(f, old[i].key)] = old[i];
  }
  free(old);
}

const rwi_word *rwi_word_of(rw_font *f, const char *text, int len, bool rtl) {
  /* 64 bits: two of a few thousand words being mistaken for each other will not happen. */
  const uint64_t key = hash(rtl ? 0x51ed270b7a3c1u : 0x2545f4914f6cdu, text, (size_t)len) | 1u;
  rwi_cached_word *slot;
  builder b;
  rwi_glyph *glyphs;
  if (f->word_count * 2 >= f->word_room)
    grow_words(f);
  slot = &f->words[find_word(f, key)];
  if (slot->key)
    return &slot->word;
  b.f = f;
  b.count = b.pen = b.len = 0;
  b.rtl = rtl;
  build(&b, text, len);
  glyphs = allocate((size_t)(b.count + 1) * sizeof(*glyphs));
  memcpy(glyphs, b.glyphs, (size_t)b.count * sizeof(*glyphs));
  slot->key = key;
  slot->word = (rwi_word){b.pen, b.count, len, rtl, glyphs};
  ++f->word_count;
  return &slot->word;
}

/* ---- Pixels ---- */

/* Moves the heights that all letters share to whole pixels, which makes small text much clearer:
 * the baseline is on one anyway, and here are the tops of small letters and of capitals. Round
 * letters reach a little beyond, which would only be a blur. */
static float fitted(float y, float x_height, float capital, float over) {
  float small = (float)round_int(x_height), large = (float)round_int(capital);
  small = small > 1.0f ? small : 1.0f;
  large = large > small ? large : small + 1.0f;
  if (y < -3.0f * over)
    return y;
  if (y < -over)
    return (y + over) * 1.5f;
  if (y <= 0.0f)
    return 0.0f;
  if (y < x_height)
    return y * small / x_height;
  if (y < x_height + over)
    return small;
  if (y < capital)
    return small + (y - x_height - over) * (large - small) / (capital - x_height - over);
  if (y < capital + over)
    return large;
  return large + y - capital - over;
}

static rwi_coverage draw_glyph(const rw_font *f, const rwi_glyph *g, float px, int phase) {
  const rwi_face *face = f->family->sources[g->face].face;
  const float scale = px / (float)face->units;
  rwi_placement at = {scale, scale, 0.0f, 0.0f, (float)phase / 4.0f};
  rwi_outline o = {0};
  rwi_coverage c = {0};
  if (f->italic && !face->italic)
    at.slant = scale * 0.2f;
  if (f->weight >= 600 && face->weight < 550)
    at.bold = px / 26.0f;
  if (rwi_face_outline(face, g->glyph, &o)) {
    const float small = (float)face->x_height * scale, large = (float)face->cap_height * scale;
    const float over = px * 0.02f;
    if (g->fit && px < 48.0f && small > 2.0f && large > small + 3.0f * over) {
      for (int i = 0; i < o.point_count; ++i)
        o.points[2 * i + 1] = fitted(o.points[2 * i + 1] * scale, small, large, over) / scale;
    }
    c = rwi_rasterize(&o, at);
  }
  rwi_outline_free(&o);
  return c;
}

static int find_glyph(const rwi_family *m, uint64_t key) {
  int i = (int)((key * 0x9e3779b97f4a7c15u) >> 40) & (m->glyph_room - 1);
  while (m->glyphs[i].key && m->glyphs[i].key != key)
    i = (i + 1) & (m->glyph_room - 1);
  return i;
}

static void grow_glyphs(rwi_family *m) {
  rwi_cached_glyph *old = m->glyphs;
  int room = m->glyph_room;
  if (m->glyph_count > MAX_GLYPHS || m->glyph_bytes > MAX_GLYPH_BYTES) {
    forget_glyphs(m);
    old = NULL;
    room = 0;
  }
  m->glyph_room = room ? room * 2 : 256;
  m->glyphs = allocate((size_t)m->glyph_room * sizeof(*m->glyphs));
  for (int i = 0; i < room; ++i) {
    if (old[i].key)
      m->glyphs[find_glyph(m, old[i].key)] = old[i];
  }
  free(old);
}

const rwi_coverage *rwi_glyph_pixels(rw_font *f, const rwi_glyph *g, int scale, int phase) {
  rwi_family *m = f->family;
  const float px = f->em * (float)scale;
  const uint64_t style = (uint64_t)(f->italic && !m->sources[g->face].face->italic) |
                         (uint64_t)(f->weight >= 600) << 1 | (uint64_t)g->fit << 2;
  const uint64_t key = (uint64_t)(g->glyph & 0x1ffffu) << 47 | (uint64_t)g->face << 39 |
                       (uint64_t)((uint32_t)(px * 16.0f) & 0xffffffu) << 8 | (uint64_t)phase << 6 |
                       style << 1 | 1u;
  rwi_cached_glyph *slot;
  if (m->glyph_count * 2 >= m->glyph_room || m->glyph_bytes > MAX_GLYPH_BYTES)
    grow_glyphs(m);
  slot = &m->glyphs[find_glyph(m, key)];
  if (!slot->key) {
    slot->key = key;
    slot->coverage = draw_glyph(f, g, px, phase);
    m->glyph_bytes += (size_t)slot->coverage.w * (size_t)slot->coverage.h;
    ++m->glyph_count;
  }
  return &slot->coverage;
}
