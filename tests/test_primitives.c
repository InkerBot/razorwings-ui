/* What components are made of: focus by id, the wheel, held keys, mouse buttons, state of any size,
 * popups in popups, and being woken by other threads. */
#include "test.h"

#include <stdlib.h>

/* ---- Focus by id ---- */

typedef struct fields {
  char first[16], second[16];
  bool check, dialog, clear, leave, nowhere, always;
  int choice, runs;
  float level;
  char inside[16];
  rw_id ids[5];
  rw_rect r_clear;
} fields;

static void fields_view(rw_ui *ui, void *user) {
  static const char *const items[] = {"One", "Two"};
  fields *m = user;
  ++m->runs;
  if (m->clear || m->always) { /* before the field, and from the state of the application */
    m->clear = false;
    m->first[0] = '\0';
    rw_focus(ui, m->ids[0]);
  }
  rw_input(ui, "First", m->first, sizeof(m->first));
  m->ids[0] = rw_last_id(ui);
  if (rw_button(ui, "To the first"))
    rw_focus(ui, m->ids[0]);
  m->r_clear = rw_last_rect(ui);
  rw_checkbox(ui, "Check", &m->check);
  m->ids[1] = rw_last_id(ui);
  rw_select(ui, "Choice", items, 2, &m->choice);
  m->ids[2] = rw_last_id(ui);
  rw_slider(ui, "Level", &m->level, 0.0f, 1.0f);
  m->ids[3] = rw_last_id(ui);
  if (m->leave)
    rw_focus(ui, 0u);
  if (m->nowhere)
    rw_focus(ui, 12345u);
  m->leave = m->nowhere = false;
  RW_MODAL(ui, "Dialog", &m->dialog) {
    rw_input(ui, "Inside", m->inside, sizeof(m->inside));
    if (m->ids[4] == 0u) { /* the dialog has just been opened */
      m->ids[4] = rw_last_id(ui);
      rw_focus(ui, m->ids[4]);
    }
  }
}

static void test_focus(void) {
  fields m = {0};
  driver d = drive(fields_view, &m);
  click(&d, m.r_clear);
  type(&d, "ab");
  CHECK_STR(m.first, "ab");
  m.clear = true;
  rw_ui_invalidate(d.ui);
  update(&d);
  type(&d, "c");
  CHECK_STR(m.first, "c");
  CHECK(rw_has_focus(d.ui, m.ids[0]));

  for (int i = 1; i < 4; ++i) { /* the id is that of the widget, not of a part of it */
    rw_focus(d.ui, m.ids[i]);
    rw_ui_invalidate(d.ui);
    update(&d);
    CHECK(rw_has_focus(d.ui, m.ids[i]));
  }
  rw_focus(d.ui, m.ids[1]);
  rw_ui_invalidate(d.ui);
  update(&d);
  key(&d, RW_KEY_SPACE, 0u);
  CHECK(m.check);

  m.nowhere = true; /* forgotten, not waited for */
  rw_ui_invalidate(d.ui);
  update(&d);
  CHECK(rw_has_focus(d.ui, m.ids[1]));
  m.leave = true;
  rw_ui_invalidate(d.ui);
  update(&d);
  CHECK(!rw_has_focus(d.ui, m.ids[1]));
  CHECK_INT(rw_ui_text_session(d.ui), 0);

  m.always = true; /* asking in every run costs nothing extra */
  rw_ui_invalidate(d.ui);
  update(&d);
  settle(&d);
  m.runs = 0;
  rw_ui_invalidate(d.ui);
  update(&d);
  CHECK_INT(m.runs, 1);
  m.always = false;

  m.dialog = true;
  rw_ui_invalidate(d.ui);
  update(&d);
  type(&d, "x");
  CHECK_STR(m.inside, "x");
  rw_focus(d.ui, m.ids[0]); /* below a dialog there is no focus */
  rw_ui_invalidate(d.ui);
  update(&d);
  CHECK(!rw_has_focus(d.ui, m.ids[0]));
  drive_end(&d);
}

/* ---- Wheel and buttons ---- */

