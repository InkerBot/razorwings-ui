/* RazorWings-UI for C++20: the UI, as a view gets it.
 *
 *   void view(rw::Ui ui) {
 *     ui.title("To-do");
 *     ui.row([&] {
 *       ui.flex(1).input("##draft", draft, {.placeholder = "What needs doing?"});
 *       if (ui.button("Add", rw::Tone::accent))
 *         tasks.push_back(std::exchange(draft, {}));
 *     });
 *   }
 *
 * rw::Ui is a pointer that knows what can be done with it: pass it by value. It turns into a
 * rw_ui * and back by itself, so everything that is written for C can be used next to it.
 *
 * Widgets take your variable and change it. Their result is true when the user has done that, or
 * has clicked; it can also be asked about more, see Response. What a function does in detail is
 * written in ui.h, widgets.h, component.h, motion.h, drag.h and window.h, where it has the same
 * name with rw_ in front.
 *
 * Containers can be used in two ways:
 *
 *   ui.card([&] { ui.text("Inside"); });              a function for the content
 *
 *   if (auto menu = ui.menu("File"))                  or an object that closes it at the end of its
 *     if (ui.menu_item("Quit")) ui.quit();            life, whatever ends that
 *
 * What may be closed, like a menu, does not call the function, or turns into false. */
#ifndef RAZORWINGS_UI_HPP
#define RAZORWINGS_UI_HPP

#include <razorwings/draw.hpp>
#include <razorwings/ranges.hpp>

#include <array>
#include <cstring>
#include <limits>
#include <memory>

namespace rw {

class Ui;
template <class T> class Table; /* table.hpp */

/* What can be shown in a window: something that can be called with a Ui. */
template <class V>
concept View = std::invocable<V &, Ui>;

/* ---- Options: name only those that are needed, {.lines = 5} ---------------------------------- */

struct Flow { /* of what is inside of a container */
  int gap = -1;
  Align align = Align::automatic;
};

struct ScrollOpts {
  int height = 0;
  int content_width = 0;   /* scrolls sideways if this is wider; can be rw::fit */
  bool follow_end = false; /* stays at the end while content is added */
};

struct BoxOpts {
  int left = 0, top = 0, right = 0, bottom = 0;
  int gap = 0;
};

struct CardOpts {
  Tone tone = Tone::neutral;
  bool clickable = false, selected = false;
  bool filled = false; /* use the tone as background as well */
};

struct ItemOpts {
  Str detail = {};
  Tone tone = Tone::neutral;
  bool selected = false;
};

struct InputOpts {
  Str placeholder = {};
  int lines = 1; /* more make an editor of that height */
  bool password = false, read_only = false;
  std::size_t max_size = 0; /* in bytes, 0 = no limit */
};

struct NumberOpts {
  /* Besides those of the type of the number. */
  double min = -std::numeric_limits<double>::infinity();
  double max = std::numeric_limits<double>::infinity();
  double step = 1;
  int decimals = -1; /* -1 = 2, or none for whole numbers */
  Str unit = {};
};

using Date = std::chrono::year_month_day;
struct DateOpts {
  Date min{}, max{};
  std::chrono::weekday first = std::chrono::Monday;
  const std::array<const char *, 7> *weekdays = nullptr; /* from Monday on */
  const std::array<const char *, 12> *months = nullptr;
};

struct MenuItemOpts {
  Shortcut shortcut = {}; /* only shown; ask ui.shortcut() for it outside of the menu */
  const Icon *icon = nullptr;
  bool checked = false, disabled = false;
};

struct PopupOpts {
  int width = 0;
  bool beside = false;
  int max_height = 0;
  Rect free = {};
};

struct Motion {
  Milliseconds duration{200}, delay{0};
  Curve curve = Curve::ease_out;
};

struct WindowOpts {
  Str title = {};
  int width = 0, height = 0;
  int min_width = 0, min_height = 0;
  bool modal = false;
  const Image *icon = nullptr;
};

struct FileType {
  std::string name, extensions; /* {"Pictures", "png jpg"}, {"Everything", "*"} */
};
struct FileOpts {
  FileMode mode = FileMode::open;
  Str title = {};
  std::filesystem::path folder = {}; /* to begin in */
  Str name = {};                     /* suggested for FileMode::save */
  std::vector<FileType> types = {};
};

/* Where a curve is at `t`, both from 0 to 1. */
inline float ease(Curve curve, float t) noexcept { return rw_ease(detail::raw(curve), t); }

/* ---- Containers ------------------------------------------------------------------------------ */

/* Closes a container when it goes out of scope. False if there is nothing to be built. */
template <auto End> class [[nodiscard]] Scope {
public:
  explicit Scope(rw_ui *ui, bool open = true) noexcept : ui_(open ? ui : nullptr) {}
  Scope(const Scope &) = delete;
  Scope &operator=(const Scope &) = delete;
  ~Scope() {
    if (ui_)
      End(ui_);
  }
  explicit operator bool() const noexcept { return ui_ != nullptr; }

protected:
  rw_ui *ui_;
};

struct CardScope : Scope<rw_card_end> {
  bool clicked;
  CardScope(rw_ui *ui, bool was_clicked) noexcept : Scope(ui), clicked(was_clicked) {}
};
struct BoxScope : Scope<rw_box_end> {
  Rect rect; /* all of it, to draw a background */
  BoxScope(rw_ui *ui, const Rect &r) noexcept : Scope(ui), rect(r) {}
};
struct FloatScope : Scope<rw_float_end> {
  Rect rect;
  FloatScope(rw_ui *ui, const Rect &r) noexcept : Scope(ui), rect(r) {}
};
struct OptionsScope : Scope<rw_options_end> {
  Interaction interaction;
  OptionsScope(rw_ui *ui, const Interaction &it) noexcept : Scope(ui), interaction(it) {}
};

/* ui.form("account", [&](rw::Form &form) {
 *   ui.check(!name.empty(), "Please enter a name").input("Name", name);
 *   if (ui.button("Create", rw::Tone::accent) && form.valid())
 *     create();
 * });  */
class Form : public Scope<rw_form_end> {
public:
  explicit Form(rw_ui *ui) noexcept : Scope(ui) {}
  /* In response to an event. Shows what is wrong and goes to the first such field. */
  bool valid() const { return rw_form_valid(ui_); }
  void reset() const { rw_form_reset(ui_); }
};

namespace detail {
/* The function for the content gets the scope if it wants to. */
template <class F, class S>
concept Body = std::invocable<F> || std::invocable<F, S &>;

template <class S, Body<S> F> void fill(S &scope, F &&body) {
  if constexpr (std::invocable<F, S &>)
    std::invoke(std::forward<F>(body), scope);
  else
    std::invoke(std::forward<F>(body));
}
template <class S, Body<S> F> bool fill_if(S &&scope, F &&body) {
  if (!scope)
    return false;
  fill(scope, std::forward<F>(body));
  return true;
}

inline void pop_dragged(rw_ui *ui) { rw_dragged_end(ui); }
} // namespace detail

/* ---- Dragging -------------------------------------------------------------------------------- */

/* What is dropped here. The type of the data says what fits together. A target is what comes right
 * before it, or the container that it is at the beginning of:
 *
 *   struct TaskDrag { int id; };
 *   ui.item(task.name).drag(TaskDrag{task.id});
 *   ...
 *   ui.card([&] {
 *     if (auto drop = ui.drop_target<TaskDrag>())
 *       finish(drop->id);
 *     ui.text("Done");
 *   });  */
template <class T> struct Drop {
  bool over = false;    /* it would be put here */
  bool dropped = false; /* now, once */
  Rect rect, dragged;   /* this target, and where the dragged thing is */
  const T *data = nullptr;

  explicit operator bool() const noexcept { return dropped && data; }
  const T &operator*() const noexcept { return *data; }
  const T *operator->() const noexcept { return data; }
};

/* The same for files from other programs: for (const auto &path : ui.drop_files().paths()) ... */
struct FileDrop {
  rw_drop drop{};
  bool over() const noexcept { return drop.over; }
  explicit operator bool() const noexcept { return drop.dropped; }
  DroppedFiles paths() const noexcept { return DroppedFiles(drop); }
};
struct TextDrop {
  bool over = false, dropped = false;
  std::string_view text;
  explicit operator bool() const noexcept { return dropped; }
};

/* ---- What a widget answers ------------------------------------------------------------------- */

/* True if the user has changed the value, or clicked. Right after the widget there is more to it:
 *
 *   if (ui.button("Save").tooltip("Writes the file"))
 *     save();
 *   if (ui.input("Name", name).submitted())
 *     next();  */
class Response {
public:
  Response(rw_ui *ui, bool value) noexcept : ui_(ui), value_(value) {}
  operator bool() const noexcept { return value_; }

