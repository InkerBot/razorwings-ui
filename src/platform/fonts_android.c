/* Installed fonts on Android. */
#include "fonts_scan.h"

#include <stdio.h>
#include <sys/system_properties.h>

void rwi_scan_all(void) {
  rwi_scan_directory("/system/fonts", 0);
  rwi_scan_directory("/product/fonts", 0);
}

bool rwi_system_font(const char *family, int weight, bool italic, const char *language,
                     rwi_font_file *out) {
  (void)language;
  return rwi_scan_font(family, weight, italic, out);
}

bool rwi_system_fallback(uint32_t cp, int nth, const char *family, int weight, bool italic,
                         const char *language, rwi_font_file *out) {
  char name[PROP_VALUE_MAX] = "";
  (void)family;
  if (!language && __system_property_get("persist.sys.locale", name) <= 0)
    (void)__system_property_get("ro.product.locale", name);
  return rwi_scan_fallback(cp, nth, weight, italic, language ? language : name, out);
}
