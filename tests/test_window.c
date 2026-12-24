/* What a view says about its window, dialogs that stand for other windows, and which windows a
 * shell opens and closes; here the shell is one that only takes notes. */
#include "platform/shell.h"
#include "test.h"

#include <razorwings/window.h>

#include <stdio.h>
#include <stdlib.h>

/* ---- Closing ---- */

typedef struct editor {
  bool changed, ask, always;
  int asked;
  rw_rect r_discard;
} editor;

static void editor_view(rw_ui *ui, void *user) {
  editor *m = user;
  if ((m->changed || m->always) && rw_close_requested(ui)) {
    m->ask = true;
    ++m->asked;
  }
  RW_MODAL(ui, "Discard?", &m->ask) {
    if (rw_button(ui, "Discard"))
      rw_quit(ui);
    m->r_discard = rw_last_rect(ui);
  }
}

static void test_close(void) {
  editor m = {false, false, false, 0, {0, 0, 0, 0}};
  driver d = drive(editor_view, &m);
  CHECK(!rw_ui_should_quit(d.ui));
  rw_ui_request_close(d.ui);
  update(&d);
  CHECK(rw_ui_should_quit(d.ui)); /* nobody minds */
  CHECK_INT(m.asked, 0);
  drive_end(&d);

  m.changed = true;
  d = drive(editor_view, &m);
  rw_ui_request_close(d.ui);
  update(&d);
  CHECK(!rw_ui_should_quit(d.ui) && m.ask);
  CHECK_INT(m.asked, 1);
  key(&d, RW_KEY_ESCAPE, 0u); /* no, stay */
  CHECK(!m.ask && !rw_ui_should_quit(d.ui));
  key(&d, RW_KEY_BACK, 0u); /* the button of a phone does the same */
  CHECK(m.ask && !rw_ui_should_quit(d.ui));
  CHECK_INT(m.asked, 2);
  settle(&d);
  click(&d, m.r_discard);
  CHECK(rw_ui_should_quit(d.ui));
  drive_end(&d);
}

/* ---- Title, icon and size ---- */

static const uint32_t red[4] = {0xffff0000u, 0xffff0000u, 0xffff0000u, 0xffff0000u};
static const rw_image red_icon = {red, 2, 2, 0u};

typedef struct titles {
  char title[32];
  const rw_image *icon;
  bool fullscreen, was_fullscreen;
} titles;

static void titles_view(rw_ui *ui, void *user) {
  titles *m = user;
  if (m->title[0])
    rw_set_title(ui, m->title);
  rw_set_icon(ui, m->icon);
  if (rw_shortcut(ui, 0u, RW_KEY_F1 + 10))
    rw_set_fullscreen(ui, !rw_is_fullscreen(ui));
  m->was_fullscreen = rw_is_fullscreen(ui);
}

static void test_wishes(void) {
  titles m = {"", NULL, false, false};
  driver d = drive(titles_view, &m);
  CHECK(rw_ui_get_title(d.ui) == NULL && rw_ui_get_icon(d.ui) == NULL);
  strcpy(m.title, "one");
  m.icon = &red_icon;
  rw_ui_invalidate(d.ui);
  update(&d);
  strcpy(m.title, "xxx"); /* it was copied */
  CHECK_STR(rw_ui_get_title(d.ui), "one");
  CHECK(rw_ui_get_icon(d.ui) == &red_icon);

  key(&d, RW_KEY_F1 + 10, 0u);
  CHECK(rw_ui_wants_fullscreen(d.ui) && !m.was_fullscreen);
  rw_ui_set_fullscreen(d.ui, true);
  update(&d);
  CHECK(m.was_fullscreen);
  rw_ui_set_fullscreen(d.ui, false); /* the user, by other means */
  update(&d);
  CHECK(!m.was_fullscreen && !rw_ui_wants_fullscreen(d.ui));
  drive_end(&d);
}

/* ---- File dialogs ---- */

typedef struct files {
  char names[128];
  int runs, answers;
  bool can;
  rw_rect r_open;
} files;

static void files_view(rw_ui *ui, void *user) {
  files *m = user;
  ++m->runs;
  RW_CARD(ui) { /* an id means the same everywhere */
    rw_push_id(ui, "inside");
    if (rw_button(ui, "Open"))
      m->can = rw_file_dialog(ui, "open",
                              (rw_file_opts){.mode = RW_FILE_OPEN_SEVERAL, .types = "A|a b|All|*"});
    m->r_open = rw_last_rect(ui);
    rw_pop_id(ui);
  }
  for (const char *f = NULL; (f = rw_chosen_file(ui, "open", f)) != NULL;) {
    strcat(m->names, f);
    strcat(m->names, "|");
    ++m->answers;
  }
  CHECK(rw_chosen_file(ui, "other", NULL) == NULL);
}

