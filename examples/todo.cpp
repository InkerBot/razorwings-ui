// RazorWings-UI from C++20: the view is an object, and its members are the state.
#include <razorwings/razorwings.hpp>

RW_FONT(ui_font, "");

namespace {

struct Task {
  int id;
  std::string text;
  bool done = false;
};

enum class Filter { all, open, done };

class Todo {
public:
  void operator()(rw::Ui ui) {
    ui.title("To-do");
    ui.row([&] {
      const bool enter =
          ui.flex().input("##draft", draft_, {.placeholder = "What needs doing?"}).submitted();
      if ((ui.button("Add", rw::Tone::accent) || enter) && !draft_.empty())
        tasks_.push_back({next_id_++, std::exchange(draft_, {})});
    });
    ui.tabs({"All", "Open", "Done"}, filter_);

    ui.scroll("tasks", [&] {
      std::optional<int> removed;
      for (Task &t : ui.each(tasks_, &Task::id)) {
        if (filter_ != Filter::all && t.done != (filter_ == Filter::done))
          continue;
        const auto card = ui.card();
        const auto row = ui.row();
        ui.checkbox(t.text, t.done);
        ui.spacer();
        if (ui.icon_button("remove", rw::icons::close))
          removed = t.id;
      }
      std::erase_if(tasks_, [&](const Task &t) { return t.id == removed; });
    });
    ui.text("{} open", std::ranges::count(tasks_, false, &Task::done));
  }

private:
  std::vector<Task> tasks_{{1, "Try the gallery example", true}, {2, "Write my own view"}};
  int next_id_ = 3;
  Filter filter_ = Filter::all;
  std::string draft_;
};

} // namespace

RW_APP({.title = "To-do", .width = 420, .height = 480, .font = {.data = &ui_font}}, Todo{})
