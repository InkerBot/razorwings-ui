/* Animations. There are no objects for them: a value is asked for in every run of the view, and as
 * long as it is on its way, the view runs again for the next picture. */
#include "internal.h"

#include <string.h>

/* The first step is part of the picture that answers the event, not of the one after it. */
#define FIRST_STEP_MS 16u
#define HOVER_IN_MS 70.0f
#define HOVER_OUT_MS 160.0f

void rw_next_frame(rw_ui *ui) { ui->animating = true; }
int rw_frame_ms(const rw_ui *ui) { return ui->frame_ms; }

void rw_set_motion(rw_ui *ui, bool on) {
  ui->still = !on;
  rw_ui_invalidate(ui);
}

bool rw_get_motion(const rw_ui *ui) { return !ui->still; }

/* ---- Curves ---- */

float rw_ease(rw_curve curve, float t) {
  float rest;
  t = t > 0.0f ? (t < 1.0f ? t : 1.0f) : 0.0f; /* also if it is not a number */
  rest = 1.0f - t;
  switch (curve) {
  case RW_LINEAR:
    return t;
  case RW_EASE_IN:
    return t * t * t;
  case RW_EASE_IN_OUT:
    return t < 0.5f ? 4.0f * t * t * t : 1.0f - 4.0f * rest * rest * rest;
  case RW_EASE_OUT_BACK:
    return 1.0f + rest * rest * (1.70158f - 2.70158f * rest);
  default:
    return 1.0f - rest * rest * rest;
  }
}

rw_color rw_mix(rw_color a, rw_color b, float t) {
  uint32_t part, rest, ag, rb;
  if (!(t > 0.0f) || a == b)
    return a;
  part = (uint32_t)((t < 1.0f ? t : 1.0f) * 256.0f + 0.5f);
  rest = 256u - part;
  ag = ((a >> 8) & 0xff00ffu) * rest + ((b >> 8) & 0xff00ffu) * part + 0x800080u;
  rb = (a & 0xff00ffu) * rest + (b & 0xff00ffu) * part + 0x800080u;
  return (ag & 0xff00ff00u) | ((rb >> 8) & 0xff00ffu);
}

/* ---- Values that follow a target ---- */

typedef struct track { /* in rw_state */
  uint32_t from, to;   /* a color, or the bits of a float */
  uint32_t start;      /* on the clock, without its upper half */
  int32_t ms, delay;
  int16_t curve, running;
  uint32_t born, seen; /* rw_ui.generation of the first use, and of the last one */
} track;

_Static_assert(sizeof(track) == RW_STATE_INTS * sizeof(int), "a track has to fit into the state");

static uint32_t bits_of(float v) {
  uint32_t bits;
  memcpy(&bits, &v, sizeof(bits));
  return bits;
}

static float float_of(uint32_t bits) {
  float v;
  memcpy(&v, &bits, sizeof(v));
  return v;
}

static uint32_t between_floats(uint32_t a, uint32_t b, float t) {
  return bits_of(float_of(a) + (float_of(b) - float_of(a)) * t);
}

/* Not limited by its caller's own use of rw_state. */
static int *state_of(rw_ui *ui, rw_id id) { return rw_state(ui, id ^ 0x5bd1e995u); }

/* Does it start from the beginning, because it has been out of use? It stays new until the layout
 * has settled, as the first targets may be wrong. */
static bool is_new(const rw_ui *ui, uint32_t *born, uint32_t *seen) {
  if (*seen == 0u || ui->generation - *seen > 1u)
    *born = ui->generation;
  *seen = ui->generation;
  return *born == ui->generation;
}

static uint32_t position(const rw_ui *ui, const track *k,
                         uint32_t (*between)(uint32_t, uint32_t, float), int *passed) {
  *passed = (int)((uint32_t)ui->now - k->start) - k->delay;
  if (!k->running || *passed >= k->ms || ui->still)
    return k->to;
  return *passed <= 0
             ? k->from
             : between(k->from, k->to, rw_ease((rw_curve)k->curve, (float)*passed / (float)k->ms));
}

static uint32_t follow(rw_ui *ui, rw_id id, uint32_t from, uint32_t target, rw_motion m,
                       uint32_t (*between)(uint32_t, uint32_t, float)) {
  int *state = state_of(ui, id), passed;
  uint32_t value;
  track k;
  memcpy(&k, state, sizeof(k));
  if (is_new(ui, &k.born, &k.seen)) {
    k.to = from;
    k.running = false;
  }
  if (k.to == target && !k.running) { /* it rests, like nearly everything */
    memcpy(state, &k, sizeof(k));
    return target;
  }
  if (k.to != target) {
    const uint32_t start = (uint32_t)ui->now - (m.delay > 0 ? 0u : FIRST_STEP_MS);
    if (!k.running || k.start != start) /* otherwise the target was wrong in the last pass */
      k.from = position(ui, &k, between, &passed);
    k.to = target;
    k.start = start;
    k.ms = m.ms;
    k.delay = rwi_max(m.delay, 0);
    k.curve = (int16_t)m.curve;
    k.running = true;
  }
  value = position(ui, &k, between, &passed);
  k.running = k.running && passed < k.ms && !ui->still;
  if (k.running && passed < 0)
    rw_wake_after(ui, -passed);
  else if (k.running)
    rw_next_frame(ui);
  memcpy(state, &k, sizeof(k));
  return value;
}

