/* Text, headings, badges and other passive content. */
#include "common.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/* ---- Shared helpers ---- */

rw_swatch rwi_mix(rw_swatch a, rw_swatch b, float t) {
  if (t <= 0.0f)
    return a;
  a.bg = rw_mix(a.bg, b.bg, t);
  a.border = rw_mix(a.border, b.border, t);
  a.fg = rw_mix(a.fg, b.fg, t);
  return a;
}

rw_swatch rwi_control_colors(rw_ui *ui, rw_interaction it) {
  const rw_theme *t = rw_get_theme(ui);
  rw_swatch c = rwi_mix(t->control, t->control_hover, it.held ? 1.0f : rw_hover_fade(ui));
  if (it.focus_ring)
    c.border = t->tone[RW_TONE_ACCENT].fg;
  return c;
}

void rwi_label(rw_ui *ui, rw_rect r, int dx, rw_color color, const char *label) {
  rw_draw_text_fit(ui, r.x + dx, r.y + (r.h - rw_get_text_h(ui)) / 2, r.w - dx, color, label,
                   rw_label_len(label));
}

void rwi_error(rw_ui *ui, int x, int y, int w, const char *message) {
  rw_draw_text_fit(ui, x, y, w, rw_get_theme(ui)->tone[RW_TONE_DANGER].fg, message,
                   strlen(message));
}

rw_color rwi_field_border(const rw_ui *ui, rw_id id, bool wrong) {
  const rw_theme *t = rw_get_theme(ui);
  return wrong                  ? t->tone[RW_TONE_DANGER].fg
         : rw_has_focus(ui, id) ? t->tone[RW_TONE_ACCENT].border
                                : t->control.border;
}

rw_rect rwi_field(rw_ui *ui, rw_id id, const char *label, const char *note, int height,
                  bool *wrong) {
  const rw_theme *t = rw_get_theme(ui);
  const char *error = rw_take_error(ui, id);
  size_t len = rw_label_len(label);
  bool header = len > 0u || note != NULL;
  rw_rect r = rw_layout(ui, RW_FILL,
                        height + (header ? rwi_label_h(ui) : 0) + (error ? rwi_label_h(ui) : 0));
  if (header) {
    size_t note_len = note ? strlen(note) : 0u;
    int note_w = rwi_text_w(ui, note ? note : "", note_len);
    rw_draw_text_fit(ui, r.x, r.y, r.w - note_w - (note ? 8 : 0), t->text_dim, label, len);
    if (note)
      rw_draw_text(ui, r.x + r.w - note_w, r.y, t->text_muted, note, note_len);
    r.y += rwi_label_h(ui);
  }
  r.h = height;
  if (error)
    rwi_error(ui, r.x, r.y + r.h + 2, r.w, error);
  *wrong = error != NULL;
  return r;
}

/* ---- Text ---- */

#define LONG_TEXT 1024 /* bytes from which it is worth keeping where the lines are */

static void paragraph(rw_ui *ui, rw_color color, const char *text) {
  size_t len = strlen(text);
  rw_size s = rw_measure_text(ui, text, len, 0);
  int natural = rwi_maxi(s.w, 1), w = rw_layout_width(ui, natural);
  rw_rect r;
  if (len >= LONG_TEXT) {
    rw_text_opts o = {.w = w < natural ? rwi_maxi(w, 1) : 0};
    const rw_text_layout *t = rw_layout_text(ui, rw_make_id(ui, "##long text"), text, len, o);
    r = rw_layout(ui, natural, t->h);
    rw_draw_text_layout(ui, r.x, r.y, color, t);
    return;
  }
  if (w < natural)
    s = rw_measure_text(ui, text, len, rwi_maxi(w, 1));
  r = rw_layout(ui, natural, s.h);
  if (rw_visible(ui, rw_inset(r, 0, -rw_get_text_h(ui) / 2))) /* accents, shadows */
    rw_draw_text_wrapped(ui, r.x, r.y, w, color, text, len);
}

void rw_title(rw_ui *ui, const char *text) {
  const rw_theme *t = rw_get_theme(ui);
  const float scale = t->title_scale > 0.0f ? t->title_scale : 1.5f;
  RW_FONT_SCOPE(ui, rw_font_variant(rw_get_font(ui), scale, t->title_weight, false))
  paragraph(ui, t->text, text);
}

void rw_text(rw_ui *ui, const char *text) { paragraph(ui, rw_get_theme(ui)->text, text); }

void rw_text_muted(rw_ui *ui, const char *text) {
  paragraph(ui, rw_get_theme(ui)->text_muted, text);
}

void rw_text_tone(rw_ui *ui, rw_tone tone, const char *text) {
  paragraph(ui, rw_get_theme(ui)->tone[tone].fg, text);
}

void rw_textf(rw_ui *ui, const char *fmt, ...) {
  char buf[1024];
  va_list args;
  va_start(args, fmt);
  (void)vsnprintf(buf, sizeof(buf), fmt, args);
  va_end(args);
  rw_text(ui, buf);
}