typedef struct map {
  int x, y, runs, presses, clicks, contexts, plain_contexts, plain_clicks, moved_clicks;
  bool held, moved, disabled, covered;
  rw_mouse_button button;
  int click_count;
  unsigned mods;
  rw_rect r, r_list, r_plain;
  int scrolled; /* of the page */
} map;

static void map_view(rw_ui *ui, void *user) {
  map *m = user;
  rw_interaction it;
  ++m->runs;
  RW_SCROLL(ui, "page") {
    rw_rect r = rw_layout(ui, RW_FILL, 100);
    m->scrolled = -r.y;
    m->r = r;
    rw_disabled_begin(ui, m->disabled);
    it = rw_interact(ui, rw_make_id(ui, "map"), r, RW_WHEEL | RW_ANY_BUTTON | RW_DRAGGABLE);
    rw_disabled_end(ui);
    m->contexts += rw_context_clicked(ui);
    m->x += it.wheel_x;
    m->y += it.wheel_y;
    if (it.wheel_y)
      m->mods = rw_mods(ui);
    m->presses += it.pressed;
    m->clicks += it.clicked;
    m->moved_clicks += it.clicked && it.moved;
    m->held = it.held;
    m->moved = it.moved;
    if (it.pressed || it.held || it.clicked)
      m->button = it.button;
    if (it.pressed)
      m->click_count = it.click_count;
    if (m->covered) {
      rw_anchor(ui, RW_ALIGN_START, RW_ALIGN_START, 0, 0);
      rw_width(ui, 100);
      rw_scroll_begin(ui, "list", 60);
      m->r_list = rw_layout(ui, 50, 90);
      rw_scroll_end(ui);
    }
    m->plain_clicks += rw_button(ui, "Plain");
    m->r_plain = rw_last_rect(ui);
    m->plain_contexts += rw_context_clicked(ui);
    rw_layout(ui, 50, 900);
  }
}

static void test_wheel(void) {
  map m = {0};
  driver d = drive(map_view, &m);
  int top = m.scrolled;
  move_to(&d, 50, 50);
  rw_ui_wheel(d.ui, -1.0f);
  update(&d);
  CHECK_INT(m.y, RW_WHEEL_NOTCH);
  rw_ui_wheel(d.ui, 2.0f);
  rw_ui_wheel_x(d.ui, -1.0f);
  rw_ui_mods(d.ui, RW_MOD_CTRL);
  update(&d);
  CHECK_INT(m.y, -RW_WHEEL_NOTCH);
  CHECK_INT(m.x, RW_WHEEL_NOTCH);
  CHECK_INT(m.mods, 0); /* went down afterwards */
  rw_ui_wheel(d.ui, 1.0f);
  update(&d);
  CHECK_INT(m.mods, RW_MOD_CTRL);
  rw_ui_scroll(d.ui, 5);
  update(&d);
  CHECK_INT(m.y, 5 - 2 * RW_WHEEL_NOTCH);
  CHECK_INT(m.scrolled, top); /* the page has not moved */

  m.y = 0;
  m.disabled = true;
  rw_ui_invalidate(d.ui);
  rw_ui_wheel(d.ui, -1.0f);
  update(&d);
  CHECK_INT(m.y, 0);
  CHECK_INT(m.scrolled, top + RW_WHEEL_NOTCH);
  rw_ui_wheel(d.ui, 1.0f);
  update(&d);
  CHECK_INT(m.scrolled, top);
  m.disabled = false;
  rw_ui_invalidate(d.ui);
  update(&d);

  /* A list on it scrolls first; what is left over at its end is for the widget. */
  m.covered = true;
  rw_ui_invalidate(d.ui);
  update(&d);
  m.y = 0;
  move_to(&d, m.r_list.x + 5, m.r_list.y + 5);
  rw_ui_wheel(d.ui, -1.0f);
  update(&d);
  CHECK_INT(m.y, 0);
  rw_ui_wheel(d.ui, -1.0f);
  update(&d);
  CHECK_INT(m.y, RW_WHEEL_NOTCH);
  drive_end(&d);
}

