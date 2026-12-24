/* File dialogs on Linux, without anybody to use them: a desktop portal that runs in this process on
 * a bus of its own, and scripts that are called zenity and kdialog.
 * RW_TEST_BUS is the address of that bus; without it only the scripts are tested. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE 1
#endif

#include "platform/linux.h"

#ifdef HAVE_DBUS
#include <dbus/dbus.h>
#endif

#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int checks, failures;
#define CHECK(c)                                                                                   \
  (++checks,                                                                                       \
   (c) ? (void)0                                                                                   \
       : (void)(++failures, fprintf(stderr, "%s:%d: failed: %s\n", __FILE__, __LINE__, #c)))
#define CHECK_STR(a, b)                                                                            \
  (++checks, strcmp(a, b) == 0 ? (void)0                                                           \
                               : (void)(++failures, fprintf(stderr, "%s:%d: \"%s\" != \"%s\"\n",   \
                                                            __FILE__, __LINE__, a, b)))

static const char *directory;
static void (*meanwhile)(void); /* what else has to run while a dialog is open */

/* The files that were chosen, with | after each of them, or "nothing". */
static const char *result_of(rwi_dialog *d) {
  static char all[1024];
  const char *files = NULL;
  size_t size = 0u;
  bool over = false;
  all[0] = '\0';
  if (!d)
    return "no dialog";
  for (int i = 0; i < 500 && !over; ++i) {
    struct pollfd p = {rwi_dialog_fd(d), POLLIN, 0};
    if (meanwhile)
      meanwhile();
    if (poll(&p, 1, 10) > 0)
      over = rwi_dialog_poll(d, &files, &size);
  }
  CHECK(over);
  for (size_t at = 0u; at < size; at += strlen(files + at) + 1u) {
    strcat(all, files + at);
    strcat(all, "|");
  }
  rwi_dialog_close(d);
  return size ? all : "nothing";
}

/* ---- Programs ---- */

static void write_script(const char *name, const char *text) {
  char path[512];
  FILE *f;
  snprintf(path, sizeof(path), "%s/%s", directory, name);
  f = fopen(path, "w");
  CHECK(f != NULL);
  if (!f)
    return;
  fprintf(f, "#!/bin/sh\nprintf '%%s\\n' \"$@\" > '%s/args'\n%s\n", directory, text);
  fclose(f);
  chmod(path, 0755);
}

static void remove_script(const char *name) {
  char path[512];
  snprintf(path, sizeof(path), "%s/%s", directory, name);
  unlink(path);
}

/* What the last script was called with, one per line. */
static const char *args(void) {
  static char text[4096];
  char path[512];
  FILE *f;
  size_t n = 0u;
  snprintf(path, sizeof(path), "%s/args", directory);
  f = fopen(path, "r");
  if (f) {
    n = fread(text, 1u, sizeof(text) - 1u, f);
    fclose(f);
  }
  text[n] = '\0';
  return text;
}

static void test_programs(void) {
  rwi_dialog *d;
  setenv("PATH", directory, 1);
  setenv("DBUS_SESSION_BUS_ADDRESS", "unix:path=/nowhere", 1);
  unsetenv("XDG_CURRENT_DESKTOP");
  remove_script("zenity");
  remove_script("kdialog");
  CHECK(rwi_dialog_open(&(rw_file_opts){0}, "") == NULL);

  write_script("zenity", "echo '/one file'");
  CHECK_STR(result_of(rwi_dialog_open(&(rw_file_opts){0}, "")), "/one file|");
  CHECK_STR(args(), "--file-selection\n");
  write_script("zenity", "echo /a; echo /b");
  CHECK_STR(result_of(rwi_dialog_open(&(rw_file_opts){.mode = RW_FILE_OPEN_SEVERAL,
                                                      .title = "Some $(files)",
                                                      .folder = "/home",
                                                      .types = "Pictures|png jp2|All|*"},
                                      "")),
            "/a|/b|");
  CHECK_STR(args(), "--file-selection\n--title=Some $(files)\n--multiple\n--separator=\n\n"
                    "--filename=/home/\n--file-filter=Pictures | *.[pP][nN][gG] *.[jJ][pP]2\n"
                    "--file-filter=All | *\n");
  write_script("zenity", "exit 1"); /* cancelled */
  CHECK_STR(result_of(rwi_dialog_open(&(rw_file_opts){.mode = RW_FILE_SAVE, .name = "x.txt"}, "")),
            "nothing");
  CHECK_STR(args(), "--file-selection\n--save\n--filename=x.txt\n");

  /* One that does not work leads to the next. */
  write_script("zenity", "exit 5");
  write_script("kdialog", "echo /from/kdialog");
  CHECK_STR(
      result_of(rwi_dialog_open(&(rw_file_opts){.mode = RW_FILE_FOLDER, .folder = "/tmp"}, "")),
      "/from/kdialog|");
  CHECK_STR(args(), "--getexistingdirectory\n/tmp/\n");
  setenv("XDG_CURRENT_DESKTOP", "KDE", 1);
  write_script("zenity", "echo /from/zenity");
  CHECK_STR(result_of(rwi_dialog_open(&(rw_file_opts){.title = "T", .types = "A|a|All|*"}, "")),
            "/from/kdialog|");
  CHECK_STR(args(), "--title\nT\n--getopenfilename\n.\nA (*.[aA])\nAll (*)\n");
  write_script("kdialog", "kill -9 $$");
  CHECK_STR(result_of(rwi_dialog_open(&(rw_file_opts){0}, "")), "/from/zenity|");
  write_script("zenity", "exit 5");
  CHECK_STR(result_of(rwi_dialog_open(&(rw_file_opts){0}, "")), "nothing");

  /* The window closes first. */
  write_script("kdialog", "exec /bin/sleep 100");
  d = rwi_dialog_open(&(rw_file_opts){0}, "");
  CHECK(d != NULL);
  rwi_dialog_close(d);
  rwi_dialog_close(NULL);
}

