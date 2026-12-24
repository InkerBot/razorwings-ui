/* RazorWings-UI: building your own components.
 *
 * A component is a function that takes an identity, reserves space, asks how the user interacts
 * with that space, and draws. The widgets in src/widgets use nothing but this header.
 *
 *   bool star(rw_ui *ui, const char *label, bool *on) {
 *     rw_id id = rw_make_id(ui, label);
 *     rw_rect r = rw_layout(ui, 24, 24);
 *     rw_interaction it = rw_interact(ui, id, r, RW_FOCUSABLE);
 *     if (it.clicked) *on = !*on;
 *     rw_draw_panel(ui, r, 4, *on ? gold : gray, it.hovered ? white : 0);
 *     return it.clicked;
 *   }  */
#ifndef RAZORWINGS_COMPONENT_H
#define RAZORWINGS_COMPONENT_H

#include <razorwings/path.h>
#include <razorwings/ui.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- Identity and state ---- */
rw_id rw_make_id(rw_ui *ui, const char *label);
rw_id rw_child_id(rw_id parent, const char *name);
/* Length of the visible part of a label, without its "##" suffix. */
size_t rw_label_len(const char *label);

/* Small persistent storage per id, zeroed on first use. Forgotten when unused for long. */
#define RW_STATE_INTS 8
int *rw_state(rw_ui *ui, rw_id id);
/* The same with any size, aligned for any type and apart from the one above. The pointer stays
 * valid until the view returns. Another size than last time starts again with zeros. Nobody is told
 * when it is forgotten, so do not keep the only pointer to something there. */
void *rw_state_data(rw_ui *ui, rw_id id, size_t size);

/* ---- Layout ---- */
/* Reserves space in the current container. RW_FILL takes the available width, or as the height of
 * an item in a row, the height of that row. */
rw_rect rw_layout(rw_ui *ui, int w, int h);
/* Width rw_layout would return for `w`; use it when the height depends on the width. */
int rw_layout_width(rw_ui *ui, int w);

/* The last widget or container in the current container, or at its beginning that container. */
rw_rect rw_item_rect(const rw_ui *ui);

/* True in a row, where separators and the like should stand upright. */
bool rw_in_row(const rw_ui *ui);
/* True if the item before took a share of the space (rw_flex) instead of a size of its own. */
bool rw_after_flex(const rw_ui *ui);
/* Physical pixels in a logical one, in each direction. */
int rw_get_scale(const rw_ui *ui);
/* False if nothing within `r` can be seen: the drawing can be skipped, but not rw_interact. */
bool rw_visible(const rw_ui *ui, rw_rect r);

/* The height of a line of text in the current font, the distance between two lines, and the height
 * of buttons and fields that goes with it. */
int rw_get_text_h(const rw_ui *ui);
int rw_get_line_h(const rw_ui *ui);
int rw_get_control_h(const rw_ui *ui);

/* Size of text in the current font, wrapped to `max_w` unless that is 0. Remembers the results for
 * long texts, so that they cost little when the view runs again. */
typedef struct rw_size {
  int w, h;
} rw_size;
rw_size rw_measure_text(rw_ui *ui, const char *text, size_t len, int max_w);

/* Column with padding that is as high as its content. Returns the whole box, so that you can draw
 * a background and call rw_interact right away; the content then goes on top. */
typedef struct rw_box_opts {
  int pad_l, pad_t, pad_r, pad_b;
  int gap;
} rw_box_opts;
rw_rect rw_box_begin(rw_ui *ui, rw_box_opts opts);
void rw_box_end(rw_ui *ui);

/* ---- Interaction ---- */
enum {
  RW_FOCUSABLE = 1,    /* reachable with Tab, activated with Enter and Space */
  RW_DRAGGABLE = 2,    /* dragging belongs to this widget and does not scroll */
  RW_TEXT_INPUT = 4,   /* receives typed text while focused; also with it: */
  RW_TEXT_LINES = 8,   /* there can be several lines */
  RW_TEXT_SECRET = 16, /* a password, which input methods must not see */
  RW_WHEEL = 32,       /* turning the wheel belongs to this widget and does not scroll */
  /* Reacts to all mouse buttons: look at `button`. A click with the right one is a context click as
   * well. */
  RW_ANY_BUTTON = 64,
  /* Tab, Enter, Space and what is a shortcut elsewhere are keys like any other while focused. Ctrl
   * and Tab still move the focus on. What a key types is not lost when the key is taken. */
  RW_ALL_KEYS = 128,
  /* One of several that the arrow keys go through, see rw_options_begin; also with it: */
  RW_OPTION = 256,
  RW_CURRENT = 512, /* what is chosen so far, where the arrow keys start */
  RW_OPENS = 1024   /* leads to a popup next to it: the right arrow key clicks as well */
};

