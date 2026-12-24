/* The Wayland shell, shared by its parts:
 *
 *   app.c     connection, window and main loop
 *   buffer.c  shared memory, and which buffer needs which repairs
 *   gpu.c     buffers of a window that the GPU draws
 *   frame.c   title bar and edges where the compositor draws none, and cursors
 *   input.c   pointer, touch and keyboard
 *   text.c    clipboard and input method
 *   wire.c    the protocol
 *
 * Only libxkbcommon is needed, for the keyboard layout, and it is loaded at run time. */
#ifndef RWI_WAYLAND_CLIENT_H
#define RWI_WAYLAND_CLIENT_H

#include "../linux.h"
#include "wire.h"

#include <stdlib.h>
#include <string.h>

/* The title bar is this high, in surface units. */
#define BAR_H 28

/* ---- libxkbcommon ---- */

/* Return type, name without prefix, parameters. */
#define XKB_FUNCTIONS(F)                                                                           \
  F(void *, context_new, (int flags))                                                              \
  F(void, context_unref, (void *context))                                                          \
  F(void *, keymap_new_from_string, (void *context, const char *text, int format, int flags))      \
  F(void, keymap_unref, (void *keymap))                                                            \
  F(int, keymap_key_repeats, (void *keymap, uint32_t code))                                        \
  F(uint32_t, keymap_num_layouts_for_key, (void *keymap, uint32_t code))                           \
  F(int, keymap_key_get_syms_by_level,                                                             \
    (void *keymap, uint32_t code, uint32_t layout, uint32_t level, const uint32_t **symbols))      \
  F(void *, state_new, (void *keymap))                                                             \
  F(void, state_unref, (void *state))                                                              \
  F(int, state_update_mask,                                                                        \
    (void *state, uint32_t depressed, uint32_t latched, uint32_t locked,                           \
     uint32_t layout_depressed, uint32_t layout_latched, uint32_t layout_locked))                  \
  F(int, state_mod_name_is_active, (void *state, const char *name, int type))                      \
  F(uint32_t, state_key_get_one_sym, (void *state, uint32_t code))                                 \
  F(int, state_key_get_utf8, (void *state, uint32_t code, char *text, size_t size))                \
  F(void *, compose_table_new_from_locale, (void *context, const char *locale, int flags))         \
  F(void, compose_table_unref, (void *table))                                                      \
  F(void *, compose_state_new, (void *table, int flags))                                           \
  F(void, compose_state_unref, (void *state))                                                      \
  F(void, compose_state_reset, (void *state))                                                      \
  F(int, compose_state_feed, (void *state, uint32_t symbol))                                       \
  F(int, compose_state_get_status, (void *state))                                                  \
  F(int, compose_state_get_utf8, (void *state, char *text, size_t size))

enum { XKB_KEYMAP_TEXT_V1 = 1, XKB_MODS_EFFECTIVE = 1 << 3 };
enum { COMPOSE_NOTHING, COMPOSE_COMPOSING, COMPOSE_COMPOSED, COMPOSE_CANCELLED };

typedef struct xkb_api {
  void *lib;
#define F(type, name, parameters) type(*name) parameters;
  XKB_FUNCTIONS(F)
#undef F
} xkb_api;

/* ---- State ---- */

#define BUFFERS 3
#define OUTPUTS 8
#define STALE 32
#define MODIFIERS 64

typedef struct buffer {
  uint32_t *pixels; /* NULL: it is in the memory of the GPU */
  size_t size;
  uint32_t pool, id;
  int width, height;
  bool busy;            /* the compositor is reading it */
  rw_rect stale[STALE]; /* what has changed since it was painted */
  int stale_count;
} buffer;

typedef struct output {
  uint32_t name, id;
  int scale;
} output;

#define CURSORS (RW_CURSOR_FORBIDDEN + 3) /* and two for the corners of the frame */

typedef struct offer { /* data of another program */
  uint32_t id;
  int type;   /* index into text_types, or how many there are for none of them */
  bool files; /* there is a list of files as well */
} offer;

/* What is under the pointer. */
typedef enum place { NOWHERE, CONTENT, BAR, EDGES } place;
typedef enum button { NO_BUTTON, CLOSE, MAXIMIZE, MINIMIZE } button;

typedef struct wayland wayland;