  /* These return the same answer, so that others can follow. */
  Response tooltip(const Str &text) const { return rw_tooltip(ui_, text.c_str()), *this; }
  template <detail::Plain T> Response drag(const T &data) const {
    return rw_drag_source(ui_, detail::type_name<T>(), &data, sizeof(data)), *this;
  }
  template <std::invocable F> Response context_menu(const Str &id, F &&body) const {
    if (rw_context_menu_begin(ui_, id.c_str())) {
      const Scope<rw_menu_end> menu(ui_);
      std::invoke(std::forward<F>(body));
    }
    return *this;
  }

  bool hovered() const { return rw_hovered(ui_); }
  bool focused() const { return rw_focused(ui_); }
  bool context_clicked() const { return rw_context_clicked(ui_); }
  bool submitted() const { return rw_submitted(ui_); } /* Enter, in a field with one line */
  Rect rect() const { return rw_item_rect(ui_); }      /* all of it, with its label */
  Id id() const { return Id(rw_last_id(ui_)); }

private:
  rw_ui *ui_;
  bool value_;
};

/* ---- For other threads ----------------------------------------------------------------------- */

/* Runs the view soon. This is the only thing that other threads may have: change what the view
 * shows under a lock, or an atomic, and call it. */
class Waker {
public:
  explicit Waker(rw_ui *ui) noexcept : ui_(ui) {}
  void operator()() const { rw_wake(ui_); }

private:
  rw_ui *ui_;
};

/* ---- The UI ---------------------------------------------------------------------------------- */

namespace detail {
template <class V> void call_view(rw_ui *ui, void *user);
template <auto Method, class T> void call_method(rw_ui *ui, void *user);
} // namespace detail

class Ui {
public:
  Ui(rw_ui *ui) noexcept : ui_(ui) {}
  operator rw_ui *() const noexcept { return ui_; }

  /* ---- Containers ---- */

  [[nodiscard]] Scope<rw_row_end> row(const Flow &f = {}) const {
    return rw_row_begin(ui_), arranged<rw_row_end>(f);
  }
  [[nodiscard]] Scope<rw_col_end> col(const Flow &f = {}) const {
    return rw_col_begin(ui_), arranged<rw_col_end>(f);
  }
  /* Like a row, but continues on the next line when out of space. */
  [[nodiscard]] Scope<rw_wrap_end> wrap(const Flow &f = {}) const {
    return rw_wrap_begin(ui_), arranged<rw_wrap_end>(f);
  }
  /* As many equal columns as fit with at least that width. */
  [[nodiscard]] Scope<rw_grid_end> grid(int min_cell_width, const Flow &f = {}) const {
    return rw_grid_begin(ui_, min_cell_width), arranged<rw_grid_end>(f);
  }
  /* Rows whose cells line up: ui.columns({rw::fit, rw::fill}, [&] { ... }); */
  [[nodiscard]] Scope<rw_columns_end> columns(std::span<const int> widths,
                                              const Flow &f = {}) const {
    rw_columns_begin(ui_, widths.data(), static_cast<int>(widths.size()));
    return arranged<rw_columns_end>(f);
  }
  [[nodiscard]] Scope<rw_columns_end> columns(std::initializer_list<int> widths,
                                              const Flow &f = {}) const {
    return columns(std::span(widths.begin(), widths.size()), f);
  }
  [[nodiscard]] Scope<rw_scroll_end> scroll(const Str &id, const ScrollOpts &o = {}) const {
    rw_scroll_begin_ex(ui_, id.c_str(), {o.height, o.content_width, o.follow_end});
    return Scope<rw_scroll_end>(ui_);
  }
  /* Is not built while it is out of sight, for long content. */
  [[nodiscard]] Scope<rw_lazy_end> lazy(int estimated_height) const {
    return Scope<rw_lazy_end>(ui_, rw_lazy_begin(ui_, estimated_height));
  }
  [[nodiscard]] BoxScope box(const BoxOpts &o = {}) const {
    return {ui_, rw_box_begin(ui_, {o.left, o.top, o.right, o.bottom, o.gap})};
  }
  [[nodiscard]] CardScope card() const { return rw_card_begin(ui_), CardScope(ui_, false); }
  /* The content follows whether it was clicked or not. */
  [[nodiscard]] CardScope card(const Str &id, const CardOpts &o) const {
    const rw_card_opts raw = {detail::raw(o.tone), o.clickable, o.selected, o.filled};
    return {ui_, rw_card_begin_ex(ui_, id.c_str(), raw)};
  }
  /* Header that folds what is below it. */
  [[nodiscard]] Scope<rw_tree_end> tree(const Str &label, bool open_by_default = false) const {
    return Scope<rw_tree_end>(ui_, rw_tree_begin(ui_, label.c_str(), open_by_default));
  }
  /* Unfolds and folds with a movement. */
  [[nodiscard]] Scope<rw_fold_end> fold(bool open) const {
    return Scope<rw_fold_end>(ui_, rw_fold_begin(ui_, open));
  }
  [[nodiscard]] Form form(const Str &id) const { return rw_form_begin(ui_, id.c_str()), Form(ui_); }

