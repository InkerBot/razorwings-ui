/* The C++ interface: rw_cpp_tests <part> */
#include <razorwings/host.hpp>
#include <razorwings/razorwings.hpp>

#include <cstdio>
#include <deque>
#include <list>
#include <map>
#include <set>
#include <stdexcept>

using namespace std::chrono_literals;
using namespace rw::literals;

namespace {

int failures = 0;

void check(bool ok, int line, const char *what) {
  if (ok)
    return;
  ++failures;
  std::fprintf(stderr, "%s:%d: %s\n", __FILE__, line, what);
}
#define CHECK(...) check((__VA_ARGS__), __LINE__, #__VA_ARGS__)

/* Plays the role of a window and its user. */
class Window {
public:
  template <class V> explicit Window(V &view) : view_([&view](rw::Ui ui) { view(ui); }) {
    update();
  }

  rw::Host host{400, 300};

  bool update(rw::Milliseconds later = 0ms) { return host.update(now_ += later, view_); }
  void settle() {
    for (int i = 0; i < 500; ++i) {
      const auto delay = host.wake_delay(now_);
      if (!delay || *delay > 16ms)
        break;
      update(16ms);
    }
  }
  void move(rw::Point p) {
    host.pointer_move(p.x, p.y);
    update();
  }
  void press(rw::Point p) {
    host.pointer_down(p.x, p.y);
    update();
  }
  void release(rw::Point p) {
    host.pointer_up(p.x, p.y);
    update();
  }
  void click(const rw::Rect &r) {
    update(1000ms); /* never a double click */
    move(r.center());
    press(r.center());
    release(r.center());
  }
  void drag(rw::Point from, rw::Point to) {
    update(1000ms);
    move(from);
    press(from);
    move({(from.x + to.x) / 2, (from.y + to.y) / 2});
    move(to);
    update(500ms);
    release(to);
    settle();
  }
  void key(rw::Shortcut k) {
    host.mods(k.mods());
    host.key(k);
    update();
    host.mods({});
    update();
  }
  void type(std::string_view text) { /* as it comes from a keyboard, or an input method */
    for (; !text.empty(); text.remove_prefix(std::min<std::size_t>(text.size(), 8u))) {
      host.text(text.substr(0, 8));
      update();
    }
  }

private:
  std::function<void(rw::Ui)> view_;
  rw::Milliseconds now_{10000};
};

/* ---- Small types ---- */

enum class Size { small, medium, large };
struct User {
  std::string name;
  int age;
};

static_assert(0xffc800_rgb == rw::Color(0xff, 0xc8, 0x00));
static_assert((0x80102030_argb).alpha() == 0x80 && (0x80102030_argb).green() == 0x20);
static_assert((0xffc800_rgb).fade(0x40) == 0x40ffc800u);
static_assert(rw::Shortcut('s') == rw::Shortcut('S') && rw::ctrl + 'S' != rw::Shortcut('S'));
static_assert((rw::ctrl + rw::shift + 'Z').mods().has(rw::shift));
static_assert(rw::Rect(10, 20, 30, 40).contains({39, 59}) &&
              !rw::Rect(10, 20, 30, 40).contains({40, 59}));
static_assert(!std::is_copy_constructible_v<rw::Path> && std::is_move_constructible_v<rw::Path>);
static_assert(std::is_trivially_copyable_v<rw::Ui> && sizeof(rw::Ui) == sizeof(rw_ui *));
static_assert(std::ranges::input_range<rw::Rows> && std::ranges::input_range<rw::TableView>);

constexpr rw::Icon heart = rw::icon(R"(
  .##.##.
  #######
  .#####.
  ..###..
  ...#...
)");
static_assert(heart.w == 7 && heart.h == 5 && heart.rows[0] == 0x6c00 && heart.rows[4] == 0x1000);

/* What must not compile. */
template <class F>
concept Paints = requires(rw::Ui ui, F f) { ui.draw().custom(rw::Rect{}, 1, f); };
template <class T>
concept Keeps = requires(rw::Ui ui) { ui.state<T>("x"); };
template <class V>
concept Opens =
    requires(rw::Ui ui, bool open, V &&v) { ui.window("x", open, {}, std::forward<V>(v)); };
template <class F>
concept Takes = std::constructible_from<rw::Str, F>;
static_assert(Keeps<rw::Point> && !Keeps<std::string>);
static_assert(Takes<const char *> && Takes<std::string> && Takes<std::string_view> &&
              Takes<const char8_t *> && !Takes<int> && !Takes<std::filesystem::path>);

void test_types() {
  int captured = 1;
  auto fine = [](rw::Canvas, rw::Rect, const int &) {};
  auto dangling = [&captured](rw::Canvas, rw::Rect, const int &) { ++captured; };
  static_assert(Paints<decltype(fine)> && !Paints<decltype(dangling)>);
  auto view = [](rw::Ui) {};
  static_assert(Opens<decltype(view) &> && !Opens<decltype(view)>);

  const std::string text = "text";
  CHECK(rw::Str(text).c_str() == text.c_str());
  CHECK(std::string_view(rw::Str(std::string_view("text, and more").substr(0, 4)).c_str()) == text);
  CHECK(rw::Str().or_null() == nullptr && rw::Str("").or_null() == nullptr);
  rw::Str copy = rw::Str(std::string_view("short"));
  const rw::Str moved = std::move(copy);
  CHECK(std::string_view(moved) == "short");

#ifdef __APPLE__
  CHECK((rw::ctrl + rw::shift + 'Z').label() == "Cmd+Shift+Z");
#else
  CHECK((rw::ctrl + rw::shift + 'Z').label() == "Ctrl+Shift+Z");
#endif
  CHECK((rw::alt + rw::Key::f12).label() == "Alt+F12" && rw::Shortcut(rw::Key::up).label() == "Up");
  CHECK(rw::Shortcut(rw::Key::space).label() == "Space" && rw::Shortcut().label().empty());

  const std::vector<User> users{{"Ada", 36}, {"Grace", 85}};
  const rw::Labels names = rw::labels(users, &User::name);
  CHECK(names.size() == 2 && names.data()[1] == users[1].name.c_str());
  const rw::Labels ages =
      rw::labels(users, [](const User &u) { return "age " + std::to_string(u.age); });
  CHECK(ages.size() == 2 && std::string_view(ages.data()[0]) == "age 36" &&
        std::string_view(ages.data()[1]) == "age 85");
  const std::set<std::string> sorted{"b", "a"};
  CHECK(std::string_view(rw::Labels(sorted).data()[0]) == "a");
  const std::array<std::string_view, 2> views{"one", "two"};
  CHECK(std::string_view(rw::Labels(views).data()[1]) == "two");
  static const char *const plain[] = {"x", "y", "z"};
  CHECK(rw::Labels(plain).size() == 3);

  CHECK((rw::Rect(0, 0, 10, 10) & rw::Rect(5, 5, 10, 10)) == rw::Rect(5, 5, 5, 5));
  const rw::Theme &dark = rw::themes::dark;
  CHECK((captured ? 0x102030_rgb : dark.border) == 0x102030_rgb);
  CHECK((0x000000_rgb).mix(0xffffff_rgb, 1.0f) == 0xffffff_rgb);
}

/* ---- Widgets ---- */

struct Widgets {
  int clicks = 0;
  bool on = false, submitted = false;
  Size size = Size::small, radio = Size::small;
  std::optional<Size> maybe;
  std::uint8_t byte = 250;
  long number = 5;
  double fraction = 0.25;
  float slide = 0.0f;
  std::optional<rw::Date> date;
  std::map<std::string, rw::Rect> at;

