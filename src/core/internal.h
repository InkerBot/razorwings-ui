/* Private state shared by the core sources. Widgets must not include this. */
#ifndef RWI_INTERNAL_H
#define RWI_INTERNAL_H

#include "../text/fonts.h"

#include <razorwings/drag.h>
#include <razorwings/host.h>
#include <razorwings/motion.h>
#include <razorwings/path.h>
#include <razorwings/surface.h>
#include <razorwings/text.h>
#include <razorwings/widgets.h>

#define RWI_MAX_DEPTH 64 /* nested containers */
#define RWI_MAX_PASSES 8 /* view runs per event; layouts normally settle after one to three */
#define RWI_LAYERS 32    /* 0 = window, then popups and modals by nesting */
#define RWI_LAYER_TOOLTIP 30
#define RWI_LAYER_TOAST 31
#define RWI_DATA_ALIGN 16
#define RWI_MEASURED 256 /* remembered text sizes, power of two */
#define RWI_OPAQUE 256
#define RWI_FRAME_MS 16 /* between the pictures of an animation, if nothing else sets the pace */
#define RWI_FADES 8 /* widgets the pointer has just left */
#define RWI_POPUPS 8
#define RWI_KEYS 288 /* numbers of keys, a multiple of 32 */

/* ---- Recorded output of one pass ---- */

typedef enum rwi_cmd_type {
  RWI_CMD_RECT,
  RWI_CMD_PANEL,
  RWI_CMD_LINE,
  RWI_CMD_TEXT,
  RWI_CMD_ICON,
  RWI_CMD_IMAGE,
  RWI_CMD_CUSTOM,
  RWI_CMD_EFFECT,
  /* CUSTOM commands whose data is known, so that the GPU can do them as well */
  RWI_CMD_IMAGE_PART,
  RWI_CMD_SHAPE,
  RWI_CMD_SURFACE,
  RWI_CMD_SCENE
} rwi_cmd_type;

typedef struct rwi_cmd {
  uint8_t type, layer;
  int radius;
  rw_rect rect; /* LINE: the end points */
  rw_rect clip; /* never larger than what the command can touch: damage tracking relies on it */
  rw_color color, border;
  uint32_t data_len; /* bytes in rw_ui.data */
  /* from here on not hashed */
  uint32_t data;
  uint64_t key; /* EFFECT: hash of everything the result depends on */
} rwi_cmd;

typedef struct rwi_hit {
  rw_rect rect;
  rw_id id;
  unsigned flags;
  int layer;
} rwi_hit;

typedef struct rwi_region { /* where the wheel has an effect */
  rw_rect rect;
  int layer;
  int *state; /* RWI_SCROLL_*, or NULL: it belongs to the widget `id` */
  rw_id id;
} rwi_region;

typedef struct rwi_tab_stop {
  rw_id id;
  unsigned flags;
  int layer;
} rwi_tab_stop;

/* ---- Options; see options.c ---- */

/* What a group remembers (rw_state). Marks count from 1. */
enum {
  RWI_MARK,
  RWI_REVEAL,  /* the mark has to be brought into view... */
  RWI_REACHED, /* ...and the option told about it, as soon as it is built */
  RWI_FRESH,   /* the popup has just opened, or the focus has just come: */
  RWI_CURRENT  /* the last one with RW_CURRENT */
};
enum { RWI_FRESH_POINTER = 1, RWI_FRESH_KEY };

typedef struct rwi_group {
  rw_id id;
  int *state;
  int layer, columns;
  int count;   /* options so far, including rows that have not been built */
  int options; /* that have been built */
  int outer;   /* the group around it, or -1 */
  bool popup, beside, has_current;
} rwi_group;

typedef struct rwi_option {
  rw_id id;
  unsigned flags;
  int group, index;
  bool off, seen;
} rwi_option;

/* ---- Layout ---- */

