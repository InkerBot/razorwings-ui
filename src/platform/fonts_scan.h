#ifndef RWI_FONTS_SCAN_H
#define RWI_FONTS_SCAN_H

#include "../text/fonts.h"

/* Provided by the platform: calls rwi_scan_directory for where fonts are. */
void rwi_scan_all(void);
void rwi_scan_directory(const char *directory, int depth);

bool rwi_scan_font(const char *family, int weight, bool italic, rwi_font_file *out);
bool rwi_scan_fallback(uint32_t cp, int nth, int weight, bool italic, const char *language,
                       rwi_font_file *out);

#endif /* RWI_FONTS_SCAN_H */
