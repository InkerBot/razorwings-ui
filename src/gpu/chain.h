/* The shaders of an effect, one after the other. */
#ifndef RWI_CHAIN_H
#define RWI_CHAIN_H

#include "../core/internal.h"
#include "api.h"

typedef struct rwi_shader {
  const char *code;
  unsigned program; /* 0 = does not compile */
} rwi_shader;

typedef struct rwi_chain {
  RWI_ARRAY(rwi_shader) shaders;
  rwi_picture between[RW_EFFECT_SHADERS]; /* what they make for each other */
} rwi_chain;

/* What an effect gets, and where the result goes; the places are pixels of the window. */
typedef struct rwi_chain_run {
  const rw_effect *effect;
  const void *data;
  size_t size;
  rw_rect rect; /* of the effect, logical */
  int scale;
  unsigned below; /* a texture */
  rw_rect below_rect;
  const rwi_picture *out;
  rw_rect out_rect;
  bool blue_first; /* in `out` */
} rwi_chain_run;

/* False if the effect has no shaders that work: then the CPU has to do it. */
bool rwi_chain_draw(rwi_chain *c, const rwi_gl_api *gl, const rwi_chain_run *run);
/* Frees what is only needed while there are effects. */
void rwi_chain_rest(rwi_chain *c, const rwi_gl_api *gl);
/* Only what is in memory; the context goes away as a whole. */
void rwi_chain_close(rwi_chain *c);

#endif /* RWI_CHAIN_H */