typedef enum rwi_kind {
  RWI_ROOT,
  RWI_ROW,
  RWI_COL,
  RWI_WRAP,
  RWI_GRID,
  RWI_COLUMNS,
  RWI_SCROLL,
  RWI_LAZY,
  RWI_BOX,
  RWI_POPUP,
  RWI_MODAL,
  RWI_FOLD,
  RWI_FLOAT,
  /* not containers, but numbered like them: */
  RWI_DRAG_SOURCE,
  RWI_DROP_TARGET
} rwi_kind;

typedef enum rwi_flow { RWI_FLOW_COL, RWI_FLOW_ROW, RWI_FLOW_WRAP, RWI_FLOW_GRID } rwi_flow;

/* Measurements a container keeps from the previous pass (rw_state of its id). A pass that ends
 * with different measurements than it started with is repeated. */
enum {
  RWI_FIXED,  /* space taken by items without a share */
  RWI_FLEX,   /* sum of the shares */
  RWI_COUNT,  /* items */
  RWI_STOPS,  /* two bits (rwi_stop) for each flexible item with limits */
  RWI_CROSS,  /* highest item */
  RWI_HEIGHT, /* of the container */
  RWI_WIDTH   /* that the content would like to have */
};

/* Scroll position, end and grip of the bar for each axis, then the size of the content. */
enum { RWI_AXIS_Y, RWI_AXIS_X };
enum { RWI_SCROLL_POS, RWI_SCROLL_MAX, RWI_SCROLL_GRAB, RWI_SCROLL_AXIS };
enum { RWI_CONTENT_H = 2 * RWI_SCROLL_AXIS, RWI_CONTENT_W };

/* What a container changes and has to put back when it closes. */
typedef struct rwi_outside {
  rw_rect clip;
  int layer, opacity, popup_depth, group;
  rw_id last_id;
  rw_rect last_rect;
  bool last_hovered;
} rwi_outside;

/* Modifiers for the next item. */
typedef struct rwi_next {
  int w, h, flex;
  int min_w, max_w, min_h, max_h; /* 0 = no limit */
  int span;
  rw_align align;
  bool anchored;
  rw_align anchor_h, anchor_v;
  int dx, dy;
  int move_x, move_y;
} rwi_next;

/* A flexible item that reached one of its limits. */
typedef enum rwi_stop { RWI_STOP_NONE, RWI_STOP_MIN, RWI_STOP_MAX } rwi_stop;

/* Where an item goes, and what its container needs to know about it. */
typedef struct rwi_slot {
  rw_rect r;
  int weight;               /* its share, or 0 and then... */
  int fixed;                /* ...what it takes along the container */
  int lo, hi;               /* limits of a share, 0 = none */
  int natural_w, natural_h; /* before stretching or shrinking; 0 = takes what it gets */
  int span;
  bool limited, anchored;
  rwi_stop stop;
} rwi_slot;

typedef struct rwi_box {
  rwi_kind kind;
  rwi_flow flow;
  rw_id id;
  int *prev;
  rw_rect outer;
  int pad_h, pad_v, pad_b;
  int x, y, w, h; /* content area; h is valid if `definite` */
  bool definite;  /* children can take a share of h */
  bool fixed_h;   /* outer.h does not depend on the content */
  bool detached;  /* overlay: takes no space in the parent */
  bool fit;       /* outer.w follows the content */
  bool own_w;     /* a width was asked for */
  int min_w, max_w, min_h;
  rwi_slot slot; /* in the parent */

  int gap;
  rw_align align;
  int cx, cy; /* cursor */
  int bottom; /* lowest edge of the content so far */
  int count;
  int fixed, flex, cross, line_h, natural_w; /* sums and maxima over the items so far */
  int weights;                               /* like flex, but including items stopped by a limit */
  int limited; /* flexible items with limits; (weight, lo, hi) of each is in rw_ui.tracks */
  int last_weight;
  bool placed;  /* there is an item, namely: */
  rw_rect item; /* the last one */
  int tracks;   /* start of this container's part of rw_ui.tracks */

  /* RWI_FLOW_GRID */
  int cols, col, row;
  bool resolved;
  int *row_h; /* height of the current row in the previous pass */

  /* RWI_SCROLL */
  int *scroll; /* RWI_SCROLL_* */
  rw_rect view;
  int sticky; /* height at the top that is always covered */
  bool fit_content, follow_end;
  bool guessed; /* some of the content is shown for the first time: rw_lazy_begin */
  int shift;    /* how much higher than expected it is, above the visible area */

  int estimate; /* RWI_LAZY: height assumed so far, 0 if it had been measured */
  float level;  /* RWI_FOLD: how far it is open */

  rwi_outside outside;
  int saved_ids;
} rwi_box;

