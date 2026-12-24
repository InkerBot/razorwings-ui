/* RazorWings-UI for C++20: strings, colors, keys, and the other small types that the rest is made
 * of. Start with razorwings.hpp. */
#ifndef RAZORWINGS_TYPES_HPP
#define RAZORWINGS_TYPES_HPP

#include <razorwings/razorwings.h>

#include <algorithm>
#include <chrono>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>
#include <version>

/* Functions that take a format string are there if the standard library has std::format: on Apple
 * systems only from macOS 13.3 and iOS 16.3 on. Define RW_USE_FMT to use {fmt} instead. */
#ifdef __APPLE__
#include <Availability.h>
#endif
#if defined(RW_USE_FMT)
#include <fmt/format.h>
#define RW_HAS_FORMAT 1
namespace rw::detail {
namespace format_library = ::fmt;
}
#elif defined(__cpp_lib_format) ||                                                                 \
    (defined(_LIBCPP_VERSION) && _LIBCPP_VERSION >= 170000 &&                                      \
     (!defined(__APPLE__) ||                                                                       \
      (defined(__MAC_OS_X_VERSION_MIN_REQUIRED) && __MAC_OS_X_VERSION_MIN_REQUIRED >= 130300) ||   \
      (defined(__IPHONE_OS_VERSION_MIN_REQUIRED) && __IPHONE_OS_VERSION_MIN_REQUIRED >= 160300)))
#include <format>
#define RW_HAS_FORMAT 1
namespace rw::detail {
namespace format_library = ::std;
}
#endif

namespace rw {

/* ---- Text ------------------------------------------------------------------------------------ */

/* What functions take for text: any kind of string. The library wants a 0 at the end, so only a
 * std::string_view has to be copied. This is for parameters, it does not keep a string alive. */
class Str {
public:
  Str() noexcept = default;
  Str(const char *s) noexcept : text_(s ? s : "") {}
  Str(const char8_t *s) noexcept : Str(reinterpret_cast<const char *>(s)) {}
  Str(std::string_view s) : copy_(s), text_(nullptr) {}
  template <class S>
    requires std::convertible_to<const S &, std::string_view> && requires(const S &s) {
      { s.c_str() } -> std::same_as<const char *>;
    }
  Str(const S &s) noexcept : text_(s.c_str()) {}

  const char *c_str() const noexcept { return text_ ? text_ : copy_.c_str(); }
  bool empty() const noexcept { return *c_str() == '\0'; }
  /* For what can be left out. */
  const char *or_null() const noexcept { return empty() ? nullptr : c_str(); }
  operator std::string_view() const noexcept { return c_str(); }

private:
  std::string copy_;
  const char *text_ = "";
};

#ifdef RW_HAS_FORMAT
template <class... A> using Format = detail::format_library::format_string<A...>;
#endif

/* Several of them, for tabs and the like: {"One", "Two"}, or any range of strings. For what is
 * inside of other things, see labels(). */
class Labels {
public:
  Labels(std::initializer_list<const char *> items) : at_(items) {}

  template <std::ranges::input_range R, class P = std::identity>
    requires(!std::same_as<std::remove_cvref_t<R>, Labels>) &&
            std::convertible_to<std::indirect_result_t<P &, std::ranges::iterator_t<R>>,
                                std::string_view>
  Labels(R &&items, P part = {}) {
    using Item = std::indirect_result_t<P &, std::ranges::iterator_t<R>>;
    if constexpr (std::is_pointer_v<std::remove_cvref_t<Item>>) {
      for (auto &&item : items)
        at_.push_back(std::invoke(part, item));
    } else if constexpr (std::is_lvalue_reference_v<Item> && requires(Item s) { s.c_str(); }) {
      for (auto &&item : items)
        at_.push_back(std::invoke(part, item).c_str());
    } else {
      for (auto &&item : items)
        copies_.emplace_back(std::string_view(std::invoke(part, item)));
      for (const std::string &copy : copies_) /* now they stay where they are */
        at_.push_back(copy.c_str());
    }
  }

  Labels(const Labels &) = delete;
  Labels &operator=(const Labels &) = delete;

