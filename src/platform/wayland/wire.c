#ifndef _GNU_SOURCE
#define _GNU_SOURCE 1
#endif

#include "wire.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#define FIRST_SERVER_ID 0xff000000u /* made by the compositor: only offers of data */
#define DEAD 0x80u                  /* destroyed, but its number is not free yet */
#define MAX_STRING 3800u            /* older compositors do not accept more than 4096 bytes */
#define SEND_TIMEOUT_MS 5000

/* ---- Connection ---- */

static int open_socket(void) {
  const char *inherited = getenv("WAYLAND_SOCKET"), *name = getenv("WAYLAND_DISPLAY");
  const char *dir = getenv("XDG_RUNTIME_DIR");
  struct sockaddr_un addr;
  int fd, n;

  if (inherited) {
    fd = atoi(inherited);
    unsetenv("WAYLAND_SOCKET"); /* not for our own children */
    return fcntl(fd, F_SETFD, FD_CLOEXEC) == 0 ? fd : -1;
  }
  if (!name || !name[0] || (name[0] != '/' && !dir))
    return -1;
  memset(&addr, 0, sizeof(addr));
  addr.sun_family = AF_UNIX;
  n = name[0] == '/' ? snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", name)
                     : snprintf(addr.sun_path, sizeof(addr.sun_path), "%s/%s", dir, name);
  if (n < 0 || (size_t)n >= sizeof(addr.sun_path))
    return -1;
  fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if (fd >= 0 && connect(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
    close(fd);
    fd = -1;
  }
  return fd;
}

bool rwi_wl_connect(rwi_wl *w) {
  memset(w, 0, sizeof(*w));
  w->types[1] = WL_DISPLAY;
  w->fd = open_socket();
  w->lost = w->fd < 0;
  return !w->lost;
}

void rwi_wl_close(rwi_wl *w) {
  while (w->fd_count > 0)
    close(w->fds[--w->fd_count]);
  if (w->fd >= 0)
    close(w->fd);
  w->fd = -1;
  w->lost = true;
}

/* ---- Requests ---- */

uint32_t rwi_wl_new(rwi_wl *w, rwi_wl_type type) {
  for (uint32_t id = 2u; id < RWI_WL_IDS; ++id) { /* the lowest one: there must be no gaps */
    if (w->types[id] == WL_FREE) {
      w->types[id] = (uint8_t)type;
      return id;
    }
  }
  w->lost = true;
  return 0u;
}

/* Sends everything, and `fd` along with it unless that is -1. */
static void transmit(rwi_wl *w, int fd) {
  char *at = (char *)w->out;
  size_t left = w->out_end;
  union {
    struct cmsghdr align;
    char bytes[CMSG_SPACE(sizeof(int))];
  } control;

  while (left > 0u && !w->lost) {
    struct iovec part = {at, left};
    struct msghdr msg = {0};
    ssize_t n;
    msg.msg_iov = &part;
    msg.msg_iovlen = 1u;
    if (fd >= 0) {
      struct cmsghdr *c;
      memset(&control, 0, sizeof(control));
      msg.msg_control = control.bytes;
      msg.msg_controllen = sizeof(control.bytes);
      c = CMSG_FIRSTHDR(&msg);
      c->cmsg_level = SOL_SOCKET;
      c->cmsg_type = SCM_RIGHTS;
      c->cmsg_len = CMSG_LEN(sizeof(int));
      memcpy(CMSG_DATA(c), &fd, sizeof(int));
    }
    n = sendmsg(w->fd, &msg, MSG_NOSIGNAL | MSG_DONTWAIT);
    if (n > 0) {
      at += n;
      left -= (size_t)n;
      fd = -1;
    } else if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
      struct pollfd p = {w->fd, POLLOUT, 0};
      w->lost = poll(&p, 1, SEND_TIMEOUT_MS) == 0;
    } else if (n == 0 || errno != EINTR) {
      w->lost = true;
    }
  }
  w->out_end = 0u;
}

void rwi_wl_flush(rwi_wl *w) { transmit(w, -1); }

void rwi_wl_send(rwi_wl *w, uint32_t object, int request, const char *types, ...) {
  uint32_t message[sizeof(w->out) / 4u];
  size_t n = 2u; /* words */
  int fd = -1;
  va_list args;

  if (w->lost)
    return;
  va_start(args, types);
  for (const char *t = types; *t; ++t) {
    if (*t == 'h') {
      fd = va_arg(args, int);
    } else if (*t == 's') {
      const char *s = va_arg(args, const char *);
      size_t len = s ? strlen(s) : 0u;
      if (!s) {
        message[n++] = 0u;
        continue;
      }
      if (len > MAX_STRING) {
        len = MAX_STRING;
        while (len > 0u && ((unsigned char)s[len] & 0xc0u) == 0x80u)
          --len;
      }
      message[n++] = (uint32_t)len + 1u;
      message[n + len / 4u] = 0u; /* end and padding */
      memcpy(&message[n], s, len);
      n += len / 4u + 1u;
    } else {
      message[n++] = va_arg(args, uint32_t);
    }
  }
  va_end(args);
  message[0] = object;
  message[1] = (uint32_t)(n * 4u) << 16 | (uint32_t)request;
  if (w->out_end + n * 4u > sizeof(w->out))
    rwi_wl_flush(w);
  memcpy((char *)w->out + w->out_end, message, n * 4u);
  w->out_end += n * 4u;
  if (fd >= 0)
    transmit(w, fd);
}

