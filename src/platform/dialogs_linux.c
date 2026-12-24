/* File dialogs on Linux: the desktop portal, which shows the ones of the desktop, or else zenity or
 * kdialog. libdbus is loaded at run time. Nothing here waits: the main loop polls rwi_dialog_fd. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE 1
#endif

#include "linux.h"

#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

#define ANSWER_MAX (1u << 24)

/* ---- libdbus, as far as it is needed ---- */

typedef struct dbus_iter {
  void *pointers[10];
  int numbers[8];
} dbus_iter; /* at least as large as a DBusMessageIter */

/* Return type, name without prefix, parameters. */
#define DBUS_FUNCTIONS(F)                                                                          \
  F(void *, bus_get_private, (int type, void *error))                                              \
  F(const char *, bus_get_unique_name, (void *connection))                                         \
  F(void, bus_add_match, (void *connection, const char *rule, void *error))                        \
  F(void, connection_set_exit_on_disconnect, (void *connection, uint32_t on))                      \
  F(uint32_t, connection_get_unix_fd, (void *connection, int *fd))                                 \
  F(uint32_t, connection_read_write, (void *connection, int timeout_ms))                           \
  F(void *, connection_pop_message, (void *connection))                                            \
  F(uint32_t, connection_send, (void *connection, void *message, uint32_t *serial))                \
  F(void, connection_flush, (void *connection))                                                    \
  F(void, connection_close, (void *connection))                                                    \
  F(void, connection_unref, (void *connection))                                                    \
  F(void *, message_new_method_call,                                                               \
    (const char *to, const char *path, const char *interface, const char *method))                 \
  F(void, message_unref, (void *message))                                                          \
  F(int, message_get_type, (void *message))                                                        \
  F(uint32_t, message_get_reply_serial, (void *message))                                           \
  F(uint32_t, message_is_signal, (void *message, const char *interface, const char *name))         \
  F(uint32_t, message_iter_init, (void *message, dbus_iter *iter))                                 \
  F(void, message_iter_init_append, (void *message, dbus_iter *iter))                              \
  F(int, message_iter_get_arg_type, (dbus_iter * iter))                                            \
  F(void, message_iter_get_basic, (dbus_iter * iter, void *value))                                 \
  F(uint32_t, message_iter_next, (dbus_iter * iter))                                               \
  F(void, message_iter_recurse, (dbus_iter * iter, dbus_iter * inner))                             \
  F(uint32_t, message_iter_append_basic, (dbus_iter * iter, int type, const void *value))          \
  F(uint32_t, message_iter_open_container,                                                         \
    (dbus_iter * iter, int type, const char *signature, dbus_iter *inner))                         \
  F(uint32_t, message_iter_close_container, (dbus_iter * iter, dbus_iter * inner))

typedef struct dbus_api {
  void *lib;
#define F(type, name, parameters) type(*name) parameters;
  DBUS_FUNCTIONS(F)
#undef F
} dbus_api;

enum { ANSWER = 2, FAILURE = 3 }; /* types of messages */