/* ---- The portal ---- */

#ifdef HAVE_DBUS

static struct {
  DBusConnection *bus;
  char asked[2048]; /* the last call, in words */
  const char *uris[4];
  uint32_t code; /* 0 = something was chosen */
  bool refuses;
} portal;

/* Writes down any value. */
static void describe(DBusMessageIter *at) {
  char *to = portal.asked + strlen(portal.asked);
  const size_t left = sizeof(portal.asked) - strlen(portal.asked);
  const int type = dbus_message_iter_get_arg_type(at);
  if (type == DBUS_TYPE_STRING) {
    const char *s;
    dbus_message_iter_get_basic(at, &s);
    snprintf(to, left, "'%s' ", s);
  } else if (type == DBUS_TYPE_BOOLEAN || type == DBUS_TYPE_UINT32) {
    uint32_t v;
    dbus_message_iter_get_basic(at, &v);
    snprintf(to, left, "%u ", v);
  } else if (type == DBUS_TYPE_BYTE) {
    char c;
    dbus_message_iter_get_basic(at, &c);
    snprintf(to, left, "%c", c ? c : '0');
  } else if (dbus_type_is_container(type)) {
    DBusMessageIter in;
    dbus_message_iter_recurse(at, &in);
    strncat(to, "(", left - 1u);
    for (; dbus_message_iter_get_arg_type(&in) != DBUS_TYPE_INVALID; dbus_message_iter_next(&in))
      describe(&in);
    strncat(portal.asked, ") ", sizeof(portal.asked) - strlen(portal.asked) - 1u);
  }
}

static void respond(DBusMessage *call) {
  static const char *const handle = "/org/freedesktop/portal/desktop/request/1/razorwings";
  DBusMessage *answer = dbus_message_new_method_return(call);
  DBusMessage *signal =
      dbus_message_new_signal(handle, "org.freedesktop.portal.Request", "Response");
  const char *name = "uris";
  DBusMessageIter args_at, results, entry, value, list;
  dbus_message_append_args(answer, DBUS_TYPE_OBJECT_PATH, &handle, DBUS_TYPE_INVALID);
  dbus_connection_send(portal.bus, answer, NULL);
  dbus_message_unref(answer);

  dbus_message_iter_init_append(signal, &args_at);
  dbus_message_iter_append_basic(&args_at, DBUS_TYPE_UINT32, &portal.code);
  dbus_message_iter_open_container(&args_at, DBUS_TYPE_ARRAY, "{sv}", &results);
  dbus_message_iter_open_container(&results, DBUS_TYPE_DICT_ENTRY, NULL, &entry);
  dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &name);
  dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, "as", &value);
  dbus_message_iter_open_container(&value, DBUS_TYPE_ARRAY, "s", &list);
  for (int i = 0; portal.uris[i]; ++i)
    dbus_message_iter_append_basic(&list, DBUS_TYPE_STRING, &portal.uris[i]);
  dbus_message_iter_close_container(&value, &list);
  dbus_message_iter_close_container(&entry, &value);
  dbus_message_iter_close_container(&results, &entry);
  dbus_message_iter_close_container(&args_at, &results);
  dbus_message_set_destination(signal, dbus_message_get_sender(call));
  dbus_connection_send(portal.bus, signal, NULL);
  dbus_message_unref(signal);
}

