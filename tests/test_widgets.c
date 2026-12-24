/* Behaviour of the built-in components. */
#include "test.h"

#include <razorwings/drag.h>

#include <stdlib.h>

/* ---- Text fields ---- */

typedef struct form {
  char name[32], notes[128], secret[16];
  int changes, submits;
  bool open;
  rw_rect r_name, r_notes, r_secret;
} form;

static void form_view(rw_ui *ui, void *user) {
  form *m = user;
  m->changes += rw_input(ui, "Name", m->name, sizeof(m->name));
  m->r_name = rw_last_rect(ui);
  m->submits += rw_submitted(ui);
  m->changes += rw_input_ex(ui, "Notes", m->notes, sizeof(m->notes), (rw_input_opts){.lines = 3});
  m->r_notes = rw_last_rect(ui);
  rw_input_ex(ui, "Secret", m->secret, sizeof(m->secret), (rw_input_opts){.password = true});
  m->r_secret = rw_last_rect(ui);
}

static void test_input(void) {
  form m = {0};
  driver d = drive(form_view, &m);
  CHECK(!rw_ui_wants_text(d.ui));
  CHECK_INT(rw_ui_get_caret(d.ui).h, 0);
  type(&d, "lost"); /* nothing has the focus */
  CHECK_STR(m.name, "");

  click(&d, m.r_name);
  CHECK(rw_ui_wants_text(d.ui));
  type(&d, "Zo\xc3\xab!");
  CHECK_STR(m.name, "Zo\xc3\xab!");
  CHECK_INT(rw_ui_get_caret(d.ui).x, m.r_name.x + 8 + rw_text_width(NULL, m.name, strlen(m.name)));
  CHECK_INT(rw_ui_get_caret(d.ui).h, RW_TEXT_H);
  CHECK_INT(m.changes, 5 - 1 + 0);
  key(&d, RW_KEY_BACKSPACE, 0u);
  key(&d, RW_KEY_BACKSPACE, 0u);
  CHECK_STR(m.name, "Zo");
  key(&d, RW_KEY_HOME, 0u);
  key(&d, RW_KEY_RIGHT, RW_MOD_SHIFT);
  type(&d, "B");
  CHECK_STR(m.name, "Bo");
  key(&d, RW_KEY_ENTER, 0u);
  CHECK_INT(m.submits, 1);

  /* Clipboard */
  key(&d, 'a', RW_MOD_CTRL);
  key(&d, 'c', RW_MOD_CTRL);
  key(&d, RW_KEY_END, 0u);
  key(&d, 'v', RW_MOD_CTRL);
  CHECK_STR(m.name, "BoBo");
  key(&d, 'a', RW_MOD_CTRL);
  key(&d, 'x', RW_MOD_CTRL);
  CHECK_STR(m.name, "");

  /* Tab selects everything, typing replaces it. */
  strcpy(m.notes, "old");
  key(&d, RW_KEY_TAB, 0u);
  type(&d, "a");
  CHECK_STR(m.notes, "a");
  key(&d, RW_KEY_ENTER, 0u);
  type(&d, "bc");
  CHECK_STR(m.notes, "a\nbc");
  key(&d, RW_KEY_UP, 0u);
  type(&d, "1");
  CHECK_STR(m.notes, "a1\nbc");
  key(&d, RW_KEY_DOWN, 0u);
  type(&d, "2");
  CHECK_STR(m.notes, "a1\nbc2");

  /* A password cannot be copied. */
  key(&d, 'a', RW_MOD_CTRL);
  key(&d, 'c', RW_MOD_CTRL);
  click(&d, m.r_secret);
  type(&d, "pw");
  key(&d, 'a', RW_MOD_CTRL);
  key(&d, 'c', RW_MOD_CTRL);
  key(&d, 'x', RW_MOD_CTRL);
  CHECK_STR(m.secret, "pw");
  key(&d, 'v', RW_MOD_CTRL);
  CHECK_STR(m.secret, "a1 bc2");

  /* The caret blinks: the UI asks to be woken up. */
  CHECK(rw_ui_wake_delay(d.ui, d.now) > 0);
  drive_end(&d);
}

