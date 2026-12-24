/* A text editor: file dialogs, a second window, a title that changes, and a question before the
 * window closes. */
#include <razorwings/razorwings.h>

#include <stdio.h>
#include <string.h>

#define P 0xfff2c14eu
#define L 0xff8a6a1fu
#define O 0u
static const uint32_t sheet[] = {
    O, P, P, P, P, P, P, O, /* */
    O, P, L, L, L, L, P, O, /* */
    O, P, P, P, P, P, P, O, /* */
    O, P, L, L, L, L, P, O, /* */
    O, P, P, P, P, P, P, O, /* */
    O, P, L, L, L, P, P, O, /* */
    O, P, P, P, P, P, P, O, /* */
    O, P, P, P, P, P, P, O,
};
static const rw_image icon = {sheet, 8, 8, 0u};

typedef struct notes {
  char text[1 << 16], path[1024];
  bool changed, counting, asking;
} notes;

static notes doc;

static const char types[] = "Text|txt md|Everything|*";

static const char *name_of(const char *path) {
  const char *name = path;
  for (const char *c = path; *c; ++c) {
    if (*c == '/' || *c == '\\')
      name = c + 1;
  }
  return *name ? name : "Untitled";
}

/* Paths are UTF-8. On Windows fopen expects something else, unless the program says so in its
 * manifest. */
static void load(rw_ui *ui, notes *n, const char *path) {
  FILE *f = fopen(path, "rb");
  size_t size;
  if (!f) {
    rw_toast(ui, RW_TONE_DANGER, "This file cannot be opened");
    return;
  }
  size = fread(n->text, 1u, sizeof(n->text) - 1u, f);
  n->text[size] = '\0';
  if (!feof(f) && fgetc(f) != EOF)
    rw_toast(ui, RW_TONE_WARNING, "Too long, the rest is missing");
  fclose(f);
  snprintf(n->path, sizeof(n->path), "%s", path);
  n->changed = false;
}

static void save(rw_ui *ui, notes *n, const char *path) {
  FILE *f = fopen(path, "wb");
  bool ok = f != NULL;
  ok = ok && fwrite(n->text, 1u, strlen(n->text), f) == strlen(n->text);
  ok = f && fclose(f) == 0 && ok;
  if (!ok) {
    rw_toast(ui, RW_TONE_DANGER, "This file cannot be saved");
    return;
  }
  if (path != n->path)
    snprintf(n->path, sizeof(n->path), "%s", path);
  n->changed = false;
  rw_toast(ui, RW_TONE_SUCCESS, "Saved");
}

static void open_dialog(rw_ui *ui) {
  if (!rw_file_dialog(ui, "open", (rw_file_opts){.types = types}))
    rw_toast(ui, RW_TONE_WARNING, "There are no file dialogs here");
}

static void save_as(rw_ui *ui, const notes *n) {
  if (!rw_file_dialog(ui, "save",
                      (rw_file_opts){.mode = RW_FILE_SAVE,
                                     .name = n->path[0] ? name_of(n->path) : "notes.txt",
                                     .types = types}))
    rw_toast(ui, RW_TONE_WARNING, "There are no file dialogs here");
}

/* The other window. It shows the same text, so it needs nothing but the state. */
static void statistics(rw_ui *ui, void *user) {
  const notes *n = user;
  int lines = n->text[0] != '\0', words = 0, characters = 0;
  bool in_word = false;
  for (const char *c = n->text; *c; ++c) {
    const bool blank = *c == ' ' || *c == '\n' || *c == '\t';
    lines += *c == '\n';
    words += !blank && !in_word;
    in_word = !blank;
    characters += ((unsigned char)*c & 0xc0u) != 0x80u; /* the first byte of each */
  }
  rw_textf(ui, "%d lines", lines);
  rw_textf(ui, "%d words", words);
  rw_textf(ui, "%d characters", characters);
  if (rw_button(ui, "Close"))
    rw_quit(ui); /* this window only */
}

static void save_it(rw_ui *ui, notes *n) {
  if (n->path[0])
    save(ui, n, n->path);
  else
    save_as(ui, n);
}

static void view(rw_ui *ui, void *user) {
  notes *n = user;
  char title[128];

  snprintf(title, sizeof(title), "%s%.100s", n->changed ? "* " : "", name_of(n->path));
  rw_set_title(ui, title);

  RW_MENU_BAR(ui) {
    RW_MENU(ui, "File") {
      if (rw_menu_item_ex(ui, "Open...", (rw_menu_item_opts){.shortcut = "Ctrl+O"}))
        open_dialog(ui);
      if (rw_menu_item_ex(ui, "Save", (rw_menu_item_opts){.shortcut = "Ctrl+S"}))
        save_it(ui, n);
      if (rw_menu_item(ui, "Save as..."))
        save_as(ui, n);
    }
    RW_MENU(ui, "View") {
      if (rw_menu_item_ex(ui, "Statistics", (rw_menu_item_opts){.checked = n->counting}))
        n->counting = !n->counting;
      if (rw_menu_item_ex(ui, "Full screen",
                          (rw_menu_item_opts){.shortcut = "F11", .checked = rw_is_fullscreen(ui)}))
        rw_set_fullscreen(ui, !rw_is_fullscreen(ui));
    }
  }
  if (rw_shortcut(ui, RW_MOD_CTRL, 'O'))
    open_dialog(ui);
  if (rw_shortcut(ui, RW_MOD_CTRL, 'S'))
    save_it(ui, n);
  if (rw_shortcut(ui, 0u, RW_KEY_F1 + 10))
    rw_set_fullscreen(ui, !rw_is_fullscreen(ui));

  for (const char *f = NULL; (f = rw_chosen_file(ui, "open", f)) != NULL;)
    load(ui, n, f);
  for (const char *f = NULL; (f = rw_chosen_file(ui, "save", f)) != NULL;)
    save(ui, n, f);

  if (rw_input_ex(ui, "###text", n->text, sizeof(n->text),
                  (rw_input_opts){.placeholder = "Write something", .lines = 16}))
    n->changed = true;

  rw_window(ui, "statistics", &n->counting,
            (rw_window_opts){
                .title = "Statistics", .width = 240, .height = 160, .view = statistics, .user = n});

  if (n->changed && rw_close_requested(ui))
    n->asking = true;
  RW_MODAL(ui, "Discard the changes?", &n->asking) {
    rw_text(ui, "This text has not been saved.");
    RW_ROW(ui) {
      if (rw_button_tone(ui, RW_TONE_DANGER, "Discard"))
        rw_quit(ui);
      if (rw_button(ui, "Keep writing"))
        n->asking = false;
    }
  }
}

static const rw_app app = {
    .title = "Notes", .width = 560, .height = 420, .view = view, .user = &doc, .icon = &icon};
RW_MAIN(app)