/* ---- Input ---- */

typedef enum rwi_event_type {
  RWI_EV_MOVE,
  RWI_EV_DOWN,
  RWI_EV_UP,
  RWI_EV_CONTEXT,
  RWI_EV_CANCEL,
  RWI_EV_LEAVE,
  RWI_EV_SCROLL,
  RWI_EV_KEY,
  RWI_EV_KEY_STATE,
  RWI_EV_KEYS_UP,
  RWI_EV_MODS,
  RWI_EV_TEXT,
  RWI_EV_COMPOSE,
  RWI_EV_ERASE,
  RWI_EV_SELECT,
  RWI_EV_DRAG_OVER,
  RWI_EV_DRAG_LEAVE,
  RWI_EV_DRAG_DROP,
  RWI_EV_CLOSE,
  RWI_EV_FILES
} rwi_event_type;

typedef struct rwi_event {
  rwi_event_type type;
  /* Logical position; SCROLL: distance; COMPOSE: cursor; ERASE: before, after; SELECT: anchor,
   * caret */
  int x, y;
  int key;        /* DOWN: is it a finger; DRAG: type */
  bool down;      /* KEY_STATE */
  uint8_t button; /* DOWN, UP: rw_mouse_button */
  unsigned mods;
  char text[32];
  char *long_text; /* COMPOSE, DRAG_DROP, FILES: owned */
  size_t size;     /* DRAG_DROP, FILES: of that */
} rwi_event;

/* What the current event means to the view. Valid during the first pass after the event. */
typedef struct rwi_pulse {
  rw_id pressed, clicked, let_go, context, dropped, files;
  bool close; /* the window */
  bool by_key;
  int key;
  unsigned mods; /* with `key` */
  bool key_taken;
  uint32_t released[RWI_KEYS / 32]; /* one bit per key */
  rw_id wheel;                      /* the widget it is for */
  int wheel_x, wheel_y;
  char text[32];
  int erase_before, erase_after;
  bool select;
  int select_anchor, select_caret;
} rwi_pulse;

/* A dialog that stands for another window, while its view runs; see window.c. */
typedef struct rwi_inner {
  bool on, closing, asked, quit; /* asked: by the view, whether it is closing */
} rwi_inner;

typedef struct rwi_files {
  bool possible, open, requested; /* requested: the host has not seen it yet */
  rw_id id;
  rw_file_opts opts; /* strings are owned */
  char *data;        /* names that end with 0 each */
  size_t size;
} rwi_files;

/* In front of the data of an EFFECT command, a CUSTOM one and those like it, whose address is a
 * multiple of RWI_DATA_ALIGN. */
typedef struct rwi_custom {
  union {
    rw_paint_fn paint;
    const rw_effect *effect;
  } what;
  size_t size;
} rwi_custom;

typedef struct rwi_image_part {
  rw_image image;
  rw_rect src;
  rw_color tint;
} rwi_image_part;

/* Followed by the points and the parts of the path. */
typedef struct rwi_drawn_path {
  rw_brush brush;
  rw_pen pen; /* no width: filled */
  int point_count, part_count;
  bool crisp, even_odd;
} rwi_drawn_path;

