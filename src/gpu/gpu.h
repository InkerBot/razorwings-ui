/* Effects on the GPU. The picture stays in memory: what an effect needs is copied to the GPU, and
 * the result back, so that windows have nothing to do with it. */
#ifndef RWI_GPU_H
#define RWI_GPU_H

#include <razorwings/component.h>

typedef struct rwi_gpu rwi_gpu;

/* Runs the shaders of an effect. `*gpu` is NULL at first. Returns false if that is not possible;
 * use the CPU then. */
bool rwi_gpu_run(rwi_gpu **gpu, const rw_effect *effect, const rw_canvas *out,
                 const rw_canvas *below, rw_rect r, const void *data, size_t size);
void rwi_gpu_close(rwi_gpu *gpu); /* or NULL */

#endif /* RWI_GPU_H */
