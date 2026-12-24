/* RazorWings-UI: text layout, for components that have to know where in a text something is, such
 * as editors, consoles and text with links. It is what the built-in text fields are made of. For
 * labels, rw_draw_text and its relatives in component.h are simpler and need no id.
 *
 *   rw_rect r;
 *   int w = rw_layout_width(ui, RW_FILL), at;
 *   const rw_text_layout *t = rw_layout_text(ui, id, text, len, (rw_text_opts){.w = w});
 *   r = rw_layout(ui, RW_FILL, t->h);
 *   rw_draw_text_range(ui, r.x, r.y, blue, t, from, to, false);
 *   rw_draw_text_layout(ui, r.x, r.y, white, t);
 *   at = rw_text_at(t, mouse_x - r.x, mouse_y - r.y);
 *
 * Positions in a text are byte offsets. Places are relative to its top left corner. */
#ifndef RAZORWINGS_TEXT_H
#define RAZORWINGS_TEXT_H

#include <razorwings/canvas.h>
#include <razorwings/ui.h>

#ifdef __cplusplus
extern "C" {
#endif

/* How a part of a text looks. Spans follow each other; what is left after them is plain. */
typedef struct rw_text_span {
  int len;             /* bytes */
  rw_color color;      /* 0 = the color of the text, or for a link the accent of the theme */
  const rw_font *font; /* NULL = the current one. All lines are as high as the largest font */
  bool bold, italic, underline;
  bool link; /* underlined; rw_rich_text tells when it is clicked */
} rw_text_span;

#define RW_ONE_LINE (-1)

typedef struct rw_text_opts {
  int w; /* wraps to this width; 0 = lines end only where the text says so, RW_ONE_LINE = never */
  const rw_text_span *spans; /* are copied */
  int span_count;
} rw_text_opts;

typedef struct rw_text_row {
  int start, end; /* without the spaces or the line break after it */
  int w;
  bool rtl; /* the paragraph runs from right to left, and is on the right side */
} rw_text_row;

typedef struct rw_text_layout {
  const char *text; /* a copy */
  int len;
  int w, h;                /* of the longest line, and of all lines */
  int line_h;              /* from one line to the next */
  int text_h;              /* of a line itself */
  const rw_text_row *rows; /* there is at least one */
  int row_count;
  /* private */
  const rw_font *font;
  const rw_text_span *spans;
  int span_count;
  int baseline, align_w;
} rw_text_layout;

/* The result is kept under the id and stays valid until the next call with it, or until the view
 * returns. Asking again costs little, and after a change only the lines around it are laid out. */
const rw_text_layout *rw_layout_text(rw_ui *ui, rw_id id, const char *text, size_t len,
                                     rw_text_opts opts);

/* The text cursor in front of a position. */
rw_rect rw_text_caret(const rw_text_layout *t, int pos);
/* The line it is on. */
int rw_text_row_of(const rw_text_layout *t, int pos);
/* The position between two characters that is closest to a place. */
int rw_text_at(const rw_text_layout *t, int x, int y);
/* The character at a place, -1 if there is none. */
int rw_text_hit(const rw_text_layout *t, int x, int y);
/* What a range covers of a line; empty if nothing. Where text from left to right and from right to
 * left meet it can be in several pieces, and this is around all of them. */
rw_rect rw_text_range(const rw_text_layout *t, int line, int from, int to);

/* Only lines that can be seen cost anything. */
void rw_draw_text_layout(rw_ui *ui, int x, int y, rw_color color, const rw_text_layout *t);
/* A range as a background, such as a selection, or underlined. */
void rw_draw_text_range(rw_ui *ui, int x, int y, rw_color color, const rw_text_layout *t, int from,
                        int to, bool underline);

/* The next and the previous position a text cursor can be at: what readers take for one character
 * can consist of several, such as a letter with its accents. */
int rw_char_next(const char *text, int len, int pos);
int rw_char_prev(const char *text, int len, int pos);

#ifdef __cplusplus
}
#endif

#endif /* RAZORWINGS_TEXT_H */
