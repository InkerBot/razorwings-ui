/* Windows of macOS and iOS that the GPU shows, see src/gpu/display.h: it draws into IOSurfaces, of
 * which a layer above the view shows the last one. */
#ifndef RWI_APPLE_GPU_H
#define RWI_APPLE_GPU_H

#include "../gpu/display.h"
#include "shell.h"

#import <IOSurface/IOSurfaceRef.h>
#import <QuartzCore/QuartzCore.h>

#include <string.h>

typedef struct rwi_gpu_layer {
  CALayer *layer;                     /* nil while the GPU is not used */
  IOSurfaceRef surfaces[RWI_TARGETS]; /* belong to the display */
  int width, height, last;
} rwi_gpu_layer;

static const rwi_native rwi_no_window = {NULL, 0u, 0u, 0u};

/* The one that was shown longest ago, or another that the system does not read any more. */
static inline int rwi_next_target(const rwi_gpu_layer *g) {
  for (int i = 1; i <= RWI_TARGETS; ++i) {
    const int target = (g->last + i) % RWI_TARGETS;
    if (!g->surfaces[target] || !IOSurfaceIsInUse(g->surfaces[target]))
      return target;
  }
  return (g->last + 1) % RWI_TARGETS;
}

static inline bool rwi_draw_target(rwi_gpu_layer *g, rwi_shell *shell, int target) {
  const rw_rect *dirty;
  int count;
  if (!g->surfaces[target]) {
    rwi_dmabuf m = {0};
    if (!rwi_display_export(shell->display, target, g->width, g->height, &m)) {
      rwi_shell_lose_gpu(shell);
      return false;
    }
    g->surfaces[target] = m.surface;
  }
  return rwi_shell_show(shell, target, &dirty, &count);
}

/* Paints and shows the window in `parent`. False if the GPU does not do that: then everything has
 * to be painted again. The size is in points. */
static inline bool rwi_gpu_show(rwi_gpu_layer *g, rwi_shell *shell, CALayer *parent, CGSize size,
                                CGFloat scale) {
  const int width = (int)(size.width * scale + 0.5), height = (int)(size.height * scale + 0.5);
  int target;
  if (!rwi_shell_use_gpu(shell, &rwi_no_window)) { /* perhaps not any more */
    [g->layer removeFromSuperlayer];
    g->layer = nil;
    return false;
  }
  if (!g->layer || g->width != width || g->height != height) {
    memset(g->surfaces, 0, sizeof(g->surfaces));
    g->width = width;
    g->height = height;
  }
  target = rwi_next_target(g);
  if (!rwi_draw_target(g, shell, target)) {
    [g->layer removeFromSuperlayer];
    g->layer = nil;
    return false;
  }
  g->last = target;
  [CATransaction begin];
  [CATransaction setDisableActions:YES]; /* now, not faded in */
  if (!g->layer) {
    g->layer = [CALayer layer];
    g->layer.opaque = YES;
    [parent addSublayer:g->layer];
  }
  g->layer.contentsScale = scale;
  g->layer.frame = CGRectMake(0.0, 0.0, width / scale, height / scale);
  g->layer.contents = (__bridge id)g->surfaces[target];
  [CATransaction commit];
  return true;
}

/* Whether the screen tells when it is time for the next picture, instead of a timer. `link`, a
 * CADisplayLink or nil, is paused until that is the case. */
static inline bool rwi_gpu_paced(id link, const rwi_shell *shell, int delay) {
  const bool paced = link && shell->display && delay >= 0 && delay < 16;
  [link setPaused:!paced];
  return paced;
}

#endif /* RWI_APPLE_GPU_H */