static bool load(dbus_api *api) {
  api->lib = dlopen("libdbus-1.so.3", RTLD_LAZY);
  if (!api->lib)
    return false;
#define F(type, name, parameters)                                                                  \
  *(void **)&api->name = dlsym(api->lib, "dbus_" #name);                                           \
  if (!api->name)                                                                                  \
    return false;
  DBUS_FUNCTIONS(F)
#undef F
  return true;
}

/* ---- State ---- */

struct rwi_dialog {
  rw_file_opts opts; /* strings are owned */
  int helper;        /* programs that have been tried */
  int fd;

  dbus_api dbus;
  void *bus; /* NULL: a program shows the dialog */
  uint32_t serial;

  pid_t child;
  char *text; /* what it has written so far; or the answer of the portal */
  size_t size, capacity;
};

static char *copy_of(const char *s) { return s ? strdup(s) : NULL; }

static void append(rwi_dialog *d, const char *text, size_t len) {
  if (d->size + len + 1u > d->capacity) {
    size_t capacity = 2u * (d->size + len) + 256u;
    char *more = capacity <= ANSWER_MAX ? realloc(d->text, capacity) : NULL;
    if (!more)
      return;
    d->text = more;
    d->capacity = capacity;
  }
  memcpy(d->text + d->size, text, len);
  d->size += len;
  d->text[d->size] = '\0';
}

/* ---- The portal ---- */

#define PORTAL "org.freedesktop.portal.Desktop"

static void append_string(const dbus_api *b, dbus_iter *to, int type, const char *s) {
  (void)b->message_iter_append_basic(to, type, &s);
}

/* Begins an entry { name, variant } of the options, whose value has this signature. */
static void begin_option(const dbus_api *b, dbus_iter *options, const char *name,
                         const char *signature, dbus_iter *entry, dbus_iter *value) {
  (void)b->message_iter_open_container(options, 'e', NULL, entry);
  append_string(b, entry, 's', name);
  (void)b->message_iter_open_container(entry, 'v', signature, value);
}

static void end_option(const dbus_api *b, dbus_iter *options, dbus_iter *entry, dbus_iter *value) {
  (void)b->message_iter_close_container(entry, value);
  (void)b->message_iter_close_container(options, entry);
}

static void string_option(const dbus_api *b, dbus_iter *options, const char *name,
                          const char *value) {
  dbus_iter entry, variant;
  begin_option(b, options, name, "s", &entry, &variant);
  append_string(b, &variant, 's', value);
  end_option(b, options, &entry, &variant);
}

static void bool_option(const dbus_api *b, dbus_iter *options, const char *name, bool value) {
  const uint32_t v = value;
  dbus_iter entry, variant;
  begin_option(b, options, name, "b", &entry, &variant);
  (void)b->message_iter_append_basic(&variant, 'b', &v);
  end_option(b, options, &entry, &variant);
}

/* A path, as bytes that end with 0. */
static void path_option(const dbus_api *b, dbus_iter *options, const char *name, const char *path) {
  dbus_iter entry, variant, bytes;
  begin_option(b, options, name, "ay", &entry, &variant);
  (void)b->message_iter_open_container(&variant, 'a', "y", &bytes);
  for (size_t i = 0u; i <= strlen(path); ++i)
    (void)b->message_iter_append_basic(&bytes, 'y', &path[i]);
  (void)b->message_iter_close_container(&variant, &bytes);
  end_option(b, options, &entry, &variant);
}

/* A pattern that finds an extension however it is written: "*.[pP][nN][gG]". */
static void pattern_of(char *to, size_t size, const char *extension, size_t len) {
  size_t n = 0u;
  if (len == 1u && *extension == '*') {
    snprintf(to, size, "*");
    return;
  }
  n += (size_t)snprintf(to, size, "*.");
  for (size_t i = 0u; i < len && n + 5u < size; ++i) {
    char c = extension[i];
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'))
      n += (size_t)snprintf(to + n, size - n, "[%c%c]", c | 0x20, c & ~0x20);
    else
      n += (size_t)snprintf(to + n, size - n, "%c", c);
  }
}

static void types_option(const dbus_api *b, dbus_iter *options, const char *types) {
  dbus_iter entry, variant, filters;
  begin_option(b, options, "filters", "a(sa(us))", &entry, &variant);
  (void)b->message_iter_open_container(&variant, 'a', "(sa(us))", &filters);
  while (types) {
    char name[128], extensions[256], pattern[256];
    dbus_iter filter, patterns, one;
    const uint32_t glob = 0u;
    types = rwi_shell_next_type(types, name, extensions);
    (void)b->message_iter_open_container(&filters, 'r', NULL, &filter);
    append_string(b, &filter, 's', name);
    (void)b->message_iter_open_container(&filter, 'a', "(us)", &patterns);
    for (const char *e = extensions + strspn(extensions, " "); *e;) {
      size_t len = strcspn(e, " ");
      pattern_of(pattern, sizeof(pattern), e, len);
      (void)b->message_iter_open_container(&patterns, 'r', NULL, &one);
      (void)b->message_iter_append_basic(&one, 'u', &glob);
      append_string(b, &one, 's', pattern);
      (void)b->message_iter_close_container(&patterns, &one);
      e += len + strspn(e + len, " ");
    }
    (void)b->message_iter_close_container(&filter, &patterns);
    (void)b->message_iter_close_container(&filters, &filter);
  }
  (void)b->message_iter_close_container(&variant, &filters);
  end_option(b, options, &entry, &variant);
}

static bool ask_portal(rwi_dialog *d, const char *parent) {
  const dbus_api *b = &d->dbus;
  const rw_file_opts *o = &d->opts;
  const bool save = o->mode == RW_FILE_SAVE;
  dbus_iter args, options;
  void *call;
  bool sent;

  if (!load(&d->dbus))
    return false;
  d->bus = b->bus_get_private(0, NULL);
  if (!d->bus)
    return false;
  b->connection_set_exit_on_disconnect(d->bus, 0u);
  /* Only this connection gets the answer, and it has no other use. */
  b->bus_add_match(
      d->bus, "type='signal',interface='org.freedesktop.portal.Request',member='Response'", NULL);
  call = b->message_new_method_call(PORTAL, "/org/freedesktop/portal/desktop",
                                    "org.freedesktop.portal.FileChooser",
                                    save ? "SaveFile" : "OpenFile");
  if (!call)
    return false;
  b->message_iter_init_append(call, &args);
  append_string(b, &args, 's', parent);
  append_string(b, &args, 's', o->title ? o->title : "");
  (void)b->message_iter_open_container(&args, 'a', "{sv}", &options);
  string_option(b, &options, "handle_token", "razorwings");
  if (o->mode == RW_FILE_OPEN_SEVERAL)
    bool_option(b, &options, "multiple", true);
  if (o->mode == RW_FILE_FOLDER)
    bool_option(b, &options, "directory", true);
  if (save && o->name)
    string_option(b, &options, "current_name", o->name);
  if (o->folder)
    path_option(b, &options, "current_folder", o->folder);
  if (o->types && o->mode != RW_FILE_FOLDER)
    types_option(b, &options, o->types);
  (void)b->message_iter_close_container(&args, &options);
  sent = b->connection_send(d->bus, call, &d->serial) != 0u;
  b->message_unref(call);
  b->connection_flush(d->bus);
  return sent && b->connection_get_unix_fd(d->bus, &d->fd) != 0u;
}

/* The files are in the results { "uris": [...] } of the signal (code, results). */
static void read_response(rwi_dialog *d, void *message) {
  const dbus_api *b = &d->dbus;
  dbus_iter args, results, entry, variant, uris;
  uint32_t code = 1u;
  if (!b->message_iter_init(message, &args) || b->message_iter_get_arg_type(&args) != 'u')
    return;
  b->message_iter_get_basic(&args, &code);
  if (code != 0u || !b->message_iter_next(&args) || b->message_iter_get_arg_type(&args) != 'a')
    return;
  b->message_iter_recurse(&args, &results);
  for (; b->message_iter_get_arg_type(&results) == 'e'; (void)b->message_iter_next(&results)) {
    const char *name = "", *uri = "";
    b->message_iter_recurse(&results, &entry);
    b->message_iter_get_basic(&entry, &name);
    (void)b->message_iter_next(&entry);
    if (strcmp(name, "uris") != 0 || b->message_iter_get_arg_type(&entry) != 'v')
      continue;
    b->message_iter_recurse(&entry, &variant);
    if (b->message_iter_get_arg_type(&variant) != 'a')
      continue;
    b->message_iter_recurse(&variant, &uris);
    for (; b->message_iter_get_arg_type(&uris) == 's'; (void)b->message_iter_next(&uris)) {
      b->message_iter_get_basic(&uris, &uri);
      append(d, uri, strlen(uri));
      append(d, "\n", 1u);
    }
  }
}

static void close_portal(rwi_dialog *d) {
  if (d->bus) {
    d->dbus.connection_close(d->bus); /* the dialog goes with it */
    d->dbus.connection_unref(d->bus);
    d->fd = -1; /* it was the one of the connection */
  }
  if (d->dbus.lib)
    dlclose(d->dbus.lib);
  d->bus = NULL;
  memset(&d->dbus, 0, sizeof(d->dbus));
}

typedef enum outcome { WAITING, DONE, FAILED } outcome;

static outcome poll_portal(rwi_dialog *d) {
  const dbus_api *b = &d->dbus;
  outcome result = b->connection_read_write(d->bus, 0) ? WAITING : FAILED;
  void *message;
  while (result != DONE && (message = b->connection_pop_message(d->bus)) != NULL) {
    if (b->message_is_signal(message, "org.freedesktop.portal.Request", "Response")) {
      read_response(d, message);
      result = DONE;
    } else if (b->message_get_type(message) == FAILURE &&
               b->message_get_reply_serial(message) == d->serial) {
      result = FAILED; /* there is no portal, or it has no file dialogs */
    }
    b->message_unref(message);
  }
  if (result == DONE && d->text)
    d->size = rwi_files_of_uris(d->text);
  return result;
}

/* ---- Programs ---- */

#define ARGS 40

typedef struct command {
  char *args[ARGS + 1];
  int count;
} command;

/* Takes the string, which may be NULL when out of memory. */
static void add(command *c, char *arg) {
  if (arg && c->count < ARGS)
    c->args[c->count++] = arg;
  else
    free(arg);
}

static char *joined(const char *a, const char *b, const char *c) {
  char *s = malloc(strlen(a) + strlen(b) + strlen(c) + 1u);
  if (s)
    strcat(strcat(strcpy(s, a), b), c);
  return s;
}

/* What the dialog begins with: the folder, and the name to save to. */
static char *start_path(const rw_file_opts *o) {
  const char *name = o->mode == RW_FILE_SAVE && o->name ? o->name : "";
  return o->folder ? joined(o->folder, "/", name) : *name ? strdup(name) : NULL;
}

/* "*.[pP][nN][gG] *.[jJ][pP][gG]" */
static void patterns_of(char *to, size_t size, const char *extensions) {
  size_t n = 0u;
  to[0] = '\0';
  for (const char *e = extensions + strspn(extensions, " "); *e && n + 16u < size;) {
    size_t len = strcspn(e, " ");
    if (n > 0u)
      to[n++] = ' ';
    pattern_of(to + n, size - n, e, len);
    n += strlen(to + n);
    e += len + strspn(e + len, " ");
  }
}

static void zenity(command *c, const rw_file_opts *o) {
  char *start = start_path(o);
  add(c, strdup("zenity"));
  add(c, strdup("--file-selection"));
  if (o->title)
    add(c, joined("--title=", o->title, ""));
  if (o->mode == RW_FILE_OPEN_SEVERAL) {
    add(c, strdup("--multiple"));
    add(c, strdup("--separator=\n"));
  }
  if (o->mode == RW_FILE_SAVE)
    add(c, strdup("--save"));
  if (o->mode == RW_FILE_FOLDER)
    add(c, strdup("--directory"));
  if (start)
    add(c, joined("--filename=", start, ""));
  for (const char *t = o->mode == RW_FILE_FOLDER ? NULL : o->types; t;) {
    char name[128], extensions[256], patterns[1024], filter[1200];
    t = rwi_shell_next_type(t, name, extensions);
    patterns_of(patterns, sizeof(patterns), extensions);
    snprintf(filter, sizeof(filter), "--file-filter=%s | %s", name, patterns);
    add(c, strdup(filter));
  }
  free(start);
}

static void kdialog(command *c, const rw_file_opts *o) {
  static const char *const modes[] = {"--getopenfilename", "--getopenfilename", "--getsavefilename",
                                      "--getexistingdirectory"};
  char *start = start_path(o), filters[4096] = "";
  size_t n = 0u;
  add(c, strdup("kdialog"));
  if (o->title) {
    add(c, strdup("--title"));
    add(c, strdup(o->title));
  }
  if (o->mode == RW_FILE_OPEN_SEVERAL) {
    add(c, strdup("--multiple"));
    add(c, strdup("--separate-output"));
  }
  add(c, strdup(modes[o->mode]));
  add(c, strdup(start ? start : "."));
  for (const char *t = o->types; t && n + 1300u < sizeof(filters);) {
    char name[128], extensions[256], patterns[1024];
    t = rwi_shell_next_type(t, name, extensions);
    patterns_of(patterns, sizeof(patterns), extensions);
    n += (size_t)snprintf(filters + n, sizeof(filters) - n, "%s%s (%s)", n ? "\n" : "", name,
                          patterns);
  }
  if (n > 0u && o->mode != RW_FILE_FOLDER)
    add(c, strdup(filters));
  free(start);
}

static bool start(rwi_dialog *d, command *c) {
  posix_spawn_file_actions_t files;
  int ends[2];
  bool ok;
  if (pipe2(ends, O_CLOEXEC) != 0)
    return false;
  posix_spawn_file_actions_init(&files);
  posix_spawn_file_actions_adddup2(&files, ends[1], STDOUT_FILENO);
  posix_spawn_file_actions_addopen(&files, STDERR_FILENO, "/dev/null", O_WRONLY, 0);
  ok = c->count > 0 && posix_spawnp(&d->child, c->args[0], &files, NULL, c->args, environ) == 0;
  posix_spawn_file_actions_destroy(&files);
  close(ends[1]);
  if (!ok) {
    d->child = 0;
    close(ends[0]);
    return false;
  }
  (void)fcntl(ends[0], F_SETFL, O_NONBLOCK);
  d->fd = ends[0];
  return true;
}

/* Tries what has not been tried yet. */
static bool ask_program(rwi_dialog *d) {
  void (*const programs[2])(command *c, const rw_file_opts *o) = {zenity, kdialog};
  const char *desktop = getenv("XDG_CURRENT_DESKTOP");
  const int first = desktop && strstr(desktop, "KDE") ? 1 : 0;
  while (d->helper < 2) {
    command c = {{NULL}, 0};
    bool ok;
    programs[(first + d->helper++) % 2](&c, &d->opts);
    ok = start(d, &c);
    while (c.count > 0)
      free(c.args[--c.count]);
    if (ok)
      return true;
  }
  return false;
}

static void end_child(rwi_dialog *d, int *status) {
  if (d->fd >= 0)
    close(d->fd);
  d->fd = -1;
  while (d->child > 0 && waitpid(d->child, status, 0) < 0 && errno == EINTR) {
  }
  d->child = 0;
}

static outcome poll_program(rwi_dialog *d) {
  char part[4096];
  int status = -1;
  ssize_t n;
  while ((n = read(d->fd, part, sizeof(part))) > 0)
    append(d, part, (size_t)n);
  if (n < 0 && (errno == EAGAIN || errno == EINTR))
    return WAITING;
  end_child(d, &status);
  if (!WIFEXITED(status) || WEXITSTATUS(status) > 1) /* 1: cancelled */
    return FAILED;
  if (WEXITSTATUS(status) != 0)
    d->size = 0u;
  /* One name per line */
  for (size_t i = 0u; i < d->size; ++i) {
    if (d->text[i] == '\n')
      d->text[i] = '\0';
  }
  if (d->size > 0u && d->text[d->size - 1u] != '\0')
    ++d->size; /* with the 0 that append has left there */
  return DONE;
}

/* ---- For the shells ---- */

rwi_dialog *rwi_dialog_open(const rw_file_opts *opts, const char *parent) {
  rwi_dialog *d = calloc(1u, sizeof(*d));
  if (!d)
    return NULL;
  d->fd = -1;
  d->opts = (rw_file_opts){opts->mode, copy_of(opts->title), copy_of(opts->folder),
                           copy_of(opts->name), copy_of(opts->types)};
  if (!ask_portal(d, parent)) {
    close_portal(d);
    if (!ask_program(d)) {
      rwi_dialog_close(d);
      return NULL;
    }
  }
  return d;
}

int rwi_dialog_fd(const rwi_dialog *d) { return d ? d->fd : -1; }

bool rwi_dialog_poll(rwi_dialog *d, const char **files, size_t *size) {
  outcome result = d->bus ? poll_portal(d) : poll_program(d);
  if (result == FAILED) {
    d->size = 0u;
    close_portal(d);
    if (ask_program(d))
      return false;
    fputs("RazorWings-UI: no file dialog: there is no desktop portal, zenity or kdialog\n", stderr);
  }
  *files = d->text;
  *size = result == DONE ? d->size : 0u;
  return result != WAITING;
}

void rwi_dialog_close(rwi_dialog *d) {
  int status;
  if (!d)
    return;
  close_portal(d);
  if (d->child > 0)
    (void)kill(d->child, SIGTERM);
  end_child(d, &status);
  free((char *)d->opts.title);
  free((char *)d->opts.folder);
  free((char *)d->opts.name);
  free((char *)d->opts.types);
  free(d->text);
  free(d);
}
