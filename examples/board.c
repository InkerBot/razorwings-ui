/* Dragging and animation: cards that can be moved between lists, a list in any order, files from
 * other programs, and values that take their time. */
#include <razorwings/razorwings.h>

#include <stdio.h>
#include <string.h>

/* ---- Cards ---- */

enum { TODO, DOING, DONE, LANES, CARDS = 24 };

typedef struct card {
  int id, lane;
  rw_tone tone;
  char title[40];
} card;

typedef struct board {
  int page;
  card cards[CARDS]; /* in the order in which they are shown */
  int count, next_id;

  int steps[7];
  char files[6][200];
  int file_count;

  bool shown, details;
  int runs;
  int ball_x, ball_y;
} board;

static const char *const step_names[7] = {"Collect ideas", "Sketch",  "Build", "Test",
                                          "Write it down", "Publish", "Rest"};

board board_state = {.cards = {{0, TODO, RW_TONE_ACCENT, "Pick a palette"},
                               {1, TODO, RW_TONE_NEUTRAL, "Draw the icons"},
                               {2, TODO, RW_TONE_DANGER, "Fix the scroll bar"},
                               {3, DOING, RW_TONE_WARNING, "Write the manual"},
                               {4, DOING, RW_TONE_NEUTRAL, "Try it on a phone"},
                               {5, DONE, RW_TONE_SUCCESS, "Open a window"}},
                     .count = 6,
                     .next_id = 6,
                     .steps = {0, 1, 2, 3, 4, 5, 6},
                     .ball_x = 60,
                     .ball_y = 50};

static int index_of(const board *b, int id) {
  for (int i = 0; i < b->count; ++i) {
    if (b->cards[i].id == id)
      return i;
  }
  return -1;
}

static void remove_card(board *b, int id) {
  int i = index_of(b, id);
  if (i < 0)
    return;
  memmove(&b->cards[i], &b->cards[i + 1], (size_t)(b->count - i - 1) * sizeof(card));
  --b->count;
}

/* Moves a card to a lane, in front of another card or to the end. */
static void move_card(board *b, int id, int lane, int before) {
  int i = index_of(b, id), to;
  card moved;
  if (i < 0 || id == before)
    return;
  moved = b->cards[i];
  moved.lane = lane;
  remove_card(b, id);
  to = before >= 0 ? index_of(b, before) : b->count;
  memmove(&b->cards[to + 1], &b->cards[to], (size_t)(b->count - to) * sizeof(card));
  b->cards[to] = moved;
  ++b->count;
}

static void show_card(rw_ui *ui, const card *c) {
  RW_ROW(ui) {
    rw_dot(ui, c->tone);
    rw_flex(ui, 1);
    rw_text_line(ui, rw_get_theme(ui)->text, c->title);
  }
}

/* The space that opens in front of a card belongs to it, so that the pointer stays above it. */
static void card_view(rw_ui *ui, board *b, const card *c) {
  rw_push_id_int(ui, c->id);
  RW_COL(ui) {
    rw_drop drop = rw_drop_target(ui, "card");
    float room = rw_animate(ui, rw_make_id(ui, "room"), drop.over ? 1.0f : 0.0f, 120);
    rw_set_gap(ui, 0);
    if (drop.dropped)
      move_card(b, *(const int *)drop.data, c->lane, c->id);
    rw_space(ui, (int)(room * 34.0f));
    RW_CARD(ui) {
      bool away = rw_drag_source(ui, "card", &c->id, sizeof(c->id));
      RW_OPACITY(ui, away ? 0.3f : 1.0f) show_card(ui, c);
    }
  }
  rw_pop_id(ui);
}

static void lane_view(rw_ui *ui, board *b, int lane) {
  static const char *const names[LANES] = {"To do", "Doing", "Done"};
  char note[8];
  int count = 0;
  rw_drop drop;
  for (int i = 0; i < b->count; ++i)
    count += b->cards[i].lane == lane;
  (void)snprintf(note, sizeof(note), "%d", count);

  RW_CARD(ui) {
    drop = rw_drop_target(ui, "card");
    rw_min_height(ui, 150);
    RW_COL(ui) {
      rw_section(ui, names[lane], note);
      for (int i = 0; i < b->count; ++i) {
        if (b->cards[i].lane == lane)
          card_view(ui, b, &b->cards[i]);
      }
      if (drop.over)
        rw_text_muted(ui, "Put it here");
    }
  }
  if (drop.dropped)
    move_card(b, *(const int *)drop.data, lane, -1);
}