  const char *const *data() const noexcept { return at_.data(); }
  int size() const noexcept { return static_cast<int>(at_.size()); }

private:
  std::vector<std::string> copies_;
  std::vector<const char *> at_;
};

/* ui.select("Owner", rw::labels(users, &User::name), owner); */
template <std::ranges::input_range R, class P> Labels labels(R &&items, P part) {
  return Labels(std::forward<R>(items), std::move(part));
}

/* ---- Identity -------------------------------------------------------------------------------- */

/* Of a widget, or of a value that is kept for it. Parts of one get theirs with `id / "part"`. */
class Id {
public:
  constexpr Id() noexcept = default; /* none */
  constexpr explicit Id(rw_id value) noexcept : value_(value) {}
  constexpr rw_id value() const noexcept { return value_; }
  constexpr explicit operator bool() const noexcept { return value_ != 0u; }
  friend constexpr bool operator==(Id, Id) noexcept = default;
  friend Id operator/(Id parent, const Str &name) {
    return Id(rw_child_id(parent.value_, name.c_str()));
  }

private:
  rw_id value_ = 0u;
};

/* ---- Colors ---------------------------------------------------------------------------------- */

/* Any rw_color, 0xAARRGGBB, is one, such as those of the theme. The other way is argb(); if that
 * went by itself as well, `on ? 0xffc800_rgb : theme.border` would not know what to become. */
class Color {
public:
  constexpr Color() noexcept = default; /* transparent */
  constexpr Color(rw_color argb) noexcept : argb_(argb) {}
  constexpr Color(int r, int g, int b, int a = 255) noexcept
      : argb_(static_cast<rw_color>(a) << 24 | static_cast<rw_color>(r) << 16 |
              static_cast<rw_color>(g) << 8 | static_cast<rw_color>(b)) {}
  constexpr rw_color argb() const noexcept { return argb_; }
  friend constexpr bool operator==(Color, Color) noexcept = default;

  constexpr int red() const noexcept { return static_cast<int>(argb_ >> 16 & 255u); }
  constexpr int green() const noexcept { return static_cast<int>(argb_ >> 8 & 255u); }
  constexpr int blue() const noexcept { return static_cast<int>(argb_ & 255u); }
  constexpr int alpha() const noexcept { return static_cast<int>(argb_ >> 24); }
  /* The same color with another opacity, 0 to 255. */
  constexpr Color fade(int alpha) const noexcept {
    return Color((argb_ & 0xffffffu) | static_cast<rw_color>(alpha) << 24);
  }
  /* 0 = this one, 1 = the other. */
  Color mix(Color other, float t) const noexcept { return rw_mix(argb_, other.argb_, t); }

private:
  rw_color argb_ = 0u;
};

namespace detail {
/* Not defined and not constexpr: what calls one of these at compile time does not compile, and the
 * message has its name in it. Unlike throw, this works without exceptions as well. */
void a_color_has_the_form_0xRRGGBB();
void a_color_has_the_form_0xAARRGGBB();
void an_icon_has_at_most_16_by_16_pixels();
void all_lines_of_an_icon_have_the_same_length();
void an_icon_consists_of_hashes_and_dots();
} // namespace detail

inline namespace literals {
/* 0xffc800_rgb. More digits than that do not compile. */
consteval Color operator""_rgb(unsigned long long value) {
  if (value > 0xffffffu)
    detail::a_color_has_the_form_0xRRGGBB();
  return Color(static_cast<rw_color>(value) | 0xff000000u);
}
/* 0x80ffc800_argb */
consteval Color operator""_argb(unsigned long long value) {
  if (value > 0xffffffffu)
    detail::a_color_has_the_form_0xAARRGGBB();
  return Color(static_cast<rw_color>(value));
}
} // namespace literals

/* ---- Places ---------------------------------------------------------------------------------- */

struct Point {
  int x = 0, y = 0;
  friend constexpr bool operator==(Point, Point) noexcept = default;
};
using PointF = rw_point; /* for paths */
using Size = rw_size;

struct Rect : rw_rect {
  constexpr Rect() noexcept : rw_rect{0, 0, 0, 0} {}
  constexpr Rect(rw_rect r) noexcept : rw_rect(r) {}
  constexpr Rect(int left, int top, int width, int height) noexcept
      : rw_rect{left, top, width, height} {}

