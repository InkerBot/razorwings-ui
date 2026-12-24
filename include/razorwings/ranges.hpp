/* RazorWings-UI for C++20: what can be looped over. All of these come from functions of rw::Ui:
 *
 *   for (Task &t : ui.each(tasks, &Task::id))          a scope for the ids of each item
 *   for (Task &t : ui.list(tasks, 30))                 only the rows that can be seen
 *   for (Task &t : ui.sortable("tasks", tasks))        can be dragged into another order
 *   for (rw::TableRow row : table)                     rows of a table that scrolls
 *   for (const auto &path : ui.chosen_files("open"))   answers of a file dialog
 *
 * It is fine to leave such a loop early, whether with break, return or an exception. */
#ifndef RAZORWINGS_RANGES_HPP
#define RAZORWINGS_RANGES_HPP

#include <razorwings/types.hpp>

#include <filesystem>
#include <span>

namespace rw {

namespace detail {

/* Makes a range of a class with
 *   bool next();      goes on to the next one, or returns false and tidies up
 *   ... current();    what the loop gets  */
template <class Derived> class Loop {
public:
  class Iterator {
  public:
    using iterator_concept = std::input_iterator_tag;
    using value_type = std::remove_cvref_t<decltype(std::declval<Derived &>().current())>;
    using difference_type = std::ptrdiff_t;
    explicit Iterator(Derived *loop) : loop_(loop), more_(loop->next()) {}
    decltype(auto) operator*() const { return loop_->current(); }
    Iterator &operator++() {
      more_ = loop_->next();
      return *this;
    }
    void operator++(int) { ++*this; }
    friend bool operator==(const Iterator &i, std::default_sentinel_t) { return !i.more_; }

  private:
    Derived *loop_;
    bool more_;
  };

  Loop() = default;
  Loop(const Loop &) = delete;
  Loop &operator=(const Loop &) = delete;
  Iterator begin() { return Iterator(static_cast<Derived *>(this)); }
  std::default_sentinel_t end() const noexcept { return {}; }
};

template <class T> void push_id(rw_ui *ui, const T &key) {
  if constexpr (std::constructible_from<Str, const T &>) {
    rw_push_id(ui, Str(key).c_str());
  } else if constexpr (std::is_pointer_v<T>) {
    push_id(ui, reinterpret_cast<std::uintptr_t>(key));
  } else if constexpr (std::is_enum_v<T>) {
    push_id(ui, static_cast<std::underlying_type_t<T>>(key));
  } else {
    static_assert(std::integral<T>, "an id is a number, an enum, a string or a pointer");
    const int small = static_cast<int>(key);
    if (static_cast<T>(small) == key)
      rw_push_id_int(ui, small);
    else
      rw_push_id(ui, std::to_string(key).c_str());
  }
}

template <class R>
concept Items = std::ranges::random_access_range<R> && std::ranges::sized_range<R>;

template <Items R> decltype(auto) item_at(R &items, int i) {
  return std::ranges::begin(items)[static_cast<std::ranges::range_difference_t<R>>(i)];
}
template <Items R> int count_of(R &items) { return static_cast<int>(std::ranges::size(items)); }

} // namespace detail

/* ---- Each item in a scope of its own --------------------------------------------------------- */

template <std::ranges::view V, class Key> class Each : public detail::Loop<Each<V, Key>> {
public:
  Each(rw_ui *ui, V items, Key key)
      : ui_(ui), items_(std::move(items)), key_(std::move(key)), at_(std::ranges::begin(items_)) {}
  ~Each() { leave(); }

  bool next() {
    leave();
    if (std::exchange(started_, true) && at_ != std::ranges::end(items_))
      ++at_;
    if (at_ == std::ranges::end(items_))
      return false;
    detail::push_id(ui_, std::invoke(key_, *at_));
    open_ = true;
    return true;
  }
  decltype(auto) current() const { return *at_; }

private:
  void leave() {
    if (std::exchange(open_, false))
      rw_pop_id(ui_);
  }

  rw_ui *ui_;
  V items_;
  Key key_;
  std::ranges::iterator_t<V> at_;
  bool started_ = false, open_ = false;
};

/* ---- Only what can be seen ------------------------------------------------------------------- */

/* Rows of the same height, for which a scroll region is needed. Gives the index of each. */
class Rows : public detail::Loop<Rows> {
public:
  Rows(rw_ui *ui, int count, int row_h) : ui_(ui), list_(rw_list_begin(ui, count, row_h)) {}
  ~Rows() {
    while (more_ && next()) {
    }
  }
  bool next() { return more_ = rw_list_next(ui_, &list_); }
  int current() const noexcept { return list_.index; }

private:
  rw_ui *ui_;
  rw_list list_;
  bool more_ = true;
};

/* The same, but gives the items. */
template <std::ranges::view V> class List : public detail::Loop<List<V>> {
public:
  List(rw_ui *ui, V items, int row_h)
      : items_(std::move(items)), rows_(ui, detail::count_of(items_), row_h) {}
  bool next() { return rows_.next(); }
  decltype(auto) current() { return detail::item_at(items_, rows_.current()); }

private:
  V items_;
  Rows rows_;
};

/* ---- In an order of the user's choice -------------------------------------------------------- */

/* When the loop is over, the items are already in their new order. To hear about it:
 *
 *   auto rows = ui.sortable("tasks", tasks);
 *   for (Task &t : rows)
 *     ui.item(t.name);
 *   if (rows.moved())
 *     save(tasks);  */
template <class R> class Sortable : public detail::Loop<Sortable<R>> {
public:
  Sortable(rw_ui *ui, const Str &id, R &items)
      : ui_(ui), items_(items), sort_(rw_sort_begin(ui, id.c_str(), detail::count_of(items))) {}
  ~Sortable() { finish(); }

  bool next() {
    if (!done_ && rw_sort_next(ui_, &sort_))
      return true;
    finish();
    return false;
  }
  decltype(auto) current() const { return detail::item_at(items_, sort_.index); }

  /* After the loop. */
  bool moved() const noexcept { return moved_; }
  int from() const noexcept { return sort_.from; }
  int to() const noexcept { return sort_.to; }

private:
  void finish() {
    if (std::exchange(done_, true))
      return;
    moved_ = rw_sort_end(ui_, &sort_);
    if (!moved_)
      return;
    const auto at = [&](int i) {
      return std::ranges::begin(items_) + static_cast<std::ranges::range_difference_t<R>>(i);
    };
    if (sort_.from < sort_.to)
      std::rotate(at(sort_.from), at(sort_.from + 1), at(sort_.to + 1));
    else
      std::rotate(at(sort_.to), at(sort_.from), at(sort_.from + 1));
  }

  rw_ui *ui_;
  R &items_;
  rw_sort sort_;
  bool done_ = false, moved_ = false;
};

/* ---- Tables ---------------------------------------------------------------------------------- */

struct Column { /* {.title = "Size", .width = 90, .align_right = true} */
  const char *title = "";
  int width = 0; /* 0 shares the space left over */
  bool align_right = false;
  bool sortable = true;
  int min_width = 0;
};
namespace detail {
class Columns {
public:
  explicit Columns(std::span<const Column> columns) {
    raw_.reserve(columns.size());
    for (const Column &c : columns)
      raw_.push_back({c.title, c.width, c.align_right, !c.sortable, c.min_width});
  }
  const rw_column *data() const noexcept { return raw_.data(); }
  int size() const noexcept { return static_cast<int>(raw_.size()); }

private:
  std::vector<rw_column> raw_;
};
} // namespace detail

/* Fills the cells of a row from left to right. */
class TableRow {
public:
  TableRow(rw_ui *ui, rw_table *table) noexcept : ui_(ui), table_(table) {}