static void at_button(driver *d, rw_mouse_button b, bool down, int x, int y) {
  (down ? rw_ui_button_down : rw_ui_button_up)(d->ui, b, x, y);
  update(d);
}

static void test_buttons(void) {
  map m = {0};
  driver d = drive(map_view, &m);
  int x = m.r_plain.x + 5, y = m.r_plain.y + 5;

  at_button(&d, RW_BUTTON_RIGHT, true, 50, 50);
  CHECK(m.held && !m.moved && m.presses == 1 && m.button == RW_BUTTON_RIGHT);
  CHECK_INT(m.contexts, 0); /* not before it is clear that nothing is dragged */
  move_to(&d, 52, 50);
  CHECK(m.held && !m.moved);
  at_button(&d, RW_BUTTON_MIDDLE, true, 52, 50); /* one at a time */
  at_button(&d, RW_BUTTON_MIDDLE, false, 52, 50);
  CHECK(m.held && m.presses == 1 && m.clicks == 0);
  at_button(&d, RW_BUTTON_RIGHT, false, 52, 50);
  CHECK(!m.held && m.clicks == 1 && m.contexts == 1 && m.moved_clicks == 0);

  at_button(&d, RW_BUTTON_MIDDLE, true, 50, 50);
  CHECK_INT(m.click_count, 1); /* another button than before */
  move_to(&d, 80, 60);
  CHECK(m.held && m.moved && m.button == RW_BUTTON_MIDDLE);
  move_to(&d, 50, 50);
  CHECK(m.moved);
  at_button(&d, RW_BUTTON_MIDDLE, false, 50, 50);
  CHECK(m.clicks == 2 && m.moved_clicks == 1 && m.contexts == 1);

  at_button(&d, RW_BUTTON_RIGHT, true, 50, 50); /* dragged: no context menu */
  move_to(&d, 90, 50);
  at_button(&d, RW_BUTTON_RIGHT, false, 90, 50);
  CHECK(m.clicks == 3 && m.contexts == 1);
  d.now += 1000u;
  at_button(&d, RW_BUTTON_LEFT, true, 50, 50);
  at_button(&d, RW_BUTTON_LEFT, false, 50, 50);
  at_button(&d, RW_BUTTON_LEFT, true, 50, 50);
  CHECK(m.click_count == 2 && m.button == RW_BUTTON_LEFT);
  at_button(&d, RW_BUTTON_LEFT, false, 50, 50);
  CHECK_INT(m.contexts, 1);

  /* The left one takes over, in case nobody has told that the other one went up. */
  m.presses = m.clicks = 0;
  at_button(&d, RW_BUTTON_RIGHT, true, 50, 50);
  at_button(&d, RW_BUTTON_RIGHT, true, 50, 50);
  CHECK_INT(m.presses, 2);
  at_button(&d, RW_BUTTON_LEFT, true, 50, 50);
  CHECK(m.presses == 3 && m.button == RW_BUTTON_LEFT);
  at_button(&d, RW_BUTTON_RIGHT, false, 50, 50);
  CHECK(m.held && m.clicks == 0);
  at_button(&d, RW_BUTTON_LEFT, false, 50, 50);
  CHECK(m.clicks == 1 && m.contexts == 1);

  /* Widgets that only know the left button. */
  at_button(&d, RW_BUTTON_RIGHT, true, x, y);
  CHECK_INT(m.plain_contexts, 1);
  at_button(&d, RW_BUTTON_RIGHT, false, x, y);
  at_button(&d, RW_BUTTON_MIDDLE, true, x, y);
  at_button(&d, RW_BUTTON_MIDDLE, false, x, y);
  CHECK(m.plain_clicks == 0 && m.plain_contexts == 1);
  at_button(&d, RW_BUTTON_LEFT, true, x, y);
  at_button(&d, RW_BUTTON_RIGHT, false, x, y); /* nobody has seen it go down */
  at_button(&d, RW_BUTTON_LEFT, false, x, y);
  CHECK_INT(m.plain_clicks, 1);
  drive_end(&d);
}

/* ---- Keys ---- */