  constexpr int right() const noexcept { return x + w; }
  constexpr int bottom() const noexcept { return y + h; }
  constexpr bool empty() const noexcept { return w <= 0 || h <= 0; }
  constexpr Point center() const noexcept { return {x + w / 2, y + h / 2}; }
  constexpr bool contains(Point p) const noexcept {
    return p.x >= x && p.y >= y && p.x < right() && p.y < bottom();
  }
  constexpr Rect moved(int dx, int dy) const noexcept { return {x + dx, y + dy, w, h}; }
  Rect inset(int dx, int dy) const noexcept { return rw_inset(*this, dx, dy); }
  Rect inset(int d) const noexcept { return rw_inset(*this, d, d); }

  /* What both have in common. */
  friend Rect operator&(const Rect &a, const Rect &b) noexcept { return rw_intersect(a, b); }
  friend constexpr bool operator==(const Rect &a, const Rect &b) noexcept {
    return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h;
  }
};

/* Special widths, see ui.h. */
inline constexpr int fill = RW_FILL;
inline constexpr int fit = RW_FIT;
constexpr int share(int weight) noexcept { return RW_SHARE(weight); }

/* ---- Names ----------------------------------------------------------------------------------- */

enum class Tone {
  neutral = RW_TONE_NEUTRAL,
  accent = RW_TONE_ACCENT,
  success = RW_TONE_SUCCESS,
  warning = RW_TONE_WARNING,
  danger = RW_TONE_DANGER,
  special = RW_TONE_SPECIAL
};

enum class Align {
  automatic = RW_ALIGN_AUTO,
  start = RW_ALIGN_START,
  center = RW_ALIGN_CENTER,
  end = RW_ALIGN_END,
  stretch = RW_ALIGN_STRETCH
};

enum class Curve {
  ease_out = RW_EASE_OUT,
  ease_in_out = RW_EASE_IN_OUT,
  ease_in = RW_EASE_IN,
  ease_out_back = RW_EASE_OUT_BACK,
  linear = RW_LINEAR
};

enum class Cursor {
  arrow = RW_CURSOR_ARROW,
  hand = RW_CURSOR_HAND,
  text = RW_CURSOR_TEXT,
  resize_h = RW_CURSOR_RESIZE_H,
  resize_v = RW_CURSOR_RESIZE_V,
  grab = RW_CURSOR_GRAB,
  grabbing = RW_CURSOR_GRABBING,
  forbidden = RW_CURSOR_FORBIDDEN
};

enum class MouseButton {
  left = RW_BUTTON_LEFT,
  right = RW_BUTTON_RIGHT,
  middle = RW_BUTTON_MIDDLE
};

enum class PixelFormat { bgrx = RW_PIXEL_BGRX, rgba = RW_PIXEL_RGBA };

enum class FileMode {
  open = RW_FILE_OPEN,
  open_several = RW_FILE_OPEN_SEVERAL,
  save = RW_FILE_SAVE,
  folder = RW_FILE_FOLDER
};

/* What a component of your own reacts to; combined with |. See component.h. */
enum class Flag : unsigned {
  none = 0,
  focusable = RW_FOCUSABLE,
  draggable = RW_DRAGGABLE,
  text_input = RW_TEXT_INPUT,
  text_lines = RW_TEXT_LINES,
  text_secret = RW_TEXT_SECRET,
  wheel = RW_WHEEL,
  any_button = RW_ANY_BUTTON,
  all_keys = RW_ALL_KEYS,
  option = RW_OPTION,
  current = RW_CURRENT,
  opens = RW_OPENS
};
constexpr Flag operator|(Flag a, Flag b) noexcept {
  return static_cast<Flag>(static_cast<unsigned>(a) | static_cast<unsigned>(b));
}
constexpr Flag &operator|=(Flag &a, Flag b) noexcept { return a = a | b; }

namespace detail {
constexpr rw_tone raw(Tone v) noexcept { return static_cast<rw_tone>(v); }
constexpr rw_align raw(Align v) noexcept { return static_cast<rw_align>(v); }
constexpr rw_curve raw(Curve v) noexcept { return static_cast<rw_curve>(v); }
constexpr rw_cursor raw(Cursor v) noexcept { return static_cast<rw_cursor>(v); }
constexpr rw_mouse_button raw(MouseButton v) noexcept { return static_cast<rw_mouse_button>(v); }
constexpr rw_pixel_format raw(PixelFormat v) noexcept { return static_cast<rw_pixel_format>(v); }
constexpr rw_file_mode raw(FileMode v) noexcept { return static_cast<rw_file_mode>(v); }
constexpr unsigned raw(Flag v) noexcept { return static_cast<unsigned>(v); }
} // namespace detail

/* ---- Keys ------------------------------------------------------------------------------------ */

enum class Key : int {
  none = RW_KEY_NONE,
  space = RW_KEY_SPACE,
  up = RW_KEY_UP,
  down = RW_KEY_DOWN,
  left = RW_KEY_LEFT,
  right = RW_KEY_RIGHT,
  page_up = RW_KEY_PAGE_UP,
  page_down = RW_KEY_PAGE_DOWN,
  home = RW_KEY_HOME,
  end = RW_KEY_END,
  enter = RW_KEY_ENTER,
  tab = RW_KEY_TAB,
  backspace = RW_KEY_BACKSPACE,
  del = RW_KEY_DELETE,
  escape = RW_KEY_ESCAPE,
  back = RW_KEY_BACK,
  f1 = RW_KEY_F1,
  f2,
  f3,
  f4,
  f5,
  f6,
  f7,
  f8,
  f9,
  f10,
  f11,
  f12
};

/* Modifiers that are down. */
class Mods {
public:
  constexpr Mods() noexcept = default;
  constexpr explicit Mods(unsigned bits) noexcept : bits_(bits) {}
  constexpr unsigned bits() const noexcept { return bits_; }
  constexpr bool has(Mods m) const noexcept { return (bits_ & m.bits_) == m.bits_; }
  friend constexpr Mods operator+(Mods a, Mods b) noexcept { return Mods(a.bits_ | b.bits_); }
  friend constexpr bool operator==(Mods, Mods) noexcept = default;

private:
  unsigned bits_ = 0u;
};
inline constexpr Mods shift{RW_MOD_SHIFT};
inline constexpr Mods ctrl{RW_MOD_CTRL}; /* Command on Apple platforms */
inline constexpr Mods alt{RW_MOD_ALT};

/* rw::ctrl + 'S', rw::ctrl + rw::shift + 'Z', rw::Key::f11, or just 'D'. */
class Shortcut {
public:
  constexpr Shortcut() noexcept = default; /* none */
  constexpr Shortcut(Key key) noexcept : key_(static_cast<int>(key)) {}
  constexpr Shortcut(char key) noexcept
      : key_(key >= 'a' && key <= 'z' ? key - 'a' + 'A' : static_cast<unsigned char>(key)) {}
  constexpr Shortcut(Mods mods, Shortcut s) noexcept : mods_(mods + s.mods_), key_(s.key_) {}
  friend constexpr bool operator==(Shortcut, Shortcut) noexcept = default;
  friend constexpr bool operator==(Shortcut a, Key b) noexcept { return a == Shortcut(b); }
  friend constexpr bool operator==(Shortcut a, char b) noexcept { return a == Shortcut(b); }