typedef enum rw_mouse_button {
  RW_BUTTON_LEFT = 0, /* or a finger */
  RW_BUTTON_RIGHT,
  RW_BUTTON_MIDDLE
} rw_mouse_button;

#define RW_WHEEL_NOTCH 48 /* distance for one step of a wheel; touchpads give smaller ones */

typedef struct rw_interaction {
  bool hovered;
  bool pressed; /* went down in this pass */
  bool held;
  bool clicked;
  bool released; /* let go, wherever the pointer is; not if scrolling took over */
  bool focused;
  bool focus_ring; /* focused by keyboard: make it visible */
  bool by_key;     /* `clicked` came from the keyboard */
  bool marked;     /* with RW_OPTION: Enter would click it */
  bool reached;    /* the arrow keys have just come here */
  int click_count; /* with `pressed`: 2 for a double click */
  bool moved;      /* while held and with `clicked`: too far for a mere click */
  rw_mouse_button button;
  int wheel_x, wheel_y; /* with RW_WHEEL: pixels, positive to the right and towards the end */
  int mouse_x, mouse_y; /* can be outside: while held, or when the layout has just changed */
} rw_interaction;
rw_interaction rw_interact(rw_ui *ui, rw_id id, rw_rect r, unsigned flags);

/* Options. All widgets with RW_OPTION between these two are a single stop for Tab; from there the
 * arrow keys, Home, End, Page Up and Page Down go from one to the other, and Enter and Space click.
 * They can be rows of a rw_list, one in each: those out of sight are reached as well. `columns` is
 * 1 for a list, more if there are that many side by side, or RW_SIDEWAYS for a single row.
 *   rw_options_begin(ui, id, 1);
 *   for (int i = 0; i < count; ++i) {
 *     rw_rect r = rw_layout(ui, RW_FILL, 24);
 *     rw_interaction it = rw_interact(ui, rw_make_id(ui, names[i]), r,
 *                                     RW_OPTION | (i == chosen ? RW_CURRENT : 0));
 *     if (it.clicked) chosen = i;
 *     ...
 *   }
 *   rw_options_end(ui);
 * In a popup this is not needed. The options there get these keys from the focus of whatever opened
 * it, even from a text field as far as it does not need them itself. */
#define RW_SIDEWAYS (-1)
rw_interaction rw_options_begin(rw_ui *ui, rw_id id, int columns);
void rw_options_end(rw_ui *ui);
/* The marked one, counted from 0, or -1; `id` can also be that of a popup. */
int rw_options_marked(rw_ui *ui, rw_id id);
void rw_options_mark(rw_ui *ui, rw_id id, int index);

bool rw_has_focus(const rw_ui *ui, rw_id id);
/* How long the pointer has been on the last widget, -1 if it is not. */
int rw_hover_ms(const rw_ui *ui);
/* Consumes a key press, or typed text (UTF-8, "" if none). Check for focus first. */
bool rw_take_key(rw_ui *ui, unsigned mods, int key);
const char *rw_take_text(rw_ui *ui);
/* For components that pass all keys on: the one that was pressed or repeated, except for the back
 * button, and one that has been let go. RW_KEY_NONE if there is none; there can be several of the
 * latter. */
int rw_take_any_key(rw_ui *ui, unsigned *mods);
int rw_take_released_key(rw_ui *ui);
void rw_mouse_pos(const rw_ui *ui, int *x, int *y);
/* Scrolls the enclosing scroll region so that `r` is visible. */
void rw_reveal(rw_ui *ui, rw_rect r);
/* At the beginning of a scroll region: space for something that always stays at its top, such as
 * the titles of a table. Clip what follows, so that it does not get there. */