typedef struct keys {
  bool watch, right, field, dialog, slash;
  unsigned mods;
  int x, released, runs;
  char text[16];
} keys;

static void keys_view(rw_ui *ui, void *user) {
  keys *m = user;
  ++m->runs;
  if (m->field) {
    rw_input(ui, "Text", m->text, sizeof(m->text));
    rw_focus(ui, rw_last_id(ui));
  }
  if (m->watch) {
    m->right = rw_key_held(ui, 'D');
    m->slash = rw_key_held(ui, '/');
    m->released += rw_key_released(ui, 'D');
    m->mods = rw_mods(ui);
    if (m->right) {
      m->x += rw_frame_ms(ui);
      rw_next_frame(ui);
    }
  }
  RW_MODAL(ui, "Dialog", &m->dialog) { rw_text(ui, "x"); }
}

static void test_keys(void) {
  keys m = {.watch = true};
  driver d = drive(keys_view, &m);
  int runs;
  d.now += 5000u;
  rw_ui_key_state(d.ui, 'd', true); /* small letters are the same key */
  rw_ui_key(d.ui, 'd', 0u);
  update(&d);
  CHECK(m.right && m.x == 0);
  wait_ms(&d, 16);
  wait_ms(&d, 20);
  CHECK_INT(m.x, 36);
  wait_ms(&d, 5000); /* the window was not drawn for a while */
  CHECK_INT(m.x, 136);
  rw_ui_key_state(d.ui, 'D', false);
  d.now += 10u;
  update(&d);
  CHECK(!m.right && m.released == 1);
  rw_ui_key_state(d.ui, 'D', false); /* it was up already */
  update(&d);
  CHECK_INT(m.released, 1);
  CHECK_INT(rw_ui_wake_delay(d.ui, d.now), -1);

  rw_ui_key_state(d.ui, 'D', true);
  rw_ui_key_state(d.ui, '/', true);
  rw_ui_mods(d.ui, RW_MOD_SHIFT);
  update(&d);
  CHECK(m.right && m.slash && m.mods == RW_MOD_SHIFT);
  m.field = true; /* letters are for the text field now */
  rw_ui_invalidate(d.ui);
  update(&d);
  CHECK(!m.right && !m.slash);
  m.field = false;
  rw_ui_invalidate(d.ui);
  update(&d);
  CHECK(m.right);
  m.dialog = true;
  rw_ui_invalidate(d.ui);
  update(&d);
  CHECK(!m.right);
  m.dialog = false;
  rw_ui_invalidate(d.ui);
  update(&d);
  CHECK(m.right);
  rw_ui_keys_up(d.ui);
  update(&d);
  CHECK(!m.right && !m.slash && m.mods == 0u && m.released == 2);

  rw_ui_key_state(d.ui, 0, true); /* not a key */
  rw_ui_key_state(d.ui, 100000, true);
  rw_ui_key_state(d.ui, RW_KEY_F12, true);
  update(&d);

  /* A view that does not care is not run. */
  m.watch = false;
  rw_ui_invalidate(d.ui);
  update(&d);
  settle(&d);
  runs = m.runs;
  rw_ui_key_state(d.ui, 'D', true);
  rw_ui_mods(d.ui, RW_MOD_CTRL);
  rw_ui_mods(d.ui, 0u);
  rw_ui_key_state(d.ui, 'D', false);
  CHECK(!update(&d));
  CHECK_INT(m.runs, runs);
  drive_end(&d);
}

/* ---- State ---- */

typedef struct store {
  size_t size;
  bool zeros, kept, shown, apart;
} store;

static void store_view(rw_ui *ui, void *user) {
  store *m = user;
  rw_id id = rw_make_id(ui, "store");
  double *data;
  if (!m->shown)
    return;
  data = rw_state_data(ui, id, m->size);
  m->zeros = m->kept = true;
  for (size_t i = 0u; i < m->size / sizeof(*data); ++i) {
    m->zeros = m->zeros && data[i] == 0.0;
    m->kept = m->kept && data[i] == (double)i + 1.0;
    data[i] = (double)i + 1.0;
  }
  for (int i = 0; i < 1000; ++i) /* the others do not move it */
    rw_state(ui, rw_child_id(id, "many") + (rw_id)i)[0] = i;
  for (size_t i = 0u; i < m->size / sizeof(*data); ++i)
    m->apart = data[i] == (double)i + 1.0;
  m->apart = m->apart && rw_state(ui, id)[0] == 0 && rw_state_data(ui, id, m->size) == data;
}

