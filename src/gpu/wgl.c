/* OpenGL ES 3.0 for Windows: the drivers of all makers have it beside the usual OpenGL. Everything
 * is loaded at run time. There are no images as in EGL. Instead, the contexts of a window share
 * their textures. */
#include "gl.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <stdlib.h>
#include <string.h>

/* Where contexts draw, which is what others call a display. */
typedef struct place {
  HWND hidden; /* ours, if there is no window to show */
  HWND window;
  HDC dc;
  HGLRC first; /* whose textures all others can use */
} place;

/* Without their wgl prefix. */
#define WGL_FUNCTIONS(F)                                                                           \
  F(HGLRC, CreateContext, (HDC))                                                                   \
  F(BOOL, DeleteContext, (HGLRC))                                                                  \
  F(BOOL, MakeCurrent, (HDC, HGLRC))                                                               \
  F(HGLRC, GetCurrentContext, (void))                                                              \
  F(PROC, GetProcAddress, (LPCSTR))

static struct {
  bool tried, works;
  HMODULE library;
#define F(type, name, args) type(WINAPI *name) args;
  WGL_FUNCTIONS(F)
#undef F
  HGLRC(WINAPI *CreateContextAttribs)(HDC, HGLRC, const int *);
  BOOL(WINAPI *SwapInterval)(int); /* may be missing */
} wgl;

/* Function pointers of one type become those of another. */
static bool set(void *to, PROC from) {
  memcpy(to, &from, sizeof(from));
  return from != NULL;
}

static bool choose_format(HDC dc) {
  PIXELFORMATDESCRIPTOR wanted;
  int format;
  ZeroMemory(&wanted, sizeof(wanted));
  wanted.nSize = sizeof(wanted);
  wanted.nVersion = 1;
  wanted.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
  wanted.iPixelType = PFD_TYPE_RGBA;
  wanted.cColorBits = 24;
  format = ChoosePixelFormat(dc, &wanted);
  return format != 0 && SetPixelFormat(dc, format, &wanted);
}

static void free_place(place *at) {
  if (!at)
    return;
  if (at->dc)
    ReleaseDC(at->window, at->dc);
  if (at->hidden)
    DestroyWindow(at->hidden);
  free(at);
}

/* `window` or, if it is NULL, one that nobody sees. A window keeps its format for ever. */
static place *new_place(HWND window) {
  place *at = calloc(1u, sizeof(*at));
  if (!at)
    return NULL;
  if (!window)
    window = at->hidden = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 1, 1, NULL, NULL,
                                          GetModuleHandleW(NULL), NULL);
  at->window = window;
  at->dc = window ? GetDC(window) : NULL;
  if (at->dc && (GetPixelFormat(at->dc) != 0 || choose_format(at->dc)))
    return at;
  free_place(at);
  return NULL;
}