static void run_portal(void) {
  DBusMessage *m;
  dbus_connection_read_write(portal.bus, 0);
  while ((m = dbus_connection_pop_message(portal.bus)) != NULL) {
    if (dbus_message_get_type(m) == DBUS_MESSAGE_TYPE_METHOD_CALL && portal.refuses) {
      DBusMessage *error = dbus_message_new_error(m, DBUS_ERROR_NOT_SUPPORTED, "no");
      dbus_connection_send(portal.bus, error, NULL);
      dbus_message_unref(error);
    } else if (dbus_message_get_type(m) == DBUS_MESSAGE_TYPE_METHOD_CALL) {
      DBusMessageIter at;
      snprintf(portal.asked, sizeof(portal.asked), "%s: ", dbus_message_get_member(m));
      dbus_message_iter_init(m, &at);
      do {
        describe(&at);
      } while (dbus_message_iter_next(&at));
      respond(m);
    }
    dbus_message_unref(m);
  }
  dbus_connection_flush(portal.bus);
}

static void test_portal(const char *address) {
  setenv("DBUS_SESSION_BUS_ADDRESS", address, 1);
  setenv("PATH", directory, 1);
  unsetenv("XDG_CURRENT_DESKTOP");
  write_script("zenity", "echo /from/zenity");

  /* A bus, but nobody on it who has dialogs */
  CHECK_STR(result_of(rwi_dialog_open(&(rw_file_opts){0}, "")), "/from/zenity|");

  portal.bus = dbus_bus_get_private(DBUS_BUS_SESSION, NULL);
  CHECK(portal.bus != NULL);
  if (!portal.bus)
    return;
  dbus_connection_set_exit_on_disconnect(portal.bus, FALSE);
  CHECK(dbus_bus_request_name(portal.bus, "org.freedesktop.portal.Desktop", 0, NULL) == 1);
  meanwhile = run_portal;

  portal.uris[0] = "file:///home/a%20b.png";
  CHECK_STR(result_of(rwi_dialog_open(&(rw_file_opts){0}, "x11:2a")), "/home/a b.png|");
  CHECK_STR(portal.asked, "OpenFile: 'x11:2a' '' (('handle_token' ('razorwings' ) ) ) ");
  portal.uris[1] = "file:///home/%E4%B8%AD";
  CHECK_STR(result_of(rwi_dialog_open(&(rw_file_opts){.mode = RW_FILE_OPEN_SEVERAL,
                                                      .title = "T",
                                                      .folder = "/tmp",
                                                      .types = "Pictures|png|All|*"},
                                      "")),
            "/home/a b.png|/home/\xe4\xb8\xad|");
  CHECK_STR(portal.asked,
            "OpenFile: '' 'T' (('handle_token' ('razorwings' ) ) ('multiple' (1 ) ) "
            "('current_folder' ((/tmp0) ) ) ('filters' ((('Pictures' ((0 '*.[pP][nN][gG]' ) ) ) "
            "('All' ((0 '*' ) ) ) ) ) ) ) ");
  portal.uris[1] = NULL;
  CHECK_STR(result_of(rwi_dialog_open(&(rw_file_opts){.mode = RW_FILE_SAVE, .name = "n"}, "")),
            "/home/a b.png|");
  CHECK_STR(portal.asked, "SaveFile: '' '' (('handle_token' ('razorwings' ) ) "
                          "('current_name' ('n' ) ) ) ");
  portal.code = 1u; /* cancelled */
  CHECK_STR(result_of(rwi_dialog_open(&(rw_file_opts){.mode = RW_FILE_FOLDER}, "")), "nothing");
  CHECK_STR(portal.asked, "OpenFile: '' '' (('handle_token' ('razorwings' ) ) "
                          "('directory' (1 ) ) ) ");
  portal.refuses = true;
  CHECK_STR(result_of(rwi_dialog_open(&(rw_file_opts){0}, "")), "/from/zenity|");
  rwi_dialog_close(rwi_dialog_open(&(rw_file_opts){0}, ""));
  dbus_connection_close(portal.bus);
  dbus_connection_unref(portal.bus);
  meanwhile = NULL;
}

#endif

int main(int argc, char **argv) {
  directory = argc > 1 ? argv[1] : ".";
  mkdir(directory, 0755);
  unsetenv("DISPLAY"); /* nothing is to appear on a screen */
  unsetenv("WAYLAND_DISPLAY");
#ifdef HAVE_DBUS
  if (getenv("RW_TEST_BUS"))
    test_portal(getenv("RW_TEST_BUS"));
  else
#endif
    test_programs();
  printf("%d checks, %d failed\n", checks, failures);
  return failures ? 1 : 0;
}
