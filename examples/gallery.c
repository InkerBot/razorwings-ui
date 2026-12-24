/* Every built-in component. */
#include <razorwings/razorwings.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FILES 200

typedef struct gallery {
  int page;
  bool light, square;
  /* Basics */
  int clicks;
  bool check, power, busy;
  int size;
  /* Forms */
  char name[64], password[64], notes[512];
  int role;
  float volume;
  int level, copies;
  /* Data */
  int row, item;
  /* Overlays */
  bool about, confirm;
  /* Pickers */
  int city, amount;
  char tag[32], mail[48];
  double weight;
  rw_date day;
  rw_color color;
  /* Files */
  rw_table_sort by;
  int order[FILES], widths[4], file, page_at;
  bool selected[FILES], marks[FILES], ordered;
} gallery;

static void apply_theme(rw_ui *ui, const gallery *g) {
  rw_theme t = g->light ? rw_theme_light : rw_theme_dark;
  if (g->square)
    t.radius = t.control_radius = 0;
  rw_set_theme(ui, &t);
}

static void page_basics(rw_ui *ui, gallery *g) {
  rw_section(ui, "TEXT", "wraps at any width");
  rw_text(ui, "Everything is drawn by the library itself, with the GPU or without: a bitmap font, "
              "rounded boxes and pixel icons, scaled by whole factors.");
  rw_text_muted(ui, "Muted text for hints, and tones for meaning:");
  RW_WRAP(ui) {
    rw_badge(ui, RW_TONE_NEUTRAL, "NEUTRAL");
    rw_badge(ui, RW_TONE_ACCENT, "ACCENT");
    rw_badge(ui, RW_TONE_SUCCESS, "SUCCESS");
    rw_badge(ui, RW_TONE_WARNING, "WARNING");
    rw_badge(ui, RW_TONE_DANGER, "DANGER");
    rw_badge(ui, RW_TONE_SPECIAL, "SPECIAL");
  }

  rw_section(ui, "BUTTONS", NULL);
  RW_WRAP(ui) {
    if (rw_button(ui, "Default"))
      ++g->clicks;
    if (rw_button_tone(ui, RW_TONE_ACCENT, "Primary"))
      ++g->clicks;
    if (rw_button_tone(ui, RW_TONE_DANGER, "Danger"))
      ++g->clicks;
    RW_DISABLED(ui, true) { rw_button(ui, "Disabled"); }
    if (rw_icon_button(ui, "refresh", &rw_icon_refresh))
      g->clicks = 0;
    rw_tooltip(ui, "Resets the counter");
    if (rw_icon_button(ui, "copy", &rw_icon_copy)) {
      rw_copy(ui, "RazorWings-UI");
      rw_toast(ui, RW_TONE_SUCCESS, "Copied to the clipboard");
    }
  }
  rw_textf(ui, "Clicked %d times", g->clicks);

  rw_section(ui, "CHOICES", NULL);
  RW_WRAP(ui) {
    rw_set_gap(ui, 16);
    rw_checkbox(ui, "Check box", &g->check);
    rw_switch(ui, "Switch", &g->power);
    rw_radio(ui, "Small", &g->size, 0);
    rw_radio(ui, "Medium", &g->size, 1);
    rw_radio(ui, "Large", &g->size, 2);
  }

  rw_section(ui, "ACTIVITY", NULL);
  rw_switch(ui, "Busy", &g->busy);
  if (g->busy) {
    float t = (float)(rw_time_ms(ui) % 4000u) / 4000.0f;
    RW_ROW(ui) {
      rw_spinner(ui);
      rw_progress(ui, t);
    }
    rw_wake_after(ui, 50);
  }
}