/* Pixels of a surface that have a version of their own, in each direction. No other block of any
 * surface has the same version, except where nothing has changed. */
#define RWI_BLOCK 64
static inline int rwi_blocks(int pixels) { return (pixels + RWI_BLOCK - 1) / RWI_BLOCK; }

/* Part of a surface, as large as the clip of the command. The surface and not its pixels, which can
 * move until it is painted. */
typedef struct rwi_tile {
  const rw_surface *surface;
  uint64_t version, opacity; /* 0..255 */
} rwi_tile;

/* What an effect has made of the picture below it. */
typedef struct rwi_result {
  uint64_t key;
  rw_rect rect; /* physical */
  uint32_t *pixels;
} rwi_result;

/* effect.c is only reached through this table, which only rw_draw_effect refers to: the linker
 * leaves all of it out of apps that have no effects. */
typedef struct rwi_effects {
  /* A command, by its place in `order`. */
  void (*paint)(rw_ui *ui, const rw_canvas *cv, int index);
  /* The same without painting it; valid until the next call. */
  const rwi_result *(*result)(rw_ui *ui, int index);
  void (*sweep)(rw_ui *ui);                                 /* the picture has changed */
  void (*free)(rw_ui *ui);
} rwi_effects;
extern const rwi_effects rwi_effect_functions;

/* The data of a SCENE command. */
typedef struct rwi_scene {
  struct rw_gl *gl;
  rw_ui *ui;
  uint64_t version;
  uint64_t opacity; /* 0..255 */
} rwi_scene;

/* ---- Motion ---- */

typedef struct rwi_fade {
  rw_id id;
  float from; /* how far it had been highlighted when the pointer left */
  uint64_t since;
} rwi_fade;

/* Where something can be picked up or put down. */
typedef struct rwi_spot {
  rw_rect rect, seen;
  rw_id id, type;
  int layer;
} rwi_spot;

typedef struct rwi_drag {
  rw_id source; /* what is being dragged, 0 = nothing */
  rw_id type;
  rw_id over;         /* target below the pointer */
  rw_rect rect;       /* of the source, when it was picked up */
  int grab_x, grab_y; /* the pointer in it */
  char *data;
  size_t size;
  bool wants_data; /* the source has to provide it in the next pass */
  bool resting;    /* picked up by a finger that has not moved yet */
  bool drawn;      /* in this pass */
} rwi_drag;

/* ---- Tables ---- */

typedef struct rwi_state {
  struct rwi_state *next;
  rw_id id;
  uint32_t used; /* rw_ui.generation of the last use */
  int v[RW_STATE_INTS];
  void *data; /* rw_state_data; v starts with its size then */
} rwi_state;

typedef struct rwi_seen {
  rw_id id;
  uint32_t pass;
  int count;
} rwi_seen;

typedef struct rwi_measured {
  uint64_t key;
  rw_size size;
} rwi_measured;

#define RWI_ARRAY(type)                                                                            \
  struct {                                                                                         \
    type *at;                                                                                      \
    int count, cap;                                                                                \
  }

struct rw_ui {
  /* Viewport */
  int px_w, px_h;
  int auto_scale, zoom, scale;
  int inset_l, inset_t, inset_r, inset_b; /* physical */
  int w, h;                               /* logical */

  /* Configuration */
  rw_theme theme;
  const rw_font *font;              /* the current one, never NULL */
  rw_font *own_font;                /* the built-in one, if it is needed */
  RWI_ARRAY(const rw_font *) fonts; /* to go back to */
  rw_clipboard clipboard;
  char *clip_text;
  void (*wake)(void *ctx);
  void *wake_ctx;

