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
void rw_title(rw_ui *ui, const char *text); /* larger, see rw_theme.title_scale */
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

/* The same, but the user can type to find an item: only those that contain the text are shown. */
bool rw_combo(rw_ui *ui, const char *label, const char *const *items, int count, int *index);

/* ---- Values ---- */
bool rw_slider(rw_ui *ui, const char *label, float *value, float min, float max);
bool rw_slider_int(rw_ui *ui, const char *label, int *value, int min, int max);
bool rw_stepper(rw_ui *ui, const char *label, int *value, int min, int max, int step);

/* A number that can be typed, or changed with the buttons, the arrow keys and Page Up and Down. The
 * value only changes to what is between the limits. */
typedef struct rw_number_opts {
  double min, max;  /* no limits if both are 0 */
  double step;      /* 0 = 1 */
  int decimals;     /* up to 9 */
  const char *unit; /* shown behind it, can be NULL */
} rw_number_opts;
bool rw_number(rw_ui *ui, const char *label, double *value, rw_number_opts opts);
bool rw_number_int(rw_ui *ui, const char *label, int *value, int min, int max);

typedef struct rw_date {
  int year, month, day; /* 2026, 12, 24; all 0 = none */
} rw_date;
typedef struct rw_date_opts {
  rw_date min, max;
  int first_weekday;           /* 0 = Monday, 6 = Sunday */
  const char *const *weekdays; /* seven short names from Monday on; NULL = "Mo", "Tu"... */
  const char *const *months;   /* twelve names; NULL = numbers */
} rw_date_opts;
/* Year-month-day, to be typed or chosen from a calendar. */
bool rw_date_input(rw_ui *ui, const char *label, rw_date *date, rw_date_opts opts);
/* Only the calendar, always visible. */
bool rw_calendar(rw_ui *ui, const char *id, rw_date *date, rw_date_opts opts);
bool rw_date_valid(rw_date date);
/* Days since 1970-01-01, to calculate with dates. */
int rw_date_to_days(rw_date date);
rw_date rw_date_from_days(int days);

/* Field with a color as RRGGBB, or AARRGGBB with `opacity`, that opens a color picker. */
bool rw_color_input(rw_ui *ui, const char *label, rw_color *color, bool opacity);
/* Only the picker, always visible. */
bool rw_color_picker(rw_ui *ui, const char *id, rw_color *color, bool opacity);

typedef struct rw_input_opts {
  const char *placeholder;
  int lines; /* more than 1 makes a multi-line editor of that height */
  bool password;
  bool read_only;
} rw_input_opts;
/* Edits the NUL-terminated UTF-8 string in `buf`, which holds `cap` bytes. */
bool rw_input(rw_ui *ui, const char *label, char *buf, size_t cap);
bool rw_input_ex(rw_ui *ui, const char *label, char *buf, size_t cap, rw_input_opts opts);
/* Suggests items that contain what has been typed, but any other text is fine as well. */
bool rw_input_suggest(rw_ui *ui, const char *label, char *buf, size_t cap, const char *const *items,
                      int count);
/* Enter was pressed in the single-line field built just before this call. */
bool rw_submitted(rw_ui *ui);

/* ---- Forms ---- */

/* The next field is only filled in correctly if `ok`, and says so with a red border and this
 * message. That does not happen before the user has been there and left again. Several of them are
 * fine, the first one that fails counts.
 *   RW_FORM(ui, "account") {
 *     rw_check(ui, name[0] != '\0', "Please enter a name");
 *     rw_input(ui, "Name", name, sizeof(name));
 *     if (rw_button_tone(ui, RW_TONE_ACCENT, "Create") && rw_form_valid(ui)) create();
 *   }  */
void rw_check(rw_ui *ui, bool ok, const char *message);
void rw_form_begin(rw_ui *ui, const char *id);
void rw_form_end(rw_ui *ui);
/* After the fields and in response to an event: true if all of them are correct. Otherwise all
 * messages are shown and the first wrong field gets the focus. */
bool rw_form_valid(rw_ui *ui);
void rw_form_reset(rw_ui *ui); /* the messages wait again, for example after clearing all fields */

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