static void test_state(void) {
  store m = {.size = 5000u, .shown = true};
  driver d = drive(store_view, &m);
  CHECK(m.zeros && m.apart);
  rw_ui_invalidate(d.ui);
  update(&d);
  CHECK(m.kept && m.apart);
  m.size = 800u;
  rw_ui_invalidate(d.ui);
  update(&d);
  CHECK(m.zeros && m.apart);
  m.shown = false;
  for (int i = 0; i < 9000; ++i) {
    rw_ui_invalidate(d.ui);
    update(&d);
  }
  m.shown = true;
  rw_ui_invalidate(d.ui);
  update(&d);
  CHECK(m.zeros); /* forgotten by now */
  m.size = 0u;
  rw_ui_invalidate(d.ui);
  update(&d);
  drive_end(&d);
}

/* ---- Popups in popups ---- */

typedef struct menus {
  int chosen, choice, behind, outside;
  bool dialog, open[3], other, in_popup;
  rw_rect r_menu, r_plain, r_sub, r_deep, r_first, r_second, r_leaf, r_select, r_option, r_behind;
  rw_rect r_custom, r_other;
} menus;

static void menus_view(rw_ui *ui, void *user) {
  static const char *const items[] = {"One", "Two", "Three"};
  menus *m = user;
  rw_id custom, other = rw_make_id(ui, "other");
  rw_interaction it;
  m->open[0] = m->open[1] = m->open[2] = false;
  m->behind += rw_button(ui, "Behind");
  m->r_behind = rw_last_rect(ui);
  RW_MENU(ui, "Menu") {
    m->open[0] = true;
    if (rw_menu_item(ui, "Plain"))
      m->chosen = 1;
    m->r_plain = rw_last_rect(ui);
    RW_SUBMENU(ui, "More") {
      m->open[1] = true;
      if (rw_menu_item(ui, "First"))
        m->chosen = 2;
      m->r_first = rw_last_rect(ui);
      RW_SUBMENU(ui, "Deeper") {
        m->open[2] = true;
        if (rw_menu_item(ui, "Leaf"))
          m->chosen = 3;
        m->r_leaf = rw_last_rect(ui);
      }
      m->r_deep = rw_last_rect(ui);
    }
    m->r_sub = rw_last_rect(ui);
    RW_SUBMENU(ui, "Others") {
      if (rw_menu_item(ui, "Second"))
        m->chosen = 4;
      m->r_second = rw_last_rect(ui);
    }
    m->r_other = rw_last_rect(ui);
  }
  if (!m->open[0])
    m->r_menu = rw_last_rect(ui);

  /* A popup with a widget in it that has a popup. */
  custom = rw_child_id(rw_make_id(ui, "custom"), "popup");
  it = rw_interact(ui, custom + 1u, rw_layout(ui, 100, 24), 0u);
  m->r_custom = rw_last_rect(ui);
  if (it.clicked)
    rw_popup_open(ui, custom);
  m->in_popup = rw_popup_begin(ui, custom, m->r_custom, 160);
  if (m->in_popup) {
    rw_select(ui, "##choice", items, 3, &m->choice);
    m->r_select = rw_last_rect(ui);
    if (rw_button(ui, "Other"))
      rw_popup_open(ui, other); /* which is not in this one */
    m->r_option = rw_last_rect(ui);
    rw_popup_end(ui);
  }
  m->other = rw_popup_begin(ui, other, m->r_custom, 80);
  if (m->other) {
    rw_text(ui, "Other");
    rw_popup_end(ui);
  }
}

static void rest(driver *d, rw_rect r) {
  move_to(d, r.x + r.w / 2, r.y + r.h / 2);
  for (int i = 0; i < 30; ++i)
    wait_ms(d, 20);
}