static void page_forms(rw_ui *ui, gallery *g) {
  static const char *const roles[] = {"Pilot", "Navigator", "Engineer", "Gunner", "Medic"};
  RW_GRID(ui, 300) {
    RW_CARD(ui) {
      rw_section(ui, "ACCOUNT", NULL);
      rw_input_ex(ui, "Name", g->name, sizeof(g->name),
                  (rw_input_opts){.placeholder = "Your name"});
      rw_input_ex(ui, "Password", g->password, sizeof(g->password),
                  (rw_input_opts){.password = true});
      rw_select(ui, "Role", roles, 5, &g->role);
      RW_ROW(ui) {
        rw_spacer(ui);
        if (rw_button(ui, "Clear"))
          g->name[0] = g->password[0] = '\0';
        RW_DISABLED(ui, !g->name[0]) {
          if (rw_button_tone(ui, RW_TONE_ACCENT, "Save"))
            rw_toastf(ui, RW_TONE_SUCCESS, "Saved %s, %s", g->name, roles[g->role]);
        }
      }
    }
    RW_CARD(ui) {
      rw_section(ui, "VALUES", NULL);
      rw_slider(ui, "Volume", &g->volume, 0.0f, 1.0f);
      rw_slider_int(ui, "Level", &g->level, 1, 10);
      rw_stepper(ui, "Copies", &g->copies, 1, 99, 1);
      rw_progress(ui, g->volume);
    }
  }
  rw_input_ex(ui, "Notes", g->notes, sizeof(g->notes), (rw_input_opts){.lines = 5});
}

static void page_data(rw_ui *ui, gallery *g) {
  static const rw_column columns[] = {{"Module", 0, false}, {"State", 90, false}, {"Size", 80, true}};
  static const char *const modules[] = {"canvas", "layout", "widgets", "platform"};
  static const int sizes[] = {8, 14, 21, 11};

  rw_section(ui, "TABLE", "click to select");
  rw_table t = rw_table_begin(ui, columns, 3);
  for (int i = 0; i < 4; ++i) {
    if (rw_table_row(ui, &t, g->row == i))
      g->row = i;
    rw_table_cell(ui, &t, modules[i]);
    rw_table_cell_tone(ui, &t, i == 3 ? RW_TONE_WARNING : RW_TONE_SUCCESS, i == 3 ? "BETA" : "OK");
    rw_table_cellf(ui, &t, "%d KB", sizes[i]);
  }
  rw_table_end(ui);

  if (rw_collapsible(ui, "Cards", true)) {
    RW_GRID(ui, 220) {
      static const char *const names[] = {"Render", "Input", "Layout"};
      for (int i = 0; i < 3; ++i) {
        rw_card_opts opts = {.tone = (rw_tone)(i + 1), .clickable = true, .selected = g->item == i};
        if (rw_card_begin_ex(ui, names[i], opts))
          g->item = i;
        rw_text(ui, names[i]);
        rw_text_muted(ui, i == 1 ? "Mouse, touch, keyboard and input methods, handled alike"
                                 : "Click to select");
        rw_card_end(ui);
      }
    }
  }

  rw_section(ui, "LIST", "100000 rows, only visible ones are built");
  rw_scroll_begin(ui, "list", 180);
  rw_list list = rw_list_begin(ui, 100000, 30);
  while (rw_list_next(ui, &list)) {
    char title[32], detail[48];
    (void)snprintf(title, sizeof(title), "Row %d", list.index);
    (void)snprintf(detail, sizeof(detail), "0x%08x", (unsigned)list.index * 2654435761u);
    if (rw_item(ui, title, detail, list.index % 7 == 3 ? RW_TONE_WARNING : RW_TONE_NEUTRAL,
                g->item == list.index + 100))
      g->item = list.index + 100;
  }
  rw_scroll_end(ui);
}

/* ---- Pickers ---- */