static void test_files(void) {
  static files m;
  const rw_file_opts *o;
  driver d = drive(files_view, &m);
  click(&d, m.r_open);
  CHECK(!m.can && !rw_ui_file_request(d.ui)); /* the host has none */

  rw_ui_set_file_dialogs(d.ui, true);
  click(&d, m.r_open);
  o = rw_ui_file_request(d.ui);
  CHECK(m.can && o != NULL);
  if (o) {
    CHECK_INT(o->mode, RW_FILE_OPEN_SEVERAL);
    CHECK_STR(o->types, "A|a b|All|*");
    CHECK(!o->title && !o->folder && !o->name);
  }
  CHECK(!rw_ui_file_request(d.ui));
  click(&d, m.r_open); /* one at a time */
  CHECK(!m.can && !rw_ui_file_request(d.ui));

  rw_ui_files_chosen(d.ui, "/a b\0/c", 8u);
  update(&d);
  CHECK_STR(m.names, "/a b|/c|");
  CHECK_INT(m.answers, 2);
  rw_ui_invalidate(d.ui);
  update(&d);
  CHECK_INT(m.answers, 2); /* only once */

  click(&d, m.r_open);
  CHECK(m.can && rw_ui_file_request(d.ui));
  rw_ui_files_chosen(d.ui, NULL, 0u); /* cancelled */
  update(&d);
  CHECK_INT(m.answers, 2);
  click(&d, m.r_open);
  CHECK(m.can);
  drive_end(&d); /* still open */
}

/* ---- Other windows ---- */

typedef struct windows {
  bool open, inner, modal, stubborn;
  int clicks, child_clicks, child_runs, grandchild_runs, close_requests;
  rw_rect r_button, r_child;
} windows;

static void grandchild_view(rw_ui *ui, void *user) {
  ++((windows *)user)->grandchild_runs;
  rw_text(ui, "Grandchild");
}

static void child_view(rw_ui *ui, void *user) {
  windows *m = user;
  ++m->child_runs;
  if (rw_button(ui, "Count"))
    ++m->child_clicks;
  m->r_child = rw_last_rect(ui);
  if (m->stubborn && rw_close_requested(ui))
    ++m->close_requests;
  if (rw_shortcut(ui, RW_MOD_CTRL, 'Q'))
    rw_quit(ui);
  rw_window(ui, "grandchild", &m->inner,
            (rw_window_opts){.title = "G", .view = grandchild_view, .user = user});
}

static void windows_view(rw_ui *ui, void *user) {
  windows *m = user;
  if (rw_button(ui, "Button"))
    ++m->clicks;
  m->r_button = rw_last_rect(ui);
  rw_window(
      ui, "child", &m->open,
      (rw_window_opts){.title = "Child", .modal = m->modal, .view = child_view, .user = user});
}

/* Without a shell that can open windows. */
static void test_inside(void) {
  windows m = {.open = true};
  driver d = drive(windows_view, &m);
  settle(&d);
  CHECK(m.child_runs > 0);
  click(&d, m.r_child);
  CHECK_INT(m.child_clicks, 1);
  click(&d, m.r_button); /* outside: closes the dialog, and does not click */
  CHECK(!m.open);
  CHECK_INT(m.clicks, 0);

  m.open = m.stubborn = true;
  rw_ui_invalidate(d.ui);
  update(&d);
  settle(&d);
  key(&d, RW_KEY_ESCAPE, 0u);
  CHECK(m.open);
  CHECK_INT(m.close_requests, 1);
  key(&d, 'Q', RW_MOD_CTRL); /* closes this one, not the real window */
  CHECK(!m.open && !rw_ui_should_quit(d.ui));

  m.open = m.inner = true;
  m.stubborn = false;
  rw_ui_invalidate(d.ui);
  update(&d);
  settle(&d);
  key(&d, RW_KEY_ESCAPE, 0u);
  CHECK(!m.inner && m.open);
  key(&d, RW_KEY_ESCAPE, 0u);
  CHECK(!m.open);
  drive_end(&d);
}

/* A shell without a system. */
static struct {
  int opened, closed, enabled, disabled, asked, refreshed;
  char title[32];
  const rw_image *icon;
  int fullscreen;
  bool refuse;
} notes;

static rwi_shell *note_open(void *ctx, const rw_app *app, rwi_shell *owner, bool modal);

