/* Chinese text, and typing it. CMake embeds the characters that appear in this file and, for the
 * text field, those of GB2312: see rw_embed_font in CMakeLists.txt. */
#include <razorwings/razorwings.h>

/* The second argument adds characters that no string literal contains. */
RW_FONT(ui_font, "零一二三四五六七八九十百千万");

typedef struct settings {
  char name[64];
  int mode;
  float music, sound;
  int distance;
  bool fullscreen, clouds, dirty;
} settings;

static void view(rw_ui *ui, void *user) {
  static const char *const modes[] = {"生存模式", "创造模式", "冒险模式", "旁观模式"};
  settings *s = user;
  bool changed = false;

  rw_title(ui, "世界设置");
  rw_text_muted(ui, "Pixel text, 像素文字：中文与 English 混排，自动换行，标点不会出现在行首。");
  RW_GRID(ui, 300) {
    RW_CARD(ui) {
      rw_section(ui, "游戏", NULL);
      changed |= rw_input(ui, "世界名称", s->name, sizeof(s->name));
      changed |= rw_select(ui, "游戏模式", modes, 4, &s->mode);
      changed |= rw_slider_int(ui, "渲染距离", &s->distance, 2, 32);
    }
    RW_CARD(ui) {
      rw_section(ui, "声音与画面", NULL);
      changed |= rw_slider(ui, "音乐", &s->music, 0.0f, 1.0f);
      changed |= rw_slider(ui, "音效", &s->sound, 0.0f, 1.0f);
      changed |= rw_checkbox(ui, "全屏显示", &s->fullscreen);
      changed |= rw_checkbox(ui, "显示云朵", &s->clouds);
    }
  }
  s->dirty |= changed;
  RW_WRAP(ui) {
    RW_DISABLED(ui, !s->dirty) {
      if (rw_button_tone(ui, RW_TONE_ACCENT, "保存")) {
        s->dirty = false;
        rw_toast(ui, RW_TONE_SUCCESS, "设置已保存");
      }
    }
    if (rw_button(ui, "返回"))
      rw_quit(ui);
    if (s->dirty)
      rw_badge(ui, RW_TONE_WARNING, "未保存");
  }
}

static settings state = {"新的世界", 0, 0.6f, 0.8f, 12, false, true, false};
static const rw_app app = {.title = "RazorWings 中文示例",
                           .width = 720,
                           .height = 440,
                           .view = view,
                           .user = &state,
                           .font = {.data = &ui_font}};
RW_MAIN(app)