  void operator()(rw::Ui ui) {
    if (auto r = ui.button("Click me", rw::Tone::accent).tooltip("Really"); r)
      ++clicks;
    at["button"] = ui.item_rect();
    ui.title("Title");
#ifdef RW_HAS_FORMAT
    ui.text("Clicked {} times, {:.1f}", clicks, fraction);
    ui.badge(rw::Tone::success, "{}%", 5);
#endif
    ui.text(rw::Tone::danger, std::string("not a {format}"));
    at["checkbox"] = ui.checkbox("On", on).rect();
    ui.row({.gap = 4, .align = rw::Align::center}, [&] {
      at["small"] = ui.radio("Small", radio, Size::small).rect();
      at["large"] = ui.radio("Large", radio, Size::large).rect();
    });
    at["tabs"] = ui.tabs({"Small", "Medium", "Large"}, size).rect();
    ui.select("Maybe", {"Small", "Medium", "Large"}, maybe);
    at["byte"] = ui.number("Byte", byte).rect();
    at["number"] = ui.number("Number", number, {.min = 0, .max = 10, .unit = "pt"}).rect();
    ui.number("Fraction", fraction);
    ui.slider("Slide", slide, 0, 1);
    ui.slider("Whole", number, 0, 10);
    ui.stepper("Step", number, 0, 10);
    ui.date_input("Date", date);
  }
};

void test_widgets() {
  Widgets w;
  Window win(w);
  win.click(w.at["button"]);
  CHECK(w.clicks == 1);
  win.click(w.at["checkbox"]);
  CHECK(w.on);
  win.click(w.at["large"]);
  CHECK(w.radio == Size::large);
  const rw::Rect tabs = w.at["tabs"];
  win.click({tabs.x + 90, tabs.y, 20, tabs.h});
  CHECK(w.size == Size::medium);
  CHECK(!w.maybe && !w.date);
}

void test_numbers() {
  struct {
    std::uint8_t byte = 250;
    rw::Rect at;
    void operator()(rw::Ui ui) { at = ui.number("Byte", byte).rect(); }
  } view;
  Window win(view);
  win.click({view.at.x + 4, view.at.y + 20, 60, view.at.h - 20});
  win.key(rw::ctrl + 'A');
  win.type("999");
  win.click({200, 200, 10, 10});
  CHECK(view.byte == 255); /* and not 231 */
}

/* ---- Text fields ---- */

struct Fields {
  std::string text, limited;
  char fixed[8] = "";
  rw::InputOpts opts;
  bool changed = false;
  int submitted = 0;
  std::map<std::string, rw::Rect> at;

