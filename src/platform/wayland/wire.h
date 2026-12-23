/* A small Wayland client: the wire protocol over a socket, without libwayland.
 *
 * A message is an object, a number that says what to do, and arguments of 32 bits, strings, arrays
 * or file descriptors. The numbers belong to the protocol and never change; those that are used are
 * listed here. */
#ifndef RWI_WAYLAND_H
#define RWI_WAYLAND_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum rwi_wl_type {
  WL_FREE,
  WL_DISPLAY,
  WL_REGISTRY,
  WL_CALLBACK,
  WL_COMPOSITOR,
  WL_SUBCOMPOSITOR,
  WL_SHM,
  WL_SHM_POOL,
  WL_BUFFER,
  WL_SURFACE,
  WL_SUBSURFACE,
  WL_OUTPUT,
  WL_SEAT,
  WL_POINTER,
  WL_KEYBOARD,
  WL_TOUCH,
  WL_DATA_DEVICE_MANAGER,
  WL_DATA_DEVICE,
  WL_DATA_SOURCE,
  WL_DATA_OFFER,
  XDG_WM_BASE,
  XDG_SURFACE,
  XDG_TOPLEVEL,
  DECORATION_MANAGER,
  DECORATION,
  VIEWPORTER,
  VIEWPORT,
  FRACTIONAL_SCALE_MANAGER,
  FRACTIONAL_SCALE,
  CURSOR_SHAPE_MANAGER,
  CURSOR_SHAPE_DEVICE,
  TEXT_INPUT_MANAGER,
  TEXT_INPUT,
  WL_DMABUF,
  WL_DMABUF_FEEDBACK,
  WL_DMABUF_PARAMS
} rwi_wl_type;

/* Requests: numbers for rwi_wl_send. Destroying is 0 where nothing else is said. */
enum {
  WL_DISPLAY_SYNC = 0,
  WL_DISPLAY_GET_REGISTRY = 1,
  WL_REGISTRY_BIND = 0,
  WL_COMPOSITOR_CREATE_SURFACE = 0,
  WL_SUBCOMPOSITOR_GET_SUBSURFACE = 1,
  WL_SUBSURFACE_SET_POSITION = 1,
  WL_SHM_CREATE_POOL = 0,
  WL_SHM_POOL_CREATE_BUFFER = 0,
  WL_SHM_POOL_DESTROY = 1,
  WL_SURFACE_ATTACH = 1,
  WL_SURFACE_FRAME = 3,
  WL_SURFACE_COMMIT = 6,
  WL_SURFACE_SET_BUFFER_SCALE = 8,
  WL_SURFACE_DAMAGE_BUFFER = 9,
  WL_SEAT_GET_POINTER = 0,
  WL_SEAT_GET_KEYBOARD = 1,
  WL_SEAT_GET_TOUCH = 2,
  WL_POINTER_SET_CURSOR = 0,
  WL_POINTER_RELEASE = 1,
  WL_KEYBOARD_RELEASE = 0,
  WL_TOUCH_RELEASE = 0,
  WL_OUTPUT_RELEASE = 0,
  WL_DATA_DEVICE_MANAGER_CREATE_SOURCE = 0,
  WL_DATA_DEVICE_MANAGER_GET_DEVICE = 1,
  WL_DATA_DEVICE_SET_SELECTION = 1,
  WL_DATA_SOURCE_OFFER = 0,
  WL_DATA_SOURCE_DESTROY = 1,
  WL_DATA_OFFER_ACCEPT = 0,
  WL_DATA_OFFER_RECEIVE = 1,
  WL_DATA_OFFER_DESTROY = 2,
  WL_DATA_OFFER_FINISH = 3,
  WL_DATA_OFFER_SET_ACTIONS = 4,
  XDG_WM_BASE_GET_XDG_SURFACE = 2,
  XDG_WM_BASE_PONG = 3,
  XDG_SURFACE_GET_TOPLEVEL = 1,
  XDG_SURFACE_SET_WINDOW_GEOMETRY = 3,
  XDG_SURFACE_ACK_CONFIGURE = 4,
  XDG_TOPLEVEL_SET_TITLE = 2,
  XDG_TOPLEVEL_SET_APP_ID = 3,
  XDG_TOPLEVEL_SHOW_WINDOW_MENU = 4,
  XDG_TOPLEVEL_MOVE = 5,
  XDG_TOPLEVEL_RESIZE = 6,
  XDG_TOPLEVEL_SET_MIN_SIZE = 8,
  XDG_TOPLEVEL_SET_MAXIMIZED = 9,
  XDG_TOPLEVEL_UNSET_MAXIMIZED = 10,
  XDG_TOPLEVEL_SET_MINIMIZED = 13,
  DECORATION_MANAGER_GET_DECORATION = 1,
  DECORATION_SET_MODE = 1,
  VIEWPORTER_GET_VIEWPORT = 1,
  VIEWPORT_SET_DESTINATION = 2,
  FRACTIONAL_SCALE_MANAGER_GET_SCALE = 1,
  CURSOR_SHAPE_MANAGER_GET_POINTER = 1,
  CURSOR_SHAPE_DEVICE_SET_SHAPE = 1,
  TEXT_INPUT_MANAGER_GET_TEXT_INPUT = 1,
  TEXT_INPUT_ENABLE = 1,
  TEXT_INPUT_DISABLE = 2,
  TEXT_INPUT_SET_SURROUNDING_TEXT = 3,
  TEXT_INPUT_SET_TEXT_CHANGE_CAUSE = 4,
  TEXT_INPUT_SET_CONTENT_TYPE = 5,
  TEXT_INPUT_SET_CURSOR_RECTANGLE = 6,
  TEXT_INPUT_COMMIT = 7,
  WL_DMABUF_CREATE_PARAMS = 1,
  WL_DMABUF_GET_DEFAULT_FEEDBACK = 2,
  WL_PARAMS_ADD = 1,
  WL_PARAMS_CREATE = 2,
  WL_PARAMS_CREATE_IMMED = 3
};