static void test_menus(void) {
  menus m = {0};
  driver d = drive(menus_view, &m);

  rw_ui_set_viewport(d.ui, 700, 300, 1.0f);
  update(&d);

  /* With the pointer alone. */
  click(&d, m.r_menu);
  settle(&d);
  CHECK(m.open[0] && !m.open[1]);
  move_to(&d, m.r_sub.x + 9, m.r_sub.y + 9);
  CHECK(!m.open[1]);
  rest(&d, m.r_sub);
  CHECK(m.open[0] && m.open[1] && !m.open[2]);
  CHECK(m.r_first.x > m.r_sub.x + m.r_sub.w && m.r_first.y == m.r_sub.y);
  move_to(&d, m.r_plain.x + 9, m.r_plain.y + 9); /* on the way to it */
  CHECK(m.open[1]);
  rest(&d, m.r_deep);
  CHECK(m.open[0] && m.open[1] && m.open[2]);
  rest(&d, m.r_other); /* takes the place of the first one, and of what belongs to it */
  CHECK(m.open[0] && !m.open[1] && !m.open[2] && m.r_second.w > 0);
  rest(&d, m.r_plain);
  CHECK(m.open[0]);
  CHECK_INT(rw_ui_wake_delay(d.ui, d.now), -1);
  rest(&d, m.r_sub);
  rest(&d, m.r_deep);
  click(&d, m.r_leaf);
  CHECK_INT(m.chosen, 3);
  CHECK(!m.open[0] && !m.open[1] && !m.open[2]);

  /* With clicks, as fingers do. */
  click(&d, m.r_menu);
  click(&d, m.r_sub);
  CHECK(m.open[1]);
  click(&d, m.r_sub); /* stays open */
  CHECK(m.open[1]);
  click(&d, m.r_first);
  CHECK(m.chosen == 2 && !m.open[0]);

  /* Escape goes back one step, a click elsewhere leaves. */
  click(&d, m.r_menu);
  click(&d, m.r_sub);
  click(&d, m.r_deep);
  CHECK(m.open[2]);
  key(&d, RW_KEY_ESCAPE, 0u);
  CHECK(m.open[1] && !m.open[2]);
  rw_ui_pointer_leave(d.ui);
  key(&d, RW_KEY_ESCAPE, 0u);
  CHECK(m.open[0] && !m.open[1]);
  click(&d, m.r_sub);
  CHECK(m.open[1]);
  click(&d, (rw_rect){680, 290, 2, 2});
  CHECK(!m.open[0] && !m.open[1]);
  click(&d, m.r_menu);
  click(&d, m.r_sub);
  click(&d, m.r_plain);
  CHECK(m.chosen == 1 && !m.open[0]);
  CHECK_INT(m.behind, 0);

  /* A selection inside a popup. */
  click(&d, m.r_custom);
  CHECK(m.in_popup);
  click(&d, m.r_select);
  settle(&d);
  click(&d, (rw_rect){m.r_select.x + 10, m.r_select.y + m.r_select.h + 8 + 24, 10, 20});
  CHECK_INT(m.choice, 1);
  CHECK(m.in_popup);
  click(&d, m.r_select);
  key(&d, RW_KEY_ESCAPE, 0u);
  CHECK(m.in_popup);
  click(&d, m.r_select);
  click(&d, (rw_rect){680, 290, 2, 2}); /* closes the selection only */
  CHECK(m.in_popup);
  click(&d, m.r_option);
  CHECK(!m.in_popup && m.other); /* one that is built elsewhere takes its place */
  key(&d, RW_KEY_ESCAPE, 0u);
  CHECK(!m.other);

  CHECK_INT(m.behind, 0);

  /* No space on the right, and none below. */
  rw_ui_set_viewport(d.ui, 330, 130, 1.0f);
  update(&d);
  click(&d, m.r_menu);
  click(&d, m.r_sub);
  CHECK(m.open[1] && m.r_first.x >= 0 && m.r_first.x + m.r_first.w <= 330);
  click(&d, m.r_deep);
  CHECK(m.open[2] && m.r_leaf.x < m.r_deep.x);
  CHECK(m.r_leaf.y + m.r_leaf.h <= 130);
  drive_end(&d);
}

