/* The activity: a NativeActivity, so that apps contain no Java code. The app is defined with
 * RW_MAIN. */
#include "shell.h"

#include "../../gpu/display.h"

#include <android/choreographer.h>
#include <android/configuration.h>
#include <android/window.h>

#include <sys/eventfd.h>
#include <sys/timerfd.h>
#include <time.h>
#include <unistd.h>

/* What is there instead of AChoreographer_postFrameCallback needs API 29. */
#pragma clang diagnostic ignored "-Wdeprecated-declarations"

static uint64_t now_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}

/* ---- Frame ---- */

static float query_scale(ANativeActivity *activity) {
  AConfiguration *config = AConfiguration_new();
  int density;
  AConfiguration_fromAssetManager(config, activity->assetManager);
  density = AConfiguration_getDensity(config);
  AConfiguration_delete(config);
  return density > 0 && density < ACONFIGURATION_DENSITY_ANY ? (float)density / 160.0f : 2.5f;
}

static void update(android_shell *s, bool force_paint);

/* The screen is ready for the next picture. Cannot be called off, so it may be too late. */
static void on_frame(long time, void *data) {
  android_shell *s = data;
  (void)time;
  s->frame_posted = false;
  if (s->activity)
    update(s, false);
  else
    free(s);
}

/* The system copies what is outside the damaged area from the buffer shown before, or extends the
 * area if it cannot. */
static void present(android_shell *s, bool everything) {
  const rwi_native native = {NULL, (uintptr_t)s->window, WINDOW_FORMAT_RGBA_8888, 0u};
  int width = ANativeWindow_getWidth(s->window), height = ANativeWindow_getHeight(s->window);
  bool gpu = rwi_shell_use_gpu(&s->shell, &native);
  const rw_rect *dirty;
  rw_rect d;
  ARect bounds;
  ANativeWindow_Buffer buffer;
  int count;

  if (gpu && rwi_shell_show(&s->shell, 0, &dirty, &count))
    return;
  d = everything || gpu ? (rw_rect){0, 0, width, height} : rw_ui_damage(s->shell.ui);
  bounds = (ARect){d.x, d.y, d.x + d.w, d.y + d.h};
  /* A new window has another one, and so has one that the GPU has left. */
  if (ANativeWindow_getFormat(s->window) != WINDOW_FORMAT_RGBA_8888)
    ANativeWindow_setBuffersGeometry(s->window, 0, 0, WINDOW_FORMAT_RGBA_8888);
  if (d.w <= 0 || ANativeWindow_lock(s->window, &buffer, &bounds) != 0)
    return;
  /* The buffer can lag behind a resize; the next resize callback paints again. */
  if (buffer.width == width && buffer.height == height) {
    d = (rw_rect){bounds.left, bounds.top, bounds.right - bounds.left, bounds.bottom - bounds.top};
    rw_ui_paint_rect(s->shell.ui, buffer.bits, buffer.stride, RW_PIXEL_RGBA, d);
  }
  ANativeWindow_unlockAndPost(s->window);
}

static void update(android_shell *s, bool force_paint) {
  rw_ui *ui = s->shell.ui;
  struct itimerspec timer;
  int width, height, delay;

  if (!s->window)
    return;
  width = ANativeWindow_getWidth(s->window);
  height = ANativeWindow_getHeight(s->window);
  rw_ui_set_viewport(ui, width, height, s->scale);
  if (s->knows_insets)
    rw_ui_set_insets(ui, s->insets.left, s->insets.top, s->insets.right, s->insets.bottom);
  else if (s->content.bottom > s->content.top)
    rw_ui_set_insets(ui, s->content.left, s->content.top, width - s->content.right,
                     height - s->content.bottom);
  else /* not known yet: keep clear of the status bar */
    rw_ui_set_insets(ui, 0, (int)(26.0f * s->scale), 0, 0);

  if (rwi_shell_update(&s->shell, now_ms()) || force_paint)
    present(s, force_paint);
  if (!rwi_shell_sync(&s->shell)) {
    ANativeActivity_finish(s->activity);
    return;
  }
  rwi_android_text_update(s);

  delay = rwi_shell_delay(&s->shell, now_ms());
  if (s->shell.display && delay >= 0 && delay < 16) {
    if (!s->frame_posted)
      AChoreographer_postFrameCallback(AChoreographer_getInstance(), on_frame, s);
    s->frame_posted = true;
    delay = -1;
  }
  memset(&timer, 0, sizeof(timer)); /* zero disarms */
  if (delay >= 0) {
    timer.it_value.tv_sec = delay / 1000;
    timer.it_value.tv_nsec = (long)(delay % 1000) * 1000000L + 1L;
  }
  timerfd_settime(s->timer, 0, &timer, NULL);
}