  /* The user can close it, which clears `open`. */
  [[nodiscard]] Scope<rw_modal_end> modal(const Str &title, bool &open) const {
    return Scope<rw_modal_end>(ui_, rw_modal_begin(ui_, title.c_str(), &open));
  }
  /* Always there, and the user cannot close it. */
  [[nodiscard]] Scope<rw_modal_end> modal(const Str &title) const {
    return Scope<rw_modal_end>(ui_, rw_modal_begin(ui_, title.c_str(), nullptr));
  }
  [[nodiscard]] Scope<rw_menu_bar_end> menu_bar() const {
    return rw_menu_bar_begin(ui_), Scope<rw_menu_bar_end>(ui_);
  }
  [[nodiscard]] Scope<rw_menu_end> menu(const Str &label) const {
    return Scope<rw_menu_end>(ui_, rw_menu_begin(ui_, label.c_str()));
  }
  [[nodiscard]] Scope<rw_submenu_end> submenu(const Str &label) const {
    return Scope<rw_submenu_end>(ui_, rw_submenu_begin(ui_, label.c_str()));
  }
  /* For the widget before it. */
  [[nodiscard]] Scope<rw_menu_end> context_menu(const Str &id) const {
    return Scope<rw_menu_end>(ui_, rw_context_menu_begin(ui_, id.c_str()));
  }
  [[nodiscard]] Scope<rw_popup_end> popup(Id id, const Rect &anchor,
                                          const PopupOpts &o = {}) const {
    const rw_popup_opts raw = {o.width, o.beside, o.max_height, o.free};
    return Scope<rw_popup_end>(ui_, rw_popup_begin_ex(ui_, id.value(), anchor, raw));
  }
  /* At any place in the window, above the rest. */
  [[nodiscard]] FloatScope floating(Id id, Point at) const {
    return {ui_, rw_float_begin(ui_, id.value(), at.x, at.y)};
  }
  /* The arrow keys go through what has Flag::option in it; `columns` side by side. */
  [[nodiscard]] OptionsScope options(Id id, int columns = 1) const {
    return {ui_, rw_options_begin(ui_, id.value(), columns)};
  }

  /* What holds for everything inside, without being a container. */
  [[nodiscard]] Scope<rw_disabled_end> disabled(bool when = true) const {
    return rw_disabled_begin(ui_, when), Scope<rw_disabled_end>(ui_);
  }
  [[nodiscard]] Scope<rw_opacity_end> opacity(float level) const {
    return rw_opacity_begin(ui_, level), Scope<rw_opacity_end>(ui_);
  }
  [[nodiscard]] Scope<rw_font_pop> font(const rw_font *f) const {
    return rw_font_push(ui_, f), Scope<rw_font_pop>(ui_);
  }
  [[nodiscard]] Scope<rw_font_pop> font(const FontStyle &s) const {
    return font(rw_font_variant(rw_get_font(ui_), s.scale, s.weight, s.italic));
  }
  [[nodiscard]] Scope<rw_clip_pop> clip(const Rect &r) const {
    return rw_clip_push(ui_, r), Scope<rw_clip_pop>(ui_);
  }
  /* Keeps the ids apart of things that can be reordered or removed. The key is a number, an enum, a
   * string or a pointer. For a loop there is each(). */
  template <class K> [[nodiscard]] Scope<rw_pop_id> scope(const K &key) const {
    return detail::push_id(ui_, key), Scope<rw_pop_id>(ui_);
  }

  /* The same with a function for the content. */
  template <std::invocable F> void row(F &&body) const { row({}, std::forward<F>(body)); }
  template <std::invocable F> void row(const Flow &f, F &&body) const {
    detail::fill_if(row(f), std::forward<F>(body));
  }
  template <std::invocable F> void col(F &&body) const { col({}, std::forward<F>(body)); }
  template <std::invocable F> void col(const Flow &f, F &&body) const {
    detail::fill_if(col(f), std::forward<F>(body));
  }
  template <std::invocable F> void wrap(F &&body) const { wrap({}, std::forward<F>(body)); }
  template <std::invocable F> void wrap(const Flow &f, F &&body) const {
    detail::fill_if(wrap(f), std::forward<F>(body));
  }
  template <std::invocable F> void grid(int min_cell_width, F &&body) const {
    detail::fill_if(grid(min_cell_width), std::forward<F>(body));
  }
  template <std::invocable F> void grid(int min_cell_width, const Flow &f, F &&body) const {
    detail::fill_if(grid(min_cell_width, f), std::forward<F>(body));
  }
  template <std::invocable F> void columns(std::initializer_list<int> widths, F &&body) const {
    detail::fill_if(columns(widths), std::forward<F>(body));
  }
  template <std::invocable F>
  void columns(std::initializer_list<int> widths, const Flow &f, F &&body) const {
    detail::fill_if(columns(widths, f), std::forward<F>(body));
  }
  template <std::invocable F> void columns(std::span<const int> widths, F &&body) const {
    detail::fill_if(columns(widths), std::forward<F>(body));
  }
  template <std::invocable F> void scroll(const Str &id, F &&body) const {
    detail::fill_if(scroll(id), std::forward<F>(body));
  }
  template <std::invocable F> void scroll(const Str &id, const ScrollOpts &o, F &&body) const {
    detail::fill_if(scroll(id, o), std::forward<F>(body));
  }
  template <std::invocable F> bool lazy(int estimated_height, F &&body) const {
    return detail::fill_if(lazy(estimated_height), std::forward<F>(body));
  }
  template <detail::Body<BoxScope> F> void box(const BoxOpts &o, F &&body) const {
    detail::fill_if(box(o), std::forward<F>(body));
  }
  template <std::invocable F> void card(F &&body) const {
    detail::fill_if(card(), std::forward<F>(body));
  }
  /* True if it was clicked. */
  template <std::invocable F> bool card(const Str &id, const CardOpts &o, F &&body) const {
    const CardScope c = card(id, o);
    std::invoke(std::forward<F>(body));
    return c.clicked;
  }
  template <std::invocable F> bool tree(const Str &label, F &&body) const {
    return detail::fill_if(tree(label), std::forward<F>(body));
  }
  template <std::invocable F> bool tree(const Str &label, bool open_by_default, F &&body) const {
    return detail::fill_if(tree(label, open_by_default), std::forward<F>(body));
  }
  template <std::invocable F> bool fold(bool open, F &&body) const {
    return detail::fill_if(fold(open), std::forward<F>(body));
  }
  template <detail::Body<Form> F> void form(const Str &id, F &&body) const {
    detail::fill_if(form(id), std::forward<F>(body));
  }
  template <std::invocable F> bool modal(const Str &title, bool &open, F &&body) const {
    return detail::fill_if(modal(title, open), std::forward<F>(body));
  }
  template <std::invocable F> void modal(const Str &title, F &&body) const {
    detail::fill_if(modal(title), std::forward<F>(body));
  }
  /* A dialog about something, which is open as long as there is something:
   *
   *   std::optional<Contact> edited;
   *   ui.modal("Edit", edited, [&](Contact &c) { ui.input("Name", c.name); });
   *
   * Closing it empties `about`. The function can do that too, as the last thing it does. */
  template <class T, std::invocable<T &> F>
  bool modal(const Str &title, std::optional<T> &about, F &&body) const {
    if (!about)
      return false;
    bool open = true;
    detail::fill_if(modal(title, open), [&] { std::invoke(std::forward<F>(body), *about); });
    if (!open)
      about.reset();
    return true;
  }
  template <std::invocable F> void menu_bar(F &&body) const {
    detail::fill_if(menu_bar(), std::forward<F>(body));
  }
  template <std::invocable F> bool menu(const Str &label, F &&body) const {
    return detail::fill_if(menu(label), std::forward<F>(body));
  }
  template <std::invocable F> bool submenu(const Str &label, F &&body) const {
    return detail::fill_if(submenu(label), std::forward<F>(body));
  }
  template <std::invocable F> bool context_menu(const Str &id, F &&body) const {
    return detail::fill_if(context_menu(id), std::forward<F>(body));
  }
  template <std::invocable F>
  bool popup(Id id, const Rect &anchor, const PopupOpts &o, F &&body) const {
    return detail::fill_if(popup(id, anchor, o), std::forward<F>(body));
  }
  template <detail::Body<FloatScope> F> void floating(Id id, Point at, F &&body) const {
    detail::fill_if(floating(id, at), std::forward<F>(body));
  }
  template <detail::Body<OptionsScope> F> void options(Id id, int columns, F &&body) const {
    detail::fill_if(options(id, columns), std::forward<F>(body));
  }
  template <std::invocable F> void disabled(bool when, F &&body) const {
    detail::fill_if(disabled(when), std::forward<F>(body));
  }
  template <std::invocable F> void opacity(float level, F &&body) const {
    detail::fill_if(opacity(level), std::forward<F>(body));
  }
  template <std::invocable F> void font(const rw_font *f, F &&body) const {
    detail::fill_if(font(f), std::forward<F>(body));
  }
  template <std::invocable F> void font(const FontStyle &s, F &&body) const {
    detail::fill_if(font(s), std::forward<F>(body));
  }
  template <std::invocable F> void clip(const Rect &r, F &&body) const {
    detail::fill_if(clip(r), std::forward<F>(body));
  }
  template <class K, std::invocable F> void scope(const K &key, F &&body) const {
    detail::fill_if(scope(key), std::forward<F>(body));
  }