  /* Input */
  RWI_ARRAY(rwi_event) events;
  rwi_pulse in;
  int mx, my;
  bool has_pointer, down, touch, dragging;
  bool pointer_rests; /* the keyboard is used: what is below the pointer does not count */
  bool strayed;   /* too far from where it was pressed for a click */
  uint8_t button; /* the one that is or was down */
  int press_x, press_y;
  rw_id hot, active;
  unsigned active_flags;
  int *drag_scroll; /* axis of a region that follows the pointer while `dragging` */
  int drag_axis, drag_from;
  int drag_last; /* pointer along the axis, and when it was there */
  uint64_t drag_at;
  float drag_speed;
  int *glide; /* axis of a region that keeps scrolling after a finger has let go */
  float glide_speed, glide_rest, edge_rest[2];
  uint64_t glided_at;
  float wheel_rest[2]; /* by axis: logical pixels not yet scrolled */
  int scroll_rest[2];  /* physical pixels not yet worth a logical one */
  bool drop_text;      /* the last key was used up, so the character it types must not be */
  uint64_t hot_since, down_at;
  rw_id down_id;
  int click_count;
  uint32_t held[RWI_KEYS / 32]; /* keys, one bit each */
  unsigned mods, pushed_mods;   /* pushed: by the last event in the queue */
  bool watches_keys;            /* the view wants to know what is held */

  /* Focus */
  rw_id focus;
  unsigned focus_flags;
  bool focus_ring, focus_reveal, focus_next;
  rw_id focus_wanted; /* gets the focus when it is seen */
  rw_id form;         /* that is being built, or 0; see form.c */
  const char *next_error; /* of the next field, or NULL */
  rw_cursor cursor;
  rw_rect caret; /* logical pixels */

  /* Input methods; see ime.c */
  uint32_t text_session, text_sessions; /* the current one or 0, and how many there have been */
  char *composition;                    /* NULL if there is none */
  int composition_cursor;
  RWI_ARRAY(char) around; /* text around the cursor, NUL-terminated */
  int around_caret, around_anchor;

  /* Persistent widget state: hash table with chains, `cap` is a power of two */
  RWI_ARRAY(rwi_state *) states;
  uint32_t generation; /* counts updates that ran the view */

  /* Time */
  uint64_t now, wake_at; /* wake_at 0 = never */
  int frame_gap;         /* milliseconds between the pictures of an animation */
  uint64_t ran_at;       /* when the view was run last */
  int frame_ms;          /* see rw_frame_ms */
  bool animating;        /* it should run again for the next picture */

  /* Animations; see motion.c */
  bool still; /* there are none */
  rwi_fade fades[RWI_FADES];
  float hot_from; /* like rwi_fade.from, for `hot` */

  /* Drag and drop; see drag.c */
  rwi_drag drag;
  rwi_spot press_source; /* below the pointer when it went down */

  /* Overlays */
  rw_id popups[RWI_POPUPS]; /* each one opened from the one before */
  int popup_count;
  int floor; /* layer of the topmost modal: everything below is inert */
  char toast[192];
  rw_tone toast_tone;
  uint64_t toast_until;

  bool built, invalid, ran, quit;

  /* The window, and others; see window.c */
  char *title; /* NULL = never said */
  const rw_image *icon;
  bool fullscreen, fullscreen_wanted;
  bool close_asked; /* the view decides about it */
  bool blocked;     /* a modal window is open */
  bool has_windows; /* the shell can open more */
  uint32_t handled; /* events that the view has run for */
  uint32_t window_number;
  RWI_ARRAY(struct rwi_window) windows;
  rwi_inner inner;
  rwi_files files;

  /* Painting; see paint.c */
  uint64_t *cells, *shown; /* hashes of the picture, and of what has been painted */
  int cell_cols, cell_rows;
  uint64_t picture; /* hash over all cells */
  bool resized;     /* since the last update */
  bool shown_valid;
  const void *target; /* what the last picture has been painted into */
  int target_stride;
  rw_pixel_format target_format;
  RWI_ARRAY(rw_rect) dirty;
  RWI_ARRAY(int) order; /* commands by layer */