static void test_input_mouse(void) {
  form m = {.name = "hello big world"};
  driver d = drive(form_view, &m);
  int x = m.r_name.x + 8, y = m.r_name.y + m.r_name.h / 2;
  int from = x + rw_text_width(NULL, m.name, 6u), to = x + rw_text_width(NULL, m.name, 9u);

  press(&d, from, y); /* drag over "big" */
  move_to(&d, to, y);
  release(&d, to, y);
  type(&d, "X");
  CHECK_STR(m.name, "hello X world");

  d.now += 1000u;
  press(&d, x + 10, y);
  release(&d, x + 10, y);
  press(&d, x + 10, y); /* double click */
  move_to(&d, x + 11, y);
  release(&d, x + 11, y);
  type(&d, "Y");
  CHECK_STR(m.name, "Y X world");
  drive_end(&d);
}

static void rename_view(rw_ui *ui, void *user) {
  form *m = user;
  if (rw_shortcut(ui, 0u, 'N')) {
    m->open = true;
    rw_focus_next(ui);
  }
  if (m->open)
    rw_input(ui, "##name", m->name, sizeof(m->name));
}

static void test_shortcut_into_field(void) {
  form m = {0};
  driver d = drive(rename_view, &m);
  type(&d, "n");
  CHECK(m.open);
  CHECK(rw_ui_wants_text(d.ui));
  CHECK_STR(m.name, ""); /* the "n" was the shortcut */
  type(&d, "nn");
  CHECK_STR(m.name, "nn");
  drive_end(&d);
}

/* ---- Values and choices ---- */

typedef struct values {
  bool check, power, open;
  int radio, tab, choice, level, copies, changes;
  float volume;
  rw_rect r_check, r_power, r_radio, r_choice, r_level, r_volume;
} values;

static void values_view(rw_ui *ui, void *user) {
  static const char *const names[] = {"One", "Two", "Three"};
  values *m = user;
  RW_ROW(ui) {
    m->changes += rw_checkbox(ui, "Check", &m->check);
    m->r_check = rw_last_rect(ui);
    m->changes += rw_switch(ui, "Power", &m->power);
    m->r_power = rw_last_rect(ui);
    m->changes += rw_radio(ui, "Third", &m->radio, 2);
    m->r_radio = rw_last_rect(ui);
  }
  m->changes += rw_tabs(ui, names, 3, &m->tab);
  m->changes += rw_select(ui, "Choice", names, 3, &m->choice);
  m->r_choice = rw_last_rect(ui);
  m->changes += rw_slider_int(ui, "Level", &m->level, 0, 10);
  m->r_level = rw_last_rect(ui);
  m->changes += rw_slider(ui, "Volume", &m->volume, -1.0f, 1.0f);
  m->r_volume = rw_last_rect(ui);
  m->changes += rw_stepper(ui, "Copies", &m->copies, 1, 3, 1);
}

static void test_values(void) {
  values m = {.copies = 1, .level = 99};
  driver d = drive(values_view, &m);
  CHECK_INT(m.changes, 0);
  CHECK_INT(m.level, 99); /* only the user changes values */

  click(&d, m.r_check);
  click(&d, m.r_power);
  click(&d, m.r_radio);
  CHECK(m.check && m.power);
  CHECK_INT(m.radio, 2);
  CHECK_INT(m.changes, 3);
  click(&d, m.r_radio); /* already selected */
  CHECK_INT(m.changes, 3);

  /* Slider: grab anywhere, drag past the end. */
  m.changes = 0;
  press(&d, m.r_level.x + m.r_level.w / 2, m.r_level.y + 8);
  CHECK_INT(m.level, 5);
  CHECK_INT(m.changes, 1);
  move_to(&d, m.r_level.x + m.r_level.w / 2 + 1, m.r_level.y + 8);
  CHECK_INT(m.changes, 1);
  move_to(&d, 5000, 0);
  release(&d, 5000, 0);
  CHECK_INT(m.level, 10);
  key(&d, RW_KEY_LEFT, 0u);
  CHECK_INT(m.level, 9);
  press(&d, m.r_volume.x, m.r_volume.y + 8);
  release(&d, m.r_volume.x, m.r_volume.y + 8);
  CHECK(m.volume == -1.0f);

  /* Drop-down with mouse and keyboard. */
  click(&d, m.r_choice);
  click(&d, (rw_rect){m.r_choice.x, m.r_choice.y + m.r_choice.h + 3 + 4 + 24, 50, 22});
  CHECK_INT(m.choice, 1);
  key(&d, RW_KEY_ENTER, 0u);
  key(&d, RW_KEY_DOWN, 0u);
  CHECK_INT(m.choice, 1);
  key(&d, RW_KEY_ENTER, 0u);
  CHECK_INT(m.choice, 2);
  key(&d, RW_KEY_UP, 0u); /* closed: changes directly */
  CHECK_INT(m.choice, 1);
  drive_end(&d);
}