float rw_animate_ex(rw_ui *ui, rw_id id, float from, float target, rw_motion motion) {
  return float_of(follow(ui, id, bits_of(from), bits_of(target), motion, between_floats));
}

float rw_animate(rw_ui *ui, rw_id id, float target, int ms) {
  rw_motion m = {0};
  m.ms = ms;
  return rw_animate_ex(ui, id, target, target, m);
}

rw_color rw_animate_color(rw_ui *ui, rw_id id, rw_color target, int ms) {
  rw_motion m = {0};
  m.ms = ms;
  return follow(ui, id, target, target, m, rw_mix);
}

/* ---- Springs ---- */

typedef struct spring {
  float at, speed; /* per ms */
  float range;     /* how far away it was: what is small compared to that does not matter */
  float target;
  uint32_t time, born, seen;
} spring;

_Static_assert(sizeof(spring) <= RW_STATE_INTS * sizeof(int), "a spring has to fit into the state");

static float magnitude(float v) { return v < 0.0f ? -v : v; }

float rw_spring(rw_ui *ui, rw_id id, float target, int ms, float bounce) {
  const float turn = 6.2831853f / (float)rwi_max(ms, 20); /* undamped, in radians per ms */
  const float friction =
      2.0f * turn * (1.0f - (bounce > 0.0f ? (bounce < 1.0f ? bounce : 1.0f) : 0.0f));
  int *state = state_of(ui, id), passed;
  spring s;
  memcpy(&s, state, sizeof(s));
  if (is_new(ui, &s.born, &s.seen) || ui->still || !(target - target == 0.0f)) {
    s.at = s.target = target;
    s.speed = s.range = 0.0f;
  }
  if (s.target != target) {
    if (s.speed == 0.0f && s.at == s.target)
      s.time = (uint32_t)ui->now - FIRST_STEP_MS; /* it has been resting */
    s.target = target;
    s.range = magnitude(target - s.at) > s.range ? magnitude(target - s.at) : s.range;
  }
  passed = rwi_clamp((int)((uint32_t)ui->now - s.time), 0, 1000);
  s.time = (uint32_t)ui->now;
  while (passed-- > 0 && (s.at != target || s.speed != 0.0f)) {
    s.speed += turn * turn * (target - s.at) - friction * s.speed;
    s.at += s.speed;
    if (magnitude(target - s.at) <= s.range * 0.002f && magnitude(s.speed) <= s.range * 0.0002f) {
      s.at = target;
      s.speed = s.range = 0.0f;
    }
  }
  if (s.at != target)
    rw_next_frame(ui);
  memcpy(state, &s, sizeof(s));
  return s.at;
}

/* ---- Hovering. Only few widgets are on their way at a time, so none keeps a state for it. ---- */

static float hover_level(const rw_ui *ui, rw_id id) {
  float level = 0.0f;
  if (id == ui->hot) {
    level = ui->hot_from + (float)(ui->now - ui->hot_since + FIRST_STEP_MS) / HOVER_IN_MS;
  } else {
    for (int i = 0; i < RWI_FADES; ++i) {
      if (ui->fades[i].id == id)
        level = ui->fades[i].from -
                (float)(ui->now - ui->fades[i].since + FIRST_STEP_MS) / HOVER_OUT_MS;
    }
  }
  return level > 0.0f ? (level < 1.0f ? level : 1.0f) : 0.0f;
}

void rwi_hot_changes(rw_ui *ui, rw_id next) {
  float level = next ? hover_level(ui, next) : 0.0f, least = 2.0f;
  rwi_fade *slot = ui->fades;
  for (int i = 0; i < RWI_FADES; ++i) {
    rwi_fade *f = &ui->fades[i];
    float left = f->id && f->id != next ? hover_level(ui, f->id) : -1.0f;
    if (f->id == next)
      f->id = 0u;
    if (left < least) {
      least = left;
      slot = f;
    }
  }
  if (ui->hot)
    *slot = (rwi_fade){ui->hot, hover_level(ui, ui->hot), ui->now};
  ui->hot_from = level;
}

float rw_hover_fade(rw_ui *ui) {
  float level;
  if (ui->still || ui->last_id == 0u || ui->disabled)
    return ui->last_hovered ? 1.0f : 0.0f;
  if (ui->last_id == ui->hot && !ui->last_hovered)
    return 0.0f; /* something else is held down */
  level = hover_level(ui, ui->last_id);
  if (level > 0.0f && !(ui->last_hovered && level >= 1.0f))
    rw_next_frame(ui);
  return level;
}