  /* ---- Loops, see ranges.hpp ---- */

  /* `key` says what tells the items apart: a member, a function, or by default the item itself. */
  template <std::ranges::viewable_range R, class K = std::identity>
  [[nodiscard]] auto each(R &&items, K key = {}) const {
    return Each<std::views::all_t<R>, K>(ui_, std::views::all(std::forward<R>(items)),
                                         std::move(key));
  }
  [[nodiscard]] Rows list(int count, int row_height) const { return {ui_, count, row_height}; }
  template <std::ranges::viewable_range R>
    requires detail::Items<R>
  [[nodiscard]] auto list(R &&items, int row_height) const {
    return List<std::views::all_t<R>>(ui_, std::views::all(std::forward<R>(items)), row_height);
  }
  template <detail::Items R>
    requires std::permutable<std::ranges::iterator_t<R>>
  [[nodiscard]] Sortable<R> sortable(const Str &id, R &items) const {
    return {ui_, id, items};
  }

  /* ---- Tables ---- */

  /* One that sorts, selects and shows by itself, see table.hpp. */
  template <class T, detail::Items R>
  auto table(const Str &id, Table<T> &table, const R &items, int height = 0) const {
    return table.show(*this, id, items, height);
  }
  /* Those to be filled by hand, see ranges.hpp. */
  [[nodiscard]] TableView table(const Str &id, std::span<const Column> columns,
                                const TableOpts &o) const {
    return {ui_, id, columns, o};
  }
  [[nodiscard]] SimpleTable table(std::span<const Column> columns) const { return {ui_, columns}; }
  int table_row_height() const { return rw_table_row_h(ui_); }

  /* ---- For the next widget or container ----
   * They return the UI: ui.width(200).max_height(300).scroll("log", [&] { ... }); */

  Ui width(int w) const { return rw_width(ui_, w), *this; }
  Ui height(int h) const { return rw_height(ui_, h), *this; }
  Ui flex(int weight = 1) const { return rw_flex(ui_, weight), *this; }
  Ui min_width(int w) const { return rw_min_width(ui_, w), *this; }
  Ui max_width(int w) const { return rw_max_width(ui_, w), *this; }
  Ui min_height(int h) const { return rw_min_height(ui_, h), *this; }
  Ui max_height(int h) const { return rw_max_height(ui_, h), *this; }
  Ui span(int columns) const { return rw_span(ui_, columns), *this; }
  Ui align(Align a) const { return rw_align_self(ui_, detail::raw(a)), *this; }
  Ui anchor(Align h, Align v, int dx = 0, int dy = 0) const {
    return rw_anchor(ui_, detail::raw(h), detail::raw(v), dx, dy), *this;
  }
  Ui offset(int dx, int dy) const { return rw_offset(ui_, dx, dy), *this; }
  /* The next field is only filled in correctly if `ok`, see rw_check. */
  Ui check(bool ok, const Str &message) const {
    if (!ok) { /* the library reads the message later, when a temporary string is gone */
      const Id copy = id("##message"); /* another one each time */
      const std::size_t size = std::strlen(message.c_str()) + 1u;
      void *text = rw_state_data(ui_, copy.value(), size);
      rw_check(ui_, false, static_cast<const char *>(std::memcpy(text, message.c_str(), size)));
    }
    return *this;
  }

  /* ---- For the current container ---- */

  Ui set_gap(int gap) const { return rw_set_gap(ui_, gap), *this; }
  Ui set_align(Align a) const { return rw_set_align(ui_, detail::raw(a)), *this; }
  void space(int size) const { rw_space(ui_, size); }
  void spacer() const { rw_spacer(ui_); }
  int available_width() const { return rw_avail_width(ui_); }
  void scroll_to(int y) const { rw_scroll_to(ui_, y); }
  void scroll_to_end() const { rw_scroll_to(ui_, std::numeric_limits<int>::max()); }

  /* ---- Text and decoration ---- */

