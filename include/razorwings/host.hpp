/* RazorWings-UI for C++20: embedding, in your own window, a game engine or a test. See host.h.
 *
 *   rw::Host host(width, height, dpi_scale);
 *   for (;;) {
 *     host.pointer_move(x, y); ...
 *     if (host.update(now, view))
 *       for (const rw_rect &r : host.repaint(pixels, stride))
 *         show(r);
 *     wait(host.wake_delay(now));
 *   }  */
#ifndef RAZORWINGS_HOST_HPP
#define RAZORWINGS_HOST_HPP

#include <razorwings/host.h>
#include <razorwings/ui.hpp>

#include <cstdlib>

namespace rw {

/* Sizes and positions in this class are physical pixels. */
class Host {
public:
  Host(int width, int height, float dpi_scale = 1.0f) : ui_(rw_ui_create()) {
    set_viewport(width, height, dpi_scale);
  }

  rw_ui *get() const noexcept { return ui_.get(); } /* for the rest of host.h */
  Ui ui() const noexcept { return get(); }

  void set_viewport(int width, int height, float dpi_scale) {
    rw_ui_set_viewport(get(), width, height, dpi_scale);
  }
  void set_insets(int left, int top, int right, int bottom) {
    rw_ui_set_insets(get(), left, top, right, bottom);
  }
  void set_gpu(bool on) { rw_ui_set_gpu(get(), on); }

  /* ---- Services that the view may use ---- */

  void set_clipboard(std::function<bool(std::string_view)> write,
                     std::function<std::optional<std::string>()> read) {
    clipboard_ = std::make_unique<Clipboard>(Clipboard{std::move(write), std::move(read)});
    rw_ui_set_clipboard(get(), {clipboard_.get(), &Clipboard::on_write, &Clipboard::on_read});
  }
  /* Is called in any thread, and has to make the thread of the UI call invalidate and update. */
  void set_waker(std::function<void()> wake) {
    waker_ = std::make_unique<std::function<void()>>(std::move(wake));
    rw_ui_set_waker(
        get(), [](void *f) { (*static_cast<std::function<void()> *>(f))(); }, waker_.get());
  }

  /* ---- Events ---- */

  void pointer_move(int x, int y) { rw_ui_pointer_move(get(), x, y); }
  void pointer_down(int x, int y, MouseButton b = MouseButton::left) {
    rw_ui_button_down(get(), detail::raw(b), x, y);
  }
  void pointer_up(int x, int y, MouseButton b = MouseButton::left) {
    rw_ui_button_up(get(), detail::raw(b), x, y);
  }
  void pointer_cancel() { rw_ui_pointer_cancel(get()); }
  void pointer_leave() { rw_ui_pointer_leave(get()); }
  void touch_down(int x, int y) { rw_ui_touch_down(get(), x, y); }
  void context_click(int x, int y) { rw_ui_context_click(get(), x, y); }
  void wheel(float notches) { rw_ui_wheel(get(), notches); }
  void wheel_x(float notches) { rw_ui_wheel_x(get(), notches); }
  void scroll(int delta_y) { rw_ui_scroll(get(), delta_y); }
  void scroll_x(int delta_x) { rw_ui_scroll_x(get(), delta_x); }

  void key(Shortcut key) { rw_ui_key(get(), key.key(), key.mods().bits()); }
  void key_state(Shortcut key, bool down) { rw_ui_key_state(get(), key.key(), down); }
  void keys_up() { rw_ui_keys_up(get()); }
  void mods(Mods m) { rw_ui_mods(get(), m.bits()); }
  void text(const Str &typed) { rw_ui_text(get(), typed.c_str()); }
  void compose(const Str &text, std::optional<int> cursor = {}) {
    rw_ui_compose(get(), text.c_str(), cursor.value_or(-1));
  }
  void request_close() { rw_ui_request_close(get()); }

  /* ---- Updating and painting ---- */

  void invalidate() { rw_ui_invalidate(get()); } /* something outside of the view has changed */

  /* True if the picture has changed. An exception that leaves the view comes out here; then
   * should_quit() is true as well. */
  template <class V>
    requires View<std::remove_reference_t<V>>
  bool update(Milliseconds now, V &&view) {
    auto run = [&view](Ui ui) { std::invoke(view, ui); };
    const bool changed = rw_ui_update(get(), static_cast<std::uint64_t>(now.count()),
                                      &detail::call_view<decltype(run)>, &run);
    detail::rethrow();
    return changed;
  }
  std::optional<Milliseconds> wake_delay(Milliseconds now) const {
    const int ms = rw_ui_wake_delay(get(), static_cast<std::uint64_t>(now.count()));
    return ms >= 0 ? std::optional(Milliseconds(ms)) : std::nullopt;
  }

  /* The buffer has the size of the viewport; `stride` is in pixels. */
  void paint(std::span<std::uint32_t> pixels, int stride, PixelFormat format = PixelFormat::bgrx) {
    rw_ui_paint(get(), pixels.data(), stride, detail::raw(format));
    detail::rethrow();
  }
  /* Only what has changed since the last time. */
  std::span<const rw_rect> repaint(std::span<std::uint32_t> pixels, int stride,
                                   PixelFormat format = PixelFormat::bgrx) {
    const rw_rect *dirty = nullptr;
    const int n = rw_ui_repaint(get(), pixels.data(), stride, detail::raw(format), &dirty);
    detail::rethrow();
    return {dirty, static_cast<std::size_t>(n)};
  }

  Cursor cursor() const { return static_cast<Cursor>(rw_ui_get_cursor(get())); }
  bool should_quit() const { return rw_ui_should_quit(get()); }
  bool wants_text() const { return rw_ui_wants_text(get()); }
  Rect caret() const { return rw_ui_get_caret(get()); }

private:
  struct Destroy {
    void operator()(rw_ui *ui) const noexcept { rw_ui_destroy(ui); }
  };
  struct Clipboard {
    std::function<bool(std::string_view)> write;
    std::function<std::optional<std::string>()> read;

    static bool on_write(void *self, const char *text) {
      bool done = false;
      detail::guard(nullptr, [&] { done = static_cast<Clipboard *>(self)->write(text); });
      return done;
    }
    static char *on_read(void *self) {
      char *copy = nullptr; /* the library frees it */
      detail::guard(nullptr, [&] {
        const std::optional<std::string> text = static_cast<Clipboard *>(self)->read();
        if (text && (copy = static_cast<char *>(std::malloc(text->size() + 1u))))
          std::memcpy(copy, text->c_str(), text->size() + 1u);
      });
      return copy;
    }
  };

  std::unique_ptr<Clipboard> clipboard_;
  std::unique_ptr<std::function<void()>> waker_;
  std::unique_ptr<rw_ui, Destroy> ui_; /* goes first */
};

} // namespace rw

#endif /* RAZORWINGS_HOST_HPP */