rw_rect rw_sticky(rw_ui *ui, int height);
/* Runs the view once more before painting. Call it after changing state that was already used. */
void rw_again(rw_ui *ui);

typedef enum rw_cursor {
  RW_CURSOR_ARROW = 0,
  RW_CURSOR_HAND,
  RW_CURSOR_TEXT,
  RW_CURSOR_RESIZE_H, /* left and right */
  RW_CURSOR_RESIZE_V,
  RW_CURSOR_GRAB, /* this can be moved */
  RW_CURSOR_GRABBING,
  RW_CURSOR_FORBIDDEN
} rw_cursor;
void rw_set_cursor(rw_ui *ui, rw_cursor cursor);

/* For fields: what is wrong with this one and should be shown now, or NULL. See rw_check. */
const char *rw_take_error(rw_ui *ui, rw_id field);

/* ---- Input methods: for components that edit text themselves ---- */

/* Where typed text will appear: candidates are shown next to it. */
void rw_set_caret(rw_ui *ui, rw_rect caret);
/* Text that is still being composed, such as the letters of pinyin, or "". Show it at the text
 * cursor, underlined, but do not store it: the result arrives as typed text. `*cursor` becomes the
 * byte offset of the cursor in it, or -1 if it is hidden. */
const char *rw_get_composition(const rw_ui *ui, int *cursor);
/* Optional: lets input methods know the text and the selection, as byte offsets... */
void rw_set_surrounding(rw_ui *ui, const char *text, size_t len, int caret, int anchor);
/* ...and correct it. True if they want to have that many bytes around the selection deleted. */
bool rw_take_erase(rw_ui *ui, int *before, int *after);
/* True if they want to select something else: byte offsets from the current text cursor. */
bool rw_take_select(rw_ui *ui, int *anchor, int *caret);

/* ---- Above everything else ---- */

/* Column at any place in the window, which takes no space in the current container. It is as wide
 * as its content unless you call rw_width before, and has no background. Returns its rectangle. */
rw_rect rw_float_begin(rw_ui *ui, rw_id id, int x, int y);
void rw_float_end(rw_ui *ui);

/* Popups. One that is opened from inside another one stays on top of it, otherwise it takes the
 * place of all that are open. */
void rw_popup_open(rw_ui *ui, rw_id id); /* 0: only closes what has been opened from here */
/* Closes the one that is being built, or outside of popups all of them... */
void rw_popup_close(rw_ui *ui);
/* ...or this one, if it is open. What was opened from it closes as well. */
void rw_popup_close_id(rw_ui *ui, rw_id id);
bool rw_popup_is_open(const rw_ui *ui, rw_id id);
/* Opens a column below (or above) `anchor` if the popup is open. It is at least `width` wide, and
 * wider if the content asks for it. */
bool rw_popup_begin(rw_ui *ui, rw_id id, rw_rect anchor, int width);
typedef struct rw_popup_opts {
  int width;
  bool beside;    /* next to `anchor` if there is space, and what is below can still be used */
  int max_height; /* of the content, which scrolls then; 0 = up to the edge of the window */
  rw_rect free;   /* what can still be used without `beside`, such as the menu bar it belongs to */
} rw_popup_opts;
bool rw_popup_begin_ex(rw_ui *ui, rw_id id, rw_rect anchor, rw_popup_opts opts);
void rw_popup_end(rw_ui *ui);

/* Text of which you have to know where something is: see text.h. */

/* ---- Drawing: recorded, clipped to the current container and painted later ---- */
void rw_draw_rect(rw_ui *ui, rw_rect r, rw_color color);
void rw_draw_panel(rw_ui *ui, rw_rect r, int radius, rw_color fill, rw_color border);
void rw_draw_text(rw_ui *ui, int x, int y, rw_color color, const char *text, size_t len);
/* Single line within `max_w`, shortened with "...". Returns the width used. */
int rw_draw_text_fit(rw_ui *ui, int x, int y, int max_w, rw_color color, const char *text,
                     size_t len);
/* Word-wrapped text. Returns the height used. */
int rw_draw_text_wrapped(rw_ui *ui, int x, int y, int max_w, rw_color color, const char *text,
                         size_t len);