void rwi_android_update(android_shell *s) { update(s, false); }

static int on_timer(int fd, int events, void *data) {
  uint64_t expirations;
  (void)events;
  if (read(fd, &expirations, sizeof(expirations)) > 0)
    update(data, false);
  return 1;
}

/* For rw_wake: runs in any thread. */
static void wake(void *ctx) {
  const uint64_t one = 1u;
  (void)write(((android_shell *)ctx)->wake, &one, sizeof(one));
}

static int on_wake(int fd, int events, void *data) {
  uint64_t count;
  (void)events;
  if (read(fd, &count, sizeof(count)) > 0) {
    rw_ui_invalidate(((android_shell *)data)->shell.ui);
    update(data, false);
  }
  return 1;
}

/* ---- Input ---- */

static rw_mouse_button mouse_button(const AInputEvent *e) {
  int32_t down = AMotionEvent_getButtonState(e);
  return (down & AMOTION_EVENT_BUTTON_SECONDARY)  ? RW_BUTTON_RIGHT
         : (down & AMOTION_EVENT_BUTTON_TERTIARY) ? RW_BUTTON_MIDDLE
                                                  : RW_BUTTON_LEFT;
}

static unsigned translate_mods(int meta) {
  return ((meta & AMETA_SHIFT_ON) ? RW_MOD_SHIFT : 0) | ((meta & AMETA_CTRL_ON) ? RW_MOD_CTRL : 0) |
         ((meta & AMETA_ALT_ON) ? RW_MOD_ALT : 0);
}

static bool on_motion(android_shell *s, const AInputEvent *e) {
  rw_ui *ui = s->shell.ui;
  int x = (int)AMotionEvent_getX(e, 0), y = (int)AMotionEvent_getY(e, 0);
  rw_ui_mods(ui, translate_mods(AMotionEvent_getMetaState(e)));
  switch (AMotionEvent_getAction(e) & AMOTION_EVENT_ACTION_MASK) {
  case AMOTION_EVENT_ACTION_DOWN:
    s->button = mouse_button(e);
    if (s->button != RW_BUTTON_LEFT)
      rw_ui_button_down(ui, s->button, x, y);
    else
      rwi_shell_touch_down(&s->shell, x, y, s->scale, now_ms());
    return true;
  case AMOTION_EVENT_ACTION_MOVE:
    if (s->button != RW_BUTTON_LEFT)
      rw_ui_pointer_move(ui, x, y);
    else
      rwi_shell_touch_move(&s->shell, x, y);
    return true;
  case AMOTION_EVENT_ACTION_UP:
    if (s->button != RW_BUTTON_LEFT) {
      rw_ui_button_up(ui, s->button, x, y);
      return true;
    }
    rwi_shell_touch_up(&s->shell, x, y);
    s->tapped = true;
    return true;
  case AMOTION_EVENT_ACTION_CANCEL:
    rwi_shell_touch_cancel(&s->shell);
    return true;
  case AMOTION_EVENT_ACTION_SCROLL: /* mouse wheel */
    rw_ui_pointer_move(ui, x, y);
    rw_ui_wheel(ui, AMotionEvent_getAxisValue(e, AMOTION_EVENT_AXIS_VSCROLL, 0));
    rw_ui_wheel_x(ui, -AMotionEvent_getAxisValue(e, AMOTION_EVENT_AXIS_HSCROLL, 0));
    return true;
  case AMOTION_EVENT_ACTION_HOVER_MOVE:
    rw_ui_pointer_move(ui, x, y);
    return true;
  default:
    return false;
  }
}

