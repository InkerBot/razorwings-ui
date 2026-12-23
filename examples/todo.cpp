// Using RazorWings-UI from C++20: plain containers as state, designated initializers for options.
#include <razorwings/razorwings.h>

#include <algorithm>
#include <string>
#include <vector>

RW_FONT(ui_font, "");

namespace {

struct Task {
  int id;
  std::string text;
  bool done;
};

struct Model {
  std::vector<Task> tasks{{1, "Try the gallery example", true}, {2, "Write my own view", false}};
  int next_id = 3;
  int filter = 0;
  char draft[128] = "";
};

void view(rw_ui *ui, void *user) {
  auto &m = *static_cast<Model *>(user);
  const auto open = std::count_if(m.tasks.begin(), m.tasks.end(), [](auto &t) { return !t.done; });

  rw_title(ui, "To-do");
  RW_ROW(ui) {
    rw_flex(ui, 1);
    rw_input_ex(ui, "##draft", m.draft, sizeof(m.draft), {.placeholder = "What needs doing?"});
    const bool enter = rw_submitted(ui);
    if ((rw_button_tone(ui, RW_TONE_ACCENT, "Add") || enter) && m.draft[0]) {
      m.tasks.push_back({m.next_id++, m.draft, false});
      m.draft[0] = '\0';
    }
  }

  static const char *const filters[] = {"All", "Open", "Done"};
  rw_tabs(ui, filters, 3, &m.filter);

  RW_SCROLL(ui, "tasks") {
    int remove = 0;
    for (auto &t : m.tasks) {
      if (m.filter != 0 && t.done != (m.filter == 2))
        continue;
      rw_push_id_int(ui, t.id);
      RW_CARD(ui) {
        RW_ROW(ui) {
          rw_checkbox(ui, t.text.c_str(), &t.done);
          rw_spacer(ui);
          if (rw_icon_button(ui, "remove", &rw_icon_close))
            remove = t.id;
        }
      }
      rw_pop_id(ui);
    }
    std::erase_if(m.tasks, [&](auto &t) { return t.id == remove; });
  }
  rw_textf(ui, "%d open", static_cast<int>(open));
}

Model model;
const rw_app app = {.title = "To-do",
                    .width = 420,
                    .height = 480,
                    .view = view,
                    .user = &model,
                    .font = &ui_font};

} // namespace

RW_MAIN(app)
