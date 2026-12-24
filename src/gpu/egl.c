/* EGL, loaded at run time: Linux and Android. */
#include "gl.h"

#include <dlfcn.h>
#include <stddef.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#ifdef __ANDROID__
#define LIBRARY "libEGL.so"
#else
#define LIBRARY "libEGL.so.1"
#endif

enum {
  EGL_NONE = 0x3038,
  EGL_NATIVE_VISUAL_ID = 0x302e,
  EGL_SURFACE_TYPE = 0x3033,
  EGL_PBUFFER_BIT = 1,
  EGL_WINDOW_BIT = 4,
  EGL_RENDERABLE_TYPE = 0x3040,
  EGL_OPENGL_ES3_BIT = 0x40,
  EGL_EXTENSIONS = 0x3055,
  EGL_HEIGHT = 0x3056,
  EGL_WIDTH = 0x3057,
  EGL_CONTEXT_CLIENT_VERSION = 0x3098,
  EGL_BUFFER_AGE = 0x313d,
  EGL_CONTEXT_RESET_NOTIFICATION = 0x3138,
  EGL_LOSE_CONTEXT_ON_RESET = 0x31bf,
  EGL_OPENGL_ES_API = 0x30a0,
  EGL_GL_TEXTURE_2D = 0x30b1,
  EGL_SYNC_FENCE = 0x30f9,
  EGL_PLATFORM_X11 = 0x31d5,
  EGL_PLATFORM_DEVICE = 0x313f,
  EGL_DRM_DEVICE_FILE = 0x3233,
  EGL_DRM_RENDER_NODE_FILE = 0x3377,
  EGL_PLATFORM_SURFACELESS = 0x31dd
};

/* Functions used, without their egl prefix. */
#define EGL_FUNCTIONS(F)                                                                           \
  F(void *, GetProcAddress, (const char *))                                                        \
  F(void *, GetDisplay, (void *))                                                                  \
  F(unsigned, Initialize, (void *, int32_t *, int32_t *))                                          \
  F(unsigned, Terminate, (void *))                                                                 \
  F(const char *, QueryString, (void *, int32_t))                                                  \
  F(unsigned, BindAPI, (unsigned))                                                                 \
  F(unsigned, ChooseConfig, (void *, const int32_t *, void **, int32_t, int32_t *))                \
  F(unsigned, GetConfigAttrib, (void *, void *, int32_t, int32_t *))                               \
  F(void *, CreatePbufferSurface, (void *, void *, const int32_t *))                               \
  F(unsigned, QuerySurface, (void *, void *, int32_t, int32_t *))                                  \
  F(void *, CreateWindowSurface, (void *, void *, uintptr_t, const int32_t *))                     \
  F(void *, CreateContext, (void *, void *, void *, const int32_t *))                              \
  F(unsigned, MakeCurrent, (void *, void *, void *, void *))                                       \
  F(void *, GetCurrentContext, (void))                                                             \
  F(unsigned, SwapInterval, (void *, int32_t))                                                     \
  F(unsigned, SwapBuffers, (void *, void *))                                                       \
  F(unsigned, DestroyContext, (void *, void *))                                                    \
  F(unsigned, DestroySurface, (void *, void *))

/* Those of extensions; they may be missing. */
#define EGL_MORE_FUNCTIONS(F)                                                                      \
  F(void *, GetPlatformDisplayEXT, (unsigned, void *, const int32_t *))                            \
  F(unsigned, QueryDevicesEXT, (int32_t, void **, int32_t *))                                      \
  F(const char *, QueryDeviceStringEXT, (void *, int32_t))                                         \
  F(void *, CreateImageKHR, (void *, void *, unsigned, void *, const int32_t *))                   \
  F(unsigned, DestroyImageKHR, (void *, void *))                                                   \
  F(void *, CreateSyncKHR, (void *, unsigned, const int32_t *))                                    \
  F(unsigned, DestroySyncKHR, (void *, void *))                                                    \
  F(int32_t, WaitSyncKHR, (void *, void *, int32_t))                                               \
  F(unsigned, SwapBuffersWithDamageKHR, (void *, void *, const int32_t *, int32_t))                \
  F(unsigned, ExportDMABUFImageQueryMESA, (void *, void *, int *, int *, uint64_t *))              \
  F(unsigned, ExportDMABUFImageMESA, (void *, void *, int *, int32_t *, int32_t *))

static struct {
  bool loaded;
#define F(type, name, args) type(*name) args;
  EGL_FUNCTIONS(F)
  EGL_MORE_FUNCTIONS(F)
#undef F
  void (*use_image)(unsigned target, void *image);
} egl;

