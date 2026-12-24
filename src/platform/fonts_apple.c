/* Installed fonts on macOS and iOS, as Core Text has them. */
#include "../text/fonts.h"

#include <CoreText/CoreText.h>

#include <string.h>

static CFStringRef string_of(const char *s) {
  return CFStringCreateWithCString(NULL, s, kCFStringEncodingUTF8);
}

/* -1 is very light, 0 regular and 1 very bold. */
static CGFloat weight_trait(int weight) {
  static const CGFloat steps[] = {-0.8, -0.8, -0.6, -0.4, 0.0, 0.23, 0.3, 0.4, 0.56, 0.62, 0.62};
  int i = weight < 0 ? 0 : weight > 999 ? 999 : weight;
  return steps[i / 100] + (steps[i / 100 + 1] - steps[i / 100]) * (CGFloat)(i % 100) / 100.0;
}

static CTFontRef create(const char *family, int weight, bool italic) {
  const CGFloat w = weight_trait(weight), slant = italic ? 0.07 : 0.0;
  CFNumberRef weight_number = CFNumberCreate(NULL, kCFNumberCGFloatType, &w);
  CFNumberRef slant_number = CFNumberCreate(NULL, kCFNumberCGFloatType, &slant);
  const void *trait_keys[] = {kCTFontWeightTrait, kCTFontSlantTrait};
  const void *trait_values[] = {weight_number, slant_number};
  CFDictionaryRef traits =
      CFDictionaryCreate(NULL, trait_keys, trait_values, 2, &kCFTypeDictionaryKeyCallBacks,
                         &kCFTypeDictionaryValueCallBacks);
  CFStringRef name = string_of(family);
  const void *keys[] = {kCTFontFamilyNameAttribute, kCTFontTraitsAttribute};
  const void *values[] = {name, traits};
  CFDictionaryRef attributes =
      name ? CFDictionaryCreate(NULL, keys, values, 2, &kCFTypeDictionaryKeyCallBacks,
                                &kCFTypeDictionaryValueCallBacks)
           : NULL;
  CTFontRef font = NULL;
  if (attributes) {
    CTFontDescriptorRef d = CTFontDescriptorCreateWithAttributes(attributes);
    font = CTFontCreateWithFontDescriptor(d, 16.0, NULL);
    CFRelease(d);
    CFRelease(attributes);
  }
  if (name)
    CFRelease(name);
  CFRelease(traits);
  CFRelease(weight_number);
  CFRelease(slant_number);
  return font;
}

/* The place of a font in its file, found by its name. */
static int index_of(const char *path, const char *name) {
  char other[128];
  for (int i = 0; i < 64; ++i) {
    rwi_face *f = rwi_face_open_file(path, i, 0);
    bool same = f && rwi_face_name(f, 6, 0, other, sizeof(other)) && strcmp(name, other) == 0;
    if (!f)
      break;
    rwi_face_drop(f);
    if (same)
      return i;
  }
  return 0;
}

static bool take(CTFontRef font, int weight, rwi_font_file *out) {
  CFURLRef url = CTFontCopyAttribute(font, kCTFontURLAttribute);
  CFStringRef name = CTFontCopyPostScriptName(font);
  char postscript[128] = "";
  bool found = url && CFURLGetFileSystemRepresentation(url, true, (UInt8 *)out->path,
                                                       (CFIndex)sizeof(out->path));
  if (name)
    (void)CFStringGetCString(name, postscript, sizeof(postscript), kCFStringEncodingUTF8);
  if (found) {
    out->index = index_of(out->path, postscript);
    out->weight = weight; /* only variable fonts care */
  }
  if (url)
    CFRelease(url);
  if (name)
    CFRelease(name);
  return found;
}

static const char *actual(const char *family) {
  if (strcmp(family, "sans-serif") == 0)
    return "Helvetica Neue";
  if (strcmp(family, "serif") == 0)
    return "Times New Roman";
  return strcmp(family, "monospace") == 0 ? "Menlo" : family;
}

static bool is_family(CTFontRef font, const char *family) {
  CFStringRef have = CTFontCopyFamilyName(font), want = string_of(family);
  bool same =
      have && want && CFStringCompare(have, want, kCFCompareCaseInsensitive) == kCFCompareEqualTo;
  if (have)
    CFRelease(have);
  if (want)
    CFRelease(want);
  return same;
}

bool rwi_system_font(const char *family, int weight, bool italic, const char *language,
                     rwi_font_file *out) {
  const bool system = strcmp(family, "system-ui") == 0;
  CTFontRef font = system ? CTFontCreateUIFontForLanguage(kCTFontUIFontSystem, 16.0, NULL)
                          : create(actual(family), weight, italic);
  bool found;
  (void)language;
  if (!font)
    return false;
  found = (system || is_family(font, actual(family))) && take(font, weight, out);
  CFRelease(font);
  return found;
}

bool rwi_system_fallback(uint32_t cp, int nth, const char *family, int weight, bool italic,
                         const char *language, rwi_font_file *out) {
  /* In case that what the system wants has a format that cannot be read here. */
  static const char *const others[] = {"PingFang SC",   "Hiragino Sans GB", "Heiti SC",
                                       "Songti SC",     "Hiragino Sans",    "Apple SD Gothic Neo",
                                       "Apple Symbols", "Arial Unicode MS"};
  CTFontRef base, font = NULL;
  bool found = false;
  if (nth > (int)(sizeof(others) / sizeof(others[0])))
    return false;
  base = create(nth > 0 ? others[nth - 1] : actual(family ? family : "sans-serif"), weight, italic);
  if (!base)
    return false;
  if (nth == 0) {
    UniChar units[2];
    CFIndex count = cp > 0xffffu ? 2 : 1;
    CFStringRef text;
    units[0] = (UniChar)(cp > 0xffffu ? 0xd7c0u + (cp >> 10) : cp);
    units[1] = (UniChar)(0xdc00u | (cp & 0x3ffu));
    text = CFStringCreateWithCharacters(NULL, units, count);
    if (text && language) {
      CFStringRef l = string_of(language);
      font = l ? CTFontCreateForStringWithLanguage(base, text, CFRangeMake(0, count), l) : NULL;
      if (l)
        CFRelease(l);
    } else if (text) {
      font = CTFontCreateForString(base, text, CFRangeMake(0, count));
    }
    if (text)
      CFRelease(text);
  }
  found = take(font ? font : base, weight, out);
  if (font)
    CFRelease(font);
  CFRelease(base);
  /* The caller stops at the first that does not exist, but not at one that lacks the character. */
  return found || nth < (int)(sizeof(others) / sizeof(others[0]));
}