void rwi_wl_destroy(rwi_wl *w, uint32_t object, int request) {
  if (object == 0u)
    return;
  rwi_wl_send(w, object, request, "");
  if (object < RWI_WL_IDS)
    w->types[object] |= DEAD;
}

/* ---- Events ---- */

void rwi_wl_read(rwi_wl *w) {
  union {
    struct cmsghdr align;
    char bytes[CMSG_SPACE(28 * sizeof(int))]; /* the most that can arrive at once */
  } control;
  struct iovec part;
  struct msghdr msg = {0};
  ssize_t n;

  memmove(w->in, (char *)w->in + w->in_at, w->in_end - w->in_at);
  w->in_end -= w->in_at;
  w->in_at = 0u;
  part.iov_base = (char *)w->in + w->in_end;
  part.iov_len = sizeof(w->in) - w->in_end;
  msg.msg_iov = &part;
  msg.msg_iovlen = 1u;
  msg.msg_control = control.bytes;
  msg.msg_controllen = sizeof(control.bytes);
  n = recvmsg(w->fd, &msg, MSG_DONTWAIT | MSG_CMSG_CLOEXEC);
  if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR))
    return;
  if (n <= 0) {
    w->lost = true;
    return;
  }
  w->in_end += (size_t)n;
  for (struct cmsghdr *c = CMSG_FIRSTHDR(&msg); c; c = CMSG_NXTHDR(&msg, c)) {
    size_t count = (c->cmsg_len - CMSG_LEN(0)) / sizeof(int);
    if (c->cmsg_level != SOL_SOCKET || c->cmsg_type != SCM_RIGHTS)
      continue;
    for (size_t i = 0u; i < count; ++i) {
      int fd;
      memcpy(&fd, CMSG_DATA(c) + i * sizeof(int), sizeof(int));
      if (w->fd_count < (int)(sizeof(w->fds) / sizeof(w->fds[0])))
        w->fds[w->fd_count++] = fd;
      else
        close(fd);
    }
  }
}

/* The display itself takes care of errors and of numbers that are free again. */
static bool handle_display(rwi_wl *w) {
  if (w->event == ON_DELETE_ID) {
    uint32_t id = rwi_wl_uint(w);
    if (id < RWI_WL_IDS)
      w->types[id] = WL_FREE;
  } else if (w->event == ON_ERROR) {
    uint32_t object = rwi_wl_uint(w), code = rwi_wl_uint(w);
    int type = object < RWI_WL_IDS ? w->types[object] & ~DEAD : 0;
    fprintf(stderr, "RazorWings-UI: Wayland error %u on object %u of type %d: %s\n", code, object,
            type, rwi_wl_string(w));
    w->lost = true;
  } else {
    return false;
  }
  return true;
}

bool rwi_wl_next(rwi_wl *w) {
  for (;;) {
    const uint32_t *message = (const uint32_t *)((const char *)w->in + w->in_at);
    size_t size;
    uint8_t type;

    if (w->has_fd) { /* nobody wanted it */
      int fd = rwi_wl_fd(w);
      if (fd >= 0)
        close(fd);
    }
    if (w->lost || w->in_end - w->in_at < 8u)
      return false;
    size = message[1] >> 16;
    if (size < 8u || size % 4u != 0u) {
      w->lost = true;
      return false;
    }
    if (w->in_end - w->in_at < size)
      return false;
    w->in_at += size;
    w->object = message[0];
    type = w->object >= FIRST_SERVER_ID ? (uint8_t)WL_DATA_OFFER
           : w->object < RWI_WL_IDS     ? w->types[w->object]
                                        : (uint8_t)WL_FREE;
    w->event = WL_EVENT(type & ~DEAD, message[1] & 0xffu);
    w->arg = message + 2;
    w->arg_end = message + size / 4u;
    w->has_fd = w->event == ON_KEYBOARD_KEYMAP || w->event == ON_SOURCE_SEND ||
                w->event == ON_FEEDBACK_TABLE;
    if (!(type & DEAD) && !handle_display(w))
      return true;
  }
}

uint32_t rwi_wl_uint(rwi_wl *w) { return w->arg < w->arg_end ? *w->arg++ : 0u; }

int rwi_wl_int(rwi_wl *w) { return (int)rwi_wl_uint(w); }

/* Bytes of a string or an array. */
static const void *block(rwi_wl *w, size_t *size) {
  const void *data = w->arg + 1;
  size_t words;
  *size = rwi_wl_uint(w);
  words = *size / 4u + (*size % 4u != 0u);
  if (words > (size_t)(w->arg_end - w->arg)) {
    *size = 0u;
    w->arg = w->arg_end;
    return NULL;
  }
  w->arg += words;
  return data;
}

const char *rwi_wl_string(rwi_wl *w) {
  size_t size;
  const char *s = block(w, &size);
  return size > 0u && s[size - 1u] == '\0' ? s : "";
}

const uint32_t *rwi_wl_array(rwi_wl *w, int *count) {
  size_t size;
  const uint32_t *a = block(w, &size);
  *count = (int)(size / 4u);
  return a;
}

int rwi_wl_fd(rwi_wl *w) {
  int fd = -1;
  w->has_fd = false;
  if (w->fd_count > 0) {
    fd = w->fds[0];
    memmove(w->fds, w->fds + 1, (size_t)--w->fd_count * sizeof(w->fds[0]));
  }
  return fd;
}
