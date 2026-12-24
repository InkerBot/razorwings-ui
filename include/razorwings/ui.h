/* RazorWings-UI: context, layout and app-level services.
 *
 * A UI is a plain function that describes the screen from your own state:
 *
 *   static void view(rw_ui *ui, void *user) {
 *     int *count = user;
 *     rw_textf(ui, "Clicked %d times", *count);
 *     if (rw_button(ui, "Click me")) ++*count;
 *   }
 *
 * The view runs only when something happened (input, timer, resize), and may run several times
 * in a row until the layout has settled. Change state in response to a widget, never
 * unconditionally in the view body.
 *
 * Every size is in logical pixels. */
#ifndef RAZORWINGS_UI_H
#define RAZORWINGS_UI_H

#include <razorwings/canvas.h>
#include <razorwings/theme.h>

#ifdef __cplusplus
extern "C" {
#endif

#if defined(__GNUC__) || defined(__clang__)
#define RW_PRINTF(fmt, args) __attribute__((format(printf, fmt, args)))
#else
#define RW_PRINTF(fmt, args)
#endif

typedef struct rw_ui rw_ui;
typedef uint32_t rw_id;
typedef void (*rw_view_fn)(rw_ui *ui, void *user);

/* ---- Layout ----------------------------------------------------------------------------------
 * Containers are opened with rw_*_begin and closed with the matching rw_*_end. The RW_* macros
 * do both around a block; do not leave such a block with return, break or goto. */

/* Children side by side, vertically centered. */
void rw_row_begin(rw_ui *ui);
void rw_row_end(rw_ui *ui);
/* Children stacked, using the full width. This is also how the window itself is laid out. */
void rw_col_begin(rw_ui *ui);
void rw_col_end(rw_ui *ui);
/* Like a row, but continues on the next line when out of space. For toolbars and tags. */
void rw_wrap_begin(rw_ui *ui);
void rw_wrap_end(rw_ui *ui);
/* As many equal columns as fit with at least `min_cell_w` each. */
void rw_grid_begin(rw_ui *ui, int min_cell_w);
void rw_grid_end(rw_ui *ui);

/* Special sizes, wherever a width is asked for. */
#define RW_FILL 0                        /* the space available */
#define RW_FIT (-1)                      /* as wide as the content */
#define RW_SHARE(weight) (-1 - (weight)) /* columns only: share of the space left over */
/* Rows whose cells line up, vertically centered like in a row. Forms, for example:
 *   static const int form[] = {RW_FIT, RW_FILL};
 *   RW_COLUMNS(ui, form) { rw_text(ui, "Name"); rw_input(ui, "##name", ...); ... }
 * RW_FILL is the same as RW_SHARE(1). */
void rw_columns_begin(rw_ui *ui, const int *widths, int count);
void rw_columns_end(rw_ui *ui);

/* Vertically scrolling region. `height` 0 takes the space left over in the parent, or grows with
 * the content up to rw_max_height. */
void rw_scroll_begin(rw_ui *ui, const char *id, int height);
void rw_scroll_end(rw_ui *ui);
typedef struct rw_scroll_opts {
  int height;      /* as above */
  int content_w;   /* scrolls sideways if this is wider than the region; can be RW_FIT */
  bool follow_end; /* stays at the end while content is added, until the user scrolls up */
} rw_scroll_opts;
void rw_scroll_begin_ex(rw_ui *ui, const char *id, rw_scroll_opts opts);
/* Scrolls the current region; positions beyond the end mean the end. In response to an event. */
void rw_scroll_to(rw_ui *ui, int y);

/* ---- Modifiers for the next widget or container ---- */
void rw_width(rw_ui *ui, int w); /* RW_FIT makes a container as wide as its content */
void rw_height(rw_ui *ui, int h);
/* Share of the space left over in a row (width), or in a column of known height (height). */
void rw_flex(rw_ui *ui, int weight);
/* Limits, also for flexible items: what one of them cannot use goes to the others (for the first
 * 16 such items of a container). */
void rw_min_width(rw_ui *ui, int w);
void rw_max_width(rw_ui *ui, int w);
void rw_min_height(rw_ui *ui, int h);
void rw_max_height(rw_ui *ui, int h); /* a container needs to scroll for this */
/* Number of columns to cover in a grid. */
void rw_span(rw_ui *ui, int columns);

/* Position across the direction of the container: vertical in rows, horizontal in columns. */
typedef enum rw_align {
  RW_ALIGN_AUTO = 0, /* rows: center, containers in them as high as the row; columns: start */
  RW_ALIGN_START,
  RW_ALIGN_CENTER,
  RW_ALIGN_END,
  RW_ALIGN_STRETCH
} rw_align;
void rw_align_self(rw_ui *ui, rw_align align);
/* Puts the next item on top of the current container instead of into the flow, where it takes no
 * space: at the start, center or end of either axis, moved by dx, dy. Badges, floating buttons, or
 * with RW_ALIGN_START twice any position. */
void rw_anchor(rw_ui *ui, rw_align h, rw_align v, int dx, int dy);

/* ---- Settings of the current container; right after its begin ---- */
void rw_set_gap(rw_ui *ui, int gap); /* distance between the items */
void rw_set_align(rw_ui *ui, rw_align align);

/* Fixed gap, and a flexible gap that pushes the following items to the far end. */
void rw_space(rw_ui *ui, int size);
void rw_spacer(rw_ui *ui);

/* Width available here; branch on it for responsive layouts. */
int rw_avail_width(rw_ui *ui);

/* Everything until the matching end is dimmed and ignores input. Can be nested. */
void rw_disabled_begin(rw_ui *ui, bool disabled);
void rw_disabled_end(rw_ui *ui);

/* ---- Long content: build only what is visible; inside a scroll region ---- */

/* Rows of the same height, any number of them; each index gets exactly one widget or container:
 *   rw_list list = rw_list_begin(ui, count, 30);
 *   while (rw_list_next(ui, &list)) rw_item(ui, names[list.index], NULL, 0, false);  */
typedef struct rw_list {
  int index;
  /* private */
  int count, row_h, last, top, base, options;
  bool open;
} rw_list;
rw_list rw_list_begin(rw_ui *ui, int count, int row_h);
bool rw_list_next(rw_ui *ui, rw_list *list);

/* Part of a column with any content. Returns false while it is out of sight: skip the content, the
 * space it took last time stays reserved (`estimate` before that). For thousands of parts:
 *   for (int i = 0; i < count; ++i) RW_LAZY(ui, 80) message(ui, &messages[i]);  */
bool rw_lazy_begin(rw_ui *ui, int estimate);
void rw_lazy_end(rw_ui *ui);

/* ---- Identity --------------------------------------------------------------------------------
 * Widgets are identified by their label. "Save##2" shows "Save" but is distinct from "Save", and
 * "Alerts (3)###alerts" keeps its identity while the visible text changes. Repeated labels are
 * told apart by order; when items can be reordered or removed, scope them with rw_push_id. */
void rw_push_id(rw_ui *ui, const char *id);
void rw_push_id_int(rw_ui *ui, int id);
void rw_pop_id(rw_ui *ui);

/* ---- Queries about the last widget ---- */
bool rw_hovered(rw_ui *ui);
bool rw_focused(rw_ui *ui);
bool rw_context_clicked(rw_ui *ui); /* right mouse button; see also RW_CONTEXT_MENU */
rw_rect rw_last_rect(rw_ui *ui);

/* ---- Keyboard ---- */

/* Printable keys are their uppercase ASCII code: 'S', '1', '['. */
typedef enum rw_key {
  RW_KEY_NONE = 0,
  RW_KEY_SPACE = ' ',
  RW_KEY_UP = 256,
  RW_KEY_DOWN,
  RW_KEY_LEFT,
  RW_KEY_RIGHT,
  RW_KEY_PAGE_UP,
  RW_KEY_PAGE_DOWN,
  RW_KEY_HOME,
  RW_KEY_END,
  RW_KEY_ENTER,
  RW_KEY_TAB,
  RW_KEY_BACKSPACE,
  RW_KEY_DELETE,
  RW_KEY_ESCAPE,
  RW_KEY_BACK, /* Android back button */
  RW_KEY_F1,
  RW_KEY_F12 = RW_KEY_F1 + 11
} rw_key;

enum {
  RW_MOD_SHIFT = 1,
  RW_MOD_CTRL = 2, /* Command on Apple platforms */
  RW_MOD_ALT = 4
};

/* True when the key was pressed. Yields to a focused text field and to an open modal. */
bool rw_shortcut(rw_ui *ui, unsigned mods, int key);
/* Escape, or the Android back button. */
bool rw_back_pressed(rw_ui *ui);
/* Moves keyboard focus to the next focusable widget. Call it once, in response to an event. */
void rw_focus_next(rw_ui *ui);
/* The same for any widget, before or after this place; 0 takes the focus away. The id is what
 * rw_last_id returned right after the widget, also in an earlier run of the view:
 *   rw_input(ui, "Name", name, sizeof(name));
 *   rw_id field = rw_last_id(ui);
 *   if (rw_button(ui, "Clear")) { name[0] = '\0'; rw_focus(ui, field); }  */
void rw_focus(rw_ui *ui, rw_id id);
rw_id rw_last_id(const rw_ui *ui);

/* Whether a key is down now, and whether it has just been let go. Like rw_shortcut, they yield to
 * a text field and to a modal. To let something move for as long as a key is down:
 *   if (rw_key_held(ui, 'D')) { x += speed * rw_frame_ms(ui); rw_next_frame(ui); }  */
bool rw_key_held(rw_ui *ui, int key);
bool rw_key_released(rw_ui *ui, int key);
/* RW_MOD_* that are down, also during a click or while the wheel turns. */
unsigned rw_mods(rw_ui *ui);

/* ---- Services ---- */
void rw_toast(rw_ui *ui, rw_tone tone, const char *text);
void rw_toastf(rw_ui *ui, rw_tone tone, const char *fmt, ...) RW_PRINTF(3, 4);
bool rw_copy(rw_ui *ui, const char *text);
/* Clipboard text, or "" if there is none. Valid until the next call. */
const char *rw_paste(rw_ui *ui);
void rw_quit(rw_ui *ui); /* closes the window; the app ends with the one of rw_app */

void rw_set_theme(rw_ui *ui, const rw_theme *theme);
const rw_theme *rw_get_theme(const rw_ui *ui);
/* The font of the window, see font.h. It has to exist for as long as it is used. NULL = the
 * built-in one. */
void rw_set_font(rw_ui *ui, const rw_font *font);
/* The one that is used right now. */
const rw_font *rw_get_font(const rw_ui *ui);
/* Another font for what follows. For a different size or weight of the current one:
 *   RW_FONT_SCOPE(ui, rw_font_variant(rw_get_font(ui), 1.5f, 700, false)) rw_text(ui, "Big");  */
void rw_font_push(rw_ui *ui, const rw_font *font);
void rw_font_pop(rw_ui *ui);
/* User zoom in whole steps, relative to the display scale. Ctrl with +, - and 0 do the same. */
void rw_zoom_by(rw_ui *ui, int steps);
void rw_zoom_reset(rw_ui *ui);

/* Clock for animations, and a request to run the view again after a delay. */
uint64_t rw_time_ms(const rw_ui *ui);
void rw_wake_after(rw_ui *ui, int ms);
/* Runs the view soon. This is the only function that other threads may call: after they have
 * changed something the view shows, which has to be protected by a lock or be atomic. They have to
 * be done with it when rw_app.on_stop returns. */
void rw_wake(rw_ui *ui);

/* ---- Block macros ---- */
#define RWI_CAT2(a, b) a##b
#define RWI_CAT(a, b) RWI_CAT2(a, b)
#define RWI_ONCE RWI_CAT(rwi_once_, __LINE__)
#define RWI_SCOPE(begin, end) for (int RWI_ONCE = ((begin), 1); RWI_ONCE; RWI_ONCE = 0, (void)(end))
#define RWI_SCOPE_IF(begin, end)                                                                   \
  for (bool RWI_ONCE = (begin); RWI_ONCE; RWI_ONCE = false, (void)(end))

#define RW_ROW(ui) RWI_SCOPE(rw_row_begin(ui), rw_row_end(ui))
#define RW_COL(ui) RWI_SCOPE(rw_col_begin(ui), rw_col_end(ui))
#define RW_WRAP(ui) RWI_SCOPE(rw_wrap_begin(ui), rw_wrap_end(ui))
#define RW_GRID(ui, min_cell_w) RWI_SCOPE(rw_grid_begin(ui, min_cell_w), rw_grid_end(ui))
/* `widths` is an array, not a pointer. */
#define RW_COLUMNS(ui, widths)                                                                     \
  RWI_SCOPE(rw_columns_begin(ui, widths, (int)(sizeof(widths) / sizeof((widths)[0]))),             \
            rw_columns_end(ui))
#define RW_SCROLL(ui, id) RWI_SCOPE(rw_scroll_begin(ui, id, 0), rw_scroll_end(ui))
#define RW_LAZY(ui, estimate) RWI_SCOPE_IF(rw_lazy_begin(ui, estimate), rw_lazy_end(ui))
#define RW_DISABLED(ui, when) RWI_SCOPE(rw_disabled_begin(ui, when), rw_disabled_end(ui))
#define RW_FONT_SCOPE(ui, font) RWI_SCOPE(rw_font_push(ui, font), rw_font_pop(ui))
#define RW_CARD(ui) RWI_SCOPE(rw_card_begin(ui), rw_card_end(ui))
#define RW_MODAL(ui, title, open) RWI_SCOPE_IF(rw_modal_begin(ui, title, open), rw_modal_end(ui))
#define RW_MENU(ui, label) RWI_SCOPE_IF(rw_menu_begin(ui, label), rw_menu_end(ui))
#define RW_SUBMENU(ui, label) RWI_SCOPE_IF(rw_submenu_begin(ui, label), rw_submenu_end(ui))
#define RW_MENU_BAR(ui) RWI_SCOPE(rw_menu_bar_begin(ui), rw_menu_bar_end(ui))
#define RW_FORM(ui, id) RWI_SCOPE(rw_form_begin(ui, id), rw_form_end(ui))
#define RW_TABLE_CELL(ui, table) RWI_SCOPE(rw_table_cell_begin(ui, table), rw_table_cell_end(ui))
#define RW_CONTEXT_MENU(ui, id) RWI_SCOPE_IF(rw_context_menu_begin(ui, id), rw_menu_end(ui))
#define RW_TREE(ui, label, open) RWI_SCOPE_IF(rw_tree_begin(ui, label, open), rw_tree_end(ui))

#ifdef __cplusplus
}
#endif

#endif /* RAZORWINGS_UI_H */