/* ---- Everything at every width, with random input ---- */

void gallery_view(rw_ui *ui, void *user);
void inspector_view(rw_ui *ui, void *user);
void workbench_view(rw_ui *ui, void *user);
void board_view(rw_ui *ui, void *user);
void drawing_view(rw_ui *ui, void *user);
extern int board_state, drawing_state, gallery_state, inspector_state, workbench_state;

/* Whatever happens, partial repainting gives the same picture as painting everything. */
static bool shows_everything(driver *d, uint32_t *px, uint32_t *full, int w, int h) {
  const rw_rect *dirty;
  if (!update(d))
    return true;
  rw_ui_repaint(d->ui, px, w, RW_PIXEL_BGRX, &dirty);
  rw_ui_paint_rect(d->ui, full, w, RW_PIXEL_BGRX, (rw_rect){0, 0, w, h});
  return memcmp(px, full, (size_t)w * (size_t)h * sizeof(*px)) == 0;
}

/* Another program drags something over the window. */
static void from_outside(rw_ui *ui, int x, int y) {
  static const char files[] = "/tmp/one.txt\0/tmp/two.txt";
  const char *type = rand() % 4 ? RW_DRAG_FILES : RW_DRAG_TEXT;
  if (rand() % 4)
    rw_ui_drag_over(ui, type, x, y);
  if (rand() % 3 == 0)
    rw_ui_drag_leave(ui);
  else if (rand() % 2)
    rw_ui_drag_drop(ui, type, x, y, files, sizeof(files));
}

void test_fuzz(rw_view_fn view, void *user, int pages, unsigned seed, int steps) {
  static const int keys[] = {RW_KEY_TAB,
                             RW_KEY_ENTER,
                             RW_KEY_ESCAPE,
                             RW_KEY_DOWN,
                             RW_KEY_UP,
                             RW_KEY_LEFT,
                             RW_KEY_END,
                             RW_KEY_HOME,
                             RW_KEY_PAGE_DOWN,
                             RW_KEY_BACKSPACE,
                             'A',
                             'C',
                             'V',
                             '+',
                             '-',
                             ']'};
  uint32_t *px = calloc(900 * 700, sizeof(*px)), *full = calloc(900 * 700, sizeof(*px));
  long differences = 0;
  driver d = drive(view, user);
  int w = 400, h = 300;
  srand(seed);
  for (int i = 0; i < steps; ++i) {
    int x = rand() % w, y = rand() % h;
    switch (rand() % 10) {
    case 0:
      if (i % 5 == 0) {
        w = 1 + rand() % 900;
        h = 1 + rand() % 700;
        rw_ui_set_viewport(d.ui, w, h, (float)(1 + rand() % 3));
      } else if (rand() % 6 == 0) {
        rw_ui_keys_up(d.ui);
      } else {
        rw_ui_key_state(d.ui, keys[rand() % 16], rand() % 2);
        rw_ui_mods(d.ui, (unsigned)rand() % 8u);
      }
      break;
    case 1:
      *(int *)user = rand() % pages;
      rw_ui_invalidate(d.ui);
      break;
    case 2:
    case 3:
      rw_ui_key(d.ui, keys[rand() % 16], rand() % 4 ? 0u : RW_MOD_CTRL);
      break;
    case 4:
      if (rand() % 2)
        rw_ui_compose(d.ui, &"zhong'wen \xe4\xb8\xad"[rand() % 11], rand() % 14 - 1);
      else if (rand() % 4 == 0)
        rand() % 2 ? rw_ui_erase(d.ui, rand() % 5, rand() % 5)
                   : rw_ui_select(d.ui, rand() % 30 - 15, rand() % 30 - 15);
      else
        rw_ui_text(d.ui, "\xe4\xb8\xad x");
      break;
    case 5:
      if (rand() % 3 == 0) {
        rw_mouse_button b = rand() % 2 ? RW_BUTTON_RIGHT : RW_BUTTON_MIDDLE;
        rw_ui_button_down(d.ui, b, x, y);
        if (rand() % 2)
          rw_ui_pointer_move(d.ui, rand() % w, rand() % h);
        if (rand() % 8)
          rw_ui_button_up(d.ui, b, x, y);
      } else if (rand() % 2)
        rw_ui_wheel_x(d.ui, (float)(rand() % 9 - 4));
      else
        rw_ui_wheel(d.ui, (float)(rand() % 9 - 4));
      break;
    case 6:
      if (rand() % 2)
        rw_ui_pointer_leave(d.ui);
      else
        from_outside(d.ui, x, y);
      break;
    case 7: /* on the way, for some pictures */
      rand() % 3 ? rw_ui_pointer_down(d.ui, x, y) : rw_ui_touch_down(d.ui, x, y);
      if (rand() % 3 == 0)
        rw_ui_context_click(d.ui, x, y);
      for (int k = rand() % 9; k > 0; --k) {
        rw_ui_pointer_move(d.ui, x += rand() % 41 - 20, y += rand() % 61 - 30);
        d.now += (uint64_t)(rand() % 20);
        differences += !shows_everything(&d, px, full, w, h);
      }
      if (rand() % 8)
        rw_ui_pointer_up(d.ui, x, y);
      break;
    default:
      rw_ui_pointer_down(d.ui, x, y);
      if (rand() % 3 == 0)
        rw_ui_pointer_move(d.ui, rand() % w, rand() % h);
      if (rand() % 8)
        rw_ui_pointer_up(d.ui, x, y);
      break;
    }
    d.now += (uint64_t)(rand() % (rand() % 2 ? 300 : 40));
    differences += !shows_everything(&d, px, full, w, h);
  }
  CHECK_INT(differences, 0);
  drive_end(&d);
  free(px);
  free(full);
}

