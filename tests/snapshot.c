/* Renders the example views without a window and writes them as PPM images. Doubles as a smoke test
 * and as a demonstration of host.h. */
#include <razorwings/host.h>
#include <razorwings/motion.h>

#include <stdio.h>
#include <stdlib.h>

void gallery_view(rw_ui *ui, void *user);
void inspector_view(rw_ui *ui, void *user);
void workbench_view(rw_ui *ui, void *user);
/* The first member of these models is the active page or tab. */
void drawing_view(rw_ui *ui, void *user);
void board_view(rw_ui *ui, void *user);
void embed_view(rw_ui *ui, void *user);
extern int board_state, drawing_state, embed_state, gallery_state, inspector_state, workbench_state;

typedef struct shot {
  const char *name;
  rw_view_fn view;
  void *user;
  int page;
  int width, height;
  float scale;
  int click_x, click_y; /* logical; 0 = none */
} shot;

static const shot shots[] = {
    {"gallery_basics", gallery_view, &gallery_state, 0, 760, 640, 1.0f, 0, 0},
    {"gallery_forms", gallery_view, &gallery_state, 1, 760, 640, 1.0f, 0, 0},
    {"gallery_data", gallery_view, &gallery_state, 2, 760, 640, 1.0f, 0, 0},
    {"gallery_overlays", gallery_view, &gallery_state, 3, 760, 640, 1.0f, 0, 0},
    {"gallery_pickers", gallery_view, &gallery_state, 4, 760, 640, 1.0f, 0, 0},
    {"gallery_files", gallery_view, &gallery_state, 5, 760, 640, 1.0f, 0, 0},
    {"gallery_phone", gallery_view, &gallery_state, 1, 780, 1500, 2.0f, 0, 0},
    {"inspector_list", inspector_view, &inspector_state, 0, 1040, 700, 1.0f, 0, 0},
    {"inspector_split", inspector_view, &inspector_state, 0, 1040, 700, 1.0f, 700, 230},
    {"inspector_phone", inspector_view, &inspector_state, 0, 780, 1500, 2.0f, 0, 0},
    {"board_cards", board_view, &board_state, 0, 760, 560, 1.0f, 0, 0},
    {"board_order", board_view, &board_state, 1, 760, 560, 1.0f, 0, 0},
    {"board_motion", board_view, &board_state, 2, 760, 560, 1.0f, 0, 0},
    {"board_phone", board_view, &board_state, 0, 780, 1500, 2.0f, 0, 0},
    {"drawing", drawing_view, &drawing_state, 0, 720, 520, 1.0f, 0, 0},
    {"drawing_phone", drawing_view, &drawing_state, 1, 780, 1500, 2.0f, 0, 0},
    {"embed", embed_view, &embed_state, 0, 720, 400, 1.0f, 0, 0},
    {"embed_phone", embed_view, &embed_state, 0, 780, 1500, 2.0f, 0, 0},
    {"workbench_assets", workbench_view, &workbench_state, 0, 1100, 700, 1.0f, 0, 0},
    {"workbench_scene", workbench_view, &workbench_state, 1, 1100, 700, 1.0f, 0, 0},
    {"workbench_phone", workbench_view, &workbench_state, 1, 780, 1500, 2.0f, 0, 0},
};

static bool write_ppm(const char *dir, const shot *s, const uint32_t *pixels) {
  char path[1024];
  FILE *f;
  (void)snprintf(path, sizeof(path), "%s/%s.ppm", dir, s->name);
  f = fopen(path, "wb");
  if (!f)
    return false;
  fprintf(f, "P6\n%d %d\n255\n", s->width, s->height);
  for (int i = 0; i < s->width * s->height; ++i) {
    fputc((int)(pixels[i] >> 16) & 255, f);
    fputc((int)(pixels[i] >> 8) & 255, f);
    fputc((int)pixels[i] & 255, f);
  }
  return fclose(f) == 0;
}

int main(int argc, char **argv) {
  const char *dir = argc > 1 ? argv[1] : ".";
  for (size_t i = 0; i < sizeof(shots) / sizeof(shots[0]); ++i) {
    const shot *s = &shots[i];
    rw_ui *ui = rw_ui_create();
    uint32_t *pixels = malloc((size_t)s->width * (size_t)s->height * sizeof(*pixels));
    int scale = (int)s->scale;
    if (!pixels)
      return 1;
    *(int *)s->user = s->page;
    rw_ui_set_viewport(ui, s->width, s->height, s->scale);
    rw_set_motion(ui, false);
    if (s->click_x) {
      rw_ui_pointer_down(ui, s->click_x * scale, s->click_y * scale);
      rw_ui_pointer_up(ui, s->click_x * scale, s->click_y * scale);
    }
    if (!rw_ui_update(ui, 1000u, s->view, s->user))
      return 1;
    rw_ui_paint(ui, pixels, s->width, RW_PIXEL_BGRX);
    if (!write_ppm(dir, s, pixels)) {
      fprintf(stderr, "cannot write %s\n", s->name);
      return 1;
    }
    printf("%s\n", s->name);
    free(pixels);
    rw_ui_destroy(ui);
  }
  return 0;
}
