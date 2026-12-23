/* RazorWings-UI: built-in components.
 *
 * Conventions: input widgets take a pointer to your value and return true when the user changed
 * it; buttons return true when activated. Labels are also the widget's identity (see ui.h). */
#ifndef RAZORWINGS_WIDGETS_H
#define RAZORWINGS_WIDGETS_H

#include <razorwings/text.h>
#include <razorwings/ui.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- Text and decoration ---- */
void rw_title(rw_ui *ui, const char *text); /* double size */
void rw_text(rw_ui *ui, const char *text);  /* word-wrapped */
void rw_textf(rw_ui *ui, const char *fmt, ...) RW_PRINTF(2, 3);
void rw_text_muted(rw_ui *ui, const char *text);
void rw_text_tone(rw_ui *ui, rw_tone tone, const char *text);
/* Text with colors, fonts, bold letters and links in it. Returns the span whose link has just been
 * clicked, otherwise -1.
 *   static const rw_text_span spans[] = {{.len = 5}, {.len = 4, .bold = true},
 *                                        {.len = 1}, {.len = 4, .link = true}};
 *   if (rw_rich_text(ui, "This bold link", spans, 4) == 3) ...  */
int rw_rich_text(rw_ui *ui, const char *text, const rw_text_span *spans, int count);
/* One line, shortened with "..." when it does not fit. */
void rw_text_line(rw_ui *ui, rw_color color, const char *text);
/* Section heading with an accent bar and an optional note on the right. */
void rw_section(rw_ui *ui, const char *title, const char *note);
void rw_badge(rw_ui *ui, rw_tone tone, const char *text);
void rw_dot(rw_ui *ui, rw_tone tone); /* status light */
void rw_separator(rw_ui *ui);
void rw_icon_view(rw_ui *ui, const rw_icon *icon, rw_color color);
void rw_image_view(rw_ui *ui, const rw_image *image, int zoom);
void rw_progress(rw_ui *ui, float fraction); /* 0..1 */
void rw_spinner(rw_ui *ui);
/* Shown when the previous widget is hovered for a moment. */
void rw_tooltip(rw_ui *ui, const char *text);

/* ---- Buttons and choices ---- */
bool rw_button(rw_ui *ui, const char *label);
/* A tone other than neutral marks a primary, dangerous or switched-on button. */
bool rw_button_tone(rw_ui *ui, rw_tone tone, const char *label);
bool rw_icon_button(rw_ui *ui, const char *id, const rw_icon *icon);
bool rw_checkbox(rw_ui *ui, const char *label, bool *value);
bool rw_switch(rw_ui *ui, const char *label, bool *value);
/* Selects `option` into `*value`. */
bool rw_radio(rw_ui *ui, const char *label, int *value, int option);
bool rw_tabs(rw_ui *ui, const char *const *labels, int count, int *active);
bool rw_select(rw_ui *ui, const char *label, const char *const *items, int count, int *index);

/* ---- Values ---- */
bool rw_slider(rw_ui *ui, const char *label, float *value, float min, float max);
bool rw_slider_int(rw_ui *ui, const char *label, int *value, int min, int max);
bool rw_stepper(rw_ui *ui, const char *label, int *value, int min, int max, int step);

typedef struct rw_input_opts {
  const char *placeholder;
  int lines; /* more than 1 makes a multi-line editor of that height */
  bool password;
  bool read_only;
} rw_input_opts;
/* Edits the NUL-terminated UTF-8 string in `buf`, which holds `cap` bytes. */
bool rw_input(rw_ui *ui, const char *label, char *buf, size_t cap);
bool rw_input_ex(rw_ui *ui, const char *label, char *buf, size_t cap, rw_input_opts opts);
/* Enter was pressed in the single-line field built just before this call. */
bool rw_submitted(rw_ui *ui);

