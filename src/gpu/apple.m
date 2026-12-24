/* OpenGL of macOS and iOS; images are IOSurfaces. Compile with ARC. */
#include "gl.h"

#define GL_SILENCE_DEPRECATION
#define GLES_SILENCE_DEPRECATION
#import <Foundation/Foundation.h>
#import <IOSurface/IOSurfaceRef.h>
#if RWI_GL_DESKTOP
#import <OpenGL/CGLIOSurface.h>
#import <OpenGL/OpenGL.h>
#import <OpenGL/gl3.h>
#else
#import <OpenGLES/EAGL.h>
#import <OpenGLES/EAGLIOSurface.h>
#import <OpenGLES/ES3/gl.h>
#import <OpenGLES/ES3/glext.h>
#endif

#include <dlfcn.h>
#include <stdlib.h>
#include <string.h>

static int only_display; /* every context can use the images of all others */

/* ---- What differs ---- */

#if RWI_GL_DESKTOP

static unsigned vertex_array; /* instead of 0; the first one is the same number in every context */

static void *create_context(void) {
  static const CGLPixelFormatAttribute wanted[] = {
      kCGLPFAOpenGLProfile, (CGLPixelFormatAttribute)kCGLOGLPVersion_GL4_Core,
      kCGLPFAAllowOfflineRenderers, kCGLPFASupportsAutomaticGraphicsSwitching,
      (CGLPixelFormatAttribute)0};
  CGLPixelFormatObj format = NULL;
  CGLContextObj context = NULL;
  GLint count = 0;
  if (CGLChoosePixelFormat(wanted, &format, &count) != kCGLNoError || !format)
    return NULL;
  CGLCreateContext(format, NULL, &context);
  CGLDestroyPixelFormat(format);
  if (context && CGLSetCurrentContext(context) == kCGLNoError) { /* is always so in OpenGL ES */
    glGenVertexArrays(1, &vertex_array);
    glBindVertexArray(vertex_array);
    glEnable(GL_PROGRAM_POINT_SIZE);
    glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS);
  }
  return context;
}

static void free_context(void *context) { CGLDestroyContext(context); }
static void *current(void) { return CGLGetCurrentContext(); }
static bool set_current(void *context) { return CGLSetCurrentContext(context) == kCGLNoError; }

static bool use_surface(IOSurfaceRef s) {
  return CGLTexImageIOSurface2D(CGLGetCurrentContext(), RWI_GL_TEXTURE, GL_RGBA,
                                (GLsizei)IOSurfaceGetWidth(s), (GLsizei)IOSurfaceGetHeight(s),
                                GL_BGRA, GL_UNSIGNED_INT_8_8_8_8_REV, s, 0) == kCGLNoError;
}

/* Shaders for OpenGL ES 3.0 are valid here except for their first line. */
static void shader_source(GLuint shader, GLsizei count, const GLchar *const *parts,
                          const GLint *lengths) {
  static const char es[] = "#version 300 es", desktop[] = "#version 330 core";
  const size_t n = sizeof(es) - 1u;
  const GLchar **p = NULL;
  GLint *l = NULL;
  if (count > 0 && (!lengths || lengths[0] < 0 || (size_t)lengths[0] >= n) &&
      strncmp(parts[0], es, n) == 0) {
    p = malloc(((size_t)count + 1u) * sizeof(*p));
    l = malloc(((size_t)count + 1u) * sizeof(*l));
  }
  if (p && l) {
    p[0] = desktop;
    l[0] = -1;
    for (GLsizei i = 0; i < count; ++i) {
      p[i + 1] = parts[i];
      l[i + 1] = lengths ? lengths[i] : -1;
    }
    p[1] += n;
    if (l[1] >= 0)
      l[1] -= (GLint)n;
    glShaderSource(shader, count + 1, p, l);
  } else {
    glShaderSource(shader, count, parts, lengths);
  }
  free(p);
  free(l);
}

static void bind_vertex_array(GLuint array) { glBindVertexArray(array ? array : vertex_array); }

void *rwi_gl_function(const char *name) {
  if (strcmp(name, "glShaderSource") == 0)
    return (void *)shader_source;
  if (strcmp(name, "glBindVertexArray") == 0)
    return (void *)bind_vertex_array;
  return dlsym(RTLD_DEFAULT, name);
}