  /* Effects; see effect.c */
  const rwi_effects *effects; /* NULL if there has never been one */
  RWI_ARRAY(rwi_result) results;
  bool gpu_wanted;
  struct rwi_gpu *gpu;

  void *gl_display; /* that OpenGL scenes have to use, or NULL; see src/gpu/display.h */

  /* Current pass */
  uint32_t pass;
  bool again;
  bool late; /* the layout should have settled by now: avoid going back and forth */
  bool focus_seen, active_seen;
  int popups_seen;
  int popup_depth; /* how many popups what is being built is in */
  int next_floor, focus_layer;
  int layer;
  int opacity; /* RWI_OPAQUE = not translucent */
  bool inert;  /* ignores the pointer and the keyboard */
  bool disabled;
  uint64_t disabled_stack; /* one bit per rw_disabled_begin */
  rw_rect clip;
  rwi_next next;
  rw_id last_id;
  rw_rect last_rect;
  bool last_hovered;
  rwi_box boxes[RWI_MAX_DEPTH];
  int depth;
  RWI_ARRAY(rwi_cmd) cmds;
  RWI_ARRAY(char) data;
  RWI_ARRAY(rwi_hit) hits;
  RWI_ARRAY(rwi_region) regions;
  RWI_ARRAY(rwi_tab_stop) tab_stops;
  RWI_ARRAY(rwi_group) groups;
  RWI_ARRAY(rwi_option) options;
  int group; /* the one that is being built, or -1 */
  RWI_ARRAY(rw_id) ids;
  RWI_ARRAY(rw_rect) clips;
  RWI_ARRAY(int) opacities;
  RWI_ARRAY(rwi_spot) sources;
  RWI_ARRAY(rwi_spot) targets;
  RWI_ARRAY(int) tracks;
  RWI_ARRAY(rwi_seen) seen; /* hash table, cap is a power of two */

  /* While a text is laid out; see text_layout.c */
  RWI_ARRAY(rw_text_row) fresh;
  RWI_ARRAY(rw_text_span) spans;

  rwi_measured measured[RWI_MEASURED];
};

/* ---- Utilities ---- */

void *rwi_alloc(size_t size); /* zeroed */
/* Makes room for `extra` more elements. Both abort when out of memory. */
void *rwi_grow(void *at, int count, int *cap, int extra, size_t elem);
#define RWI_RESERVE(arr, extra)                                                                    \
  ((arr).count + (extra) <= (arr).cap                                                              \
       ? (void)0                                                                                   \
       : (void)((arr).at = rwi_grow((arr).at, (arr).count, &(arr).cap, extra, sizeof(*(arr).at))))
#define RWI_PUSH(arr) (RWI_RESERVE(arr, 1), &(arr).at[(arr).count++])

