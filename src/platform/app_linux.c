/* Linux: chooses between Wayland and X11. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE 1
#endif

#include "linux.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <time.h>
#include <unistd.h>

#define WRITE_TIMEOUT_MS 1000

uint64_t rwi_now_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}

float rwi_scale_from_env(void) {
  const char *env = getenv("RW_UI_SCALE");
  float scale = env ? (float)atof(env) : 0.0f;
  return scale >= 1.0f && scale <= 4.0f ? scale : 0.0f;
}

int rwi_wake_open(void) { return eventfd(0u, EFD_NONBLOCK | EFD_CLOEXEC); }
void rwi_wake(void *fd) { (void)eventfd_write(*(const int *)fd, 1u); }
bool rwi_woken(int fd) {
  eventfd_t count;
  return eventfd_read(fd, &count) == 0;
}

int rwi_key_of_symbol(unsigned long s) {
  static const struct {
    unsigned short symbol;
    short key;
  } map[] = {{0xff08, RW_KEY_BACKSPACE},
             {0xff09, RW_KEY_TAB},
             {0xfe20, RW_KEY_TAB}, /* with Shift */
             {0xff0d, RW_KEY_ENTER},
             {0xff1b, RW_KEY_ESCAPE},
             {0xffff, RW_KEY_DELETE},
             {0xff50, RW_KEY_HOME},
             {0xff51, RW_KEY_LEFT},
             {0xff52, RW_KEY_UP},
             {0xff53, RW_KEY_RIGHT},
             {0xff54, RW_KEY_DOWN},
             {0xff55, RW_KEY_PAGE_UP},
             {0xff56, RW_KEY_PAGE_DOWN},
             {0xff57, RW_KEY_END},
             /* the same on the keypad */
             {0xff8d, RW_KEY_ENTER},
             {0xff9f, RW_KEY_DELETE},
             {0xff95, RW_KEY_HOME},
             {0xff96, RW_KEY_LEFT},
             {0xff97, RW_KEY_UP},
             {0xff98, RW_KEY_RIGHT},
             {0xff99, RW_KEY_DOWN},
             {0xff9a, RW_KEY_PAGE_UP},
             {0xff9b, RW_KEY_PAGE_DOWN},
             {0xff9c, RW_KEY_END},
             {0xffab, '+'},
             {0xffad, '-'}};
  if (s >= 32u && s < 127u)
    return (int)s;
  if (s >= 0xffb0u && s <= 0xffb9u) /* keypad */
    return '0' + (int)(s - 0xffb0u);
  if (s >= 0xffbeu && s <= 0xffc9u)
    return RW_KEY_F1 + (int)(s - 0xffbeu);
  for (size_t i = 0u; i < sizeof(map) / sizeof(map[0]); ++i) {
    if (map[i].symbol == s)
      return map[i].key;
  }
  return RW_KEY_NONE;
}

/* ---- Clipboard ---- */

void rwi_write_all(int fd, const char *text, size_t len) {
  struct sigaction ignore, previous;
  memset(&ignore, 0, sizeof(ignore));
  ignore.sa_handler = SIG_IGN;
  sigaction(SIGPIPE, &ignore, &previous);
  (void)fcntl(fd, F_SETFL, O_NONBLOCK);
  while (len > 0u) {
    ssize_t n = write(fd, text, len);
    if (n > 0) {
      text += n;
      len -= (size_t)n;
    } else if (errno == EAGAIN) {
      struct pollfd p = {fd, POLLOUT, 0};
      if (poll(&p, 1, WRITE_TIMEOUT_MS) == 0)
        break;
    } else if (errno != EINTR) {
      break;
    }
  }
  sigaction(SIGPIPE, &previous, NULL);
}

static bool pipe_to(const char *command, const char *text) {
  FILE *f = popen(command, "w");
  if (!f)
    return false;
  rwi_write_all(fileno(f), text, strlen(text));
  return pclose(f) == 0;
}

void rwi_hand_over_clipboard(const char *text) {
  if (!text)
    return;
  if (getenv("WAYLAND_DISPLAY") && pipe_to("wl-copy 2>/dev/null", text))
    return;
  if (getenv("DISPLAY") && !pipe_to("xclip -selection clipboard 2>/dev/null", text))
    (void)pipe_to("xsel --clipboard --input 2>/dev/null", text);
}

/* ---- Drag and drop ---- */

static int hex_digit(char c) {
  return c >= '0' && c <= '9'   ? c - '0'
         : c >= 'a' && c <= 'f' ? c - 'a' + 10
         : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                : -1;
}

size_t rwi_files_of_uris(char *text) {
  static const char scheme[] = "file://";
  char *out = text;
  for (const char *line = text; *line;) {
    size_t len = strcspn(line, "\r\n");
    const char *end = line + len, *p = line + sizeof(scheme) - 1u;
    if (len > sizeof(scheme) - 1u && strncmp(line, scheme, sizeof(scheme) - 1u) == 0 &&
        (p = memchr(p, '/', (size_t)(end - p))) != NULL) { /* after the name of the host */
      while (p < end) {
        int high = *p == '%' && end - p > 2 ? hex_digit(p[1]) : -1;
        int low = high >= 0 ? hex_digit(p[2]) : -1;
        *out++ = low >= 0 && high + low > 0 ? (char)(high * 16 + low) : *p;
        p += low >= 0 && high + low > 0 ? 3 : 1;
      }
      line = end + strspn(end, "\r\n"); /* before the next line writes over it */
      *out++ = '\0';
    } else {
      line = end + strspn(end, "\r\n");
    }
  }
  return (size_t)(out - text);
}

/* ---- Entry ---- */

int rw_app_run(const rw_app *app) {
  const char *backend = getenv("RW_UI_BACKEND"); /* "wayland" or "x11" to insist on one */
  int result = RWI_NO_DISPLAY;
  if (!backend || strcmp(backend, "x11") != 0)
    result = rwi_run_wayland(app);
  if (result == RWI_NO_DISPLAY && (!backend || strcmp(backend, "wayland") != 0))
    result = rwi_run_x11(app);
  if (result == RWI_NO_DISPLAY) {
    fputs("RazorWings-UI: cannot open a window: neither Wayland nor X11 is available\n", stderr);
    result = 1;
  }
  return result;
}