  constexpr Mods mods() const noexcept { return mods_; }
  constexpr int key() const noexcept { return key_; }
  constexpr explicit operator bool() const noexcept { return key_ != RW_KEY_NONE; }

  /* As menus show it: "Ctrl+S". */
  std::string label() const {
    static constexpr const char *names[] = {
        "Up",  "Down",      "Left",   "Right", "PgUp", "PgDn", "Home", "End", "Enter",
        "Tab", "Backspace", "Delete", "Esc",   "Back", "F1",   "F2",   "F3",  "F4",
        "F5",  "F6",        "F7",     "F8",    "F9",   "F10",  "F11",  "F12"};
    std::string text;
    if (mods_.has(ctrl))
#ifdef __APPLE__
      text += "Cmd+";
#else
      text += "Ctrl+";
#endif
    if (mods_.has(alt))
      text += "Alt+";
    if (mods_.has(shift))
      text += "Shift+";
    if (key_ >= RW_KEY_UP && key_ <= RW_KEY_F12)
      text += names[key_ - RW_KEY_UP];
    else if (key_ == RW_KEY_SPACE)
      text += "Space";
    else if (key_ != RW_KEY_NONE)
      text += static_cast<char>(key_);
    return text;
  }

private:
  Mods mods_;
  int key_ = RW_KEY_NONE;
};

constexpr Shortcut operator+(Mods mods, Shortcut s) noexcept { return {mods, s}; }

/* ---- What the user does with a component ----------------------------------------------------- */

struct Interaction : rw_interaction {
  constexpr Interaction() noexcept : rw_interaction{} {}
  constexpr Interaction(const rw_interaction &it) noexcept : rw_interaction(it) {}
  constexpr Point mouse() const noexcept { return {mouse_x, mouse_y}; }
  constexpr bool with(MouseButton b) const noexcept { return button == detail::raw(b); }
  constexpr bool double_clicked() const noexcept { return pressed && click_count == 2; }
};

using Milliseconds = std::chrono::milliseconds;

/* ---- Behind the scenes ----------------------------------------------------------------------- */

namespace detail {

inline int ms(Milliseconds t) noexcept {
  return static_cast<int>(std::clamp<Milliseconds::rep>(t.count(), 0, 0x7fffffff));
}

/* Exceptions must not travel through the library, which is written in C. One that leaves a view, or
 * something that paints, waits here. All windows close, and App::run or Host::update throws it
 * again. */
#ifdef __cpp_exceptions
inline thread_local std::exception_ptr failure;
inline thread_local rw_ui *main_window = nullptr; /* of an App: when it closes, the others do */

template <class F> void guard(rw_ui *ui, F &&f) noexcept {
  if (!failure) {
    try {
      std::forward<F>(f)();
    } catch (...) {
      if (!failure) /* a window inside of this one may have been first */
        failure = std::current_exception();
    }
  }
  if (failure && ui)
    rw_quit(ui);
  if (failure && main_window)
    rw_wake(main_window); /* comes here as well then */
}
inline void rethrow() {
  if (failure)
    std::rethrow_exception(std::exchange(failure, nullptr));
}
inline void set_main_window(rw_ui *ui) noexcept { main_window = ui; }
#else
template <class F> void guard(rw_ui *, F &&f) noexcept { std::forward<F>(f)(); }
inline void rethrow() {}
inline void set_main_window(rw_ui *) noexcept {}
#endif

/* An index in the type that the application has for it: any integer, an enum, or an optional one of
 * those, where nothing stands for the -1 of the library. */
template <class T>
concept Countable = (std::integral<T> && !std::same_as<T, bool>) || std::is_enum_v<T>;
template <Countable T> constexpr int to_index(T v) noexcept { return static_cast<int>(v); }
template <Countable T> constexpr int to_index(const std::optional<T> &v) noexcept {
  return v ? static_cast<int>(*v) : -1;
}
template <Countable T> constexpr void set_index(T &v, int i) noexcept { v = static_cast<T>(i); }
template <Countable T> constexpr void set_index(std::optional<T> &v, int i) noexcept {
  if (i < 0)
    v.reset();
  else
    v = static_cast<T>(i);
}

/* Lends a value to a function that wants to have it as another type. `f` returns whether it has
 * changed it. */
template <class As, class T, class F> bool lend(T &value, F &&f) {
  As copy = static_cast<As>(value);
  if (!std::forward<F>(f)(&copy))
    return false;
  value = static_cast<T>(copy);
  return true;
}
template <class T, class F> bool lend_index(T &value, F &&f) {
  int index = to_index(value);
  if (!std::forward<F>(f)(&index))
    return false;
  set_index(value, index);
  return true;
}

/* A name for a type, to tell what is dragged and what is kept apart. */
template <class T> constexpr const char *type_name() noexcept {
#if defined(_MSC_VER) && !defined(__clang__)
  return __FUNCSIG__;
#else
  return __PRETTY_FUNCTION__;
#endif
}

/* Something without state of its own, such as a lambda that captures nothing: it can be called long
 * after it was given. */
template <class F>
concept Stateless = std::is_empty_v<F> && std::is_default_constructible_v<F>;

/* What can be copied byte by byte. */
template <class T>
concept Plain = std::is_trivially_copyable_v<T> && std::is_trivially_destructible_v<T>;

} // namespace detail

/* What can be selected with an index. */
template <class T>
concept Index = requires(T &v) {
  detail::to_index(v);
  detail::set_index(v, 0);
};

template <class T>
concept Number = (std::integral<T> && !std::same_as<T, bool>) || std::floating_point<T>;

} // namespace rw

#endif /* RAZORWINGS_TYPES_HPP */