static void trash_view(rw_ui *ui, board *b) {
  bool dragging = rw_dragged(ui, "card") != NULL;
  float level = rw_animate(ui, rw_make_id(ui, "trash"), dragging ? 1.0f : 0.0f, 200);
  rw_card_opts opts = {.tone = RW_TONE_DANGER, .filled = true};
  if (level <= 0.0f)
    return;
  /* Comes up from below, and leaves the same way. */
  rw_anchor(ui, RW_ALIGN_CENTER, RW_ALIGN_END, 0, (int)((1.0f - level) * 60.0f));
  rw_width(ui, 220);
  RW_OPACITY(ui, level) {
    rw_drop drop;
    (void)rw_card_begin_ex(ui, "trash", opts);
    drop = rw_drop_target(ui, "card");
    rw_text_tone(ui, RW_TONE_DANGER, drop.over ? "Let go to delete" : "Delete");
    rw_card_end(ui);
    if (drop.dropped) {
      remove_card(b, *(const int *)drop.data);
      rw_toast(ui, RW_TONE_DANGER, "Deleted");
    }
  }
}

static void cards_page(rw_ui *ui, board *b) {
  const int *id;
  RW_ROW(ui) {
    rw_flex(ui, 1);
    rw_text_muted(ui, "Drag the cards. With a finger, rest on them for a moment first.");
    RW_DISABLED(ui, b->count == CARDS) {
      if (rw_button(ui, "New card")) {
        card *c = &b->cards[b->count++];
        *c = (card){b->next_id, TODO, RW_TONE_NEUTRAL, ""};
        (void)snprintf(c->title, sizeof(c->title), "Card %d", b->next_id++);
      }
    }
  }
  RW_SCROLL(ui, "cards") {
    RW_GRID(ui, 190) {
      for (int lane = 0; lane < LANES; ++lane)
        lane_view(ui, b, lane);
    }
  }
  trash_view(ui, b);
  id = rw_dragged_begin(ui, "card");
  if (id) {
    int i = index_of(b, *id);
    RW_CARD(ui) {
      if (i >= 0)
        show_card(ui, &b->cards[i]);
    }
    rw_dragged_end(ui);
  }
}

/* ---- Order and files ---- */

static void order_page(rw_ui *ui, board *b) {
  rw_sort sort;
  rw_drop drop;
  rw_section(ui, "Any order", "drag");
  sort = rw_sort_begin(ui, "steps", 7);
  while (rw_sort_next(ui, &sort)) {
    RW_CARD(ui) RW_ROW(ui) {
      rw_textf(ui, "%d.", sort.index + 1);
      rw_flex(ui, 1);
      rw_text_line(ui, rw_get_theme(ui)->text, step_names[b->steps[sort.index]]);
      rw_icon_view(ui, &rw_icon_menu, rw_get_theme(ui)->text_muted);
    }
  }
  if (rw_sort_end(ui, &sort))
    rw_sort_apply(&sort, b->steps, sizeof(b->steps[0]));

  RW_ROW(ui) {
    sort = rw_sort_begin(ui, "chips", 7);
    while (rw_sort_next(ui, &sort))
      rw_badge(ui, RW_TONE_ACCENT, step_names[b->steps[sort.index]]);
    if (rw_sort_end(ui, &sort))
      rw_sort_apply(&sort, b->steps, sizeof(b->steps[0]));
  }

  rw_section(ui, "Files", "from other programs");
  RW_CARD(ui) {
    drop = rw_drop_target(ui, RW_DRAG_FILES);
    if (b->file_count == 0 || drop.over)
      rw_text_muted(ui, drop.over ? "Let go!" : "Drop files here.");
    for (int i = 0; i < b->file_count; ++i)
      rw_text_line(ui, rw_get_theme(ui)->text, b->files[i]);
  }
  if (drop.dropped) {
    b->file_count = 0;
    for (const char *f = NULL; b->file_count < 6 && (f = rw_drop_file(&drop, f)) != NULL;)
      (void)snprintf(b->files[b->file_count++], sizeof(b->files[0]), "%s", f);
  }
}

/* ---- Motion ---- */