  void title(const Str &text) const { rw_title(ui_, text.c_str()); }
  void text(const Str &text) const { rw_text(ui_, text.c_str()); }
  void text(Tone tone, const Str &text) const {
    rw_text_tone(ui_, detail::raw(tone), text.c_str());
  }
  void muted(const Str &text) const { rw_text_muted(ui_, text.c_str()); }
  void line(Color color, const Str &text) const { rw_text_line(ui_, color.argb(), text.c_str()); }
  void line(const Str &text) const { line(theme().text, text); }
  void section(const Str &title, const Str &note = {}) const {
    rw_section(ui_, title.c_str(), note.or_null());
  }
  void badge(Tone tone, const Str &text) const { rw_badge(ui_, detail::raw(tone), text.c_str()); }
  void toast(Tone tone, const Str &text) const { rw_toast(ui_, detail::raw(tone), text.c_str()); }

#ifdef RW_HAS_FORMAT
  /* ui.text("{} of {} files", done, files.size()); the compiler checks that it fits. */
  template <class... A>
    requires(sizeof...(A) > 0)
  void title(Format<A...> format, A &&...args) const {
    title(formatted(format, std::forward<A>(args)...));
  }
  template <class... A>
    requires(sizeof...(A) > 0)
  void text(Format<A...> format, A &&...args) const {
    text(formatted(format, std::forward<A>(args)...));
  }
  template <class... A>
    requires(sizeof...(A) > 0)
  void text(Tone tone, Format<A...> format, A &&...args) const {
    text(tone, formatted(format, std::forward<A>(args)...));
  }
  template <class... A>
    requires(sizeof...(A) > 0)
  void muted(Format<A...> format, A &&...args) const {
    muted(formatted(format, std::forward<A>(args)...));
  }
  template <class... A>
    requires(sizeof...(A) > 0)
  void badge(Tone tone, Format<A...> format, A &&...args) const {
    badge(tone, formatted(format, std::forward<A>(args)...));
  }
  template <class... A>
    requires(sizeof...(A) > 0)
  void toast(Tone tone, Format<A...> format, A &&...args) const {
    toast(tone, formatted(format, std::forward<A>(args)...));
  }
#endif

  /* Which part was clicked, if it is a link:
   *   if (ui.rich_text({"See the ", rw::link("manual")}) == 1u) ...  */
  std::optional<std::size_t> rich_text(std::span<const Span> parts) const {
    const detail::Spans s(parts);
    const int clicked = rw_rich_text(ui_, s.text.c_str(), s.looks.data(), s.count());
    return clicked >= 0 ? std::optional(static_cast<std::size_t>(clicked)) : std::nullopt;
  }
  std::optional<std::size_t> rich_text(std::initializer_list<Span> parts) const {
    return rich_text(std::span(parts.begin(), parts.size()));
  }

  void dot(Tone tone) const { rw_dot(ui_, detail::raw(tone)); }
  void separator() const { rw_separator(ui_); }
  void icon(const Icon &i, Color color) const { rw_icon_view(ui_, &i, color.argb()); }
  void icon(const Icon &i) const { icon(i, theme().text); }
  void image(const Image &i, int zoom = 1) const { rw_image_view(ui_, &i, zoom); }
  void progress(float fraction) const { rw_progress(ui_, fraction); }
  void spinner() const { rw_spinner(ui_); }

  /* ---- Buttons and choices ---- */

  Response button(const Str &label, Tone tone = Tone::neutral) const {
    return {ui_, tone == Tone::neutral ? rw_button(ui_, label.c_str())
                                       : rw_button_tone(ui_, detail::raw(tone), label.c_str())};
  }
  Response icon_button(const Str &id, const Icon &i) const {
    return {ui_, rw_icon_button(ui_, id.c_str(), &i)};
  }
  Response item(const Str &title, const ItemOpts &o = {}) const {
    return {ui_, rw_item(ui_, title.c_str(), o.detail.or_null(), detail::raw(o.tone), o.selected)};
  }
  Response menu_item(const Str &label, const MenuItemOpts &o = {}) const {
    const std::string keys = o.shortcut ? o.shortcut.label() : std::string();
    return {ui_, rw_menu_item_ex(
                     ui_, label.c_str(),
                     {keys.empty() ? nullptr : keys.c_str(), o.icon, o.checked, o.disabled})};
  }
  bool collapsible(const Str &label, bool open_by_default = false) const {
    return rw_collapsible(ui_, label.c_str(), open_by_default);
  }

  Response checkbox(const Str &label, bool &value) const {
    return {ui_, rw_checkbox(ui_, label.c_str(), &value)};
  }
  Response toggle(const Str &label, bool &value) const { /* rw_switch */
    return {ui_, rw_switch(ui_, label.c_str(), &value)};
  }
  /* Sets `value` to `option`, which can be of any type: ui.radio("Large", size, Size::large); */
  template <class T>
    requires std::equality_comparable<T> && std::copyable<T>
  Response radio(const Str &label, T &value, const std::type_identity_t<T> &option) const {
    int chosen = value == option;
    const bool changed = rw_radio(ui_, label.c_str(), &chosen, 1);
    if (changed)
      value = option;
    return {ui_, changed};
  }
  /* An index is any integer, or an enum that counts from 0. If it is a std::optional of those,
   * nothing has to be chosen at first. */
  template <Index T> Response tabs(const Labels &labels, T &active) const {
    return {ui_, detail::lend_index(active, [&](int *i) {
              return rw_tabs(ui_, labels.data(), labels.size(), i);
            })};
  }
  template <Index T> Response select(const Str &label, const Labels &items, T &index) const {
    return {ui_, detail::lend_index(index, [&](int *i) {
              return rw_select(ui_, label.c_str(), items.data(), items.size(), i);
            })};
  }
  /* The same, but the user can type to find something. */
  template <Index T> Response combo(const Str &label, const Labels &items, T &index) const {
    return {ui_, detail::lend_index(index, [&](int *i) {
              return rw_combo(ui_, label.c_str(), items.data(), items.size(), i);
            })};
  }
  template <Index T> Response pagination(const Str &id, T &page, int pages) const {
    return {ui_, detail::lend_index(
                     page, [&](int *i) { return rw_pagination(ui_, id.c_str(), i, pages); })};
  }

  /* ---- Values ---- */

  template <Number T>
  Response slider(const Str &label, T &value, std::type_identity_t<T> min,
                  std::type_identity_t<T> max) const {
    if constexpr (std::integral<T>)
      return {ui_, detail::lend<int>(value, [&](int *v) {
                return rw_slider_int(ui_, label.c_str(), v, static_cast<int>(min),
                                     static_cast<int>(max));
              })};
    else
      return {ui_, detail::lend<float>(value, [&](float *v) {
                return rw_slider(ui_, label.c_str(), v, static_cast<float>(min),
                                 static_cast<float>(max));
              })};
  }
  template <std::integral T>
  Response stepper(const Str &label, T &value, std::type_identity_t<T> min,
                   std::type_identity_t<T> max, int step = 1) const {
    return {ui_, detail::lend<int>(value, [&](int *v) {
              return rw_stepper(ui_, label.c_str(), v, static_cast<int>(min), static_cast<int>(max),
                                step);
            })};
  }
  /* A number that can be typed. It never becomes one that its type cannot hold. */
  template <Number T> Response number(const Str &label, T &value, const NumberOpts &o = {}) const {
    using Limits = std::numeric_limits<T>;
    constexpr double exact = 1e15; /* a double has no place for every larger whole number */
    rw_number_opts raw = {o.min, o.max, o.step, o.decimals, o.unit.or_null()};
    if constexpr (std::integral<T>) {
      raw.min = std::max({raw.min, static_cast<double>(Limits::lowest()), -exact});
      raw.max = std::min({raw.max, static_cast<double>(Limits::max()), exact});
    }
    if (raw.decimals < 0)
      raw.decimals = std::integral<T> ? 0 : 2;
    return {ui_, detail::lend<double>(
                     value, [&](double *v) { return rw_number(ui_, label.c_str(), v, raw); })};
  }