  /* Which item it is about. */
  int index() const noexcept { return table_->index; }

  const TableRow &cell(const Str &text) const {
    return rw_table_cell(ui_, table_, text.c_str()), *this;
  }
  const TableRow &cell(Tone tone, const Str &text) const {
    return rw_table_cell_tone(ui_, table_, detail::raw(tone), text.c_str()), *this;
  }
#ifdef RW_HAS_FORMAT
  template <class... A>
    requires(sizeof...(A) > 0)
  const TableRow &cell(Format<A...> format, A &&...args) const {
    return cell(detail::format_library::format(format, std::forward<A>(args)...));
  }
#endif
  /* Anything else, side by side. */
  template <std::invocable F> const TableRow &cell(F &&body) const {
    rw_table_cell_begin(ui_, table_);
    const End end{ui_};
    std::invoke(std::forward<F>(body));
    return *this;
  }

private:
  struct End {
    rw_ui *ui;
    ~End() { rw_table_cell_end(ui); }
  };

  rw_ui *ui_;
  rw_table *table_;
};

/* A table with few rows, all of which are built:
 *
 *   auto table = ui.table(columns);
 *   for (int i = 0; i < count; ++i)
 *     if (table.row(i == chosen, [&](rw::TableRow row) { row.cell(names[i]); }))
 *       chosen = i;  */
class SimpleTable {
public:
  SimpleTable(rw_ui *ui, std::span<const Column> columns)
      : ui_(ui), columns_(columns), table_(rw_table_begin(ui, columns_.data(), columns_.size())) {}
  SimpleTable(const SimpleTable &) = delete;
  SimpleTable &operator=(const SimpleTable &) = delete;
  ~SimpleTable() { rw_table_end(ui_); }