static int translate_key(int code) {
  if (code >= AKEYCODE_A && code <= AKEYCODE_Z)
    return 'A' + code - AKEYCODE_A;
  if (code >= AKEYCODE_0 && code <= AKEYCODE_9)
    return '0' + code - AKEYCODE_0;
  switch (code) {
  case AKEYCODE_BACK:
    return RW_KEY_BACK;
  case AKEYCODE_ESCAPE:
    return RW_KEY_ESCAPE;
  case AKEYCODE_DPAD_UP:
    return RW_KEY_UP;
  case AKEYCODE_DPAD_DOWN:
    return RW_KEY_DOWN;
  case AKEYCODE_DPAD_LEFT:
    return RW_KEY_LEFT;
  case AKEYCODE_DPAD_RIGHT:
    return RW_KEY_RIGHT;
  case AKEYCODE_PAGE_UP:
    return RW_KEY_PAGE_UP;
  case AKEYCODE_PAGE_DOWN:
    return RW_KEY_PAGE_DOWN;
  case AKEYCODE_MOVE_HOME:
    return RW_KEY_HOME;
  case AKEYCODE_MOVE_END:
    return RW_KEY_END;
  case AKEYCODE_ENTER:
  case AKEYCODE_NUMPAD_ENTER:
  case AKEYCODE_DPAD_CENTER:
    return RW_KEY_ENTER;
  case AKEYCODE_TAB:
    return RW_KEY_TAB;
  case AKEYCODE_DEL:
    return RW_KEY_BACKSPACE;
  case AKEYCODE_FORWARD_DEL:
    return RW_KEY_DELETE;
  case AKEYCODE_SPACE:
    return RW_KEY_SPACE;
  case AKEYCODE_PLUS:
    return '+';
  case AKEYCODE_EQUALS:
    return '=';
  case AKEYCODE_MINUS:
    return '-';
  default:
    return RW_KEY_NONE;
  }
}

bool rwi_android_key(android_shell *s, int code, int meta, int character) {
  int key = translate_key(code);
  unsigned mods = translate_mods(meta);
  bool types = character >= 32 && character < 0x110000 && !(mods & (RW_MOD_CTRL | RW_MOD_ALT));
  if (key != RW_KEY_NONE)
    rw_ui_key(s->shell.ui, key, mods);
  if (types) {
    unsigned c = (unsigned)character;
    char text[5] = {0}, *p = text;
    if (c < 0x80u) {
      *p++ = (char)c;
    } else {
      if (c >= 0x10000u)
        *p++ = (char)(0xf0u | c >> 18);
      if (c >= 0x800u)
        *p++ = (char)(c >= 0x10000u ? 0x80u | (c >> 12 & 0x3fu) : 0xe0u | c >> 12);
      *p++ = (char)(c >= 0x800u ? 0x80u | (c >> 6 & 0x3fu) : 0xc0u | c >> 6);
      *p++ = (char)(0x80u | (c & 0x3fu));
    }
    rw_ui_text(s->shell.ui, text);
  }
  return key != RW_KEY_NONE || types;
}

static bool on_key(android_shell *s, const AInputEvent *e) {
  int code = AKeyEvent_getKeyCode(e), key = translate_key(code);
  rw_ui_mods(s->shell.ui, translate_mods(AKeyEvent_getMetaState(e)));
  if (AKeyEvent_getAction(e) != AKEY_EVENT_ACTION_DOWN) {
    rwi_shell_key_up(&s->shell, (uint32_t)code);
    return key != RW_KEY_NONE;
  }
  rwi_shell_key_down(&s->shell, (uint32_t)code, key);
  return rwi_android_key(s, AKeyEvent_getKeyCode(e), AKeyEvent_getMetaState(e),
                         rwi_android_character(s, e));
}

static int on_input(int fd, int events, void *data) {
  android_shell *s = data;
  AInputEvent *e = NULL;
  (void)fd;
  (void)events;
  while (s->input && AInputQueue_getEvent(s->input, &e) >= 0) {
    bool handled = false;
    if (AInputQueue_preDispatchEvent(s->input, e))
      continue;
    if (AInputEvent_getType(e) == AINPUT_EVENT_TYPE_MOTION)
      handled = on_motion(s, e);
    else if (AInputEvent_getType(e) == AINPUT_EVENT_TYPE_KEY)
      handled = on_key(s, e);
    AInputQueue_finishEvent(s->input, e, handled);
  }
  update(s, false);
  return 1;
}

/* ---- Activity callbacks; all run on the main thread ---- */

