/* Finding text without regard to case. */
#include "common.h"

#include <string.h>

/* Letters of the scripts that have two cases, as far as simple rules go. */
static uint32_t lower(uint32_t c) {
  if (c >= 'A' && c <= 'Z')
    return c + 32u;
  if (c < 0xc0u)
    return c;
  if ((c <= 0xdeu && c != 0xd7u) || (c >= 0x391u && c <= 0x3a9u) || (c >= 0x410u && c <= 0x42fu))
    return c + 32u;
  if (c >= 0x400u && c <= 0x40fu)
    return c + 80u;
  if (((c >= 0x100u && c <= 0x137u && c != 0x130u) || (c >= 0x14au && c <= 0x177u) ||
       (c >= 0x460u && c <= 0x481u) || (c >= 0x48au && c <= 0x4bfu) ||
       (c >= 0x4d0u && c <= 0x52fu) || (c >= 0x1e00u && c <= 0x1e95u) ||
       (c >= 0x1ea0u && c <= 0x1effu)))
    return c | 1u;
  if ((c >= 0x139u && c <= 0x148u) || (c >= 0x179u && c <= 0x17eu))
    return c + (c & 1u);
  if (c >= 0xff21u && c <= 0xff3au)
    return c + 32u;
  return c;
}

/* Bytes of `text` that match all of `part`, or -1. */
static int match_at(const char *text, const char *end, const char *part, const char *part_end) {
  const char *p = text;
  while (part < part_end) {
    if (p >= end || lower(rw_utf8_next(&p, end)) != lower(rw_utf8_next(&part, part_end)))
      return -1;
  }
  return (int)(p - text);
}

bool rwi_begins_with(const char *text, const char *part) {
  return match_at(text, text + rw_label_len(text), part, part + strlen(part)) >= 0;
}

int rwi_find(const char *text, size_t len, const char *part, int *matched) {
  const char *end = text + len, *part_end = part + strlen(part), *p = text;
  for (;;) {
    const int n = match_at(p, end, part, part_end);
    if (n >= 0) {
      *matched = n;
      return (int)(p - text);
    }
    if (p >= end)
      return -1;
    (void)rw_utf8_next(&p, end);
  }
}