  /* A date that is not ok() means none. */
  Response date_input(const Str &label, Date &date, const DateOpts &o = {}) const {
    return {ui_, lend_date(date, [&](rw_date *d) {
              return rw_date_input(ui_, label.c_str(), d, raw(o));
            })};
  }
  Response date_input(const Str &label, std::optional<Date> &date, const DateOpts &o = {}) const {
    Date d = date.value_or(Date{});
    const Response r = date_input(label, d, o);
    if (r)
      date = d.ok() ? std::optional(d) : std::nullopt;
    return r;
  }
  Response calendar(const Str &id, Date &date, const DateOpts &o = {}) const {
    return {ui_,
            lend_date(date, [&](rw_date *d) { return rw_calendar(ui_, id.c_str(), d, raw(o)); })};
  }

  Response color_input(const Str &label, Color &color, bool opacity = false) const {
    return {ui_, lend_color(color, [&](rw_color *c) {
              return rw_color_input(ui_, label.c_str(), c, opacity);
            })};
  }
  Response color_picker(const Str &id, Color &color, bool opacity = false) const {
    return {ui_, lend_color(color, [&](rw_color *c) {
              return rw_color_picker(ui_, id.c_str(), c, opacity);
            })};
  }
  /* Line between two panes that can be dragged, see rw_splitter. */
  Response splitter(const Str &id, int &size, int min, int max) const {
    return {ui_, rw_splitter(ui_, id.c_str(), &size, min, max)};
  }

  /* ---- Text fields ---- */

  /* The string grows as needed. At most 1 MB can be pasted at once. */
  Response input(const Str &label, std::string &text, const InputOpts &o = {}) const {
    const rw_input_opts raw = {o.placeholder.or_null(), o.lines, o.password, o.read_only};
    return edit(label, text, o.max_size, 0u, [&](char *buf, std::size_t size) {
      return rw_input_ex(ui_, label.c_str(), buf, size, raw);
    });
  }
  /* An array of characters works as well, and is a limit. */
  template <std::size_t N>
  Response input(const Str &label, char (&text)[N], const InputOpts &o = {}) const {
    return {ui_, rw_input_ex(ui_, label.c_str(), text, N,
                             {o.placeholder.or_null(), o.lines, o.password, o.read_only})};
  }
  /* Suggests items that contain what has been typed; any other text is fine as well. */
  Response input_suggest(const Str &label, std::string &text, const Labels &items) const {
    std::size_t longest = 0u;
    for (int i = 0; i < items.size(); ++i)
      longest = std::max(longest, std::strlen(items.data()[i]));
    return edit(label, text, 0u, longest, [&](char *buf, std::size_t size) {
      return rw_input_suggest(ui_, label.c_str(), buf, size, items.data(), items.size());
    });
  }

  /* ---- About what came last ---- */

  /* For widgets that are written in C, or in a function of your own that does not return this. */
  Response last() const { return {ui_, false}; }
  /* The last widget or container in this one, or at its beginning this one. */
  Rect item_rect() const { return rw_item_rect(ui_); }
  /* What the user can click of the last widget. */
  Rect last_rect() const { return rw_last_rect(ui_); }
  Id last_id() const { return Id(rw_last_id(ui_)); }

  /* ---- Keyboard ---- */

  /* if (ui.shortcut(rw::ctrl + 'S')) save(); */
  bool shortcut(Shortcut s) const { return rw_shortcut(ui_, s.mods().bits(), s.key()); }
  bool back_pressed() const { return rw_back_pressed(ui_); }
  bool key_held(Shortcut key) const { return rw_key_held(ui_, key.key()); }
  bool key_released(Shortcut key) const { return rw_key_released(ui_, key.key()); }
  Mods mods() const { return Mods(rw_mods(ui_)); }
  void focus(Id id) const { rw_focus(ui_, id.value()); } /* Id() takes the focus away */
  void focus_next() const { rw_focus_next(ui_); }

  /* ---- Services ---- */

  bool copy(const Str &text) const { return rw_copy(ui_, text.c_str()); }
  std::string paste() const { return rw_paste(ui_); }
  void quit() const { rw_quit(ui_); } /* closes this window */

  const Theme &theme() const { return *rw_get_theme(ui_); }
  const Swatch &swatch(Tone tone) const { return theme().tone[detail::raw(tone)]; }
  void set_theme(const Theme &t) const { rw_set_theme(ui_, &t); }
  /* They have to exist for as long as they are used. */
  void set_font(const Font &f) const { rw_set_font(ui_, f.get()); }
  void set_font(Font &&) const = delete;
  const rw_font *current_font() const { return rw_get_font(ui_); }
  void zoom_by(int steps) const { rw_zoom_by(ui_, steps); }
  void zoom_reset() const { rw_zoom_reset(ui_); }

  Milliseconds time() const { return Milliseconds(rw_time_ms(ui_)); }
  void wake_after(Milliseconds delay) const { rw_wake_after(ui_, detail::ms(delay)); }
  Waker waker() const { return Waker(ui_); }

  /* ---- Animation, see motion.h ---- */

  float animate(Id id, float target, Milliseconds duration = Milliseconds(200)) const {
    return rw_animate(ui_, id.value(), target, detail::ms(duration));
  }
  Color animate(Id id, Color target, Milliseconds duration = Milliseconds(200)) const {
    return rw_animate_color(ui_, id.value(), target.argb(), detail::ms(duration));
  }
  /* Starts somewhere else, which makes things appear. */
  float animate(Id id, float from, float target, const Motion &m) const {
    return rw_animate_ex(ui_, id.value(), from, target,
                         {detail::ms(m.duration), detail::ms(m.delay), detail::raw(m.curve)});
  }
  float spring(Id id, float target, Milliseconds duration, float bounce = 0.0f) const {
    return rw_spring(ui_, id.value(), target, detail::ms(duration), bounce);
  }
  float hover_fade() const { return rw_hover_fade(ui_); }
  void next_frame() const { rw_next_frame(ui_); }
  Milliseconds frame_time() const { return Milliseconds(rw_frame_ms(ui_)); }
  void set_motion(bool on) const { rw_set_motion(ui_, on); }
  bool motion() const { return rw_get_motion(ui_); }

  /* ---- Dragging ---- */