/* ---- Containers and data ---- */
typedef struct rw_card_opts {
  rw_tone tone;   /* colors the border and adds a stripe on the left */
  bool clickable; /* hover effect and arrow */
  bool selected;
  bool filled; /* use the tone as background as well */
} rw_card_opts;
void rw_card_begin(rw_ui *ui);
/* Returns true when a clickable card was clicked. The content follows in either case. */
bool rw_card_begin_ex(rw_ui *ui, const char *id, rw_card_opts opts);
void rw_card_end(rw_ui *ui);

/* Clickable row. `detail` may be NULL; it moves to a second line when space is tight. */
bool rw_item(rw_ui *ui, const char *title, const char *detail, rw_tone tone, bool selected);
/* Header that folds the content below it; build that content only when this returns true. */
bool rw_collapsible(rw_ui *ui, const char *label, bool open_by_default);
/* The same with indented content, for trees: call the end function only if this returned true. */
bool rw_tree_begin(rw_ui *ui, const char *label, bool open_by_default);
void rw_tree_end(rw_ui *ui);
/* Line between two panes of a row or column that can be dragged. `*size` is the size you give to
 * the pane before it or, if that one is flexible, to the pane after it:
 *   rw_width(ui, side); RW_COL(ui) { ... }
 *   rw_splitter(ui, "side", &side, 120, 400);
 *   rw_flex(ui, 1); RW_COL(ui) { ... }  */
bool rw_splitter(rw_ui *ui, const char *id, int *size, int min, int max);

typedef struct rw_column {
  const char *title;
  int width; /* 0 shares the space left over */
  bool align_right;
} rw_column;
typedef struct rw_table { /* private */
  const rw_column *columns;
  int count, share, row, col, x;
  rw_rect rect;
} rw_table;
#define RW_TABLE_ROW_H 24 /* for rw_list_begin */
/* Header, then for each row rw_table_row and one cell per column:
 *   rw_table t = rw_table_begin(ui, columns, 3);
 *   for (...) {
 *     if (rw_table_row(ui, &t, selected == i)) selected = i;
 *     rw_table_cell(ui, &t, name[i]); ...
 *   }
 *   rw_table_end(ui);  */
rw_table rw_table_begin(rw_ui *ui, const rw_column *columns, int count);
bool rw_table_row(rw_ui *ui, rw_table *table, bool selected); /* true when clicked */
void rw_table_cell(rw_ui *ui, rw_table *table, const char *text);
void rw_table_cellf(rw_ui *ui, rw_table *table, const char *fmt, ...) RW_PRINTF(3, 4);
void rw_table_cell_tone(rw_ui *ui, rw_table *table, rw_tone tone, const char *text);
void rw_table_end(rw_ui *ui);

/* ---- Overlays: build the content and call the end function only if begin returned true ---- */

/* Dialog above everything else, shown while `*open`. Escape, the close button and a click outside
 * clear `*open`. With `open` NULL the dialog is always shown and the user cannot dismiss it. */
bool rw_modal_begin(rw_ui *ui, const char *title, bool *open);
void rw_modal_end(rw_ui *ui);
/* Button that opens a drop-down menu. */
bool rw_menu_begin(rw_ui *ui, const char *label);
bool rw_menu_item(rw_ui *ui, const char *label);
void rw_menu_end(rw_ui *ui);
/* A menu in a menu, see RW_SUBMENU: opens when the pointer rests on it, or with a click. Choosing
 * one of its items closes all of them. */
bool rw_submenu_begin(rw_ui *ui, const char *label);
void rw_submenu_end(rw_ui *ui);
/* Menu that opens when the previous widget is clicked with the right mouse button; it has the same
 * items and end function. */
bool rw_context_menu_begin(rw_ui *ui, const char *id);

/* ---- Built-in icons ---- */
extern const rw_icon rw_icon_check, rw_icon_close, rw_icon_plus, rw_icon_minus, rw_icon_menu,
    rw_icon_search, rw_icon_chevron_right, rw_icon_chevron_down, rw_icon_chevron_up,
    rw_icon_chevron_left, rw_icon_copy, rw_icon_refresh;

#ifdef __cplusplus
}
#endif

#endif /* RAZORWINGS_WIDGETS_H */
