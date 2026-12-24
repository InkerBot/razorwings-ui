// A larger example in C++20: a table that sorts your structs, a dialog about a std::optional, a
// list that can be reordered, and two components of its own.
#include <razorwings/razorwings.hpp>

#include <map>

using namespace std::chrono_literals;
using namespace rw::literals;

namespace {

enum class Shelf { reading, finished, wanted };
constexpr const char *shelf_names[] = {"Reading", "Finished", "Wanted"};
constexpr rw::Tone shelf_tones[] = {rw::Tone::accent, rw::Tone::success, rw::Tone::neutral};

struct Book {
  std::string title, author;
  int year = 2000;
  int stars = 0;
  Shelf shelf = Shelf::wanted;
  std::optional<rw::Date> finished = {};
};

constexpr rw::Icon star = rw::icon(R"(
  ....#....
  ....#....
  ...###...
  #########
  .#######.
  ..#####..
  ..#####..
  .##...##.
  .#.....#.
)");

// A component is a function. This one has five stars, and a click on one of them sets that many.
bool rating(rw::Ui ui, const rw::Str &label, int &stars) {
  const rw::Id id = ui.id(label);
  const rw::Rect r = ui.layout(5 * 14, ui.control_height());
  const auto it = ui.interact(id, r);
  const int over = it.hovered ? std::clamp((it.mouse_x - r.x) / 14 + 1, 1, 5) : 0;
  for (int i = 0; i < 5; ++i) {
    const bool lit = i < (over ? over : stars);
    ui.draw().icon({r.x + 14 * i, r.y + (r.h - star.h) / 2}, star,
                   ui.animate(id / std::to_string(i), lit ? 0xffc800_rgb : ui.theme().border));
  }
  if (it.clicked)
    stars = over == stars ? 0 : over;
  return it.clicked;
}

void stars(rw::Ui ui, int count) {
  const rw::Rect r = ui.layout(5 * 14, star.h);
  for (int i = 0; i < count; ++i)
    ui.draw().icon({r.x + 14 * i, r.y}, star, 0xffc800_rgb);
}

// And this one only shows something: how many books there are of each decade.
void decades(rw::Ui ui, const std::vector<Book> &books) {
  std::map<int, int> count;
  for (const Book &b : books)
    ++count[b.year / 10 * 10];
  int most = 1;
  for (const auto &[decade, n] : count)
    most = std::max(most, n);

  const rw::Theme &t = ui.theme();
  const rw::Rect r = ui.layout(rw::fill, 110);
  const int step = r.w / std::max(1, static_cast<int>(count.size())), base = r.bottom() - 20;
  const rw::Id id = ui.id("decades");
  int x = r.x;
  for (const auto &[decade, n] : count) {
    const std::string name = std::to_string(decade);
    const float grown = ui.spring(id / name, static_cast<float>(n), 400ms, 0.3f);
    const int h =
        static_cast<int>(grown * static_cast<float>(base - r.y) / static_cast<float>(most));
    ui.draw()
        .panel({x + 3, base - h, step - 6, h}, 3, ui.swatch(rw::Tone::accent).fg)
        .text({x + (step - ui.measure(name).w) / 2, base + 4}, t.text_muted, name);
    x += step;
  }
}

class Library {
public:
  void operator()(rw::Ui ui) {
    menus(ui);
    ui.flex().row([&] {
      ui.flex(2).col([&] { list(ui); });
      ui.flex(1).col([&] { side(ui); });
    });

    ui.modal("Book", edited_, [&](Book &b) { edit(ui, b); });
  }

private:
  void menus(rw::Ui ui) {
    ui.menu_bar([&] {
      ui.menu("File", [&] {
        if (ui.menu_item("New book", {.shortcut = rw::ctrl + 'N', .icon = &rw::icons::plus}))
          open({});
        ui.separator();
        if (ui.menu_item("Quit", {.shortcut = rw::ctrl + 'Q'}))
          ui.quit();
      });
      ui.menu("View", [&] {
        if (ui.menu_item("Dark", {.checked = dark_}))
          ui.set_theme((dark_ = !dark_) ? rw::themes::dark : rw::themes::light);
      });
    });
    if (ui.shortcut(rw::ctrl + 'N'))
      open({});
    if (ui.shortcut(rw::ctrl + 'Q'))
      ui.quit();
  }