int rw_rich_text(rw_ui *ui, const char *text, const rw_text_span *spans, int count) {
  const rw_theme *theme = rw_get_theme(ui);
  rw_id id = rw_make_id(ui, "##rich text");
  rw_text_opts o = {.spans = spans, .span_count = count};
  size_t len = strlen(text);
  const rw_text_layout *t = rw_layout_text(ui, id, text, len, o);
  int natural = rwi_maxi(t->w, 1), clicked = -1;
  rw_rect r;
  o.w = rwi_maxi(rw_layout_width(ui, natural), 1);
  if (o.w < natural)
    t = rw_layout_text(ui, rw_child_id(id, "wrapped"), text, len, o);
  r = rw_layout(ui, natural, t->h);

  for (int i = 0, from = 0; i < t->span_count; from = t->spans[i++].len) {
    int to = t->spans[i].len, row = rw_text_row_of(t, from), first = row;
    rw_id link = rw_child_id(id, "link") + (rw_id)i;
    for (; t->spans[i].link && row < t->row_count && t->rows[row].start < to; ++row) {
      rw_rect part = rw_text_range(t, row, from, to);
      rw_interaction it;
      if (part.w == 0) /* it begins on the next line */
        first += row == first;
      if (part.w == 0)
        continue;
      part.x += r.x;
      part.y += r.y - 1;
      it = rw_interact(ui, link, part, row == first ? RW_FOCUSABLE : 0u);
      if (it.hovered)
        rw_set_cursor(ui, RW_CURSOR_HAND);
      if (it.clicked)
        clicked = i;
      if (it.hovered || it.focus_ring)
        rw_draw_panel(ui, rw_inset(part, -2, 0), 3, theme->surface_hover,
                      it.focus_ring ? theme->tone[RW_TONE_ACCENT].fg : 0u);
    }
  }
  rw_draw_text_layout(ui, r.x, r.y, theme->text, t);
  return clicked;
}

void rw_text_line(rw_ui *ui, rw_color color, const char *text) {
  size_t len = strlen(text);
  rw_rect r = rw_layout(ui, rwi_maxi(rwi_text_w(ui, text, len), 1), rw_get_text_h(ui));
  rw_draw_text_fit(ui, r.x, r.y, r.w, color, text, len);
}

void rw_section(rw_ui *ui, const char *title, const char *note) {
  const rw_theme *t = rw_get_theme(ui);
  size_t len = strlen(title), note_len = note ? strlen(note) : 0u;
  int note_w = rwi_text_w(ui, note ? note : "", note_len);
  rw_rect r = rw_layout(ui, RW_FILL, rw_get_text_h(ui) + 2);
  rw_draw_rect(ui, (rw_rect){r.x, r.y + 2, 3, r.h - 4}, t->tone[RW_TONE_ACCENT].fg);
  rw_draw_text_fit(ui, r.x + 8, r.y + 1, r.w - 8, t->text, title, len);
  if (note && rwi_text_w(ui, title, len) + note_w + 32 < r.w)
    rw_draw_text(ui, r.x + r.w - note_w, r.y + 1, t->text_muted, note, note_len);
}

/* ---- Decoration ---- */

void rw_badge(rw_ui *ui, rw_tone tone, const char *text) {
  const rw_swatch *c = &rw_get_theme(ui)->tone[tone];
  rw_rect r = rw_layout(ui, rwi_text_w(ui, text, strlen(text)) + 2 * 8, rw_get_text_h(ui) + 4);
  rw_draw_panel(ui, r, r.h / 2, c->bg, c->border);
  rw_draw_text_fit(ui, r.x + 8, r.y + 2, r.w - 2 * 8, c->fg, text, strlen(text));
}

void rw_dot(rw_ui *ui, rw_tone tone) {
  rw_rect r = rw_layout(ui, 10, 10);
  rw_draw_panel(ui, r, 5, rw_get_theme(ui)->tone[tone].fg, 0u);
}

void rw_separator(rw_ui *ui) {
  rw_rect r = rw_in_row(ui) ? rw_layout(ui, 1, RW_FILL) : rw_layout(ui, RW_FILL, 1);
  rw_draw_rect(ui, r, rw_get_theme(ui)->line);
}

void rw_icon_view(rw_ui *ui, const rw_icon *icon, rw_color color) {
  rw_rect r = rw_layout(ui, icon->w, icon->h);
  rw_draw_icon(ui, r.x, r.y, icon, color);
}

void rw_image_view(rw_ui *ui, const rw_image *image, int zoom) {
  int natural = rwi_maxi(image->w * rwi_maxi(zoom, 1), 1);
  int w = rw_layout_width(ui, natural);
  rw_rect r = rw_layout(ui, natural, (int)((int64_t)image->h * w / rwi_maxi(image->w, 1)));
  rw_draw_image(ui, r, image);
}

/* ---- Activity ---- */

void rw_progress(rw_ui *ui, float fraction) {
  const rw_theme *t = rw_get_theme(ui);
  const int block = 6, step = block + 2;
  rw_rect r = rw_layout(ui, RW_FILL, 14);
  int blocks = rwi_maxi((r.w - 6 + 2) / step, 1);
  int lit = (int)((fraction < 0.0f   ? 0.0f
                   : fraction > 1.0f ? 1.0f
                                     : fraction) *
                      (float)blocks +
                  0.5f);
  rw_draw_panel(ui, r, 3, t->field, t->border);
  for (int i = 0; i < lit; ++i)
    rw_draw_rect(ui, (rw_rect){r.x + 3 + i * step, r.y + 3, block, r.h - 6},
                 t->tone[RW_TONE_ACCENT].fg);
}

void rw_spinner(rw_ui *ui) {
  /* Four squares lit in turn. */
  static const int pos[4][2] = {{0, 0}, {8, 0}, {8, 8}, {0, 8}};
  const rw_theme *t = rw_get_theme(ui);
  rw_rect r = rw_layout(ui, 14, 14);
  int lit = (int)(rw_time_ms(ui) / 160u % 4u);
  for (int i = 0; i < 4; ++i)
    rw_draw_rect(ui, (rw_rect){r.x + pos[i][0], r.y + pos[i][1], 6, 6},
                 i == lit ? t->tone[RW_TONE_ACCENT].fg : t->line);
  rw_wake_after(ui, 160 - (int)(rw_time_ms(ui) % 160u));
}