static void page_pickers(rw_ui *ui, gallery *g) {
  static const char *const cities[] = {"Amsterdam", "Berlin", "Dublin", "Helsinki",
                                       "Lisbon",    "Madrid", "Oslo",   "Prague",
                                       "Shanghai",  "Tokyo",  "Vienna", "Warsaw"};
  static const char *const tags[] = {"urgent", "later", "waiting", "home", "work"};
  RW_GRID(ui, 300) {
    RW_CARD(ui) {
      rw_section(ui, "FIELDS", NULL);
      rw_combo(ui, "City (type to search)", cities, 12, &g->city);
      rw_input_suggest(ui, "Tag, with suggestions", g->tag, sizeof(g->tag), tags, 5);
      rw_number(ui, "Weight", &g->weight,
                (rw_number_opts){.max = 500.0, .step = 0.5, .decimals = 1, .unit = "kg"});
      rw_number_int(ui, "Amount", &g->amount, 1, 99);
      rw_date_input(ui, "Date", &g->day, (rw_date_opts){0});
      rw_color_input(ui, "Color", &g->color, false);
    }
    RW_CARD(ui) {
      rw_section(ui, "FORM", "checked when you leave a field");
      RW_FORM(ui, "newsletter") {
        rw_check(ui, g->mail[0] != '\0', "Please enter your address");
        rw_check(ui, strchr(g->mail, '@') != NULL, "An address needs an @");
        rw_input(ui, "Mail", g->mail, sizeof(g->mail));
        RW_ROW(ui) {
          rw_spacer(ui);
          if (rw_button_tone(ui, RW_TONE_ACCENT, "Subscribe") && rw_form_valid(ui)) {
            rw_toastf(ui, RW_TONE_SUCCESS, "Subscribed %s", g->mail);
            g->mail[0] = '\0';
            rw_form_reset(ui);
          }
        }
      }
      rw_section(ui, "COLOR", NULL);
      rw_color_picker(ui, "picker", &g->color, false);
      rw_section(ui, "PAGES", NULL);
      rw_pagination(ui, "pages", &g->page_at, 20);
    }
  }
}

/* ---- Files: a menu bar, and a table to sort, resize and select ---- */

static int file_size(int i) { return 4 + i * 7919 % 900; }

static const gallery *sorting;
static int compare_files(const void *a, const void *b) {
  const int x = *(const int *)a, y = *(const int *)b;
  int d = sorting->by.column == 1   ? file_size(x) - file_size(y)
          : sorting->by.column == 2 ? x % 3 - y % 3
                                    : 0;
  d = d ? d : x - y;
  return sorting->by.descending ? -d : d;
}

static void page_files(rw_ui *ui, gallery *g) {
  static const rw_column columns[] = {{.title = "Name"},
                                      {.title = "Size", .width = 90, .align_right = true},
                                      {.title = "Kind", .width = 110},
                                      {.title = "Mark", .width = 70, .unsorted = true}};
  static const char *const kinds[] = {"texture", "sound", "shader"};
  const rw_table_opts opts = {.rows = FILES,
                              .height = 320,
                              .order = g->order,
                              .sort = &g->by,
                              .widths = g->widths,
                              .current = &g->file,
                              .selected = g->selected};
  int count = 0;
  for (int i = 0; i < FILES && !g->ordered; ++i)
    g->order[i] = i;
  g->ordered = true;

  RW_MENU_BAR(ui) {
    RW_MENU(ui, "File") {
      rw_menu_item_ex(ui, "New", (rw_menu_item_opts){.shortcut = "Ctrl+N", .icon = &rw_icon_plus});
      RW_SUBMENU(ui, "Recent") {
        rw_menu_item(ui, "stone.png");
        rw_menu_item(ui, "steps.wav");
      }
      rw_separator(ui);
      rw_menu_item_ex(ui, "Save", (rw_menu_item_opts){.shortcut = "Ctrl+S", .disabled = true});
    }
    RW_MENU(ui, "Edit") {
      if (rw_menu_item_ex(ui, "Select all", (rw_menu_item_opts){.shortcut = "Ctrl+A"}))
        memset(g->selected, 1, sizeof(g->selected));
      if (rw_menu_item(ui, "Select nothing"))
        memset(g->selected, 0, sizeof(g->selected));
    }
    RW_MENU(ui, "View") {
      if (rw_menu_item_ex(ui, "Light", (rw_menu_item_opts){.checked = g->light})) {
        g->light = !g->light;
        apply_theme(ui, g);
      }
    }
  }
  rw_table t = rw_table_open(ui, "files", columns, 4, &opts);
  if (t.sorted) {
    sorting = g;
    qsort(g->order, FILES, sizeof(g->order[0]), compare_files);
  }
  while (rw_table_next(ui, &t)) {
    rw_table_cellf(ui, &t, "asset_%03d", t.index);
    rw_table_cellf(ui, &t, "%d KB", file_size(t.index));
    rw_table_cell(ui, &t, kinds[t.index % 3]);
    RW_TABLE_CELL(ui, &t) rw_checkbox(ui, "##mark", &g->marks[t.index]);
  }
  if (t.opened >= 0)
    rw_toastf(ui, RW_TONE_ACCENT, "Opened asset_%03d", t.opened);
  for (int i = 0; i < FILES; ++i)
    count += g->selected[i];
  rw_textf(ui,
           "%d selected. Click a title to sort, drag the edge of one to resize, and use Ctrl "
           "and Shift to select several.",
           count);
}

