/* RazorWings-UI: colors, shapes and sizes.
 *
 * To customize, copy a built-in theme, change some fields and pass it to rw_set_theme():
 *   rw_theme t = rw_theme_dark;
 *   t.radius = t.control_radius = 0;
 *   rw_set_theme(ui, &t);
 * The size of text is part of the font, see font.h. */
#ifndef RAZORWINGS_THEME_H
#define RAZORWINGS_THEME_H

#include <razorwings/canvas.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Semantic color of a component. */
typedef enum rw_tone {
  RW_TONE_NEUTRAL = 0,
  RW_TONE_ACCENT,
  RW_TONE_SUCCESS,
  RW_TONE_WARNING,
  RW_TONE_DANGER,
  RW_TONE_SPECIAL,
  RW_TONE_COUNT
} rw_tone;

typedef struct rw_swatch {
  rw_color fg, bg, border;
} rw_swatch;

typedef struct rw_theme {
  rw_color background;
  rw_color panel; /* modals, popups, side panels */
  rw_color line;  /* separators, scrollbar track */
  rw_color surface, surface_alt, surface_hover, surface_selected; /* cards and rows */
  rw_color border, border_hover;
  rw_color text, text_dim, text_muted;
  rw_color field;  /* background of text fields and tracks */
  rw_color shadow; /* translucent */
  rw_color scrim;  /* translucent, behind modals */
  rw_swatch control, control_hover;
  rw_swatch tone[RW_TONE_COUNT];
  int radius;         /* cards, modals */
  int control_radius; /* buttons, fields */
  int pad;            /* window and card padding */
  int gap;            /* default distance between items */
  /* Sizes that follow those of the font, unless you set them. */
  int control_h;     /* buttons, fields, rows of menus; 0 = the height of the text + 8 */
  float title_scale; /* size of titles compared to other text; 0 = 1.5 */
  int title_weight;  /* 0 = that of the font, 700 = bold */
} rw_theme;

extern const rw_theme rw_theme_dark;
extern const rw_theme rw_theme_light;

#ifdef __cplusplus
}
#endif

#endif /* RAZORWINGS_THEME_H */
