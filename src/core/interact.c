/* How the user interacts with a widget, and which keys were pressed. */
#include "internal.h"

#include <limits.h>

/* ---- Interaction ---- */

bool rwi_focus_stop(rw_ui *ui, rw_id id, unsigned flags, rw_interaction *it) {
  bool reached = false;
  rwi_tab_stop *t = RWI_PUSH(ui->tab_stops);
  t->id = id;
  t->flags = flags;
  t->layer = ui->layer;
  if (ui->focus_next || ui->focus_wanted == id) {
    ui->focus_next = false;
    ui->focus_wanted = 0u;
    rwi_set_focus(ui, id, flags, true);
    ui->again = true;
  }
  if (ui->focus == id) {
    if (ui->focus_flags != flags) { /* for example no longer read-only */
      ui->focus_flags = flags;
      rwi_new_text_session(ui);
    }
    ui->focus_seen = true;
    ui->focus_layer = ui->layer;
    it->focused = true;
    it->focus_ring = ui->focus_ring;
    reached = ui->focus_reveal;
    ui->focus_reveal = false;
  }
  return reached;
}

rw_interaction rw_interact(rw_ui *ui, rw_id id, rw_rect r, unsigned flags) {
  rw_interaction it = {0};
  rw_rect seen = rw_intersect(r, ui->clip);

  ui->last_id = id;
  ui->last_rect = r;
  ui->last_hovered = false;
  it.mouse_x = ui->mx;
  it.mouse_y = ui->my;
  if (flags & RW_OPTION)
    rwi_option_add(ui, id, r, flags, &it);
  if (ui->disabled || ui->inert)
    return it;
  if ((flags & RW_FOCUSABLE) && rwi_focus_stop(ui, id, flags, &it))
    rw_reveal(ui, r);
  if (seen.w > 0 && seen.h > 0) {
    rwi_hit *h = RWI_PUSH(ui->hits);
    h->rect = seen;
    h->id = id;
    h->flags = flags;
    h->layer = ui->layer;
    if (flags & RW_WHEEL) {
      rwi_region *region = RWI_PUSH(ui->regions);
      region->rect = seen;
      region->layer = ui->layer;
      region->state = NULL;
      region->id = id;
    }
  }
  if (ui->active == id)
    ui->active_seen = true;

  it.hovered = ui->hot == id && (ui->active == 0u || ui->active == id);
  it.held = ui->active == id && ((flags & RW_DRAGGABLE) || ui->hot == id);
  it.pressed = ui->in.pressed == id;
  it.clicked = ui->in.clicked == id;
  it.released = ui->in.let_go == id;
  it.by_key = it.clicked && ui->in.by_key;
  it.click_count = it.pressed ? ui->click_count : 0;
  if (it.pressed || it.held || it.released) {
    it.moved = ui->strayed;
    it.button = (rw_mouse_button)ui->button;
  }
  if (ui->in.wheel == id) {
    it.wheel_x = ui->in.wheel_x;
    it.wheel_y = ui->in.wheel_y;
  }
  if (it.pressed || it.clicked || it.released || it.wheel_x || it.wheel_y)
    ui->again = true; /* the view may change its state now */
  ui->last_hovered = it.hovered;
  return it;
}

void rw_again(rw_ui *ui) { ui->again = true; }
void rw_set_cursor(rw_ui *ui, rw_cursor cursor) { ui->cursor = cursor; }
void rw_set_caret(rw_ui *ui, rw_rect caret) { ui->caret = caret; }

bool rw_has_focus(const rw_ui *ui, rw_id id) { return id != 0u && ui->focus == id; }
bool rw_hovered(rw_ui *ui) { return ui->last_hovered; }
int rw_hover_ms(const rw_ui *ui) {
  uint64_t ms = ui->now - ui->hot_since;
  return !ui->last_hovered ? -1 : ms < INT_MAX ? (int)ms : INT_MAX;
}
bool rw_focused(rw_ui *ui) { return ui->last_id != 0u && ui->last_id == ui->focus; }
bool rw_context_clicked(rw_ui *ui) {
  bool clicked =
      ui->in.context != 0u && ui->in.context == ui->last_id && !ui->disabled && !ui->inert;
  if (clicked) {
    ui->again = true;
    ui->active = 0u; /* a finger still on the screen does not click as well */
    ui->active_flags = 0u;
    ui->down = false;
  }
  return clicked;
}
rw_rect rw_last_rect(rw_ui *ui) { return ui->last_rect; }
rw_id rw_last_id(const rw_ui *ui) { return ui->last_id; }
void rw_mouse_pos(const rw_ui *ui, int *x, int *y) {
  *x = ui->mx;
  *y = ui->my;
}