/* Events, combined with the type of the object they are for. */
#define WL_EVENT(type, number) ((int)(type) << 8 | (number))
enum {
  ON_ERROR = WL_EVENT(WL_DISPLAY, 0),
  ON_DELETE_ID = WL_EVENT(WL_DISPLAY, 1),
  ON_GLOBAL = WL_EVENT(WL_REGISTRY, 0),
  ON_GLOBAL_REMOVE = WL_EVENT(WL_REGISTRY, 1),
  ON_CALLBACK_DONE = WL_EVENT(WL_CALLBACK, 0),
  ON_BUFFER_RELEASE = WL_EVENT(WL_BUFFER, 0),
  ON_SURFACE_ENTER = WL_EVENT(WL_SURFACE, 0),
  ON_SURFACE_LEAVE = WL_EVENT(WL_SURFACE, 1),
  ON_SURFACE_PREFERRED_SCALE = WL_EVENT(WL_SURFACE, 2),
  ON_OUTPUT_SCALE = WL_EVENT(WL_OUTPUT, 3),
  ON_SEAT_CAPABILITIES = WL_EVENT(WL_SEAT, 0),
  ON_POINTER_ENTER = WL_EVENT(WL_POINTER, 0),
  ON_POINTER_LEAVE = WL_EVENT(WL_POINTER, 1),
  ON_POINTER_MOTION = WL_EVENT(WL_POINTER, 2),
  ON_POINTER_BUTTON = WL_EVENT(WL_POINTER, 3),
  ON_POINTER_AXIS = WL_EVENT(WL_POINTER, 4),
  ON_POINTER_FRAME = WL_EVENT(WL_POINTER, 5),
  ON_POINTER_AXIS_SOURCE = WL_EVENT(WL_POINTER, 6),
  ON_POINTER_AXIS_DISCRETE = WL_EVENT(WL_POINTER, 8),
  ON_POINTER_AXIS_VALUE120 = WL_EVENT(WL_POINTER, 9),
  ON_KEYBOARD_KEYMAP = WL_EVENT(WL_KEYBOARD, 0),
  ON_KEYBOARD_ENTER = WL_EVENT(WL_KEYBOARD, 1),
  ON_KEYBOARD_LEAVE = WL_EVENT(WL_KEYBOARD, 2),
  ON_KEYBOARD_KEY = WL_EVENT(WL_KEYBOARD, 3),
  ON_KEYBOARD_MODIFIERS = WL_EVENT(WL_KEYBOARD, 4),
  ON_KEYBOARD_REPEAT_INFO = WL_EVENT(WL_KEYBOARD, 5),
  ON_TOUCH_DOWN = WL_EVENT(WL_TOUCH, 0),
  ON_TOUCH_UP = WL_EVENT(WL_TOUCH, 1),
  ON_TOUCH_MOTION = WL_EVENT(WL_TOUCH, 2),
  ON_TOUCH_CANCEL = WL_EVENT(WL_TOUCH, 4),
  ON_DATA_OFFER = WL_EVENT(WL_DATA_DEVICE, 0),
  ON_DRAG_ENTER = WL_EVENT(WL_DATA_DEVICE, 1),
  ON_DRAG_LEAVE = WL_EVENT(WL_DATA_DEVICE, 2),
  ON_DRAG_MOTION = WL_EVENT(WL_DATA_DEVICE, 3),
  ON_DROP = WL_EVENT(WL_DATA_DEVICE, 4),
  ON_SELECTION = WL_EVENT(WL_DATA_DEVICE, 5),
  ON_OFFER_TYPE = WL_EVENT(WL_DATA_OFFER, 0),
  ON_OFFER_ACTION = WL_EVENT(WL_DATA_OFFER, 2),
  ON_SOURCE_SEND = WL_EVENT(WL_DATA_SOURCE, 1),
  ON_SOURCE_CANCELLED = WL_EVENT(WL_DATA_SOURCE, 2),
  ON_PING = WL_EVENT(XDG_WM_BASE, 0),
  ON_CONFIGURE = WL_EVENT(XDG_SURFACE, 0),
  ON_TOPLEVEL_CONFIGURE = WL_EVENT(XDG_TOPLEVEL, 0),
  ON_TOPLEVEL_CLOSE = WL_EVENT(XDG_TOPLEVEL, 1),
  ON_TOPLEVEL_BOUNDS = WL_EVENT(XDG_TOPLEVEL, 2),
  ON_TOPLEVEL_CAPABILITIES = WL_EVENT(XDG_TOPLEVEL, 3),
  ON_DECORATION_MODE = WL_EVENT(DECORATION, 0),
  ON_FRACTIONAL_SCALE = WL_EVENT(FRACTIONAL_SCALE, 0),
  ON_TEXT_ENTER = WL_EVENT(TEXT_INPUT, 0),
  ON_TEXT_LEAVE = WL_EVENT(TEXT_INPUT, 1),
  ON_TEXT_PREEDIT = WL_EVENT(TEXT_INPUT, 2),
  ON_TEXT_COMMIT = WL_EVENT(TEXT_INPUT, 3),
  ON_TEXT_DELETE = WL_EVENT(TEXT_INPUT, 4),
  ON_TEXT_DONE = WL_EVENT(TEXT_INPUT, 5),
  ON_DMABUF_MODIFIER = WL_EVENT(WL_DMABUF, 1),
  ON_FEEDBACK_TABLE = WL_EVENT(WL_DMABUF_FEEDBACK, 1),
  ON_FEEDBACK_DEVICE = WL_EVENT(WL_DMABUF_FEEDBACK, 2),
  ON_PARAMS_CREATED = WL_EVENT(WL_DMABUF_PARAMS, 0)
};