  void operator()(rw::Ui ui) {
    auto r = ui.input("Text", text, opts);
    changed |= r;
    submitted += r.submitted();
    at["text"] = r.rect();
    at["limited"] = ui.input("Limited", limited, {.max_size = 5}).rect();
    at["fixed"] = ui.input("Fixed", fixed).rect();
  }
};

void test_input() {
  Fields f;
  std::string clipboard;
  Window win(f);
  win.host.set_clipboard(
      [&](std::string_view s) {
        clipboard = s;
        return true;
      },
      [&] { return std::optional(clipboard); });
  const auto field = [&](const char *name) {
    const rw::Rect r = f.at[name];
    return rw::Rect(r.x, r.bottom() - 16, r.w, 10);
  };

  win.click(field("text"));
  const std::string words = "The quick brown fox jumps over the lazy dog";
  std::string all;
  for (int i = 0; i < 10; ++i) {
    f.changed = false;
    win.type(words);
    all += words;
    CHECK(f.changed);
  }
  CHECK(f.text == all && f.text.size() == std::string_view(f.text.c_str()).size());
  f.changed = false;
  win.key(rw::Key::enter);
  CHECK(f.submitted == 1 && !f.changed);

  clipboard.assign(100000, 'x'); /* longer than anything that can be typed */
  win.key(rw::ctrl + 'V');
  CHECK(f.text == all + clipboard);
  win.key(rw::ctrl + 'A');
  win.key(rw::ctrl + 'C');
  CHECK(clipboard == f.text);
  win.type("y");
  CHECK(f.text == "y");
  win.key(rw::Key::backspace);
  CHECK(f.text.empty());

  win.type(words);
  win.key(rw::ctrl + 'A');
  win.key(rw::Key::del);
  CHECK(f.text.empty());
  win.key(rw::ctrl + 'Z');
  CHECK(f.text == words);

  win.type("\xe4\xbd\xa0\xe5\xa5\xbd"); /* UTF-8 */
  CHECK(f.text.ends_with("\xe4\xbd\xa0\xe5\xa5\xbd"));

  win.click(field("limited"));
  win.type("abcdefgh");
  CHECK(f.limited == "abcde");
  clipboard = "123456789";
  win.key(rw::ctrl + 'A');
  win.key(rw::ctrl + 'V');
  CHECK(f.limited == "12345");
  win.click(field("fixed"));
  win.type("abcdefghij");
  CHECK(std::string_view(f.fixed) == "abcdefg");

  /* The program can change it at any time, also to something longer than the limit. */
  f.limited = "much longer than that";
  win.host.invalidate();
  win.update();
  CHECK(f.limited == "much longer than that");

  f.opts.lines = 4;
  f.text = "one\ntwo";
  win.host.invalidate();
  win.update();
  win.click(field("text"));
  win.key(rw::ctrl + rw::Key::end);
  win.key(rw::Key::enter);
  win.type("three");
  CHECK(f.text == "one\ntwo\nthree");

  f.opts = {.read_only = true};
  win.host.invalidate();
  win.update();
  win.type("!");
  CHECK(f.text == "one\ntwo\nthree");
}

/* Only one kind of label is stable when what is shown changes. */
void test_input_label() {
  struct {
    std::string text;
    rw::Rect at;
    void operator()(rw::Ui ui) {
      at = ui.input(std::to_string(text.size()) + " characters###text", text).rect();
    }
  } view;
  Window win(view);
  win.click({view.at.x, view.at.bottom() - 16, view.at.w, 10});
  win.type("abcdefghijklmnopqrstuvwxyz");
  CHECK(view.text == "abcdefghijklmnopqrstuvwxyz");
}

/* ---- Containers ---- */

void test_containers() {
  struct {
    std::optional<User> edited;
    bool open = false, built = false, clicked = false;
    rw::Rect card, next;
    int content = 0;
    void operator()(rw::Ui ui) {
      content = 0;
      ui.width(200).max_height(100).scroll("log", [&] {
        for (int i = 0; i < 50; ++i)
          ui.text("line");
      });
      next = ui.last_rect();
      clicked |= ui.card("card", {.clickable = true}, [&] { ui.text("Inside"); });
      card = ui.item_rect();
      {
        auto row = ui.row();
        ui.columns({rw::fit, rw::share(2), rw::fill}, [&] {
          ui.text("a");
          ui.text("b");
          ui.text("c");
        });
      }
      ui.modal("Edit", edited, [&](User &u) {
        built = true;
        ui.input("Name", u.name);
        if (ui.shortcut(rw::Key::f5))
          edited.reset();
      });
      if (auto m = ui.modal("Other", open))
        ++content;
      ui.disabled(true, [&] { ui.button("No"); });
      ui.form("form", [&](rw::Form &form) {
        std::string name;
        ui.check(!name.empty(), "Please enter " + std::string("a name")).input("Name", name);
        if (ui.shortcut(rw::Key::f6))
          CHECK(!form.valid());
      });
      ui.box({.left = 4, .gap = 2}, [&](rw::BoxScope &box) {
        ui.draw().panel(box.rect, 4, ui.theme().surface);
        ui.text("Box");
      });
      ui.font({.scale = 1.5f, .weight = 700}, [&] { ui.text("Large"); });
      ui.menu_bar(
          [&] { ui.menu("File", [&] { ui.menu_item("Save", {.shortcut = rw::ctrl + 'S'}); }); });
      if (!ui.tree("Closed"))
        ++content;
      ui.lazy(20, [&] { ui.text("Lazy"); });
    }
  } view;
  Window win(view);
  win.click(view.card);
  CHECK(view.clicked && !view.built && view.content == 1);
  view.edited = User{"Ada", 36};
  win.host.invalidate();
  win.update();
  CHECK(view.built && view.edited);
  win.settle();
  win.key(rw::Key::escape);
  CHECK(!view.edited);
  view.edited = User{"Ada", 36};
  win.host.invalidate();
  win.update();
  win.key(rw::Key::f5);
  CHECK(!view.edited);
  win.settle();
  win.key(rw::Key::f6);
  view.open = true;
  win.host.invalidate();
  win.update();
  CHECK(view.content == 2);
}

/* Messages may be temporary strings, and there can be several at once. */
void test_form() {
  struct {
    std::string name, mail;
    std::optional<rw::Date> date;
    rw::Rect button, date_at;
    int sent = 0;
    void operator()(rw::Ui ui) {
      ui.form("form", [&](rw::Form &form) {
        ui.check(name.size() > 2, "At least " + std::to_string(3 - name.size()) + " more")
            .input("Name", name);
        ui.check(mail.find('@') != mail.npos, std::string("There has to be an @ in an address"))
            .input("Mail", mail);
        date_at = ui.date_input("Date", date, {.first = std::chrono::Sunday}).rect();
        const auto send = ui.button("Send");
        button = send.rect();
        if (send && form.valid())
          ++sent;
      });
    }
  } view;
  Window win(view);
  win.click(view.button);
  CHECK(view.sent == 0);
  win.type("Ada"); /* it has gone to the first field that is wrong */
  CHECK(view.name == "Ada");
  win.click(view.button);
  CHECK(view.sent == 0);
  win.type("ada@example.org");
  win.click(view.button);
  CHECK(view.mail == "ada@example.org" && view.sent == 1);

  win.click({view.date_at.x + 4, view.date_at.bottom() - 16, 60, 10});
  win.type("2024-02-29");
  win.click(view.button);
  CHECK(view.date == std::chrono::year(2024) / 2 / 29);

  /* The first one that fails counts. */
  struct {
    std::string shown;
    void operator()(rw::Ui ui) {
      ui.form("form", [&](rw::Form &form) {
        ui.check(true, "fine").check(false, std::string("first")).check(false, "the second one");
        const char *error = ui.take_error(ui.id("field"));
        shown = error ? error : "";
        if (ui.shortcut(rw::Key::f5))
          form.valid();
      });
    }
  } several;
  Window other(several);
  CHECK(several.shown.empty());
  other.key(rw::Key::f5);
  CHECK(several.shown == "first");
}

/* ---- State, ids and drawing ---- */

struct Knob {
  int turns = 7;
  bool made = true;
};

bool star(rw::Ui ui, rw::Str label, bool &on) {
  const auto id = ui.id(label);
  const auto r = ui.layout(24, 24);
  const auto it = ui.interact(id, r, rw::Flag::focusable);
  if (it.clicked)
    on = !on;
  ui.draw().panel(r, 4, on ? 0xffc800_rgb : 0x3c3c46_rgb).icon({r.x + 8, r.y + 8}, heart, 0u);
  return it.clicked;
}

void test_components() {
  static constexpr auto invert = rw::effect([](rw::Canvas out, rw::Picture below, rw::Rect r) {
    out.shade(r, [&](int x, int y) { return below.at(x, y).argb() ^ 0xffffffu; });
  });
  static constexpr auto dim = rw::effect<float>(
      [](rw::Canvas out, rw::Picture below, rw::Rect r, float t) {
        out.shade(r, [&](int x, int y) { return below.at(x, y).mix(0x000000_rgb, t); });
      },
      {.reach = 2});
  struct {
    bool on = false;
    rw::Rect star_at;
    void operator()(rw::Ui ui) {
      const rw::Id id = ui.id("knob");
      Knob &knob = ui.state<Knob>(id);
      CHECK(knob.made && knob.turns >= 7);
      ++knob.turns;
      CHECK(ui.state<int>(id, 3) == 3); /* another type is another value */

      star(ui, "Star", on);
      star_at = ui.item_rect();
      ui.draw().rect({100, 100, 20, 20}, 0x102030_rgb).effect({100, 100, 10, 10}, invert);
      ui.draw().effect({110, 110, 10, 10}, dim, 1.0f);
      ui.draw().custom({200, 100, 4, 4}, 0x00ff00_rgb,
                       [](rw::Canvas c, rw::Rect r, const rw::Color &color) {
                         c.shade(r, [&](int x, int) { return x == r.x ? color : rw::Color(); });
                       });
      ui.draw().fill(rw::Path().rect(rw::Rect{300, 100, 10, 10}), 0xff0000_rgb);
      ui.draw().fill(rw::Path().circle(305, 205, 5),
                     rw::linear({300, 200}, 0xff0000_rgb, {310, 200}, 0x0000ff_rgb));
      if (ui.shortcut(rw::Key::f5))
        CHECK(knob.turns > 8);
      const auto text = ui.layout_text(ui.id("text"), "one two", RW_ONE_LINE);
      CHECK(text.rows().size() == 1 && text.text() == "one two" && text.hit({1, 1}) == 0);
      CHECK(!text.hit({1000, 1}) && text.size().w == ui.measure("one two").w);
    }
  } view;
  Window win(view);
  win.click(view.star_at);
  CHECK(view.on);
  win.key(rw::Key::f5);
  std::vector<std::uint32_t> pixels(400 * 300);
  win.host.paint(pixels, 400);
  const auto at = [&](int x, int y) {
    return pixels[static_cast<std::size_t>(y * 400 + x)] & 0xffffffu;
  };
  CHECK(at(105, 105) == 0xefdfcf);
  CHECK(at(118, 102) == 0x102030);
  CHECK(at(115, 115) == 0x000000);
  CHECK(at(200, 102) == 0x00ff00 && at(201, 102) != 0x00ff00);
  CHECK(at(305, 105) == 0xff0000);

  rw::Bitmap bitmap(20, 10);
  bitmap.canvas().rect({0, 0, 10, 10}, 0xff0000_rgb);
  for (const auto &row : bitmap.canvas().rows({15, 0, 10, 5}))
    std::ranges::fill(row.pixels, bitmap.canvas().native(0x0000ff_rgb));
  CHECK(bitmap.pixels()[0] == 0xffff0000 && bitmap.pixels()[19] == 0xff0000ff);
  CHECK(bitmap.pixels()[12] == 0xff000000 && bitmap.pixels()[19 + 5 * 20] == 0xff000000);

  rw::Path a;
  a.rect(0, 0, 10, 10);
  const rw::Path b = std::move(a);
  CHECK(b.contains(5.0f, 5.0f) && !b.contains({12, 5}) && b.bounds().contains({9, 9}));
}

/* ---- Loops ---- */

void test_loops() {
  struct {
    std::list<User> users{{"Ada", 36}, {"Grace", 85}, {"Alan", 41}};
    std::vector<int> numbers;
    std::vector<rw::Id> ids;
    int seen = 0, leave_at = -1;
    void operator()(rw::Ui ui) {
      ids.clear();
      for ([[maybe_unused]] User &u : ui.each(users, &User::name)) {
        ids.push_back(ui.id("x"));
        if (static_cast<int>(ids.size()) == leave_at)
          break;
      }
      ids.push_back(ui.id("x"));
      for (int i : ui.each(std::views::iota(0, 3)))
        CHECK(ui.id("x") && i < 3);
      for (User &u : ui.each(users | std::views::filter([](const User &x) { return x.age > 40; }),
                             &User::age))
        CHECK(u.age > 40);
      for (const User &u : ui.each(users, [](const User &x) { return &x; }))
        CHECK(!u.name.empty());
      ui.height(100).scroll("list", [&] {
        seen = 0;
        for (int &n : ui.list(numbers, 20)) {
          CHECK(n == static_cast<int>(&n - numbers.data()));
          ui.layout(rw::fill, 20);
          if (++seen == leave_at)
            break;
        }
      });
      ui.height(100).scroll("rows", [&] {
        for (int i : ui.list(1000000, 20)) {
          CHECK(i < 100);
          ui.layout(rw::fill, 20);
        }
      });
    }
  } view;
  view.numbers.resize(10000);
  std::iota(view.numbers.begin(), view.numbers.end(), 0);
  Window win(view);
  CHECK(view.ids.size() == 4 && std::set<rw_id>{view.ids[0].value(), view.ids[1].value(),
                                                view.ids[2].value(), view.ids[3].value()}
                                        .size() == 4);
  CHECK(view.seen > 4 && view.seen < 20);
  const rw::Id outside = view.ids[3];
  view.leave_at = 2;
  win.host.invalidate();
  win.update();
  CHECK(view.ids.size() == 3 && view.ids[2] == outside && view.seen == 2);
}

void test_sortable() {
  struct {
    std::deque<std::string> items{"a", "b", "c", "d"};
    std::map<std::string, rw::Rect> at;
    int moves = 0, from = -1, to = -1;
    bool leave = false;
    void operator()(rw::Ui ui) {
      auto rows = ui.sortable("list", items);
      for (std::string &s : rows) {
        at[s] = ui.layout(rw::fill, 20);
        if (leave)
          break;
      }
      if (rows.moved()) {
        ++moves;
        from = rows.from();
        to = rows.to();
      }
    }
  } view;
  Window win(view);
  win.drag(view.at["a"].center(), view.at["c"].moved(0, 6).center());
  CHECK(view.moves == 1 && view.from == 0 && view.to == 2);
  CHECK(view.items == std::deque<std::string>{"b", "c", "a", "d"});
  win.drag(view.at["d"].center(), view.at["b"].moved(0, -6).center());
  CHECK(view.items == std::deque<std::string>{"d", "b", "c", "a"});
  view.leave = true;
  win.host.invalidate();
  win.update();
  CHECK(view.moves == 2);
}

void test_table() {
  struct File {
    std::string name;
    double size;
    bool ok;
  };
  struct {
    std::vector<File> files{{"b", 20, true}, {"c", 10, false}, {"a", 30, true}, {"d", 10, true}};
    rw::Table<File> table{
        {{"Name", &File::name},
         {"Size", &File::size, [](double s) { return std::to_string(s); }, {.width = 90}},
         {"State",
          &File::ok,
          [](rw::TableRow row, const File &f) {
            row.cell(f.ok ? rw::Tone::success : rw::Tone::danger, "state");
          },
          {.width = 60, .sortable = false}}},
        rw::Selection::many};
    std::optional<int> opened;
    int changes = 0;
    rw::Rect at;
    void operator()(rw::Ui ui) {
      const auto events = ui.table("files", table, files, 200);
      at = ui.item_rect();
      changes += events.changed;
      if (events.opened)
        opened = events.opened;
    }
    std::vector<int> selected() const {
      std::vector<int> all;
      for (int i : table.selection())
        all.push_back(i);
      return all;
    }
  } view;
  Window win(view);
  const int h = win.host.ui().table_row_height();
  const auto title = [&](int x) { return rw::Rect(view.at.x + x, view.at.y + 2, 10, h - 4); };
  const auto row = [&](int i) {
    return rw::Rect(view.at.x + 10, view.at.y + 2 + h * (i + 1), 10, h - 4);
  };
  using Order = std::vector<int>;
  const auto order = [&] { return Order(view.table.order().begin(), view.table.order().end()); };

  CHECK(order() == Order{0, 1, 2, 3});
  win.click(title(5));
  CHECK(order() == Order{2, 0, 1, 3});
  win.click(title(5));
  CHECK(order() == Order{3, 1, 0, 2});
  win.click(title(view.at.w - 100));
  CHECK((view.table.sort().column == 1 && order() == Order{1, 3, 0, 2}));

  win.click(row(0));
  CHECK(view.table.current() == 1 && view.selected() == Order{1} && view.changes == 1);
  win.host.mods(rw::ctrl);
  win.click(row(2));
  win.host.mods({});
  CHECK(view.table.current() == 0 && view.selected() == Order{0, 1});

  view.files[1].size = 100; /* the order follows, the selection stays */
  win.host.invalidate();
  win.update();
  CHECK(order() == Order{3, 0, 2, 1} && view.selected() == Order{0, 1});
  win.press(row(2).center());
  win.release(row(2).center());
  win.press(row(2).center());
  win.release(row(2).center());
  CHECK(view.opened == 2);

  view.files.resize(1);
  win.host.invalidate();
  win.update();
  CHECK(order() == Order{0} && !view.table.current());
  view.table.select(0);
  CHECK(view.table.selected(0) && !view.table.selected(1) && !view.table.selected(-1));
  view.files.clear();
  win.host.invalidate();
  win.update();
  CHECK(view.selected().empty());

  /* By hand, and left early. */
  struct {
    int rows = 0, chosen = -1, widths[2] = {};
    rw::Rect at;
    void operator()(rw::Ui ui) {
      static const rw::Column columns[] = {{.title = "A"}, {.title = "B", .width = 50}};
      rows = 0;
      auto table = ui.table("t", columns, {.rows = 1000, .height = 100, .widths = widths});
      for (rw::TableRow r : table) {
        r.cell("x").cell([&] { ui.text("y"); });
        if (++rows == 2)
          break;
      }
      auto simple = ui.table(columns);
      for (int i = 0; i < 3; ++i)
        if (simple.row(i == chosen,
                       [&](rw::TableRow r) { r.cell("x").cell(rw::Tone::accent, "y"); }))
          chosen = i;
    }
  } manual;
  Window other(manual);
  CHECK(manual.rows == 2);
}

/* ---- Dragging, windows ---- */

struct Parcel {
  int id;
  char kind;
};

void test_drag() {
  struct {
    rw::Rect from, to;
    int got = 0, wrong = 0;
    bool shown = false;
    std::vector<std::filesystem::path> files;
    void operator()(rw::Ui ui) {
      from = ui.item("Parcel").drag(Parcel{42, 'x'}).rect();
      ui.card([&] {
        if (auto drop = ui.drop_target<Parcel>())
          got = drop->id;
        if (ui.drop_target<int>())
          ++wrong;
        if (auto drop = ui.drop_files())
          for (const auto &path : drop.paths())
            files.push_back(path);
        ui.text("Here");
      });
      to = ui.item_rect();
      ui.show_dragged<Parcel>([&](const Parcel &p) { shown = p.id == 42; });
    }
  } view;
  Window win(view);
  win.drag(view.from.center(), view.to.center());
  CHECK(view.got == 42 && view.wrong == 0 && view.shown);
  const char files[] = "/tmp/a\0/tmp/\xc3\xa9";
  rw_ui_drag_over(win.host.get(), RW_DRAG_FILES, view.to.center().x, view.to.center().y);
  win.update();
  rw_ui_drag_drop(win.host.get(), RW_DRAG_FILES, view.to.center().x, view.to.center().y, files,
                  sizeof(files));
  win.update();
  CHECK(view.files.size() == 2 && view.files[1] == std::filesystem::path(u8"/tmp/\u00e9"));
}

void free_view(rw::Ui ui) { ui.text("A function"); }

void test_windows() {
  struct Note {
    std::string name = "Note";
    bool open = true;
    int runs = 0;
    void view(rw::Ui ui) {
      ++runs;
      if (ui.shortcut(rw::Key::f5))
        ui.quit();
    }
    void operator()(rw::Ui) const {}
  };
  struct {
    Note note;
    bool other = true;
    void operator()(rw::Ui ui) {
      ui.window<&Note::view>("note", note.open, {.title = note.name}, note);
      ui.window("function", other, {}, free_view);
    }
  } view;
  Window win(view);
  CHECK(view.note.runs > 0 && view.note.open);
  view.other = false;
  win.host.invalidate();
  win.update();
  win.key(rw::Key::f5);
  CHECK(!view.note.open && !win.host.should_quit());
}

void test_files() {
  struct {
    std::vector<std::filesystem::path> chosen;
    bool ask = true;
    void operator()(rw::Ui ui) {
      if (std::exchange(ask, false))
        CHECK(ui.file_dialog("open", {.mode = rw::FileMode::open_several,
                                      .title = "Pictures",
                                      .types = {{"Pictures", "png jpg"}, {"Everything", "*"}}}));
      for (const auto &path : ui.chosen_files("open"))
        chosen.push_back(path);
    }
  } view;
  rw::Host host(400, 300);
  rw_ui_set_file_dialogs(host.get(), true);
  host.update(1s, view);
  const rw_file_opts *request = rw_ui_file_request(host.get());
  CHECK(request && std::string_view(request->types) == "Pictures|png jpg|Everything|*");
  CHECK(request && !request->folder && std::string_view(request->title) == "Pictures");
  rw_ui_files_chosen(host.get(), "/a\0/b", 6);
  host.update(2s, view);
  CHECK(view.chosen == std::vector<std::filesystem::path>{"/a", "/b"});
}

/* ---- Exceptions ---- */

#ifdef __cpp_exceptions
void test_exceptions() {
  struct {
    int where = 0;
    void operator()(rw::Ui ui) {
      const std::vector<int> three{1, 2, 3};
      const auto fail = [&](int here) {
        if (where == here)
          throw std::runtime_error("place " + std::to_string(here));
      };
      ui.row([&] {
        auto card = ui.card();
        for (int i : ui.each(three)) {
          ui.scope(i, [&] { fail(1); });
          ui.disabled(true, [&] { ui.opacity(0.5f, [&] { fail(2); }); });
        }
        ui.height(60).scroll("list", [&] {
          for (int i : ui.list(100, 20)) {
            ui.layout(rw::fill, 20);
            fail(i == 1 ? 3 : -1);
          }
        });
      });
      std::vector<int> items = three;
      for (int &i : ui.sortable("sort", items)) {
        ui.layout(20, 20);
        fail(i == 2 ? 4 : -1);
      }
      static const rw::Column columns[] = {{.title = "A"}, {.title = "B"}};
      for (rw::TableRow row : ui.table("table", columns, {.rows = 50, .height = 60}))
        row.cell("x").cell([&] { fail(5); });
      bool open = true;
      ui.modal("Modal", open, [&] { ui.form("form", [&] { fail(6); }); });
      if (where == 7)
        ui.draw().custom({0, 0, 10, 10},
                         [](rw::Canvas, rw::Rect) { throw std::out_of_range("7"); });
    }
  } view;
  for (int where = 1; where <= 7; ++where) {
    std::string what;
    view.where = 0;
    Window win(view);
    view.where = where;
    win.host.invalidate();
    try {
      win.update();
      std::vector<std::uint32_t> pixels(400 * 300);
      win.host.paint(pixels, 400);
    } catch (const std::exception &e) {
      what = e.what();
    }
    CHECK(what == (where == 7 ? "7" : "place " + std::to_string(where)));
    CHECK(win.host.should_quit() == (where != 7));
    view.where = 0; /* everything was closed, so that it can go on */
    win.host.invalidate();
    win.update();
  }

  /* In a window inside of it. */
  struct {
    bool open = true;
    int after = 0;
    void operator()(rw::Ui ui) {
      static auto inner = [](rw::Ui) { throw std::runtime_error("inner"); };
      ui.window("inner", open, {}, inner);
      ++after;
    }
  } outer;
  rw::Host host(400, 300);
  bool caught = false;
  try {
    host.update(1s, outer);
  } catch (const std::runtime_error &e) {
    caught = std::string_view(e.what()) == "inner";
  }
  CHECK(caught && host.should_quit() && outer.after > 0);
}
#endif

/* ---- The application ---- */

void test_app() {
  struct View {
    int started = 0, stopped = 0, runs = 0;
    void start(rw::Ui) { ++started; }
    void operator()(rw::Ui) { ++runs; }
    void stop(rw::Ui) { ++stopped; }
  } view;
  const rw::App app({.title = std::string("A title that is longer than a small string"),
                     .width = 300,
                     .theme = rw::themes::light},
                    view);
  const rw_app *raw = app.get();
  rw::Host host(300, 200);
  CHECK(std::string_view(raw->title).starts_with("A title") && raw->theme == &rw_theme_light);
  raw->on_start(host.get(), raw->user);
  rw_ui_update(host.get(), 1000, raw->view, raw->user);
  raw->on_stop(host.get(), raw->user);
  CHECK(view.started == 1 && view.runs > 0 && view.stopped == 1);
  CHECK(rw::App({}, free_view).get()->on_start != nullptr);
  CHECK(rw::App({}, [n = std::make_unique<int>(1)](rw::Ui) {}).get()->width == 0);
}

} // namespace

int main(int argc, char **argv) {
  const std::map<std::string_view, void (*)()> parts{{"types", test_types},
                                                     {"widgets", test_widgets},
                                                     {"numbers", test_numbers},
                                                     {"input", test_input},
                                                     {"input_label", test_input_label},
                                                     {"containers", test_containers},
                                                     {"form", test_form},
                                                     {"components", test_components},
                                                     {"loops", test_loops},
                                                     {"sortable", test_sortable},
                                                     {"table", test_table},
                                                     {"drag", test_drag},
                                                     {"windows", test_windows},
                                                     {"files", test_files},
#ifdef __cpp_exceptions
                                                     {"exceptions", test_exceptions},
#endif
                                                     {"app", test_app}};
  for (const auto &[name, test] : parts)
    if (argc < 2 || name == argv[1])
      test();
  if (argc > 1 && !parts.contains(argv[1])) {
    std::fprintf(stderr, "no such part: %s\n", argv[1]);
    return 2;
  }
  return failures > 0;
}
