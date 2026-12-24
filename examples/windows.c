/* Several windows: a desk with any number of notes, each in a window of its own; the window that a
 * note opens; and modal ones, which the window behind them has to wait for. */
#include <razorwings/razorwings.h>

#include <stdio.h>
#include <stdlib.h>

typedef struct note {
  int number;
  char name[64], text[4096];
  rw_color color;
  bool open, coloring; /* whether there are windows */
  bool deleted;
} note;

/* Windows keep pointers to the notes, so these must not move: only the pointers are in an array. */
typedef struct desk {
  note *notes[100];
  int count, last;
  bool settings, light;
} desk;

enum { MOST = sizeof(((desk *)0)->notes) / sizeof(note *) };

static void add_note(desk *d, bool open) {
  static const rw_color colors[] = {0xfff2c14eu, 0xff5ec4b6u, 0xffef767au, 0xff7d8cf0u};
  note *n = d->count < MOST ? calloc(1u, sizeof(*n)) : NULL;
  if (!n)
    return;
  n->number = ++d->last;
  n->color = colors[(n->number - 1) % 4];
  n->open = open;
  snprintf(n->name, sizeof(n->name), "Note %d", n->number);
  d->notes[d->count++] = n;
}

static void remove_note(desk *d, int at) {
  free(d->notes[at]);
  for (--d->count; at < d->count; ++at)
    d->notes[at] = d->notes[at + 1];
}

/* ---- Views, one for each kind of window ---- */

static void color_view(rw_ui *ui, void *user) {
  note *n = user;
  rw_color_picker(ui, "picker", &n->color, false);
  if (rw_button(ui, "Done"))
    rw_quit(ui); /* this window only; n->coloring becomes false */
}

static void note_view(rw_ui *ui, void *user) {
  note *n = user;
  rw_input(ui, "Name", n->name, sizeof(n->name));
  rw_input_ex(ui, "###text", n->text, sizeof(n->text),
              (rw_input_opts){.placeholder = "Write something", .lines = 8});
  RW_ROW(ui) {
    if (rw_button(ui, "Color..."))
      n->coloring = true;
    rw_spacer(ui);
    if (rw_button_tone(ui, RW_TONE_DANGER, "Delete"))
      n->deleted = true; /* not here: this view still needs it */
  }
  /* Belongs to this window: only this note has to wait for it, and it closes together with it. */
  rw_window(ui, "color", &n->coloring,
            (rw_window_opts){.title = "Color",
                             .width = 280,
                             .height = 210,
                             .modal = true,
                             .view = color_view,
                             .user = n});
}

static void settings_view(rw_ui *ui, void *user) {
  desk *d = user;
  rw_switch(ui, "Light", &d->light);
  rw_text_muted(ui, "The desk waits until this window is closed. The notes do not.");
  if (rw_button(ui, "Close"))
    rw_quit(ui);
}

static void desk_view(rw_ui *ui, void *user) {
  desk *d = user;
  rw_set_theme(ui, d->light ? &rw_theme_light : &rw_theme_dark); /* the other windows follow */

  RW_ROW(ui) {
    RW_DISABLED(ui, d->count == MOST) {
      if (rw_button_tone(ui, RW_TONE_ACCENT, "New note"))
        add_note(d, true);
    }
    if (rw_button(ui, "Open all")) {
      for (int i = 0; i < d->count; ++i)
        d->notes[i]->open = true;
    }
    if (rw_button(ui, "Close all")) {
      for (int i = 0; i < d->count; ++i)
        d->notes[i]->open = false;
    }
    rw_spacer(ui);
    if (rw_button(ui, "Settings..."))
      d->settings = true;
  }
  rw_separator(ui);
  RW_SCROLL(ui, "notes") {
    if (d->count == 0)
      rw_text_muted(ui, "There are no notes.");
    for (int i = 0; i < d->count; ++i) {
      note *n = d->notes[i];
      rw_push_id_int(ui, n->number);
      RW_ROW(ui) {
        rw_flex(ui, 1);
        rw_text_line(ui, n->color, n->name[0] ? n->name : "(no name)");
        rw_switch(ui, "Open", &n->open);
        if (rw_icon_button(ui, "delete", &rw_icon_close))
          n->deleted = true;
      }
      rw_pop_id(ui);
    }
  }

  /* A window exists for as long as this is called for it. The id has to be that of the note, not
   * its place in the list, which changes when another one is deleted. */
  for (int i = 0; i < d->count; ++i) {
    note *n = d->notes[i];
    if (n->deleted) {
      remove_note(d, i--); /* here nobody uses it any more, not even the window of its color */
      continue;
    }
    rw_push_id_int(ui, n->number);
    rw_window(ui, "note", &n->open,
              (rw_window_opts){
                  .title = n->name, .width = 340, .height = 260, .view = note_view, .user = n});
    rw_pop_id(ui);
  }
  rw_window(ui, "settings", &d->settings,
            (rw_window_opts){.title = "Settings",
                             .width = 300,
                             .height = 150,
                             .modal = true,
                             .view = settings_view,
                             .user = d});
}

static void start(rw_ui *ui, void *user) {
  (void)ui;
  add_note(user, true);
  add_note(user, false);
}

static void stop(rw_ui *ui, void *user) {
  desk *d = user;
  (void)ui;
  while (d->count > 0)
    remove_note(d, d->count - 1);
}

static desk the_desk;
static const rw_app app = {.title = "Desk",
                           .width = 520,
                           .height = 320,
                           .view = desk_view,
                           .user = &the_desk,
                           .on_start = start,
                           .on_stop = stop};
RW_MAIN(app)