#define RWI_WL_IDS 256       /* far more than one window needs */
#define RWI_WL_BUFFER 131072 /* twice the largest message */

typedef struct rwi_wl {
  int fd;
  bool lost; /* the connection: nothing works any more */
  uint8_t types[RWI_WL_IDS];
  uint32_t in[RWI_WL_BUFFER / 4], out[1024];
  size_t in_at, in_end, out_end; /* bytes */
  int fds[32];                   /* received, but not taken yet */
  int fd_count;

  /* Current event */
  uint32_t object;
  int event;
  const uint32_t *arg, *arg_end;
  bool has_fd;
} rwi_wl;

/* Connects to the compositor the environment names. */
bool rwi_wl_connect(rwi_wl *w);
void rwi_wl_close(rwi_wl *w);

/* A number for a new object, to be passed to the request that creates it. */
uint32_t rwi_wl_new(rwi_wl *w, rwi_wl_type type);
/* One letter for each argument: u = 32 bits of any kind, s = string, h = file descriptor. */
void rwi_wl_send(rwi_wl *w, uint32_t object, int request, const char *types, ...);
/* Sends a destructor. No more events arrive for the object. Object 0 is ignored. */
void rwi_wl_destroy(rwi_wl *w, uint32_t object, int request);
void rwi_wl_flush(rwi_wl *w);

/* Reads what has arrived, without waiting. */
void rwi_wl_read(rwi_wl *w);
/* Goes to the next event that has been read. Its arguments have to be taken in order. */
bool rwi_wl_next(rwi_wl *w);
uint32_t rwi_wl_uint(rwi_wl *w);
int rwi_wl_int(rwi_wl *w);
const char *rwi_wl_string(rwi_wl *w); /* never NULL; valid until the next read */
const uint32_t *rwi_wl_array(rwi_wl *w, int *count);
int rwi_wl_fd(rwi_wl *w); /* owned by the caller; -1 if missing */

#endif /* RWI_WAYLAND_H */