static void on_window(ANativeActivity *activity, ANativeWindow *window) {
  android_shell *s = activity->instance;
  s->window = window;
  update(s, true);
}

static void on_window_destroyed(ANativeActivity *activity, ANativeWindow *window) {
  android_shell *s = activity->instance;
  (void)window;
  rwi_shell_lose_gpu(&s->shell);
  s->shell.no_gpu = false; /* try again with the next one */
  s->window = NULL;
}

static void on_content_rect(ANativeActivity *activity, const ARect *rect) {
  android_shell *s = activity->instance;
  s->content = *rect;
  update(s, false);
}

static void on_focus(ANativeActivity *activity, int focused) {
  android_shell *s = activity->instance;
  if (!focused)
    rwi_shell_keys_up(&s->shell);
  update(s, false);
}

static void on_configuration(ANativeActivity *activity) {
  android_shell *s = activity->instance;
  s->scale = query_scale(activity);
  update(s, false);
}

static void on_input_created(ANativeActivity *activity, AInputQueue *queue) {
  android_shell *s = activity->instance;
  s->input = queue;
  AInputQueue_attachLooper(queue, ALooper_forThread(), ALOOPER_POLL_CALLBACK, on_input, s);
}

static void on_input_destroyed(ANativeActivity *activity, AInputQueue *queue) {
  ((android_shell *)activity->instance)->input = NULL;
  AInputQueue_detachLooper(queue);
}

static void on_destroy(ANativeActivity *activity) {
  android_shell *s = activity->instance;
  ALooper_removeFd(ALooper_forThread(), s->timer);
  close(s->timer);
  ALooper_removeFd(ALooper_forThread(), s->wake);
  rwi_android_text_close(s);
  rwi_shell_stop(&s->shell);
  close(s->wake); /* threads of the app have ended by now */
  s->activity = NULL;
  if (!s->frame_posted)
    free(s);
  activity->instance = NULL;
}

/* There is only one window, and without the status bar it fills the screen. */
static void set_fullscreen(void *ctx, rwi_shell *s, bool on) {
  ANativeActivity_setWindowFlags(((android_shell *)ctx)->activity,
                                 on ? AWINDOW_FLAG_FULLSCREEN : 0u,
                                 on ? 0u : AWINDOW_FLAG_FULLSCREEN);
  rwi_shell_fullscreen(s, on);
}

static const rwi_platform platform = {.set_fullscreen = set_fullscreen};

int rw_app_run(const rw_app *app) {
  (void)app;
  return 1; /* the system starts the activity below; use RW_MAIN */
}

JNIEXPORT void ANativeActivity_onCreate(ANativeActivity *activity, void *saved, size_t saved_size);
JNIEXPORT void ANativeActivity_onCreate(ANativeActivity *activity, void *saved, size_t saved_size) {
  android_shell *s = calloc(1u, sizeof(*s));
  ANativeActivityCallbacks *on = activity->callbacks;
  (void)saved;
  (void)saved_size;
  if (!s)
    return;
  s->activity = activity;
  s->scale = query_scale(activity);
  s->timer = timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC);
  ALooper_addFd(ALooper_forThread(), s->timer, ALOOPER_POLL_CALLBACK, ALOOPER_EVENT_INPUT, on_timer,
                s);
  s->wake = eventfd(0u, EFD_NONBLOCK | EFD_CLOEXEC);
  ALooper_addFd(ALooper_forThread(), s->wake, ALOOPER_POLL_CALLBACK, ALOOPER_EVENT_INPUT, on_wake,
                s);
  rwi_shell_start(&s->shell, rw_android_app(), NULL, &platform, s, wake, s);
  rw_ui_set_clipboard(s->shell.ui, rwi_android_clipboard(s));

  activity->instance = s;
  rwi_android_text_open(s);
  on->onNativeWindowCreated = on_window;
  on->onNativeWindowResized = on_window;
  on->onNativeWindowRedrawNeeded = on_window;
  on->onNativeWindowDestroyed = on_window_destroyed;
  on->onContentRectChanged = on_content_rect;
  on->onConfigurationChanged = on_configuration;
  on->onWindowFocusChanged = on_focus;
  on->onInputQueueCreated = on_input_created;
  on->onInputQueueDestroyed = on_input_destroyed;
  on->onDestroy = on_destroy;
}