#else

static void *create_context(void) {
  return (__bridge_retained void *)[[EAGLContext alloc] initWithAPI:kEAGLRenderingAPIOpenGLES3];
}

static void free_context(void *context) { (void)(__bridge_transfer EAGLContext *)context; }
static void *current(void) { return (__bridge void *)[EAGLContext currentContext]; }
static bool set_current(void *context) {
  return [EAGLContext setCurrentContext:(__bridge EAGLContext *)context];
}

static bool use_surface(IOSurfaceRef s) {
#if TARGET_OS_SIMULATOR
  return (void)s, false; /* it has no way to do this */
#else
  return [[EAGLContext currentContext] texImageIOSurface:s
                                                  target:RWI_GL_TEXTURE
                                          internalFormat:GL_RGBA
                                                   width:(uint32_t)IOSurfaceGetWidth(s)
                                                  height:(uint32_t)IOSurfaceGetHeight(s)
                                                  format:GL_BGRA
                                                    type:GL_UNSIGNED_BYTE
                                                   plane:0];
#endif
}

void *rwi_gl_function(const char *name) { return dlsym(RTLD_DEFAULT, name); }

#endif

/* ---- Contexts ---- */

bool rwi_gl_open(rwi_gl_context *c, void *display) {
  (void)display;
  *c = (rwi_gl_context){NULL, NULL, create_context()};
  if (c->context)
    c->display = &only_display;
  return c->context != NULL;
}

void rwi_gl_close(rwi_gl_context *c) {
  if (c->context) {
    if (current() == c->context)
      set_current(NULL);
    free_context(c->context);
  }
  *c = (rwi_gl_context){NULL, NULL, NULL};
}

bool rwi_gl_enter(const rwi_gl_context *c) {
  return c->context && (current() == c->context || set_current(c->context));
}

/* ---- Images ---- */

void *rwi_gl_image(const rwi_gl_context *c, unsigned texture, int w, int h, bool share) {
  NSDictionary *wanted = @{
    (__bridge NSString *)kIOSurfaceWidth : @(w),
    (__bridge NSString *)kIOSurfaceHeight : @(h),
    (__bridge NSString *)kIOSurfaceBytesPerElement : @4,
    (__bridge NSString *)kIOSurfacePixelFormat : @0x42475241 /* BGRA */
  };
  IOSurfaceRef surface = share ? IOSurfaceCreate((__bridge CFDictionaryRef)wanted) : NULL;
  (void)c;
  (void)texture;
  if (surface && use_surface(surface))
    return surface;
  rwi_gl_image_free(c, surface);
  glTexImage2D(RWI_GL_TEXTURE, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
  return NULL;
}

void rwi_gl_image_free(const rwi_gl_context *c, void *image) {
  (void)c;
  if (image)
    CFRelease(image);
}

bool rwi_gl_use_image(void *image) { return image && use_surface(image); }

/* The GPU does what concerns an IOSurface in the order in which it was flushed. */
void *rwi_gl_fence(const rwi_gl_context *c) {
  (void)c;
  glFlush();
  return NULL;
}

void rwi_gl_wait(const rwi_gl_context *c, void *fence) { (void)c, (void)fence; }

bool rwi_gl_export(const rwi_gl_context *c, void *image, rwi_dmabuf *out) {
  (void)c;
  out->surface = image;
  return true;
}

/* ---- Not needed: the shells show IOSurfaces ---- */

void *rwi_gl_display_of(uint64_t device) { return (void)device, NULL; }
bool rwi_gl_open_window(rwi_gl_context *c, void *x11_display, uintptr_t window, uintptr_t visual) {
  return (void)c, (void)x11_display, (void)window, (void)visual, false;
}
void rwi_gl_close_window(rwi_gl_context *c) { rwi_gl_close(c); }
int rwi_gl_window_height(const rwi_gl_context *c) { return (void)c, 0; }
unsigned rwi_gl_age(const rwi_gl_context *c) { return (void)c, 0u; }
bool rwi_gl_swap(const rwi_gl_context *c, const int *changed, bool *slow) {
  return (void)c, (void)changed, (void)slow, false;
}