static void note_close(void *ctx, rwi_shell *s) {
  (void)ctx;
  ++notes.closed;
  rwi_shell_stop(s);
  free(s);
}
static void note_title(void *ctx, rwi_shell *s, const char *title) {
  (void)ctx;
  (void)s;
  snprintf(notes.title, sizeof(notes.title), "%s", title);
}
static void note_icon(void *ctx, rwi_shell *s, const rw_image *icon) {
  (void)ctx;
  (void)s;
  notes.icon = icon;
}
static void note_fullscreen(void *ctx, rwi_shell *s, bool on) {
  (void)ctx;
  notes.fullscreen += on ? 1 : -1;
  rwi_shell_fullscreen(s, on);
}
static void note_enabled(void *ctx, rwi_shell *s, bool on) {
  (void)ctx;
  (void)s;
  ++*(on ? &notes.enabled : &notes.disabled);
}
static void note_files(void *ctx, rwi_shell *s, const rw_file_opts *opts) {
  (void)ctx;
  (void)opts;
  ++notes.asked;
  rw_ui_files_chosen(s->ui, "/x", 3u);
}
static void note_refresh(void *ctx, rwi_shell *s) {
  (void)ctx;
  (void)s;
  ++notes.refreshed;
}
static void no_wake(void *ctx) { (void)ctx; }

static const rwi_platform notes_platform = {note_open,    note_close,      note_title,
                                            note_icon,    note_fullscreen, note_enabled,
                                            note_refresh, note_files};

static rwi_shell *note_open(void *ctx, const rw_app *app, rwi_shell *owner, bool modal) {
  rwi_shell *s = calloc(1u, sizeof(*s));
  (void)modal;
  if (notes.refuse) {
    free(s);
    return NULL;
  }
  ++notes.opened;
  rwi_shell_start(s, app, owner, &notes_platform, ctx, no_wake, NULL);
  return s;
}

/* One round of a main loop. */
static bool round_of(rwi_shell *first) {
  static uint64_t now = 1000u;
  now += 16u;
  for (rwi_shell *s = first; s; s = s->next)
    (void)rwi_shell_update(s, now);
  return rwi_shell_sync(first);
}

static void rounds(rwi_shell *first) {
  for (int i = 0; i < 6; ++i)
    CHECK(round_of(first));
}

static void click_in(rwi_shell *s, rw_rect r) {
  rw_ui_pointer_move(s->ui, r.x + r.w / 2, r.y + r.h / 2);
  rw_ui_pointer_down(s->ui, r.x + r.w / 2, r.y + r.h / 2);
  rw_ui_pointer_up(s->ui, r.x + r.w / 2, r.y + r.h / 2);
}