  /* True if it was clicked. */
  template <std::invocable<TableRow> F> bool row(bool selected, F &&cells) {
    const bool clicked = rw_table_row(ui_, &table_, selected);
    std::invoke(std::forward<F>(cells), TableRow(ui_, &table_));
    return clicked;
  }
  template <std::invocable<TableRow> F> bool row(F &&cells) {
    return row(false, std::forward<F>(cells));
  }

private:
  rw_ui *ui_;
  detail::Columns columns_;
  rw_table table_;
};

using TableSort = rw_table_sort;
struct TableOpts { /* only `rows` is needed; see rw_table_opts. rw::Table does all this for you */
  int rows = 0;
  int height = 0;
  std::span<const int> order = {};
  TableSort *sort = nullptr;
  std::span<int> widths = {};
  int *current = nullptr;
  bool *selected = nullptr;
};

/* A table that scrolls, with any number of rows:
 *
 *   auto table = ui.table("files", columns, {.rows = count, .order = order, .sort = &by});
 *   if (table.sorted())
 *     sort_files(order, by);
 *   for (rw::TableRow row : table)
 *     row.cell(files[row.index()].name).cell("{} KB", files[row.index()].size);
 *   if (auto i = table.opened())
 *     open(files[*i]);  */
class TableView : public detail::Loop<TableView> {
public:
  TableView(rw_ui *ui, const Str &id, std::span<const Column> columns, const TableOpts &o)
      : ui_(ui), columns_(columns), opts_{o.rows,
                                          o.height,
                                          o.order.empty() ? nullptr : o.order.data(),
                                          o.sort,
                                          o.widths.empty() ? nullptr : o.widths.data(),
                                          o.current,
                                          o.selected},
        table_(rw_table_open(ui, id.c_str(), columns_.data(), columns_.size(), &opts_)) {}
  ~TableView() {
    while (more_ && next()) {
    }
  }
  bool next() { return more_ = rw_table_next(ui_, &table_); }
  TableRow current() noexcept { return {ui_, &table_}; }

  /* Before the loop: the user has clicked on a title. */
  bool sorted() const noexcept { return table_.sorted; }
  /* After the loop: something else is selected; an item was double-clicked, or Enter pressed. */
  bool changed() const noexcept { return table_.changed; }
  std::optional<int> opened() const noexcept {
    return table_.opened >= 0 ? std::optional(table_.opened) : std::nullopt;
  }

private:
  rw_ui *ui_;
  detail::Columns columns_;
  rw_table_opts opts_;
  rw_table table_;
  bool more_ = true;
};

/* ---- Files ----------------------------------------------------------------------------------- */

namespace detail {
/* The library has UTF-8 everywhere, Windows has not. */
inline std::filesystem::path to_path(const char *utf8) {
  return std::filesystem::path(reinterpret_cast<const char8_t *>(utf8));
}
inline std::string from_path(const std::filesystem::path &path) {
  const std::u8string utf8 = path.u8string();
  return {reinterpret_cast<const char *>(utf8.data()), utf8.size()};
}
} // namespace detail

/* Those that have just been chosen in a dialog. */
class ChosenFiles : public detail::Loop<ChosenFiles> {
public:
  ChosenFiles(rw_ui *ui, const Str &id) : ui_(ui), id_(id.c_str()) {}
  bool next() {
    at_ = rw_chosen_file(ui_, id_.c_str(), at_);
    return at_ != nullptr;
  }
  std::filesystem::path current() const { return detail::to_path(at_); }

private:
  rw_ui *ui_;
  std::string id_;
  const char *at_ = nullptr;
};

/* Those that were dropped from another program. */
class DroppedFiles : public detail::Loop<DroppedFiles> {
public:
  explicit DroppedFiles(const rw_drop &drop) noexcept : drop_(drop) {}
  bool next() {
    at_ = rw_drop_file(&drop_, at_);
    return at_ != nullptr;
  }
  std::filesystem::path current() const { return detail::to_path(at_); }

private:
  rw_drop drop_;
  const char *at_ = nullptr;
};

} // namespace rw

#endif /* RAZORWINGS_RANGES_HPP */