/* Buttons for the pages of something long. `*page` counts from 0. */
bool rw_pagination(rw_ui *ui, const char *id, int *page, int pages);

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
  bool unsorted; /* a click on the title does nothing, see rw_table_opts */
  int min_width; /* 0 = 40 */
} rw_column;
typedef struct rw_table {
  /* For rw_table_open: */
  int index;    /* the item that this row is about */
  int opened;   /* after the last row: an item that has been double-clicked, or Enter pressed; or -1
                 */
  bool sorted;  /* the user has clicked on a title: sort the items before the first row */
  bool changed; /* after the last row: something else is selected */
  /* private */
  const rw_column *columns;
  const struct rw_table_opts *opts;
  int count, share, row, col, x, top;
  rw_id id;
  rw_list list;
  rw_rect rect;
} rw_table;
int rw_table_row_h(const rw_ui *ui); /* for rw_list_begin */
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
/* Anything else in a cell, in a row; see RW_TABLE_CELL. */
void rw_table_cell_begin(rw_ui *ui, rw_table *table);
void rw_table_cell_end(rw_ui *ui);
void rw_table_end(rw_ui *ui);

/* A table that scrolls, with any number of rows, which can be sorted and selected:
 *   static rw_table_sort by = {.column = -1};
 *   static int order[COUNT], widths[3], current = -1;
 *   rw_table_opts opts = {.rows = COUNT, .order = order, .sort = &by, .widths = widths,
 *                         .current = &current};
 *   rw_table t = rw_table_open(ui, "files", columns, 3, &opts);
 *   if (t.sorted) sort_files(order, by);
 *   while (rw_table_next(ui, &t)) {
 *     rw_table_cell(ui, &t, files[t.index].name); ...
 *   }
 *   if (t.opened >= 0) show(&files[t.opened]);
 * Do not leave the loop early. There is no rw_table_end. */
typedef struct rw_table_sort {
  int column; /* -1 = none */
  bool descending;
} rw_table_sort;
typedef struct rw_table_opts { /* only `rows` is needed */
  int rows;
  int height;          /* as for rw_scroll_begin */
  const int *order;    /* item in each row; NULL = item 0 is in row 0 and so on */
  rw_table_sort *sort; /* changes when a title is clicked */
  int *widths;         /* one per column, 0 = that of the column. The user can change them. */
  /* What the user has selected. With `selected`, one per item, Ctrl and Shift can select several;
   * `current` is the last one then. */
  int *current; /* -1 = none */
  bool *selected;
} rw_table_opts;
rw_table rw_table_open(rw_ui *ui, const char *id, const rw_column *columns, int count,
                       const rw_table_opts *opts);
bool rw_table_next(rw_ui *ui, rw_table *table);

/* ---- Overlays: build the content and call the end function only if begin returned true ---- */

/* Dialog above everything else, shown while `*open`. Escape, the close button and a click outside
 * clear `*open`. With `open` NULL the dialog is always shown and the user cannot dismiss it. */
bool rw_modal_begin(rw_ui *ui, const char *title, bool *open);
void rw_modal_end(rw_ui *ui);
/* Button that opens a drop-down menu. */
bool rw_menu_begin(rw_ui *ui, const char *label);
bool rw_menu_item(rw_ui *ui, const char *label);
typedef struct rw_menu_item_opts {
  const char *shortcut; /* shown on the right; rw_shortcut has to be called elsewhere */
  const rw_icon *icon;
  bool checked, disabled;
} rw_menu_item_opts;
bool rw_menu_item_ex(rw_ui *ui, const char *label, rw_menu_item_opts opts);
void rw_menu_end(rw_ui *ui);
/* Row of menus at the top of a window, see RW_MENU_BAR. F10 opens the first one. */
void rw_menu_bar_begin(rw_ui *ui);
void rw_menu_bar_end(rw_ui *ui);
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
    rw_icon_chevron_left, rw_icon_copy, rw_icon_refresh, rw_icon_calendar;

#ifdef __cplusplus
}
#endif

#endif /* RAZORWINGS_WIDGETS_H */
