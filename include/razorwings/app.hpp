/* RazorWings-UI for C++20: native window and event loop. A complete program:
 *
 *   #include <razorwings/razorwings.hpp>
 *
 *   struct Counter {
 *     int clicks = 0;
 *     void operator()(rw::Ui ui) {
 *       if (ui.button("Click me"))
 *         ++clicks;
 *       ui.text("Clicked {} times", clicks);
 *     }
 *   };
 *
 *   RW_APP({.title = "Counter", .width = 480, .height = 320}, Counter{})
 *
 * A view is anything that can be called with a rw::Ui: a function, a lambda, or like here an object
 * that has the state in it. If it has functions `start(rw::Ui)` and `stop(rw::Ui)`, they are called
 * before the first picture and after the window has closed, but not after an exception. */
#ifndef RAZORWINGS_APP_HPP
#define RAZORWINGS_APP_HPP

#include <razorwings/ui.hpp>

#ifdef __APPLE__
#include <TargetConditionals.h>
#endif

namespace rw {

struct AppOpts {
  std::string title = {};
  int width = 0, height = 0;         /* initial window size; 0 = 960x640 */
  int min_width = 0, min_height = 0; /* 0 = 320x240 */
  std::reference_wrapper<const Theme> theme = themes::dark;
  FontDesc font = {}; /* the built-in one; see font.h */
  const Image *icon = nullptr;
  bool fullscreen = false; /* to begin with */
};

/* Takes a view that is a temporary, or refers to one that you keep. On desktop systems you can
 * write your own main():
 *
 *   int main() {
 *     Model model = load();
 *     return rw::App({.title = "Notes"}, [&](rw::Ui ui) { show(ui, model); }).run();
 *   }  */
template <class V>
  requires View<std::remove_reference_t<V>>
class App {
public:
  App(AppOpts opts, V &&view)
      : opts_(std::move(opts)), view_(std::forward<V>(view)),
        app_{
            opts_.title.c_str(), opts_.width, opts_.height,       opts_.min_width, opts_.min_height,
            &App::view,          this,        &opts_.theme.get(), opts_.font,      opts_.icon,
            opts_.fullscreen,    &App::start, &App::stop} {}
  App(const App &) = delete;
  App &operator=(const App &) = delete;

  /* Until the window is closed. Returns 0, or nonzero if no window could be opened. An exception
   * that leaves the view closes all windows and comes out here. */
  int run() {
    const int result = rw_app_run(&app_);
    detail::rethrow();
    return result;
  }

  const rw_app *get() const noexcept { return &app_; }

private:
  using Object = std::remove_reference_t<V>;

  template <class F> static void call(rw_ui *ui, F &&f) {
#if defined(__ANDROID__) || (defined(__APPLE__) && TARGET_OS_IPHONE)
    /* There is no run() that returns. The report about the crash says what it was. */
    detail::guard(ui, [&]() noexcept {
      detail::rethrow();
      f();
    });
#else
    detail::guard(ui, std::forward<F>(f));
#endif
  }

  static void view(rw_ui *ui, void *user) {
    call(ui, [&] { std::invoke(static_cast<App *>(user)->view_, Ui(ui)); });
  }
  static void start(rw_ui *ui, void *user) {
    detail::set_main_window(ui);
    if constexpr (requires(Object &view) { view.start(Ui(ui)); })
      call(ui, [&] { static_cast<App *>(user)->view_.start(Ui(ui)); });
  }
  static void stop(rw_ui *ui, void *user) {
    detail::set_main_window(nullptr);
    if constexpr (requires(Object &view) { view.stop(Ui(ui)); })
      call(ui, [&] { static_cast<App *>(user)->view_.stop(Ui(ui)); });
  }

  AppOpts opts_;
  V view_;
  rw_app app_;
};
template <class V> App(AppOpts, V &&) -> App<V>;

} // namespace rw

/* The entry point on every platform. */
#if defined(__ANDROID__)
#define RW_APP(...)                                                                                \
  const rw_app *rw_android_app(void) {                                                             \
    static ::rw::App app(__VA_ARGS__);                                                             \
    return app.get();                                                                              \
  }
#else
#define RW_APP(...)                                                                                \
  int main() { return ::rw::App(__VA_ARGS__).run(); }
#endif

#endif /* RAZORWINGS_APP_HPP */
