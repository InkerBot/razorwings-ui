/* RazorWings-UI for C++20: a table that knows how to show, sort and select your data.
 *
 *   struct File { std::string name; int size; };
 *   std::vector<File> files;
 *
 *   rw::Table<File> table{{"Name", &File::name},
 *                         {"Size", &File::size, {.width = 90}}};
 *
 *   if (auto i = ui.table("files", table, files).opened)
 *     open(files[*i]);
 *
 * Keep the table next to the data: it remembers the order, the widths and what is selected. The
 * data itself is never moved, so an index always means the same item. */
#ifndef RAZORWINGS_TABLE_HPP
#define RAZORWINGS_TABLE_HPP

#include <razorwings/ui.hpp>

#include <numeric>

namespace rw {

struct ColumnOpts {
  int width = 0; /* 0 shares the space left over */
  int min_width = 0;
  std::optional<bool> align_right = {}; /* by default only numbers are */
  bool sortable = true;                 /* if its values can be compared with < */
};

namespace detail {
/* NaN comes last, so that there is an order. */
template <class V> constexpr bool before(const V &a, const V &b) {
  if constexpr (std::floating_point<V>)
    return a < b || (b != b && a == a);
  else
    return a < b;
}

template <class V> void show_value(const TableRow &row, const V &value) {
  if constexpr (std::constructible_from<Str, const V &>) {
    row.cell(Str(value));
#ifdef RW_HAS_FORMAT
  } else if constexpr (std::semiregular<format_library::formatter<V, char>>) {
    row.cell("{}", value);
#endif
  } else {
    static_assert(std::is_arithmetic_v<V>, "tell how to show this: {title, value, show}");
    row.cell(std::to_string(value));
  }
}
} // namespace detail

/* A title, where the value comes from, and if needed how to show it:
 *
 *   {"Name", &File::name}                                          a member
 *   {"Path", [](const File &f) { return f.folder / f.name; }}      or a function
 *   {"Size", &File::size, [](int n) { return std::format("{} KB", n); }}
 *   {"State", &File::ok, [](rw::Ui ui, const File &f) {            any widgets, side by side
 *      ui.dot(f.ok ? rw::Tone::success : rw::Tone::danger);
 *    }}
 *   {"State", &File::ok, [](rw::TableRow row, const File &f) {     or see TableRow::cell
 *      row.cell(f.ok ? rw::Tone::success : rw::Tone::danger, f.ok ? "Ready" : "Missing");
 *    }}
 *
 * It is sorted by the value, not by what is shown. At the end there can be ColumnOpts. */
template <class T> class TableColumn {
  template <class P> using Value = std::remove_cvref_t<std::invoke_result_t<const P &, const T &>>;

public:
  template <class P>
    requires std::invocable<const P &, const T &>
  TableColumn(std::string title, P value, const ColumnOpts &o = {})
      : TableColumn(std::move(title), std::move(value), o,
                    [value](Ui, const TableRow &row, const T &item) {
                      detail::show_value(row, std::invoke(value, item));
                    }) {}

  template <class P, class F>
    requires std::invocable<const P &, const T &> &&
             (std::invocable<const F &, const Value<P> &> ||
              std::invocable<const F &, Ui, const T &> ||
              std::invocable<const F &, const TableRow &, const T &>)
  TableColumn(std::string title, P value, F show, const ColumnOpts &o = {})
      : TableColumn(std::move(title), value, o, cell(value, std::move(show))) {}

private:
  template <class> friend class Table;

  template <class P, class F> static auto cell(P value, F show) {
    if constexpr (std::invocable<const F &, const TableRow &, const T &>)
      return [show = std::move(show)](Ui, const TableRow &row, const T &item) {
        std::invoke(show, row, item);
      };
    else if constexpr (std::invocable<const F &, Ui, const T &>)
      return [show = std::move(show)](Ui ui, const TableRow &row, const T &item) {
        row.cell([&] { std::invoke(show, ui, item); });
      };
    else
      return [value = std::move(value), show = std::move(show)](Ui, const TableRow &row,
                                                                const T &item) {
        detail::show_value(row, std::invoke(show, std::invoke(value, item)));
      };
  }

  template <class P, class Show>
  TableColumn(std::string title, P value, const ColumnOpts &o, Show show)
      : title_(std::move(title)), opts_(o), show_(std::move(show)) {
    if constexpr (std::totally_ordered<Value<P>>)
      if (o.sortable)
        before_ = [value](const T &a, const T &b) {
          return detail::before<Value<P>>(std::invoke(value, a), std::invoke(value, b));
        };
    if (!opts_.align_right)
      opts_.align_right = Number<Value<P>>;
  }

  Column raw() const noexcept {
    return {title_.c_str(), opts_.width, *opts_.align_right, before_ != nullptr, opts_.min_width};
  }

  std::string title_;
  ColumnOpts opts_;
  std::function<void(Ui, const TableRow &, const T &)> show_;
  std::function<bool(const T &, const T &)> before_;
};

/* What the user can select. With `many`, Ctrl and Shift add to it. */
enum class Selection { none, one, many };

/* What has happened now. True if something else is selected. */
struct TableEvents {
  bool changed = false, sorted = false;
  std::optional<int> opened; /* double-clicked, or Enter pressed */
  explicit operator bool() const noexcept { return changed; }
};

template <class T> class Table {
public:
  using Column = TableColumn<T>;

  Table(std::initializer_list<Column> columns, Selection selection = Selection::one)
      : columns_(columns), widths_(columns.size()), mode_(selection) {}

  /* The last item that was selected. */
  std::optional<int> current() const noexcept {
    return current_ >= 0 ? std::optional(current_) : std::nullopt;
  }
  bool selected(int item) const noexcept {
    return mode_ == Selection::many ? item >= 0 && item < count_ && selected_[at(item)]
                                    : item >= 0 && item == current_;
  }
  /* All of them: for (int i : table.selection()) ... */
  auto selection() const {
    return std::views::iota(0, count_) |
           std::views::filter([this](int item) { return selected(item); });
  }
  /* Instead of what is selected now. Items are known by their index: when some are removed, call
   * one of these. */
  void select(int item) noexcept {
    select_none();
    current_ = item;
    if (mode_ == Selection::many && item >= 0 && item < count_)
      selected_[at(item)] = true;
  }
  void select_none() noexcept {
    current_ = -1;
    std::fill_n(selected_.get(), at(count_), false);
  }

  /* As if the user had clicked on the title; -1 = in the order of the data. */
  void sort_by(int column, bool descending = false) noexcept { sort_ = {column, descending}; }
  TableSort sort() const noexcept { return sort_; }
  /* Which item is in which row. */
  std::span<const int> order() const noexcept { return order_; }

  /* This is what ui.table() calls. */
  template <detail::Items R>
    requires std::convertible_to<std::ranges::range_reference_t<const R>, const T &>
  TableEvents show(Ui ui, const Str &id, const R &items, int height = 0) {
    std::vector<rw::Column> columns;
    columns.reserve(columns_.size());
    for (const Column &c : columns_)
      columns.push_back(c.raw());
    resize(detail::count_of(items));
    arrange(items);

    TableView view = ui.table(id, columns,
                              {.rows = count_,
                               .height = height,
                               .order = order_,
                               .sort = &sort_,
                               .widths = widths_,
                               .current = mode_ == Selection::none ? nullptr : &current_,
                               .selected = mode_ == Selection::many ? selected_.get() : nullptr});
    if (view.sorted())
      arrange(items);
    for (const TableRow row : view) {
      const T &item = detail::item_at(items, row.index());
      for (const Column &c : columns_)
        c.show_(ui, row, item);
    }
    return {view.changed(), view.sorted(), view.opened()};
  }

private:
  static std::size_t at(int i) noexcept { return static_cast<std::size_t>(i); }

  void resize(int count) {
    if (count == count_)
      return;
    if (mode_ == Selection::many) {
      auto selected = std::make_unique<bool[]>(at(count));
      std::copy_n(selected_.get(), at(std::min(count, count_)), selected.get());
      selected_ = std::move(selected);
    }
    if (current_ >= count)
      current_ = -1;
    count_ = count;
    order_.resize(at(count));
    reset_order();
  }
  void reset_order() {
    std::iota(order_.begin(), order_.end(), 0);
    ordered_ = {-1, false};
  }

  /* The data can change at any time, so look whether the order is still right. */
  template <class R> void arrange(const R &items) {
    const bool same = ordered_.column == sort_.column && ordered_.descending == sort_.descending;
    if (!same)
      reset_order(); /* items that are equal stay in the order of the data */
    if (sort_.column < 0 || at(sort_.column) >= columns_.size() ||
        !columns_[at(sort_.column)].before_)
      return;
    const auto before = [&, &by = columns_[at(sort_.column)].before_](int a, int b) {
      if (sort_.descending)
        std::swap(a, b);
      return by(detail::item_at(items, a), detail::item_at(items, b));
    };
    if (!std::is_sorted(order_.begin(), order_.end(), before)) {
      reset_order();
      std::stable_sort(order_.begin(), order_.end(), before);
    }
    ordered_ = sort_;
  }

  std::vector<Column> columns_;
  std::vector<int> widths_, order_;
  std::unique_ptr<bool[]> selected_;
  TableSort sort_{-1, false}, ordered_{-1, false}; /* what is wanted, and what order_ has */
  int count_ = 0, current_ = -1;
  Selection mode_;
};

} // namespace rw

#endif /* RAZORWINGS_TABLE_HPP */
