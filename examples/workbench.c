/* A complex layout: resizable panes, a tree, aligned columns, a wide table that scrolls both ways,
 * and a log with thousands of entries of different heights. */
#include <razorwings/razorwings.h>

#include <stdio.h>
#include <string.h>

/* ---- Model ---- */

typedef struct node {
  const char *name;
  int depth; /* children follow their folder */
  bool folder;
} node;

static const node scene[] = {
    {"World", 0, true},       {"Sun", 1, false},     {"Terrain", 1, false}, {"Village", 1, true},
    {"Mill", 2, false},       {"Well", 2, false},    {"Houses", 2, true},   {"House 1", 3, false},
    {"House 2", 3, false},    {"House 3", 3, false}, {"Bridge", 1, false},  {"Interface", 0, true},
    {"Health bar", 1, false}, {"Minimap", 1, false}};
enum { NODES = sizeof(scene) / sizeof(scene[0]), LOG_MAX = 5000 };

typedef struct workbench {
  int tab;
  int side, props, console; /* sizes of the panes */
  int selected;
  int log_count;
  float x, y;
  int layer;
  bool visible, shadow, follow;
  char name[32];
} workbench;

static void select_node(workbench *w, int i) {
  w->selected = i;
  (void)snprintf(w->name, sizeof(w->name), "%s", scene[i].name);
}

/* ---- Panes ---- */

static void node_menu(rw_ui *ui, const node *n) {
  RW_CONTEXT_MENU(ui, "node") {
    if (rw_menu_item(ui, "Copy name"))
      rw_copy(ui, n->name);
    if (rw_menu_item(ui, "Duplicate with all children"))
      rw_toastf(ui, RW_TONE_SUCCESS, "Duplicated %s", n->name);
    RW_SUBMENU(ui, "Move to") {
      for (int i = 0; i < NODES; ++i)
        if (scene[i].folder && rw_menu_item(ui, scene[i].name))
          rw_toastf(ui, RW_TONE_SUCCESS, "Moved %s to %s", n->name, scene[i].name);
    }
    if (rw_menu_item(ui, "Delete"))
      rw_toastf(ui, RW_TONE_DANGER, "%s is needed", n->name);
  }
}

/* Builds the children of a folder; returns the index after them. */
static int branch(rw_ui *ui, workbench *w, int i, int depth, bool shown) {
  while (i < NODES && scene[i].depth == depth) {
    const node *n = &scene[i];
    int at = i++;
    if (n->folder) {
      bool open = shown && rw_tree_begin(ui, n->name, true);
      i = branch(ui, w, i, depth + 1, open);
      if (open)
        rw_tree_end(ui);
    } else if (shown) {
      if (rw_item(ui, n->name, NULL, RW_TONE_NEUTRAL, w->selected == at))
        select_node(w, at);
      rw_push_id_int(ui, at);
      node_menu(ui, n);
      rw_pop_id(ui);
    }
  }
  return i;
}

static void table_pane(rw_ui *ui) {
  static const rw_column columns[] = {{"Asset", 150, false},   {"Type", 100, false},
                                      {"Vertices", 100, true}, {"Texture", 220, false},
                                      {"Memory", 90, true},    {"Status", 120, false}};
  static const char *const kinds[] = {"Mesh", "Sprite", "Sound", "Script"};
  rw_scroll_begin_ex(ui, "assets", (rw_scroll_opts){.content_w = 800});
  rw_table t = rw_table_begin(ui, columns, 6);
  rw_list rows = rw_list_begin(ui, 10000, rw_table_row_h(ui));
  while (rw_list_next(ui, &rows)) {
    int i = rows.index;
    rw_table_row(ui, &t, false);
    rw_table_cellf(ui, &t, "asset_%04d", i);
    rw_table_cell(ui, &t, kinds[i % 4]);
    rw_table_cellf(ui, &t, "%d", i * 7919 % 20000);
    rw_table_cellf(ui, &t, "textures/atlas_%02d.png", i % 37);
    rw_table_cellf(ui, &t, "%d KB", 4 + i * 31 % 900);
    rw_table_cell_tone(ui, &t, i % 9 ? RW_TONE_SUCCESS : RW_TONE_WARNING,
                       i % 9 ? "ready" : "stale");
  }
  rw_table_end(ui);
  rw_scroll_end(ui);
}

static void scene_pane(rw_ui *ui) {
  RW_CARD(ui) {
    rw_title(ui, "Village");
    rw_text_muted(ui, "The badge and the buttons are anchored to the corners of this card.");
    rw_space(ui, 90);
    rw_anchor(ui, RW_ALIGN_END, RW_ALIGN_START, 0, 0);
    RW_ROW(ui) rw_badge(ui, RW_TONE_ACCENT, "LIVE");
    rw_anchor(ui, RW_ALIGN_END, RW_ALIGN_END, 0, 0);
    RW_ROW(ui) {
      rw_icon_button(ui, "zoom out", &rw_icon_minus);
      rw_icon_button(ui, "zoom in", &rw_icon_plus);
    }
  }
}