static bool load(void) {
  void *lib = egl.loaded ? NULL : dlopen(LIBRARY, RTLD_LAZY);
  if (egl.loaded || !lib)
    return egl.loaded;
#define F(type, name, args)                                                                        \
  *(void **)&egl.name = dlsym(lib, "egl" #name);                                                   \
  if (!egl.name)                                                                                   \
    return false;
  EGL_FUNCTIONS(F)
#undef F
#define F(type, name, args) *(void **)&egl.name = egl.GetProcAddress("egl" #name);
  EGL_MORE_FUNCTIONS(F)
#undef F
  *(void **)&egl.use_image = egl.GetProcAddress("glEGLImageTargetTexture2DOES");
  return egl.loaded = true;
}

static bool has(const rwi_gl_context *c, const char *extension) {
  const char *all = egl.QueryString(c->display, EGL_EXTENSIONS);
  return all && strstr(all, extension);
}

/* ---- Contexts ---- */

/* One that needs no window system if possible, else the default. */
static void *open_display(void) {
  void *display = egl.GetPlatformDisplayEXT
                      ? egl.GetPlatformDisplayEXT(EGL_PLATFORM_SURFACELESS, NULL, NULL)
                      : NULL;
  if (display && egl.Initialize(display, NULL, NULL))
    return display;
  display = egl.GetDisplay(NULL);
  return display && egl.Initialize(display, NULL, NULL) ? display : NULL;
}

static bool is_file(const char *path, uint64_t device) {
  struct stat info;
  return path && stat(path, &info) == 0 && (uint64_t)info.st_rdev == device;
}

void *rwi_gl_display_of(uint64_t device) {
  void *devices[16];
  int32_t count = 0;
  if (!load() || !egl.GetPlatformDisplayEXT || !egl.QueryDevicesEXT || !egl.QueryDeviceStringEXT ||
      !egl.QueryDevicesEXT(16, devices, &count))
    return NULL;
  for (int i = 0; i < count; ++i) {
    /* A GPU has two files, and it is not said which one we get to know. */
    if (is_file(egl.QueryDeviceStringEXT(devices[i], EGL_DRM_RENDER_NODE_FILE), device) ||
        is_file(egl.QueryDeviceStringEXT(devices[i], EGL_DRM_DEVICE_FILE), device)) {
      void *display = egl.GetPlatformDisplayEXT(EGL_PLATFORM_DEVICE, devices[i], NULL);
      return display && egl.Initialize(display, NULL, NULL) ? display : NULL;
    }
  }
  return NULL;
}

/* If the GPU is reset, we want to know: else the driver may end the program. */
static void *create_context(const rwi_gl_context *c, void *config) {
  static const int32_t wanted[] = {EGL_CONTEXT_RESET_NOTIFICATION, EGL_LOSE_CONTEXT_ON_RESET,
                                   EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
  void *context = has(c, "EGL_EXT_create_context_robustness")
                      ? egl.CreateContext(c->display, config, NULL, wanted)
                      : NULL;
  return context ? context : egl.CreateContext(c->display, config, NULL, wanted + 2);
}

bool rwi_gl_open(rwi_gl_context *c, void *display) {
  static const int32_t wanted[] = {EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE,
                                   EGL_OPENGL_ES3_BIT, EGL_NONE};
  static const int32_t size[] = {EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE};
  void *config;
  int32_t count = 0;

  *c = (rwi_gl_context){NULL, NULL, NULL};
  if (!load() || !(c->display = display ? display : open_display()))
    return false;
  if (egl.BindAPI(EGL_OPENGL_ES_API) && egl.ChooseConfig(c->display, wanted, &config, 1, &count) &&
      count > 0) {
    c->surface = egl.CreatePbufferSurface(c->display, config, size);
    c->context = create_context(c, config);
  }
  if (c->surface && c->context)
    return true;
  rwi_gl_close(c);
  return false;
}

void rwi_gl_close(rwi_gl_context *c) {
  if (c->display) {
    egl.MakeCurrent(c->display, NULL, NULL, NULL);
    if (c->context)
      egl.DestroyContext(c->display, c->context);
    if (c->surface)
      egl.DestroySurface(c->display, c->surface);
  }
  *c = (rwi_gl_context){NULL, NULL, NULL}; /* the display may be in use by others */
}

bool rwi_gl_enter(const rwi_gl_context *c) {
  return egl.GetCurrentContext() == c->context ||
         egl.MakeCurrent(c->display, c->surface, c->surface, c->context) != 0u;
}

void *rwi_gl_function(const char *name) { return egl.GetProcAddress(name); }

/* ---- Windows ---- */

/* All windows of a program are on the same display, which goes away with the last one. */
static struct {
  void *display;
  int windows;
} used;

bool rwi_gl_open_window(rwi_gl_context *c, void *x11_display, uintptr_t window, uintptr_t visual) {
  static const int32_t wanted[] = {EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_RENDERABLE_TYPE,
                                   EGL_OPENGL_ES3_BIT, EGL_NONE};
  void *configs[256];
  int32_t count = 0;

  *c = (rwi_gl_context){NULL, NULL, NULL};
  if (!load())
    return false;
  if (!x11_display)
    c->display = egl.GetDisplay(NULL);
  else if (egl.GetPlatformDisplayEXT)
    c->display = egl.GetPlatformDisplayEXT(EGL_PLATFORM_X11, x11_display, NULL);
  if (!c->display || !egl.Initialize(c->display, NULL, NULL)) {
    c->display = NULL;
    return false;
  }
  used.windows = used.display == c->display ? used.windows + 1 : 1;
  used.display = c->display;
  if (!egl.BindAPI(EGL_OPENGL_ES_API) ||
      !egl.ChooseConfig(c->display, wanted, configs, 256, &count))
    count = 0;
  for (int i = 0; i < count && !c->context; ++i) { /* the simplest ones come first */
    int32_t id = 0;
    if (egl.GetConfigAttrib(c->display, configs[i], EGL_NATIVE_VISUAL_ID, &id) &&
        (uintptr_t)id == visual) {
      c->surface = egl.CreateWindowSurface(c->display, configs[i], window, NULL);
      c->context = create_context(c, configs[i]);
    }
  }
  if (c->surface && c->context)
    return true;
  rwi_gl_close_window(c);
  return false;
}

void rwi_gl_close_window(rwi_gl_context *c) {
  void *display = c->display;
  rwi_gl_close(c);
  if (display && display == used.display && --used.windows == 0) {
    egl.Terminate(display);
    used.display = NULL;
  }
}

int rwi_gl_window_height(const rwi_gl_context *c) {
  int32_t h = 0;
  egl.QuerySurface(c->display, c->surface, EGL_HEIGHT, &h);
  return h;
}

unsigned rwi_gl_age(const rwi_gl_context *c) {
  int32_t age = 0;
  if (!has(c, "EGL_EXT_buffer_age") ||
      !egl.QuerySurface(c->display, c->surface, EGL_BUFFER_AGE, &age) || age < 0)
    return 0u;
  return (unsigned)age;
}

static double seconds(void) {
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return (double)now.tv_sec + (double)now.tv_nsec * 1e-9;
}

bool rwi_gl_swap(const rwi_gl_context *c, const int *changed, bool *slow) {
  const double before = seconds();
  const bool ok =
      changed && has(c, "EGL_KHR_swap_buffers_with_damage") && egl.SwapBuffersWithDamageKHR
          ? egl.SwapBuffersWithDamageKHR(c->display, c->surface, changed, 1) != 0u
          : egl.SwapBuffers(c->display, c->surface) != 0u;
  *slow = seconds() - before > 0.3;
  if (*slow)
    egl.SwapInterval(c->display, 0);
  return ok;
}

/* ---- Pictures ---- */

void *rwi_gl_image(const rwi_gl_context *c, unsigned texture, int w, int h, bool share) {
  enum { GL_TEXTURE_2D = 0x0de1, GL_RGBA8 = 0x8058 };
  void (*storage)(unsigned, int, unsigned, int, int);
  *(void **)&storage = egl.GetProcAddress("glTexStorage2D");
  storage(GL_TEXTURE_2D, 1, GL_RGBA8, w, h);
  if (!share || !has(c, "EGL_KHR_gl_texture_2D_image") || !egl.CreateImageKHR ||
      !egl.DestroyImageKHR)
    return NULL;
  return egl.CreateImageKHR(c->display, c->context, EGL_GL_TEXTURE_2D, (void *)(uintptr_t)texture,
                            NULL);
}

void rwi_gl_image_free(const rwi_gl_context *c, void *image) {
  if (image)
    egl.DestroyImageKHR(c->display, image);
}

bool rwi_gl_use_image(void *image) {
  enum { GL_TEXTURE_2D = 0x0de1 };
  if (!image || !egl.use_image)
    return false;
  egl.use_image(GL_TEXTURE_2D, image);
  return true;
}

void *rwi_gl_fence(const rwi_gl_context *c) {
  void (*flush)(void), (*finish)(void);
  void *fence = NULL;
  *(void **)&flush = egl.GetProcAddress("glFlush");
  *(void **)&finish = egl.GetProcAddress("glFinish");
  if (has(c, "EGL_KHR_fence_sync") && has(c, "EGL_KHR_wait_sync"))
    fence = egl.CreateSyncKHR(c->display, EGL_SYNC_FENCE, NULL);
  if (fence)
    flush();
  else
    finish(); /* now, and nobody has to wait later */
  return fence;
}

void rwi_gl_wait(const rwi_gl_context *c, void *fence) {
  if (!fence)
    return;
  egl.WaitSyncKHR(c->display, fence, 0);
  egl.DestroySyncKHR(c->display, fence);
}

bool rwi_gl_export(const rwi_gl_context *c, void *image, rwi_dmabuf *out) {
  int format = 0;
  if (!has(c, "EGL_MESA_image_dma_buf_export") ||
      !egl.ExportDMABUFImageQueryMESA(c->display, image, &format, &out->planes, NULL) ||
      out->planes < 1 || out->planes > RWI_PLANES)
    return false;
  out->format = (uint32_t)format;
  for (int i = 0; i < RWI_PLANES; ++i)
    out->fd[i] = -1;
  {
    uint64_t modifiers[RWI_PLANES] = {0u}; /* the same for all */
    if (!egl.ExportDMABUFImageQueryMESA(c->display, image, NULL, NULL, modifiers))
      return false;
    out->modifier = modifiers[0];
  }
  return egl.ExportDMABUFImageMESA(c->display, image, out->fd, out->stride, out->offset) != 0u;
}