/* The functions that we need can only be found with a context of the old kind. */
static bool load(void) {
  place *at;
  HGLRC old;
  if (wgl.tried)
    return wgl.works;
  wgl.tried = true;
  wgl.library = LoadLibraryW(L"opengl32.dll");
  if (!wgl.library)
    return false;
#define F(type, name, args)                                                                        \
  if (!set(&wgl.name, (PROC)GetProcAddress(wgl.library, "wgl" #name)))                             \
    return false;
  WGL_FUNCTIONS(F)
#undef F
  if (!(at = new_place(NULL)))
    return false;
  old = wgl.CreateContext(at->dc);
  if (old && wgl.MakeCurrent(at->dc, old)) {
    wgl.works = set(&wgl.CreateContextAttribs, wgl.GetProcAddress("wglCreateContextAttribsARB"));
    set(&wgl.SwapInterval, wgl.GetProcAddress("wglSwapIntervalEXT"));
    wgl.MakeCurrent(NULL, NULL);
  }
  if (old)
    wgl.DeleteContext(old);
  free_place(at);
  return wgl.works;
}

/* ---- Contexts ---- */

static HGLRC create_context(const place *at) {
  enum {
    MAJOR_VERSION = 0x2091,
    MINOR_VERSION = 0x2092,
    PROFILE_MASK = 0x9126,
    ES_PROFILE = 4,
    RESET_NOTIFICATION = 0x8256,
    LOSE_CONTEXT_ON_RESET = 0x8252
  };
  /* If the GPU is reset, we want to know. */
  static const int wanted[] = {RESET_NOTIFICATION,
                               LOSE_CONTEXT_ON_RESET,
                               MAJOR_VERSION,
                               3,
                               MINOR_VERSION,
                               0,
                               PROFILE_MASK,
                               ES_PROFILE,
                               0};
  HGLRC context = wgl.CreateContextAttribs(at->dc, at->first, wanted);
  return context ? context : wgl.CreateContextAttribs(at->dc, at->first, wanted + 2);
}

/* The first one of a place owns it. */
static bool open_place(rwi_gl_context *c, HWND window) {
  place *at;
  *c = (rwi_gl_context){NULL, NULL, NULL};
  if (!load() || !(at = new_place(window)))
    return false;
  at->first = create_context(at);
  if (!at->first) {
    free_place(at);
    return false;
  }
  *c = (rwi_gl_context){at, at, at->first};
  return true;
}

bool rwi_gl_open(rwi_gl_context *c, void *display) {
  if (!display)
    return open_place(c, NULL);
  *c = (rwi_gl_context){display, NULL, create_context(display)};
  if (c->context)
    return true;
  c->display = NULL;
  return false;
}

void *rwi_gl_display_of(uint64_t device) { return (void)device, NULL; }

void rwi_gl_close(rwi_gl_context *c) {
  if (c->context) {
    wgl.MakeCurrent(NULL, NULL);
    wgl.DeleteContext(c->context);
  }
  free_place(c->surface);
  *c = (rwi_gl_context){NULL, NULL, NULL};
}

bool rwi_gl_enter(const rwi_gl_context *c) {
  const place *at = c->display;
  return at && (wgl.GetCurrentContext() == c->context || wgl.MakeCurrent(at->dc, c->context));
}

/* The oldest functions are only in the library itself, and failure has many faces. */
void *rwi_gl_function(const char *name) {
  PROC function = wgl.GetProcAddress(name);
  void *result;
  if ((uintptr_t)function + 1u <= 4u)
    function = (PROC)GetProcAddress(wgl.library, name);
  set(&result, function);
  return result;
}

/* ---- Windows ---- */

bool rwi_gl_open_window(rwi_gl_context *c, void *x11_display, uintptr_t window, uintptr_t visual) {
  (void)x11_display;
  (void)visual;
  if (!open_place(c, (HWND)window))
    return false;
  /* The shell waits for the screen, once for all windows. */
  if (wgl.SwapInterval && rwi_gl_enter(c))
    wgl.SwapInterval(0);
  return true;
}

void rwi_gl_close_window(rwi_gl_context *c) { rwi_gl_close(c); }

int rwi_gl_window_height(const rwi_gl_context *c) {
  RECT r = {0, 0, 0, 0};
  GetClientRect(((const place *)c->display)->window, &r);
  return r.bottom;
}

unsigned rwi_gl_age(const rwi_gl_context *c) { return (void)c, 0u; }

bool rwi_gl_swap(const rwi_gl_context *c, const int *changed, bool *slow) {
  (void)changed;
  *slow = false;
  return SwapBuffers(((const place *)c->display)->dc) != FALSE;
}

/* ---- Pictures ---- */

void *rwi_gl_image(const rwi_gl_context *c, unsigned texture, int w, int h, bool share) {
  enum { GL_TEXTURE_2D = 0x0de1, GL_RGBA8 = 0x8058 };
  void(APIENTRY * storage)(unsigned, int, unsigned, int, int);
  (void)c;
  *(void **)&storage = rwi_gl_function("glTexStorage2D");
  storage(GL_TEXTURE_2D, 1, GL_RGBA8, w, h);
  return share ? (void *)(uintptr_t)texture : NULL;
}

void rwi_gl_image_free(const rwi_gl_context *c, void *image) { (void)c, (void)image; }

bool rwi_gl_use_image(void *image) {
  enum { GL_TEXTURE_2D = 0x0de1 };
  void(APIENTRY * bind)(unsigned, unsigned);
  *(void **)&bind = rwi_gl_function("glBindTexture");
  bind(GL_TEXTURE_2D, (unsigned)(uintptr_t)image);
  return image != NULL;
}

void *rwi_gl_fence(const rwi_gl_context *c) {
  enum { GL_SYNC_GPU_COMMANDS_COMPLETE = 0x9117 };
  void *(APIENTRY * create)(unsigned, unsigned);
  void(APIENTRY * flush)(void);
  void *fence;
  (void)c;
  *(void **)&create = rwi_gl_function("glFenceSync");
  *(void **)&flush = rwi_gl_function("glFlush");
  fence = create(GL_SYNC_GPU_COMMANDS_COMPLETE, 0u);
  flush();
  return fence;
}

void rwi_gl_wait(const rwi_gl_context *c, void *fence) {
  void(APIENTRY * wait)(void *, unsigned, uint64_t);
  void(APIENTRY * destroy)(void *);
  (void)c;
  if (!fence)
    return;
  *(void **)&wait = rwi_gl_function("glWaitSync");
  *(void **)&destroy = rwi_gl_function("glDeleteSync");
  wait(fence, 0u, ~(uint64_t)0);
  destroy(fence);
}

bool rwi_gl_export(const rwi_gl_context *c, void *image, rwi_dmabuf *out) {
  return (void)c, (void)image, (void)out, false;
}
