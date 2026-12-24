#ifndef RWI_WIDGETS_NUMBER_H
#define RWI_WIDGETS_NUMBER_H

#include <stdbool.h>
#include <stddef.h>

/* Numbers without an exponent, with a point or a comma, whatever the locale is. */
bool rwi_parse_number(const char *text, double *value);
void rwi_format_number(char *buf, size_t size, double value, int decimals);

#endif /* RWI_WIDGETS_NUMBER_H */