/* ---- Overlays ---- */

static void page_overlays(rw_ui *ui, gallery *g) {
  rw_section(ui, "OVERLAYS", NULL);
  RW_WRAP(ui) {
    if (rw_button(ui, "Dialog"))
      g->about = true;
    if (rw_button_tone(ui, RW_TONE_DANGER, "Delete..."))
      g->confirm = true;
    RW_MENU(ui, "Menu") {
      if (rw_menu_item(ui, "Success toast"))
        rw_toast(ui, RW_TONE_SUCCESS, "Everything went well");
      if (rw_menu_item(ui, "Warning toast"))
        rw_toast(ui, RW_TONE_WARNING, "This is a warning that is long enough to need more than one "
                                      "line on a narrow window");
      if (rw_menu_item(ui, "Open dialog"))
        g->about = true;
    }
  }
  rw_text_muted(ui, "Try the keyboard: Tab, Enter, arrow keys, Escape, Ctrl and + or -.");

  RW_MODAL(ui, "About", &g->about) {
    rw_text(ui, "Dialogs block what is below, keep the keyboard focus inside, and scroll when "
                "their content does not fit.");
    rw_select(ui, "Popups work in dialogs", (const char *const[]){"One", "Two", "Three"}, 3,
              &g->size);
    if (rw_button_tone(ui, RW_TONE_ACCENT, "Close"))
      g->about = false;
  }
  rw_width(ui, 300);
  RW_MODAL(ui, "Delete everything?", &g->confirm) {
    rw_text(ui, "This cannot be undone.");
    RW_ROW(ui) {
      rw_spacer(ui);
      if (rw_button(ui, "Cancel"))
        g->confirm = false;
      if (rw_button_tone(ui, RW_TONE_DANGER, "Delete")) {
        g->confirm = false;
        rw_toast(ui, RW_TONE_DANGER, "Deleted (not really)");
      }
    }
  }
}

void gallery_view(rw_ui *ui, void *user);
void gallery_view(rw_ui *ui, void *user) {
  static const char *const pages[] = {"Basics", "Forms", "Data", "Overlays", "Pickers", "Files"};
  gallery *g = user;

  RW_WRAP(ui) {
    rw_set_gap(ui, 16);
    rw_title(ui, "RazorWings-UI");
    bool changed = rw_switch(ui, "Light", &g->light);
    changed = rw_switch(ui, "Square", &g->square) || changed;
    if (changed)
      apply_theme(ui, g);
  }
  rw_tabs(ui, pages, 6, &g->page);
  rw_separator(ui);
  rw_push_id_int(ui, g->page); /* each page keeps its own scroll position */
  RW_SCROLL(ui, "page") {
    switch (g->page) {
    case 0:
      page_basics(ui, g);
      break;
    case 1:
      page_forms(ui, g);
      break;
    case 2:
      page_data(ui, g);
      break;
    case 3:
      page_overlays(ui, g);
      break;
    case 4:
      page_pickers(ui, g);
      break;
    default:
      page_files(ui, g);
      break;
    }
  }
  rw_pop_id(ui);
}

gallery gallery_state = {.check = true,
                         .size = 1,
                         .volume = 0.6f,
                         .level = 4,
                         .copies = 2,
                         .notes = "Multi-line text with selection, copy and paste.\n\nTry it.",
                         .item = 0,
                         .city = 1,
                         .amount = 3,
                         .weight = 12.5,
                         .day = {2026, 12, 24},
                         .color = RW_RGB(56, 189, 248),
                         .by = {0, false},
                         .file = -1};

#ifndef RW_NO_MAIN
static const rw_app app = {.title = "RazorWings Gallery",
                           .width = 760,
                           .height = 640,
                           .view = gallery_view,
                           .user = &gallery_state};
RW_MAIN(app)
#endif