  void list(rw::Ui ui) {
    ui.row({.align = rw::Align::center}, [&] {
      ui.title("Books");
      ui.badge(rw::Tone::accent, "{}", books_.size());
      ui.spacer();
      if (ui.button("New book").tooltip((rw::ctrl + 'N').label()))
        open({});
    });
    if (const auto i = ui.flex().table("books", table_, books_).opened)
      open(books_[static_cast<std::size_t>(*i)], *i);
  }

  void side(rw::Ui ui) {
    ui.card([&] {
      ui.section("By decade");
      decades(ui, books_);
    });
    ui.section("Read next", "Drag to sort");
    ui.flex().scroll("next", [&] {
      for (const std::string &title : ui.sortable("next", next_))
        ui.item(title);
    });
  }

  void edit(rw::Ui ui, Book &b) {
    ui.form("book", [&](rw::Form &form) {
      ui.check(!b.title.empty(), "A book has a title").input("Title", b.title);
      ui.input("Author", b.author, {.placeholder = "Unknown"});
      ui.row([&] {
        ui.flex().number("Year", b.year, {.min = 1450, .max = 2100});
        ui.flex().select("Shelf", shelf_names, b.shelf);
      });
      if (b.shelf == Shelf::finished)
        ui.date_input("Finished", b.finished);
      rating(ui, "stars", b.stars);

      ui.row([&] {
        ui.spacer();
        if (ui.button("Cancel"))
          edited_.reset();
        else if (ui.button("Save", rw::Tone::accent) && form.valid())
          save(ui);
      });
    });
  }

  void open(Book book, std::optional<int> index = {}) {
    edited_ = std::move(book);
    index_ = index;
  }
  void save(rw::Ui ui) {
    ui.toast(rw::Tone::success, "\"{}\" is on the shelf", edited_->title);
    (index_ ? books_[static_cast<std::size_t>(*index_)] : books_.emplace_back()) = *edited_;
    edited_.reset();
  }

  std::vector<Book> books_{
      {"The Left Hand of Darkness", "Ursula K. Le Guin", 1969, 5, Shelf::finished},
      {"Neuromancer", "William Gibson", 1984, 4, Shelf::finished},
      {"Kindred", "Octavia E. Butler", 1979, 5, Shelf::finished},
      {"A Fire Upon the Deep", "Vernor Vinge", 1992, 4, Shelf::reading},
      {"The Dispossessed", "Ursula K. Le Guin", 1974, 0, Shelf::wanted},
      {"Solaris", "Stanislaw Lem", 1961, 4, Shelf::finished},
      {"Ancillary Justice", "Ann Leckie", 2013, 3, Shelf::reading},
      {"Dune", "Frank Herbert", 1965, 4, Shelf::finished}};
  std::vector<std::string> next_{"The Dispossessed", "Ancillary Justice", "A Fire Upon the Deep"};

  rw::Table<Book> table_{{"Title", &Book::title},
                         {"Author", &Book::author},
                         {"Year", &Book::year, {.width = 70}},
                         {"Stars",
                          &Book::stars,
                          [](rw::Ui ui, const Book &b) { stars(ui, b.stars); },
                          {.width = 90, .align_right = false}},
                         {"Shelf",
                          &Book::shelf,
                          [](rw::TableRow row, const Book &b) {
                            const auto i = static_cast<std::size_t>(b.shelf);
                            row.cell(shelf_tones[i], shelf_names[i]);
                          },
                          {.width = 100}}};

  std::optional<Book> edited_; // the dialog is open as long as there is one
  std::optional<int> index_;   // where it belongs, or nowhere yet
  bool dark_ = true;
};

} // namespace

RW_APP({.title = "Shelf", .width = 980, .height = 520}, Library{})