#define DEEPEST 20

typedef struct depths {
  rw_rect more[DEEPEST + 1];
  int open; /* how many there are */
} depths;

static void bottomless(rw_ui *ui, depths *m, int level) {
  RW_SUBMENU(ui, "More") {
    rw_menu_item(ui, "Item");
    m->open = level + 1;
    if (level < DEEPEST)
      bottomless(ui, m, level + 1);
  }
  m->more[level] = rw_last_rect(ui);
}

static void bottomless_view(rw_ui *ui, void *user) {
  depths *m = user;
  m->open = 0;
  RW_MENU(ui, "Menu") { bottomless(ui, m, 0); }
}

/* More of them than there can be: the last one does not open. */
static void test_depth(void) {
  depths m = {0};
  driver d = drive(bottomless_view, &m);
  click(&d, (rw_rect){20, 20, 2, 2});
  for (int i = 0; i < 12; ++i) {
    click(&d, m.more[m.open]);
    settle(&d);
    CHECK_INT(m.open, i < 7 ? i + 1 : 7);
  }
  drive_end(&d);
}

/* ---- Other threads ---- */

static void count_wakes(void *ctx) { ++*(int *)ctx; }

static void test_wake(void) {
  int wakes = 0;
  driver d = drive(store_view, &(store){0});
  rw_wake(d.ui); /* without a window */
  rw_ui_set_waker(d.ui, count_wakes, &wakes);
  rw_wake(d.ui);
  CHECK_INT(wakes, 1);
  drive_end(&d);
}

/* ---- Everything at once ---- */

typedef struct mixture {
  int page; /* first: chosen by the test */
  menus menus;
  map map;
  keys keys;
  fields fields;
  depths depths;
} mixture;

static void mixture_view(rw_ui *ui, void *user) {
  mixture *m = user;
  m->keys.watch = true;
  m->map.covered = m->page == 1;
  menus_view(ui, &m->menus);
  keys_view(ui, &m->keys);
  if (rw_key_held(ui, 'C') && rw_key_released(ui, 'V'))
    m->keys.dialog = m->fields.dialog = true;
  if (m->page == 2)
    fields_view(ui, &m->fields);
  RW_CONTEXT_MENU(ui, "context") { bottomless(ui, &m->depths, DEEPEST - 3); }
  map_view(ui, &m->map);
}

/* ---- Where a context menu opens ---- */

typedef struct placed {
  rw_rect item;
} placed;

static void placed_view(rw_ui *ui, void *user) {
  placed *m = user;
  RW_COL(ui) {
    rw_interact(ui, rw_make_id(ui, "area"), rw_layout(ui, RW_FILL, 200), 0u);
    m->item = (rw_rect){0, 0, 0, 0};
    RW_CONTEXT_MENU(ui, "menu") {
      rw_menu_item(ui, "First");
      m->item = rw_last_rect(ui);
      rw_menu_item(ui, "Second");
    }
  }
}

/* Below the pointer, and it stays there. */
static void test_place(void) {
  placed m = {0};
  driver d = drive(placed_view, &m);
  for (int i = 0; i < 3; ++i) {
    int x = 40 + 50 * i, y = 30 + 40 * i;
    rw_ui_context_click(d.ui, x, y);
    for (int k = 0; k < 3; ++k) {
      update(&d);
      rw_ui_invalidate(d.ui);
      CHECK(m.item.x >= x && m.item.x < x + 10 && m.item.y >= y && m.item.y < y + 14);
    }
    key(&d, RW_KEY_ESCAPE, 0u);
    CHECK_INT(m.item.w, 0);
  }
  drive_end(&d);
}

void test_primitives(void) {
  mixture m = {0};
  test_focus();
  test_wheel();
  test_buttons();
  test_keys();
  test_state();
  test_menus();
  test_depth();
  test_place();
  test_wake();
  test_fuzz(mixture_view, &m, 3, 21u, 8000);
}
