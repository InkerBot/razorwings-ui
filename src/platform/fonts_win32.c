/* Installed fonts on Windows. */
#include "fonts_scan.h"

#include <windows.h>

#include <stdio.h>

void rwi_scan_all(void) {
  wchar_t wide[MAX_PATH];
  char path[1024], fonts[1100];
  DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", wide, MAX_PATH);
  if (n > 0u && n < MAX_PATH &&
      WideCharToMultiByte(CP_UTF8, 0, wide, -1, path, sizeof(path), NULL, NULL)) {
    (void)snprintf(fonts, sizeof(fonts), "%s\\Microsoft\\Windows\\Fonts", path); /* of the user */
    rwi_scan_directory(fonts, 0);
  }
  n = GetWindowsDirectoryW(wide, MAX_PATH);
  if (n > 0u && n < MAX_PATH &&
      WideCharToMultiByte(CP_UTF8, 0, wide, -1, path, sizeof(path), NULL, NULL)) {
    (void)snprintf(fonts, sizeof(fonts), "%s\\Fonts", path);
    rwi_scan_directory(fonts, 0);
  }
}

bool rwi_system_font(const char *family, int weight, bool italic, const char *language,
                     rwi_font_file *out) {
  (void)language;
  return rwi_scan_font(family, weight, italic, out);
}

bool rwi_system_fallback(uint32_t cp, int nth, const char *family, int weight, bool italic,
                         const char *language, rwi_font_file *out) {
  wchar_t wide[LOCALE_NAME_MAX_LENGTH];
  char name[LOCALE_NAME_MAX_LENGTH * 3] = "";
  (void)family;
  if (!language && GetUserDefaultLocaleName(wide, LOCALE_NAME_MAX_LENGTH) > 0)
    (void)WideCharToMultiByte(CP_UTF8, 0, wide, -1, name, sizeof(name), NULL, NULL);
  return rwi_scan_fallback(cp, nth, weight, italic, language ? language : name, out);
}