static inline int rwi_min(int a, int b) { return a < b ? a : b; }
static inline int rwi_max(int a, int b) { return a > b ? a : b; }
static inline int rwi_clamp(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

/* Reports a programming error in the view; aborts in debug builds. */
void rwi_misuse(const char *what);

/* ---- state.c ---- */
rw_id rwi_hash(rw_id seed, const void *bytes, size_t len);
uint64_t rwi_hash64(uint64_t seed, const void *bytes, size_t len); /* faster on long input */
rw_id rwi_scope(const rw_ui *ui);
rw_id rwi_unique(rw_ui *ui, rw_id id); /* tells repeated ids apart by order */
/* What a container remembers about itself, apart from what its caller keeps under the same id. */
int *rwi_box_state(rw_ui *ui, rw_id id);
/* Like rw_state_data, but the block is allocated and grown by the caller. NULL at first. */
void **rwi_state_block(rw_ui *ui, rw_id id);
void rwi_remember(rw_ui *ui, int *slot, int value);
void rwi_drop_stale_states(rw_ui *ui);
void rwi_free_states(rw_ui *ui);

/* ---- window.c ---- */

/* Is the event of no interest because the window has to wait for another one? */
bool rwi_is_blocked(const rw_ui *ui, const rwi_event *e);
bool rwi_files_chosen(rw_ui *ui, rwi_event *e);
/* Forgets windows that the view does not want any more. */
void rwi_windows_sweep(rw_ui *ui);
void rwi_windows_free(rw_ui *ui);

/* ---- input.c ---- */
rwi_event *rwi_push_event(rw_ui *ui, rwi_event_type type, int x, int y);
bool rwi_interpret(rw_ui *ui, rwi_event *e); /* false: cannot affect the view */
bool rwi_key_fallback(rw_ui *ui, int key, unsigned mods);
void rwi_set_focus(rw_ui *ui, rw_id id, unsigned flags, bool by_key);
bool rwi_set_hot(rw_ui *ui, rw_id id);
bool rwi_update_hot(rw_ui *ui); /* true if the pointer is over something else now */
int rwi_layer_at(const rw_ui *ui, int x, int y);
/* Scrolling without events: after a finger has let go, and near an edge while dragging. */
bool rwi_glides(const rw_ui *ui);
void rwi_glide(rw_ui *ui);

/* ---- interact.c ---- */
/* Makes the widget reachable with Tab. True if it has just been reached that way. */
bool rwi_focus_stop(rw_ui *ui, rw_id id, unsigned flags, rw_interaction *it);

/* ---- options.c ---- */
void rwi_group_begin(rw_ui *ui, rw_id id, int columns, bool popup, bool beside);
void rwi_group_end(rw_ui *ui);
void rwi_option_add(rw_ui *ui, rw_id id, rw_rect r, unsigned flags, rw_interaction *it);
int rwi_options_so_far(rw_ui *ui); /* in the current group */
void rwi_options_skip_to(rw_ui *ui, int count);
int rwi_row_to_reveal(rw_ui *ui, int count);
bool rwi_options_key(rw_ui *ui, int key, unsigned mods); /* true if it was for them */
void rwi_option_pressed(rw_ui *ui, rw_id id);
void rwi_option_hot(rw_ui *ui, rw_id id);
void rwi_options_fresh(rw_ui *ui, rw_id popup); /* called when it opens */

/* ---- motion.c ---- */
void rwi_hot_changes(rw_ui *ui, rw_id next); /* called just before */

/* ---- drag.c ---- */
void rwi_drag_press(rw_ui *ui); /* remembers what could be picked up */
void rwi_drag_begin(rw_ui *ui, bool resting);
bool rwi_drag_update(rw_ui *ui); /* true if it is over another target now */
void rwi_drag_end(rw_ui *ui, bool drop);
static inline bool rwi_drags(const rw_ui *ui) { return ui->drag.source > 1u; } /* our own things */
bool rwi_drag_outside(rw_ui *ui, const rwi_event *e);
void rwi_drag_draw(rw_ui *ui);

/* ---- ime.c ---- */
bool rwi_compose(rw_ui *ui, rwi_event *e); /* takes the text; true if the composition changed */
bool rwi_drop_composition(rw_ui *ui);
void rwi_new_text_session(rw_ui *ui); /* input methods have to start over */

/* ---- layout.c ---- */
void rwi_root_begin(rw_ui *ui);
void rwi_root_end(rw_ui *ui);
rwi_box *rwi_current(rw_ui *ui);
rw_box_opts rwi_plain(const rw_ui *ui); /* no padding, default gap */
/* Id for a new container in the current one. */
rw_id rwi_box_id(rw_ui *ui, rwi_kind kind);
rwi_box *rwi_open_id(rw_ui *ui, rwi_kind kind, rwi_flow flow, rw_id id, rw_box_opts opts);
rwi_box *rwi_open(rw_ui *ui, rwi_kind kind, rwi_flow flow, rw_box_opts opts);
/* Reserves the space of a container of known height without opening it. */
void rwi_skip(rw_ui *ui, int h);
rwi_outside rwi_save_outside(const rw_ui *ui);
void rwi_restore_outside(rw_ui *ui, const rwi_outside *o);
/* Overlay container one layer up, not clipped by its surroundings. `outside` is what to return to,
 * saved before anything was drawn for the overlay. */
rwi_box *rwi_open_detached(rw_ui *ui, rwi_kind kind, rw_id id, rw_rect r, rw_box_opts opts,
                           const rwi_outside *outside);
/* Column at any place on the given layer; closed with RWI_FLOAT. */
void rwi_open_float(rw_ui *ui, int layer, rw_id id, int x, int y, int w);
void rwi_close(rw_ui *ui, rwi_kind kind);

/* ---- draw.c ---- */
/* Part of a line of text: the bytes from `from` to `to`, whose color is the same, in the context of
 * those from `start` to `end`, which decides about their shapes. */
typedef struct rwi_run {
  const rw_font *font;
  int start, end, from, to;
  int x, w; /* of the context, in 1/64 */
  rwi_direction direction;
} rwi_run;
void rwi_draw_run(rw_ui *ui, int x, int y, rw_color color, const char *text, const rwi_run *run);

/* What the data of a RWI_CMD_TEXT begins with; the text follows. */
typedef struct rwi_text_cmd {
  const rw_font *font;
  int x; /* 1/64, from rect.x */
  int from, to;
  int direction;
} rwi_text_cmd;

/* ---- overlay.c ---- */
void rwi_toast_draw(rw_ui *ui);

/* ---- draw.c ---- */
/* For the types that are like RWI_CMD_CUSTOM. */
void rwi_draw_custom(rw_ui *ui, rwi_cmd_type type, rw_rect r, rw_paint_fn paint, const void *data,
                     size_t size);

/* ---- paint.c ---- */
/* Takes note of the recorded commands. Returns whether the picture differs from the last one. */
bool rwi_picture_changed(rw_ui *ui);
/* Logical to physical pixels, inside the window. */
rw_rect rwi_physical(const rw_ui *ui, rw_rect r);
/* Paints the background and the first `count` commands of `order` into the clip of the canvas. */
void rwi_paint_commands(rw_ui *ui, rw_canvas cv, int count);
/* One that is not an effect. The clip of the canvas is that of the command. */
void rwi_paint_command(const rw_ui *ui, rw_canvas cv, const rwi_cmd *c);
/* For a picture that is kept somewhere else than in memory, at `target`: what is to be painted
 * there, and that it has been. */
int rwi_damage(rw_ui *ui, const void *target, const rw_rect **dirty);
void rwi_painted(rw_ui *ui, rw_rect r);

/* ---- canvas.c ---- */
/* The straight pieces of a line, as many as there are steps across. */
typedef struct rwi_line_walk {
  bool steep;
  int from, side, along, across, n, d, thickness;
  int i, first, at;
} rwi_line_walk;
rwi_line_walk rwi_line_begin(int x0, int y0, int x1, int y1, int thickness);
bool rwi_line_next(rwi_line_walk *w, rw_rect *piece);

/* ---- path.c, fill.c ---- */
/* The shape of a stroke, to be freed. */
void rwi_stroke_outline(const rw_path *p, rw_pen pen, rw_path *out);
/* How much of the pixels in `clip` is inside, 0..255, in up to RWI_BAND rows at a time from the
 * top. `done` gets `clip.w` bytes for each row; rows without anything are left out. */
#define RWI_BAND 8
typedef void (*rwi_band_fn)(void *ctx, int y, int rows, const uint8_t *cover);
void rwi_path_cover(const rw_path *p, int scale, rw_rect clip, rwi_band_fn done, void *ctx);

/* ---- draw.c ---- */
/* The path of a shape, which is part of the data. */
rw_path rwi_shape_path(const rwi_drawn_path *s);

#endif /* RWI_INTERNAL_H */