void test_widgets(void) {
  test_input();
  test_input_mouse();
  test_shortcut_into_field();
  test_values();
}

static void fuzz(rw_view_fn view, void *user, int pages) { test_fuzz(view, user, pages, 7u, 6000); }

/* In parts that can run side by side. */
#define PART(name, view, state, pages, seed, steps)                                                \
  void test_##name(void) { test_fuzz(view, state, pages, seed, steps); }
PART(board_0, board_view, &board_state, 3, 11u, 2500)
PART(board_1, board_view, &board_state, 3, 12u, 2500)
PART(board_2, board_view, &board_state, 3, 13u, 2500)
PART(board_3, board_view, &board_state, 3, 14u, 2500)
PART(board_4, board_view, &board_state, 3, 15u, 2500)
PART(board_5, board_view, &board_state, 3, 16u, 2500)
PART(drawing_0, drawing_view, &drawing_state, 2, 7u, 400)
PART(drawing_1, drawing_view, &drawing_state, 2, 8u, 400)
PART(drawing_2, drawing_view, &drawing_state, 2, 9u, 400)
PART(drawing_3, drawing_view, &drawing_state, 2, 10u, 400)
PART(drawing_4, drawing_view, &drawing_state, 2, 17u, 400)
PART(drawing_5, drawing_view, &drawing_state, 2, 18u, 400)
PART(drawing_6, drawing_view, &drawing_state, 2, 19u, 400)
PART(drawing_7, drawing_view, &drawing_state, 2, 20u, 400)
PART(drawing_8, drawing_view, &drawing_state, 2, 21u, 400)
PART(drawing_9, drawing_view, &drawing_state, 2, 22u, 400)
PART(drawing_10, drawing_view, &drawing_state, 2, 23u, 400)
PART(drawing_11, drawing_view, &drawing_state, 2, 24u, 400)
PART(drawing_12, drawing_view, &drawing_state, 2, 25u, 400)
PART(drawing_13, drawing_view, &drawing_state, 2, 26u, 400)
PART(drawing_14, drawing_view, &drawing_state, 2, 27u, 400)
PART(drawing_15, drawing_view, &drawing_state, 2, 28u, 400)
PART(workbench_0, workbench_view, &workbench_state, 2, 7u, 1500)
PART(workbench_1, workbench_view, &workbench_state, 2, 8u, 1500)
PART(workbench_2, workbench_view, &workbench_state, 2, 9u, 1500)
PART(workbench_3, workbench_view, &workbench_state, 2, 10u, 1500)
PART(gallery_0, gallery_view, &gallery_state, 6, 7u, 4000)
PART(gallery_1, gallery_view, &gallery_state, 6, 8u, 4000)
PART(gallery_2, gallery_view, &gallery_state, 6, 9u, 4000)
PART(gallery_3, gallery_view, &gallery_state, 6, 10u, 4000)
PART(inspector, inspector_view, &inspector_state, 2, 7u, 6000)
