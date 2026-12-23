/* Pictures that come from elsewhere: a cube drawn with OpenGL, and a program that has its own
 * pixels and takes its own input. See gl.h and surface.h. */
#include <razorwings/razorwings.h>

#include <string.h>

/* ---- OpenGL: turned with the mouse, zoomed with the wheel ---- */

typedef struct cube {
  float yaw, pitch, zoom;
  bool spin;
  int last_x, last_y;
} cube;

/* Use the headers and the loader you like best; this is all the cube needs. */
enum {
  GL_TRIANGLES = 4,
  GL_COLOR_AND_DEPTH = 0x4100,
  GL_DEPTH_TEST = 0x0b71,
  GL_FRAGMENT_SHADER = 0x8b30,
  GL_VERTEX_SHADER = 0x8b31
};
#define GL_FUNCTIONS(F)                                                                            \
  F(unsigned, CreateShader, (unsigned))                                                            \
  F(void, ShaderSource, (unsigned, int, const char *const *, const int *))                         \
  F(void, CompileShader, (unsigned))                                                               \
  F(unsigned, CreateProgram, (void))                                                               \
  F(void, AttachShader, (unsigned, unsigned))                                                      \
  F(void, LinkProgram, (unsigned))                                                                 \
  F(void, UseProgram, (unsigned))                                                                  \
  F(int, GetUniformLocation, (unsigned, const char *))                                             \
  F(void, Uniform4f, (int, float, float, float, float))                                            \
  F(void, Enable, (unsigned))                                                                      \
  F(void, ClearColor, (float, float, float, float))                                                \
  F(void, Clear, (unsigned))                                                                       \
  F(void, DrawArrays, (unsigned, int, int))
static struct {
#define F(type, name, args) type(*name) args;
  GL_FUNCTIONS(F)
#undef F
} gl;

static const char *const shaders[2] = {
    "#version 300 es\n"
    "uniform vec4 camera;\n" /* yaw, pitch, zoom, width / height */
    "out vec3 color;\n"
    "void main() {\n"
    "  int side = gl_VertexID / 6, corner = gl_VertexID % 6;\n"
    "  vec2 q = vec2(corner == 1 || corner == 2 || corner == 4, corner == 2 || corner > 3);\n"
    "  vec3 p = vec3(q * 2.0 - 1.0, side < 3 ? 1.0 : -1.0), n = vec3(0, 0, p.z);\n"
    "  if (side % 3 == 1) { p = p.zxy; n = n.zxy; }\n"
    "  if (side % 3 == 2) { p = p.yzx; n = n.yzx; }\n"
    "  vec2 c = cos(camera.xy), s = sin(camera.xy);\n"
    "  mat3 turn = mat3(1, 0, 0, 0, c.y, s.y, 0, -s.y, c.y) *\n"
    "              mat3(c.x, 0, -s.x, 0, 1, 0, s.x, 0, c.x);\n"
    "  p = turn * p;\n"
    "  color = (abs(n) * 0.6 + 0.3) * (0.5 + 0.6 * max(dot(turn * n, vec3(0.3, 0.5, 0.8)), 0.0));\n"
    "  gl_Position = vec4(p.x / camera.w, p.y, -p.z * 0.2, 1.0 - p.z * 0.2);\n"
    "  gl_Position.xy *= camera.z;\n"
    "}\n",
    "#version 300 es\n"
    "precision mediump float;\n"
    "in vec3 color;\n"
    "out vec4 result;\n"
    "void main() { result = vec4(color, 1); }\n"};

static void draw_cube(const rw_gl_frame *frame, void *user) {
  static int camera;
  const cube *c = user;
  if (frame->fresh) {
    unsigned program;
#define F(type, name, args) *(void **)&gl.name = frame->function("gl" #name);
    GL_FUNCTIONS(F)
#undef F
    program = gl.CreateProgram();
    for (int i = 0; i < 2; ++i) {
      unsigned shader = gl.CreateShader(i == 0 ? GL_VERTEX_SHADER : GL_FRAGMENT_SHADER);
      gl.ShaderSource(shader, 1, &shaders[i], NULL);
      gl.CompileShader(shader);
      gl.AttachShader(program, shader);
    }
    gl.LinkProgram(program);
    gl.UseProgram(program);
    camera = gl.GetUniformLocation(program, "camera");
    gl.Enable(GL_DEPTH_TEST);
    gl.ClearColor(0.07f, 0.08f, 0.1f, 1.0f);
  }
  gl.Clear(GL_COLOR_AND_DEPTH);
  gl.Uniform4f(camera, c->yaw, c->pitch, c->zoom, (float)frame->w / (float)frame->h);
  gl.DrawArrays(GL_TRIANGLES, 0, 36);
}

static cube cube_state = {0.6f, 0.5f, 0.5f, false, 0, 0};
static rw_gl scene = {.draw = draw_cube, .user = &cube_state, .samples = 4};