/* Sizes without a remark are in surface units, which are as large everywhere. */
typedef struct window {
  rwi_shell shell;
  wayland *x;
  uint32_t surface, xdg_surface, toplevel, decoration, viewport, fractional_scale;
  int width, height;                            /* of the content */
  int floating_w, floating_h;                   /* before the window was maximized */
  int bounds_w, bounds_h;                       /* largest sensible size, 0 = unknown */
  int wanted_w, wanted_h;                       /* asked for by the compositor, 0 = our choice */
  int shown_w, shown_h, shown_scale, shown_bar; /* state of the surface */
  int scale;                                    /* pixels per unit, times 120 */
  bool scale_known;
  bool on_output[OUTPUTS]; /* it can be seen there */
  bool maximized, fullscreen, tiled, activated;
  bool can_maximize, can_minimize, can_menu;
  uint32_t configured; /* serial that has to be acknowledged, 0 = none */
  bool visible;        /* the first configuration has arrived */

  /* Drawing */
  buffer buffers[BUFFERS];
  bool dirty;     /* the picture is newer than the window */
  uint32_t frame; /* callback: the compositor wants a new picture; 0 = it does already */
  uint64_t updated_at;

  /* Frame */
  bool framed; /* we draw it */
  uint32_t bar, bar_subsurface, bar_viewport;
  buffer bar_buffers[2];
  bool bar_dirty;
  button bar_hot, bar_down;
  uint64_t bar_clicked_at;
  uint32_t edges[4], edge_subsurfaces[4], edge_viewports[4];
  buffer edge_buffer;

  buffer icon_buffer;
  rwi_dialog *dialog;
  uint32_t exported; /* while there is one: what gives the window a name for it */
} window;

struct wayland {
  xkb_api xkb;
  rwi_wl wl;
  int wake;     /* see rwi_wake_open */
  window *main; /* the first of the list that begins with its shell */

  /* Globals */
  uint32_t registry, compositor, subcompositor, shm, wm_base, seat, data_manager;
  uint32_t decoration_manager, viewporter, scale_manager, cursor_manager, text_manager;
  uint32_t icon_manager, exporter;
  uint32_t seat_version;
  output outputs[OUTPUTS];
  uint32_t sync; /* callback of the current round trip */

  /* The GPU */
  uint32_t dmabuf, dmabuf_name, dmabuf_version; /* bound only when it is needed */
  uint64_t gpu_device;                          /* that the compositor uses */
  uint64_t modifiers[MODIFIERS];                /* ways to arrange pixels that it knows */
  int modifier_count;
  bool dmabuf_works;

  /* Pointer */
  uint32_t pointer, shape_device, cursor_surface;
  uint32_t enter_serial, press_serial; /* press: also of keys */
  window *pointed;                     /* NULL if it is on none of our windows */
  place over;
  uint32_t over_surface;
  int pointer_x, pointer_y; /* CONTENT: pixels; otherwise units from the corner of the frame */
  int cursor;               /* shape shown, -1 = none yet */
  buffer cursors[CURSORS];
  int axis_source, axis_notches[2]; /* notches times 120 */
  float axis_distance[2];

  /* Touch: one finger */
  uint32_t touch;
  int finger; /* -1 = none on the content */
  window *touched;

  /* Keyboard */
  uint32_t keyboard;
  window *focused; /* NULL = not known, see rwi_focused */
  void *xkb_context, *keymap, *key_state, *compose;
  uint32_t repeat_key;
  int repeat_rate, repeat_delay;
  uint64_t repeat_at;

  /* Clipboard */
  uint32_t data_device, source, data_version;
  char *owned; /* text offered to other programs, NULL if we do not own the selection */
  offer incoming, selection, drag;

  /* What another program drags over a window: the offer `drag` */
  uint32_t drag_serial, drag_action;
  window *drag_over;  /* NULL if it is on none of our windows, or on a frame */
  bool drag_accepted; /* what the other program knows */
  int drag_x, drag_y;

  /* Input method */
  uint32_t text_input;
  bool text_entered;
  window *text_window;   /* like `focused` */
  uint32_t text_session; /* that has been enabled, 0 = none */
  char *preedit, *commit;
  int preedit_cursor, delete_before, delete_after;
  rw_rect text_caret;
  char *surrounding;
  int surrounding_caret, surrounding_anchor;
  bool text_changed_by_method;