static void console_pane(rw_ui *ui, workbench *w) {
  static const char *const lines[] = {
      "Loaded scene", "Compiled 12 shaders in 340 ms",
      "Texture atlas_07.png is larger than 2048 pixels and has been scaled down. Consider "
      "splitting "
      "it, or mark it as streaming if it is only seen from a distance.",
      "Autosave"};
  RW_ROW(ui) {
    rw_text(ui, "Console");
    rw_text_muted(ui, "lazy");
    rw_spacer(ui);
    rw_checkbox(ui, "Follow", &w->follow);
    if (rw_button(ui, "Add") && w->log_count < LOG_MAX)
      ++w->log_count;
  }
  rw_scroll_begin_ex(ui, "log", (rw_scroll_opts){.follow_end = w->follow});
  rw_set_gap(ui, 4);
  for (int i = 0; i < w->log_count; ++i) {
    rw_push_id_int(ui, i);
    RW_LAZY(ui, 16) {
      static const int columns[] = {60, RW_FILL};
      RW_COLUMNS(ui, columns) {
        rw_set_align(ui, RW_ALIGN_START);
        rw_textf(ui, "%d", i + 1);
        rw_text_tone(ui, i % 4 == 2 ? RW_TONE_WARNING : RW_TONE_NEUTRAL, lines[i % 4]);
      }
    }
    rw_pop_id(ui);
  }
  rw_scroll_end(ui);
}

static void properties_pane(rw_ui *ui, workbench *w) {
  static const char *const layers[] = {"Background", "Default", "Foreground"};
  static const int form[] = {RW_FIT, RW_FILL};
  rw_section(ui, "PROPERTIES", NULL);
  RW_SCROLL(ui, "properties") {
    RW_COLUMNS(ui, form) {
      rw_text(ui, "Name");
      rw_input(ui, "##name", w->name, sizeof(w->name));
      rw_text(ui, "Position X");
      rw_slider(ui, "##x", &w->x, -100.0f, 100.0f);
      rw_text(ui, "Y");
      rw_slider(ui, "##y", &w->y, -100.0f, 100.0f);
      rw_text(ui, "Layer");
      rw_select(ui, "##layer", layers, 3, &w->layer);
      rw_span(ui, 2);
      rw_separator(ui);
      rw_text(ui, "Visible");
      rw_switch(ui, "##visible", &w->visible);
      rw_text(ui, "Shadow");
      rw_switch(ui, "##shadow", &w->shadow);
    }
  }
}

/* ---- View ---- */

void workbench_view(rw_ui *ui, void *user);
void workbench_view(rw_ui *ui, void *user) {
  static const char *const tabs[] = {"Assets", "Scene"};
  workbench *w = user;
  bool wide = rw_avail_width(ui) >= 640;

  rw_flex(ui, 1);
  RW_ROW(ui) {
    if (wide) {
      rw_width(ui, w->side);
      RW_COL(ui) {
        rw_section(ui, "SCENE", "right-click");
        RW_SCROLL(ui, "scene") {
          rw_set_gap(ui, 2);
          branch(ui, w, 0, 0, true);
        }
      }
      rw_splitter(ui, "side", &w->side, 120, 320);
    }
    rw_flex(ui, 1);
    RW_COL(ui) {
      rw_tabs(ui, tabs, 2, &w->tab);
      rw_flex(ui, 1);
      RW_COL(ui) {
        if (w->tab == 0)
          table_pane(ui);
        else
          scene_pane(ui);
      }
      rw_splitter(ui, "console", &w->console, 60, 400);
      rw_height(ui, w->console);
      RW_COL(ui) console_pane(ui, w);
    }
    if (wide) {
      rw_splitter(ui, "props", &w->props, 160, 360);
      rw_width(ui, w->props);
      RW_COL(ui) properties_pane(ui, w);
    }
  }
}

workbench workbench_state = {.side = 190,
                             .props = 230,
                             .console = 170,
                             .selected = 4,
                             .log_count = LOG_MAX - 1000,
                             .layer = 1,
                             .visible = true,
                             .follow = true,
                             .name = "Mill"};

#ifndef RW_NO_MAIN
static const rw_app app = {.title = "Workbench",
                           .width = 1100,
                           .height = 700,
                           .view = workbench_view,
                           .user = &workbench_state};
RW_MAIN(app)
#endif