  /* For a container, at its beginning or right after it; widgets have Response::drag. True while it
   * is being dragged. */
  template <detail::Plain T> bool drag_source(const T &data) const {
    return rw_drag_source(ui_, detail::type_name<T>(), &data, sizeof(data));
  }
  template <detail::Plain T> Drop<T> drop_target() const {
    return typed<T>(rw_drop_target(ui_, detail::type_name<T>()));
  }
  template <detail::Plain T> Drop<T> drop_anywhere() const {
    return typed<T>(rw_drop_anywhere(ui_, detail::type_name<T>()));
  }
  FileDrop drop_files() const { return {rw_drop_target(ui_, RW_DRAG_FILES)}; }
  TextDrop drop_text() const {
    const rw_drop d = rw_drop_target(ui_, RW_DRAG_TEXT);
    return {d.over, d.dropped,
            d.dropped && d.data ? std::string_view(static_cast<const char *>(d.data), d.size)
                                : std::string_view()};
  }
  /* What is being dragged, or NULL. */
  template <detail::Plain T> const T *dragged() const {
    return static_cast<const T *>(rw_dragged(ui_, detail::type_name<T>()));
  }
  /* What is shown at the pointer meanwhile:
   *   ui.show_dragged<TaskDrag>([&](const TaskDrag &d) { ui.badge(Tone::accent, name(d.id)); }); */
  template <detail::Plain T, std::invocable<const T &> F> void show_dragged(F &&body) const {
    if (const void *data = rw_dragged_begin(ui_, detail::type_name<T>())) {
      const Scope<detail::pop_dragged> end(ui_);
      std::invoke(std::forward<F>(body), *static_cast<const T *>(data));
    }
  }

  /* ---- Windows and files ---- */

  void set_title(const Str &title) const { rw_set_title(ui_, title.c_str()); }
  void set_icon(const Image *icon) const { rw_set_icon(ui_, icon); }
  void set_fullscreen(bool on) const { rw_set_fullscreen(ui_, on); }
  bool fullscreen() const { return rw_is_fullscreen(ui_); }
  /* A window whose view asks this only closes with quit(). */
  bool close_requested() const { return rw_close_requested(ui_); }

  /* Another window, for as long as this is called with `open`. Its view runs later, so it has to be
   * something that stays, and not a lambda written here, which does not compile:
   *
   *   struct Inspector { void operator()(rw::Ui ui); } inspector;
   *   ui.window("inspector", inspecting, {.title = "Inspector"}, inspector);
   *
   * or a function of an object that stays:
   *
   *   ui.window<&Note::view>("note", note.open, {.title = note.name}, note);  */
  template <View V> void window(const Str &id, bool &open, const WindowOpts &o, V &view) const {
    open_window(id, open, o, &detail::call_view<V>, address(view));
  }
  template <auto Method, class T>
    requires std::invocable<decltype(Method), T &, Ui>
  void window(const Str &id, bool &open, const WindowOpts &o, T &object) const {
    open_window(id, open, o, &detail::call_method<Method, T>, address(object));
  }

  /* Opens a dialog of the system. The answer comes later:
   *   if (ui.button("Open...")) ui.file_dialog("open", {.types = {{"Text", "txt md"}}});
   *   for (const auto &path : ui.chosen_files("open")) load(path);
   * False if there are no such dialogs, or one is open already. */
  bool file_dialog(const Str &id, const FileOpts &o = {}) const {
    const std::string folder = detail::from_path(o.folder);
    std::string types;
    for (const FileType &t : o.types)
      types += (types.empty() ? "" : "|") + t.name + "|" + t.extensions;
    return rw_file_dialog(ui_, id.c_str(),
                          {detail::raw(o.mode), o.title.or_null(),
                           folder.empty() ? nullptr : folder.c_str(), o.name.or_null(),
                           types.empty() ? nullptr : types.c_str()});
  }
  [[nodiscard]] ChosenFiles chosen_files(const Str &id) const { return {ui_, id}; }

  /* ---- Components of your own, see component.h ----
   *
   *   bool star(rw::Ui ui, rw::Str label, bool &on) {
   *     auto id = ui.id(label);
   *     auto r = ui.layout(24, 24);
   *     auto it = ui.interact(id, r, rw::Flag::focusable);
   *     if (it.clicked)
   *       on = !on;
   *     ui.draw().panel(r, 4, on ? 0xffc800_rgb : 0x3c3c46_rgb);
   *     return it.clicked;
   *   }  */

  /* Ask once and keep it: the second time, the same label means a second component. */
  Id id(const Str &label) const { return Id(rw_make_id(ui_, label.c_str())); }
  /* Is kept from one run of the view to the next, until the component has been gone for a while. It
   * begins as T() or as `initial`. Nobody is told when it is forgotten, so it cannot be something
   * that has to be destroyed, like a string. */
  template <detail::Plain T>
    requires std::default_initializable<T>
  T &state(Id id, const T &initial = T()) const {
    static_assert(alignof(T) <= alignof(std::max_align_t));
    struct Slot {
      bool made;
      T value;
    };
    auto *slot = static_cast<Slot *>(
        rw_state_data(ui_, (id / detail::type_name<T>()).value(), sizeof(Slot)));
    if (!slot->made)
      std::construct_at(slot, true, initial);
    return slot->value;
  }
  template <detail::Plain T>
    requires std::default_initializable<T>
  T &state(const Str &label, const T &initial = T()) const {
    return state<T>(id(label), initial);
  }

  Rect layout(int w, int h) const { return rw_layout(ui_, w, h); }
  int layout_width(int w = fill) const { return rw_layout_width(ui_, w); }
  Rect sticky(int height) const { return rw_sticky(ui_, height); }
  bool in_row() const { return rw_in_row(ui_); }
  bool after_flex() const { return rw_after_flex(ui_); }
  bool visible(const Rect &r) const { return rw_visible(ui_, r); }
  int scale() const { return rw_get_scale(ui_); }
  int text_height() const { return rw_get_text_h(ui_); }
  int line_height() const { return rw_get_line_h(ui_); }
  int control_height() const { return rw_get_control_h(ui_); }
  /* Wrapped to `max_width` unless that is 0. */
  Size measure(std::string_view text, int max_width = 0) const {
    return rw_measure_text(ui_, text.data(), text.size(), max_width);
  }
  /* `width` 0 = lines end only where the text says so, RW_ONE_LINE = never. */
  TextLayout layout_text(Id id, std::string_view text, int width = 0) const {
    return TextLayout(
        rw_layout_text(ui_, id.value(), text.data(), text.size(), {width, nullptr, 0}));
  }
  TextLayout layout_text(Id id, std::span<const Span> parts, int width = 0) const {
    const detail::Spans s(parts);
    return TextLayout(rw_layout_text(ui_, id.value(), s.text.data(), s.text.size(),
                                     {width, s.looks.data(), s.count()}));
  }