void rw_disabled_begin(rw_ui *ui, bool disabled) {
  ui->disabled_stack = (ui->disabled_stack << 1) | (ui->disabled ? 1u : 0u);
  ui->disabled = ui->disabled || disabled;
}

void rw_disabled_end(rw_ui *ui) {
  ui->disabled = (ui->disabled_stack & 1u) != 0u;
  ui->disabled_stack >>= 1;
}

/* ---- Keyboard ---- */

static bool is_punctuation(int key) {
  return key > ' ' && key < 127 && !(key >= '0' && key <= '9') && !(key >= 'A' && key <= 'Z');
}

bool rw_take_key(rw_ui *ui, unsigned mods, int key) {
  unsigned pressed = ui->in.mods;
  if (ui->in.key != key || key == RW_KEY_NONE || ui->in.key_taken)
    return false;
  if (is_punctuation(key))
    pressed &= ~(unsigned)RW_MOD_SHIFT; /* '+' needs Shift on some keyboards only */
  if (pressed != mods)
    return false;
  ui->in.key_taken = true;
  ui->again = true;
  return true;
}

const char *rw_take_text(rw_ui *ui) {
  if (ui->in.text[0])
    ui->again = true;
  return ui->in.text;
}

/* Keys a focused text field needs for itself. */
static bool is_editing_key(unsigned mods, int key) {
  if (mods & RW_MOD_ALT)
    return false;
  if (mods & RW_MOD_CTRL)
    return key == 'A' || key == 'C' || key == 'V' || key == 'X' || key == 'Y' || key == 'Z' ||
           key == RW_KEY_LEFT || key == RW_KEY_RIGHT || key == RW_KEY_HOME || key == RW_KEY_END ||
           key == RW_KEY_BACKSPACE || key == RW_KEY_DELETE;
  return key < 256 || (key >= RW_KEY_UP && key <= RW_KEY_RIGHT) || key == RW_KEY_HOME ||
         key == RW_KEY_END || key == RW_KEY_ENTER || key == RW_KEY_BACKSPACE ||
         key == RW_KEY_DELETE;
}

/* The key means nothing to what is being built. */
static bool is_out_of_reach(const rw_ui *ui, unsigned mods, int key) {
  return ui->disabled || ui->layer < ui->floor || (ui->focus_flags & RW_ALL_KEYS) ||
         ((ui->focus_flags & RW_TEXT_INPUT) && is_editing_key(mods, key));
}

bool rw_shortcut(rw_ui *ui, unsigned mods, int key) {
  return !is_out_of_reach(ui, mods, key) && rw_take_key(ui, mods, key);
}

static bool bit(const uint32_t *keys, int key) {
  return key > 0 && key < RWI_KEYS && (keys[key / 32] >> (key % 32) & 1u);
}

bool rw_key_held(rw_ui *ui, int key) {
  ui->watches_keys = true;
  return bit(ui->held, key) && !is_out_of_reach(ui, ui->mods, key);
}

bool rw_key_released(rw_ui *ui, int key) {
  bool released = bit(ui->in.released, key) && !is_out_of_reach(ui, ui->mods, key);
  ui->watches_keys = true;
  ui->again = ui->again || released;
  return released;
}

int rw_take_any_key(rw_ui *ui, unsigned *mods) {
  if (ui->in.key_taken || ui->in.key == RW_KEY_NONE || ui->in.key == RW_KEY_BACK)
    return RW_KEY_NONE;
  ui->in.key_taken = true;
  ui->again = true;
  *mods = ui->in.mods;
  return ui->in.key;
}

int rw_take_released_key(rw_ui *ui) {
  ui->watches_keys = true;
  for (int key = 1; key < RWI_KEYS; ++key) {
    if (bit(ui->in.released, key)) {
      ui->in.released[key / 32] &= ~(1u << (key % 32));
      ui->again = true;
      return key;
    }
  }
  return RW_KEY_NONE;
}

unsigned rw_mods(rw_ui *ui) {
  ui->watches_keys = true;
  return ui->in.key ? ui->in.mods : ui->mods;
}

bool rw_back_pressed(rw_ui *ui) {
  return rw_shortcut(ui, 0u, RW_KEY_ESCAPE) || rw_shortcut(ui, 0u, RW_KEY_BACK);
}

void rw_focus_next(rw_ui *ui) { ui->focus_next = true; }

void rw_focus(rw_ui *ui, rw_id id) {
  if (ui->focus == id || (id && ui->focus_wanted == id))
    return;
  if (id)
    ui->focus_wanted = id;
  else
    rwi_set_focus(ui, 0u, 0u, false);
  ui->again = true;
}