  char *exported; /* name of a window for the desktop portal */
};

static inline window *next_window(const window *v) { return (window *)(void *)v->shell.next; }

/* The window that a surface is the content or a part of the frame of, or NULL. */
window *rwi_window_of(const wayland *x, uint32_t surface);
/* The window that gets the keys. */
static inline window *rwi_focused(const wayland *x) { return x->focused ? x->focused : x->main; }

static inline int bar_height(const window *v) { return v->framed && !v->fullscreen ? BAR_H : 0; }

static inline int to_pixels(const window *v, int units) { return (units * v->scale + 60) / 120; }

static inline int fixed_to_pixels(const window *v, int fixed) {
  return (int)((int64_t)fixed * v->scale / (120 * 256));
}

/* Pixels per logical pixel, before rounding to a whole number. */
static inline float ui_scale(const window *v) {
  float env = rwi_scale_from_env();
  return env > 0.0f ? env : (float)v->scale / 120.0f;
}

/* ---- app.c ---- */

uint32_t rwi_bind(wayland *x, uint32_t name, const char *interface, uint32_t version,
                  rwi_wl_type type);
/* Waits until the compositor has answered everything sent so far. */
bool rwi_round_trip(wayland *x);

/* ---- buffer.c ---- */

/* Gives the buffer another size, in pixels. Its content is lost then. */
bool rwi_buffer_resize(wayland *x, buffer *b, int width, int height, bool translucent);
void rwi_buffer_free(wayland *x, buffer *b);
void rwi_buffer_stale(buffer *b, rw_rect r);
/* One that the compositor does not need, preferably of the right size and with little to do. */
buffer *rwi_buffer_find(buffer *buffers, int count, int width, int height);

uint32_t rwi_surface_create(wayland *x);
uint32_t rwi_surface_attach_viewport(wayland *x, uint32_t surface); /* 0 if there are none */
void rwi_surface_attach(wayland *x, uint32_t surface, buffer *b);   /* NULL hides the surface */
void rwi_surface_damage(wayland *x, uint32_t surface, rw_rect r);
void rwi_surface_commit(wayland *x, uint32_t surface);
void rwi_viewport_set_size(wayland *x, uint32_t viewport, int width, int height);

/* ---- gpu.c ---- */

/* Lets the GPU paint the window if it can. True if this has just been decided: that takes a while,
 * and other events have arrived. */
bool rwi_dmabuf_start(window *v);
/* Paints one of the buffers of the window, and tells what has changed. After false the window has
 * to be painted without the GPU. */
bool rwi_dmabuf_paint(window *v, buffer *b, int width, int height, const rw_rect **dirty,
                      int *count);
void rwi_dmabuf_event(wayland *x);

/* ---- frame.c ---- */

void rwi_frame_create(window *v);
/* Both appear together with the next commit of the window. */
void rwi_frame_show_bar(window *v);
void rwi_frame_show_edges(window *v);
button rwi_frame_button_at(const window *v, int px, int py);
/* The left button went down on the title bar, or a finger, and up. */
void rwi_frame_press(window *v, uint32_t serial);
void rwi_frame_release(window *v);
/* Which edges a point on the frame is at, as XDG_TOPLEVEL_RESIZE wants it. */
uint32_t rwi_frame_edges_at(const window *v, int px, int py);
/* Where a point on an edge is, seen from the corner of the frame. */
void rwi_frame_locate(const window *v, uint32_t surface, int *px, int *py);
void rwi_cursor_update(wayland *x);

/* ---- input.c ---- */

void rwi_pointer_event(wayland *x);
void rwi_pointer_leave(wayland *x);
void rwi_touch_event(wayland *x);
void rwi_keyboard_open(wayland *x);
void rwi_keyboard_close(wayland *x);
void rwi_keyboard_event(wayland *x);
void rwi_keyboard_repeat(wayland *x, uint64_t now);

/* ---- text.c ---- */

rw_clipboard rwi_clipboard(wayland *x);
void rwi_data_event(wayland *x);
/* Tells the other program whether what it drags would be taken. */
void rwi_drag_answer(wayland *x);
void rwi_text_event(wayland *x);
/* Tells the input method about the focused text field. */
void rwi_text_update(wayland *x);

#endif /* RWI_WAYLAND_CLIENT_H */