static void show_cube(rw_ui *ui, cube *c) {
  rw_interaction it =
      rw_gl_show(ui, "cube", &scene, RW_FILL, 240, RW_FOCUSABLE | RW_DRAGGABLE | RW_WHEEL);
  if (it.held && !it.pressed) {
    c->yaw += (float)(it.mouse_x - c->last_x) * 0.01f;
    c->pitch += (float)(it.mouse_y - c->last_y) * 0.01f;
  }
  c->last_x = it.mouse_x;
  c->last_y = it.mouse_y;
  c->zoom -= (float)it.wheel_y * 0.001f;
  c->zoom = c->zoom < 0.2f ? 0.2f : c->zoom > 1.0f ? 1.0f : c->zoom;
  if (it.held || it.wheel_y)
    rw_gl_changed(&scene);
  if (c->spin) {
    c->yaw += (float)rw_frame_ms(ui) * 0.001f;
    rw_gl_changed(&scene);
    rw_next_frame(ui);
  }
}

/* ---- Another program: Conway's Game of Life. It knows nothing about the UI. ---- */

enum { LIFE_W = 96, LIFE_H = 72 };
typedef struct life {
  uint32_t pixels[LIFE_W * LIFE_H];
  bool started, paused, changed;
} life;

#define ALIVE RW_RGB(120, 220, 140)
#define DEAD RW_RGB(18, 24, 32)

static void life_clear(life *l) {
  for (int i = 0; i < LIFE_W * LIFE_H; ++i)
    l->pixels[i] = DEAD;
  l->changed = true;
}

static void life_start(life *l) {
  uint32_t random = 1u;
  life_clear(l);
  l->started = true;
  for (int i = 0; i < LIFE_W * LIFE_H; ++i) {
    random = random * 1664525u + 1013904223u;
    if (random >> 30 == 0u)
      l->pixels[i] = ALIVE;
  }
}

static void life_step(life *l) {
  static uint32_t before[LIFE_W * LIFE_H];
  memcpy(before, l->pixels, sizeof(before));
  l->changed = true;
  for (int y = 0; y < LIFE_H; ++y) {
    for (int x = 0; x < LIFE_W; ++x) {
      uint32_t *cell = &l->pixels[y * LIFE_W + x];
      int around = *cell == ALIVE ? -1 : 0;
      for (int i = 0; i < 9; ++i)
        around += before[(y + LIFE_H - 1 + i / 3) % LIFE_H * LIFE_W +
                         (x + LIFE_W - 1 + i % 3) % LIFE_W] == ALIVE;
      *cell = around == 3 || (around == 2 && *cell == ALIVE) ? ALIVE : DEAD;
    }
  }
}

static void life_pointer(life *l, int x, int y, bool alive) {
  uint32_t color = alive ? ALIVE : DEAD;
  if (x >= 0 && x < LIFE_W && y >= 0 && y < LIFE_H && l->pixels[y * LIFE_W + x] != color) {
    l->pixels[y * LIFE_W + x] = color;
    l->changed = true;
  }
}

static void life_key(life *l, int key) {
  if (key == RW_KEY_SPACE)
    l->paused = !l->paused;
  else if (key == 'C')
    life_clear(l);
  else if (key == RW_KEY_ENTER)
    life_step(l);
}

/* What connects the two. */
static void show_life(rw_ui *ui, life *l, int step_ms) {
  static rw_surface picture;
  static uint64_t stepped_at;
  rw_interaction it;
  rw_rect r;
  unsigned mods;
  int key;

  if (!l->started)
    life_start(l);
  if (!l->paused && rw_time_ms(ui) - stepped_at >= (uint64_t)step_ms) {
    stepped_at = rw_time_ms(ui);
    life_step(l);
  }
  if (!l->paused)
    rw_wake_after(ui, step_ms);

  it = rw_surface_show(ui, "life", &picture, RW_FILL, 240,
                       RW_FOCUSABLE | RW_DRAGGABLE | RW_ANY_BUTTON | RW_ALL_KEYS);
  r = rw_last_rect(ui);
  if (it.held)
    life_pointer(l, (it.mouse_x - r.x) * LIFE_W / r.w, (it.mouse_y - r.y) * LIFE_H / r.h,
                 it.button == RW_BUTTON_LEFT);
  while (it.focused && (key = rw_take_any_key(ui, &mods)) != RW_KEY_NONE)
    life_key(l, key);

  if (l->changed) { /* somewhere; a program that knows where should tell */
    l->changed = false;
    rw_surface_copy(&picture, LIFE_W, LIFE_H, l->pixels, LIFE_W, (rw_rect){0, 0, LIFE_W, LIFE_H});
    rw_again(ui); /* it has been shown already */
  }
}

/* ---- Page ---- */

typedef struct embed {
  int speed;
  life life;
} embed;

void embed_view(rw_ui *ui, void *user) {
  static const char *const speeds[] = {"Slow", "Fast"};
  embed *e = user;
  RW_SCROLL(ui, "page") {
    RW_GRID(ui, 280) {
      RW_CARD(ui) {
        rw_section(ui, "OpenGL", "drag, or turn the wheel");
        show_cube(ui, &cube_state);
        rw_checkbox(ui, "Spin", &cube_state.spin);
      }
      RW_CARD(ui) {
        rw_section(ui, "Another program", "draw with the mouse");
        show_life(ui, &e->life, e->speed == 0 ? 200 : 50);
        rw_tabs(ui, speeds, 2, &e->speed);
        rw_text_muted(ui, "Click it, then: Space pauses, Enter does a step, C clears.");
      }
    }
  }
}

embed embed_state = {0};

#ifndef RW_NO_MAIN
static const rw_app app = {
    .title = "Embed", .width = 720, .height = 400, .view = embed_view, .user = &embed_state};
RW_MAIN(app)
#endif