  Interaction interact(Id id, const Rect &r, Flag flags = Flag::none) const {
    return rw_interact(ui_, id.value(), r, detail::raw(flags));
  }
  std::optional<int> marked_option(Id id) const {
    const int i = rw_options_marked(ui_, id.value());
    return i >= 0 ? std::optional(i) : std::nullopt;
  }
  void mark_option(Id id, int index) const { rw_options_mark(ui_, id.value(), index); }
  bool has_focus(Id id) const { return rw_has_focus(ui_, id.value()); }
  std::optional<Milliseconds> hover_time() const {
    const int ms = rw_hover_ms(ui_);
    return ms >= 0 ? std::optional(Milliseconds(ms)) : std::nullopt;
  }
  bool take_key(Shortcut s) const { return rw_take_key(ui_, s.mods().bits(), s.key()); }
  std::string_view take_text() const { return rw_take_text(ui_); }
  /* while (auto key = ui.take_any_key()) send(key); */
  Shortcut take_any_key() const {
    unsigned mods = 0u;
    const int key = rw_take_any_key(ui_, &mods);
    return Mods(mods) + Shortcut(static_cast<Key>(key));
  }
  Shortcut take_released_key() const {
    return Shortcut(static_cast<Key>(rw_take_released_key(ui_)));
  }
  Point mouse() const {
    Point p;
    rw_mouse_pos(ui_, &p.x, &p.y);
    return p;
  }
  void reveal(const Rect &r) const { rw_reveal(ui_, r); }
  void again() const { rw_again(ui_); }
  void set_cursor(Cursor c) const { rw_set_cursor(ui_, detail::raw(c)); }
  /* What is wrong with a field and should be shown now, or NULL. */
  const char *take_error(Id field) const { return rw_take_error(ui_, field.value()); }

  void open_popup(Id id) const { rw_popup_open(ui_, id.value()); }
  void close_popup() const { rw_popup_close(ui_); }
  void close_popup(Id id) const { rw_popup_close_id(ui_, id.value()); }
  bool popup_is_open(Id id) const { return rw_popup_is_open(ui_, id.value()); }

  Draw draw() const noexcept { return Draw(ui_); }
  float current_opacity() const { return rw_get_opacity(ui_); }

  /* Input methods, for components that edit text themselves. */
  struct Composition {
    std::string_view text;
    std::optional<int> cursor;
  };
  Composition composition() const {
    int cursor = -1;
    const char *text = rw_get_composition(ui_, &cursor);
    return {text, cursor >= 0 ? std::optional(cursor) : std::nullopt};
  }
  void set_caret(const Rect &caret) const { rw_set_caret(ui_, caret); }
  void set_surrounding(std::string_view text, int caret, int anchor) const {
    rw_set_surrounding(ui_, text.data(), text.size(), caret, anchor);
  }

  /* Pictures from elsewhere, as widgets. */
  Interaction show(const Str &id, const Surface &s, int w, int h, Flag flags = Flag::none) const {
    return rw_surface_show(ui_, id.c_str(), s.get(), w, h, detail::raw(flags));
  }
  Interaction show(const Str &id, Gl &gl, int w, int h, Flag flags = Flag::none) const {
    return rw_gl_show(ui_, id.c_str(), gl.get(), w, h, detail::raw(flags));
  }

private:
#ifdef RW_HAS_FORMAT
  template <class... A> static std::string formatted(Format<A...> format, A &&...args) {
    return detail::format_library::format(format, std::forward<A>(args)...);
  }
#endif

  template <auto End> Scope<End> arranged(const Flow &f) const {
    if (f.gap >= 0)
      rw_set_gap(ui_, f.gap);
    if (f.align != Align::automatic)
      rw_set_align(ui_, detail::raw(f.align));
    return Scope<End>(ui_);
  }

  template <class T> static Drop<T> typed(const rw_drop &d) noexcept {
    const bool fits = d.data && d.size == sizeof(T);
    return {d.over, d.dropped, d.rect, d.dragged, fits ? static_cast<const T *>(d.data) : nullptr};
  }

  template <class T> static void *address(T &object) noexcept {
    if constexpr (std::is_function_v<T>)
      return reinterpret_cast<void *>(&object);
    else
      return const_cast<void *>(static_cast<const volatile void *>(std::addressof(object)));
  }
  void open_window(const Str &id, bool &open, const WindowOpts &o, rw_view_fn view,
                   void *user) const {
    rw_window(ui_, id.c_str(), &open,
              {o.title.or_null(), o.width, o.height, o.min_width, o.min_height, o.modal, o.icon,
               view, user});
  }

  static rw_date raw(const Date &d) noexcept {
    return {static_cast<int>(d.year()), static_cast<int>(static_cast<unsigned>(d.month())),
            static_cast<int>(static_cast<unsigned>(d.day()))};
  }
  static rw_date_opts raw(const DateOpts &o) noexcept {
    return {raw(o.min), raw(o.max), static_cast<int>(o.first.iso_encoding()) - 1,
            o.weekdays ? o.weekdays->data() : nullptr, o.months ? o.months->data() : nullptr};
  }
  template <class F> static bool lend_color(Color &color, F &&f) {
    rw_color c = color.argb();
    const bool changed = std::forward<F>(f)(&c);
    if (changed)
      color = c;
    return changed;
  }
  template <class F> static bool lend_date(Date &date, F &&f) {
    rw_date d = date.ok() ? raw(date) : rw_date{0, 0, 0};
    if (!std::forward<F>(f)(&d))
      return false;
    date = std::chrono::year(d.year) / static_cast<int>(d.month) / d.day;
    return true;
  }

  /* Lets a field edit a string in place. Only the one that has the focus needs room, and only as
   * much as an event can bring: typed text comes in small pieces, while Ctrl is needed to paste, or
   * to undo. */
  template <class F>
  Response edit(const Str &label, std::string &text, std::size_t max, std::size_t at_least,
                F &&field) const {
    constexpr std::size_t typed = 64u, pasted = std::size_t(1) << 20;
    const char *stable = std::strstr(label.c_str(), "###");
    rw_push_id(ui_, stable ? stable : label.c_str());
    int *focus = rw_state(ui_, rw_make_id(ui_, "##string")); /* id of the field, once it is known */
    rw_pop_id(ui_);

    const bool focused = rw_has_focus(ui_, static_cast<rw_id>(focus[0]));
    const bool much = focused && mods().has(ctrl);
    const std::size_t before = text.size();
    std::size_t size = std::max(before, at_least) + (much ? pasted : focused ? typed : 0u);
    if (max > 0u)
      size = std::max(std::min(size, max), before);

    bool changed;
    if (much) { /* the string itself does not have to become that large */
      std::string copy;
      copy.reserve(size);
      copy = text;
      copy.resize(size);
      changed = field(copy.data(), size + 1u);
      if (changed)
        text.assign(copy.c_str());
    } else {
      text.resize(size);
      changed = field(text.data(), size + 1u);
      text.resize(changed ? std::strlen(text.c_str()) : before);
    }
    focus[0] = static_cast<int>(rw_last_id(ui_));
    return {ui_, changed};
  }

  rw_ui *ui_;
};

namespace detail {
template <class V> void call_view(rw_ui *ui, void *user) {
  guard(ui, [&] {
    if constexpr (std::is_function_v<V>)
      reinterpret_cast<V *>(user)(Ui(ui));
    else
      std::invoke(*static_cast<V *>(user), Ui(ui));
  });
}
template <auto Method, class T> void call_method(rw_ui *ui, void *user) {
  guard(ui, [&] { std::invoke(Method, *static_cast<T *>(user), Ui(ui)); });
}
} // namespace detail

} // namespace rw

#endif /* RAZORWINGS_UI_HPP */