static void test_shell(void) {
  windows m = {0};
  const rw_app app = {.title = "Main", .view = windows_view, .user = &m, .icon = &red_icon};
  rwi_shell *s, *child;
  int runs, grandchild_runs;
  rw_theme theme = rw_theme_light;

  memset(&notes, 0, sizeof(notes));
  s = note_open(NULL, &app, NULL, false);
  rounds(s);
  CHECK(notes.icon == &red_icon);
  CHECK_INT(notes.opened, 1);
  CHECK(!s->next);

  /* A window that shares state with the first one. */
  m.open = true;
  rwi_shell_wake(s);
  rounds(s);
  CHECK_INT(notes.opened, 2);
  child = s->next;
  CHECK(child && child->owner == s && !child->next);
  if (!child)
    return;
  CHECK_STR(child->title, "Child");
  click_in(child, m.r_child);
  rounds(s);
  CHECK_INT(m.child_clicks, 1);
  runs = m.child_runs;
  rounds(s);
  CHECK_INT(m.child_runs, runs); /* it comes to rest */
  click_in(s, m.r_button);
  rounds(s);
  CHECK(m.child_runs > runs); /* what happened there may matter here */
  CHECK_INT(m.clicks, 1);

  rw_set_theme(s->ui, &theme);
  rounds(s);
  CHECK(rw_get_theme(child->ui)->background == theme.background);

  /* The user closes it, and it opens again. */
  rw_ui_request_close(child->ui);
  rounds(s);
  CHECK(!m.open && !s->next);
  CHECK_INT(notes.closed, 1);
  m.open = m.inner = true;
  rwi_shell_wake(s);
  rounds(s);
  CHECK(s->next && s->next->next && s->next->next->owner == s->next);
  /* The view closes it; what it had opened goes too, and their views do not run again, even if
   * there is something to do: what they show may be gone. */
  m.open = false;
  runs = m.child_runs;
  grandchild_runs = m.grandchild_runs;
  CHECK(grandchild_runs > 0);
  rwi_shell_wake(s);
  rounds(s);
  CHECK(!s->next);
  CHECK_INT(m.child_runs, runs);
  CHECK_INT(m.grandchild_runs, grandchild_runs);
  CHECK_INT(notes.closed, 3);
  m.inner = false;

  /* One that minds. */
  m.open = m.stubborn = true;
  rwi_shell_wake(s);
  rounds(s);
  rw_ui_request_close(s->next->ui);
  rounds(s);
  CHECK(m.open && s->next);
  CHECK_INT(m.close_requests, 1);
  rw_ui_key(s->next->ui, 'Q', RW_MOD_CTRL);
  rounds(s);
  CHECK(!m.open && !s->next);
  m.stubborn = false;

  /* A modal one: the first window ignores everything, and asking it to close as well. */
  m.open = m.modal = true;
  m.clicks = 0;
  rwi_shell_wake(s);
  rounds(s);
  CHECK_INT(notes.disabled, 1);
  click_in(s, m.r_button);
  rw_ui_key(s->ui, RW_KEY_TAB, 0u);
  rw_ui_key(s->ui, RW_KEY_ENTER, 0u);
  rw_ui_request_close(s->ui);
  rounds(s);
  CHECK_INT(m.clicks, 0);
  rw_ui_request_close(s->next->ui);
  rounds(s);
  CHECK_INT(notes.enabled, 1);
  click_in(s, m.r_button);
  rounds(s);
  CHECK_INT(m.clicks, 1);

  /* The system can refuse. */
  notes.refuse = m.open = true;
  rwi_shell_wake(s);
  rounds(s);
  CHECK(!m.open && !s->next);
  CHECK_INT(notes.enabled, notes.disabled);
  notes.refuse = false;

  /* The end of the first is the end of all. */
  m.open = m.inner = true;
  m.modal = false;
  rwi_shell_wake(s);
  rounds(s);
  notes.closed = 0;
  rw_ui_request_close(s->ui);
  CHECK(!round_of(s));
  note_close(NULL, s);
  CHECK_INT(notes.closed, 3);
}

static void test_shell_wishes(void) {
  static files f;
  titles m = {"", NULL, false, false};
  const rw_app app = {.title = "Main", .view = titles_view, .user = &m, .fullscreen = true};
  const rw_app other = {.view = files_view, .user = &f};
  char name[128], extensions[256];
  const char *types = "Pictures|png jpg|Everything|*";
  const uint32_t two[4] = {0xffff0000u, 0x000000ffu, 0xffff0000u, 0x000000ffu};
  const rw_image half = {two, 2, 2, 0u};
  uint32_t scaled[16];
  rwi_shell *s;

  memset(&notes, 0, sizeof(notes));
  s = note_open(NULL, &app, NULL, false);
  rounds(s);
  CHECK_INT(notes.fullscreen, 1);
  CHECK(m.was_fullscreen);
  CHECK_STR(notes.title, ""); /* it opened with that one */
  strcpy(m.title, "Two");
  rwi_shell_wake(s);
  rounds(s);
  CHECK_STR(notes.title, "Two");
  rw_ui_key(s->ui, RW_KEY_F1 + 10, 0u);
  rounds(s);
  CHECK_INT(notes.fullscreen, 0);
  CHECK(!m.was_fullscreen);
  note_close(NULL, s);

  memset(&f, 0, sizeof(f));
  s = note_open(NULL, &other, NULL, false);
  rounds(s);
  click_in(s, f.r_open);
  rounds(s);
  CHECK_INT(notes.asked, 1);
  CHECK_STR(f.names, "/x|");
  note_close(NULL, s);

  types = rwi_shell_next_type(types, name, extensions);
  CHECK_STR(name, "Pictures");
  CHECK_STR(extensions, "png jpg");
  types = rwi_shell_next_type(types, name, extensions);
  CHECK_STR(name, "Everything");
  CHECK_STR(extensions, "*");
  CHECK(types == NULL);
  CHECK(rwi_shell_next_type("Broken", name, extensions) == NULL && !extensions[0]);

  rwi_shell_scale_icon(&half, scaled, 4);
  CHECK(scaled[0] == 0xffff0000u && scaled[1] == 0xffff0000u && scaled[3] >> 24 == 0u);
  rwi_shell_scale_icon(&half, scaled, 1);
  CHECK(scaled[0] == 0x7fff0000u); /* what cannot be seen has no color */
}

void test_window(void) {
  test_close();
  test_wishes();
  test_files();
  test_inside();
  test_shell();
  test_shell_wishes();
}