static void curves(rw_ui *ui, const board *b) {
  static const struct {
    const char *name;
    rw_curve curve;
  } all[] = {{"out", RW_EASE_OUT},
             {"in and out", RW_EASE_IN_OUT},
             {"in", RW_EASE_IN},
             {"out, back", RW_EASE_OUT_BACK},
             {"linear", RW_LINEAR}};
  static const int columns[] = {RW_FIT, RW_FILL};
  const rw_theme *t = rw_get_theme(ui);
  RW_COLUMNS(ui, columns) {
    for (size_t i = 0u; i < sizeof(all) / sizeof(all[0]); ++i) {
      rw_motion m = {700, 0, all[i].curve};
      float to = b->runs & 1 ? 1.0f : 0.0f;
      float at = rw_animate_ex(ui, rw_make_id(ui, all[i].name), to, to, m);
      rw_rect r;
      rw_text_muted(ui, all[i].name);
      r = rw_layout(ui, RW_FILL, 14);
      rw_draw_rect(ui, (rw_rect){r.x, r.y + 6, r.w, 1}, t->line);
      rw_draw_panel(ui, (rw_rect){r.x + 12 + (int)(at * (float)(r.w - 38)), r.y, 14, 14}, 4,
                    t->tone[RW_TONE_ACCENT].fg, 0u);
    }
  }
}

/* A ball on a spring that comes to wherever the pointer goes down. */
static void spring_box(rw_ui *ui, board *b) {
  const rw_theme *t = rw_get_theme(ui);
  rw_id id = rw_make_id(ui, "box");
  rw_rect r = rw_layout(ui, RW_FILL, 120);
  rw_interaction it = rw_interact(ui, id, r, RW_DRAGGABLE);
  int x, y;
  if (it.pressed || it.held) {
    b->ball_x = it.mouse_x - r.x;
    b->ball_y = it.mouse_y - r.y;
  }
  x = r.x + (int)rw_spring(ui, rw_child_id(id, "x"), (float)b->ball_x, 450, 0.6f);
  y = r.y + (int)rw_spring(ui, rw_child_id(id, "y"), (float)b->ball_y, 450, 0.6f);
  rw_draw_panel(ui, r, t->radius, t->field, t->border);
  rw_clip_push(ui, r);
  rw_draw_line(ui, r.x + b->ball_x, r.y + b->ball_y, x, y, 1, t->border_hover);
  rw_draw_panel(ui, (rw_rect){x - 8, y - 8, 16, 16}, 8, t->tone[RW_TONE_WARNING].fg, 0u);
  rw_clip_pop(ui);
}

static void motion_page(rw_ui *ui, board *b) {
  rw_motion late = {260, 0, RW_EASE_OUT_BACK};
  rw_section(ui, "Curves", NULL);
  curves(ui, b);
  RW_WRAP(ui) {
    if (rw_button_tone(ui, RW_TONE_ACCENT, "Run"))
      ++b->runs;
    (void)rw_switch(ui, "Cards", &b->shown);
    (void)rw_switch(ui, "Details", &b->details);
  }
  RW_FOLD(ui, b->details) {
    rw_text(ui, "This part unfolds. What is below it moves out of the way step by step, and comes "
                "back when it is folded again.");
  }
  RW_GRID(ui, 130) {
    for (int i = 0; i < 4; ++i) {
      float level;
      rw_push_id_int(ui, i);
      late.delay = i * 60; /* one after the other */
      level = rw_animate_ex(ui, rw_make_id(ui, "card"), 0.0f, b->shown ? 1.0f : 0.0f, late);
      if (level > 0.0f) {
        rw_offset(ui, 0, (int)((1.0f - level) * 24.0f));
        RW_OPACITY(ui, level) RW_CARD(ui) rw_textf(ui, "Card %d", i + 1);
      }
      rw_pop_id(ui);
    }
  }
  rw_section(ui, "Spring", "drag inside");
  spring_box(ui, b);
}

/* ---- Window ---- */

void board_view(rw_ui *ui, void *user) {
  static const char *const pages[] = {"Cards", "Order", "Motion"};
  board *b = user;
  (void)rw_tabs(ui, pages, 3, &b->page);
  if (b->page == 0) {
    cards_page(ui, b);
  } else {
    RW_SCROLL(ui, pages[b->page]) {
      if (b->page == 1)
        order_page(ui, b);
      else
        motion_page(ui, b);
    }
  }
}

#ifndef RW_NO_MAIN
static const rw_app app = {
    .title = "Board", .width = 760, .height = 560, .view = board_view, .user = &board_state};
RW_MAIN(app)
#endif