void rw_draw_line(rw_ui *ui, int x0, int y0, int x1, int y1, int thickness, rw_color color);
void rw_draw_icon(rw_ui *ui, int x, int y, const rw_icon *icon, rw_color color);
void rw_draw_image(rw_ui *ui, rw_rect r, const rw_image *image);
/* Part of an image, multiplied by a color; see rw_canvas_image_part. The GPU keeps a copy: other
 * pixels at the same address need another `version`. */
void rw_draw_image_part(rw_ui *ui, rw_rect r, const rw_image *image, rw_rect src, rw_color tint);

/* Shapes of any form, see path.h. The path is copied. */
void rw_draw_fill(rw_ui *ui, const rw_path *path, rw_brush brush);
void rw_draw_stroke(rw_ui *ui, const rw_path *path, rw_pen pen, rw_brush brush);

/* Anything else: `paint` gets a canvas, and `r` and a copy of `data` as given here.
 *
 *   static void paint_noise(rw_canvas *cv, rw_rect r, const void *data) { ... }
 *   rw_draw_custom(ui, r, paint_noise, &settings, sizeof(settings));
 *
 * It is called while the window is painted, which can be never, or several times with different
 * parts of `r` to paint, in the clip of the canvas. For the same data it has to paint the same, as
 * it is only called again where the bytes of `data` or something nearby have changed. If they
 * contain a pointer, add a number that you count up whenever something behind it changes. Unused
 * bytes of a struct are compared as well, so start with memset. Do not call functions that take a
 * rw_ui from there.
 *
 * What was drawn before is not always in the canvas: if the GPU paints the window, there is nothing
 * in it at first, and the result is put above the rest. So do not read it, use an effect for that.
 * Pixels that you write yourself need an alpha of 255, as those of RW_RGB have. */
typedef void (*rw_paint_fn)(rw_canvas *cv, rw_rect r, const void *data);
void rw_draw_custom(rw_ui *ui, rw_rect r, rw_paint_fn paint, const void *data, size_t size);

/* ---- Effects: changing what has been drawn before, such as making it blurred, gray or wavy ----
 */

/* Paints `out`, which starts as a copy of `below`: everything drawn so far, `reach` more of it on
 * each side as far as the window goes. Pixels are 0xAARRGGBB; get at them with rw_canvas_row. */
typedef void (*rw_effect_fn)(rw_canvas *out, const rw_canvas *below, rw_rect r, const void *data);

/* The same for the GPU, in GLSL ES 3.00: a function that returns the color of a pixel.
 *
 *   vec4 effect(vec2 at) { return vec4(1.0 - below(at).rgb, 1.0); }
 *
 * Positions are physical pixels of the window, with the middle of a pixel at 0.5. It can use:
 *   vec4 below(vec2 at)      the picture below, smoothed between pixels
 *   vec4 previous(vec2 at)   what the shader before this one has made of it
 *   vec4 rect                `r` in physical pixels: x, y, width, height
 *   float scale              physical pixels in a logical one
 *   vec4 data[16]            `data`, which has to consist of up to 64 floats  */
typedef struct rw_shader {
  const char *code;
  int shrink; /* works at 1/2, 1/3... of the resolution; not for the last one. 0 = 1 */
} rw_shader;

#define RW_EFFECT_SHADERS 8

typedef struct rw_effect { /* has to stay where it is, best make it static const */
  rw_effect_fn cpu;
  int reach; /* logical pixels */
  /* Optional: run one after the other instead of `cpu`, if there is a GPU. Without them the CPU
   * also paints everything below once more, which is slow if the effect is large. */
  rw_shader shaders[RW_EFFECT_SHADERS];
} rw_effect;

/* The rules for `data` are those of rw_draw_custom. The result is kept until something below or
 * the data changes, and fades with rw_opacity_begin. */
void rw_draw_effect(rw_ui *ui, rw_rect r, const rw_effect *effect, const void *data, size_t size);

/* Additional clipping for the drawing and interaction that follows. */
void rw_clip_push(rw_ui *ui, rw_rect r);
void rw_clip_pop(rw_ui *ui);

rw_rect rw_inset(rw_rect r, int dx, int dy);
rw_rect rw_intersect(rw_rect a, rw_rect b);
bool rw_contains(rw_rect r, int x, int y);

#ifdef __cplusplus
}
#endif

#endif /* RAZORWINGS_COMPONENT_H */
