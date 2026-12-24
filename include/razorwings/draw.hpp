/* RazorWings-UI for C++20: drawing in a component, pictures of other programs, and OpenGL. */
#ifndef RAZORWINGS_DRAW_HPP
#define RAZORWINGS_DRAW_HPP

#include <razorwings/paint.hpp>

namespace rw {

/* ---- Text with places ------------------------------------------------------------------------ */

/* What one part of a text looks like. A plain string is one as well:
 *   ui.rich_text({"Please read ", rw::bold("carefully"), " or ", rw::link("ask")});  */
class Span {
public:
  Span(const char *text) noexcept : text_(text) {}
  Span(std::string_view text) noexcept : text_(text) {}
  Span(const std::string &text) noexcept : text_(text) {}

  Span color(Color c) const noexcept {
    return with([&](rw_text_span &s) { s.color = c.argb(); });
  }
  Span font(const rw_font *f) const noexcept {
    return with([&](rw_text_span &s) { s.font = f; });
  }
  Span bold() const noexcept {
    return with([](rw_text_span &s) { s.bold = true; });
  }
  Span italic() const noexcept {
    return with([](rw_text_span &s) { s.italic = true; });
  }
  Span underline() const noexcept {
    return with([](rw_text_span &s) { s.underline = true; });
  }
  Span link() const noexcept {
    return with([](rw_text_span &s) { s.link = true; });
  }

  std::string_view text() const noexcept { return text_; }
  rw_text_span raw() const noexcept {
    rw_text_span look = look_;
    look.len = static_cast<int>(text_.size());
    return look;
  }

private:
  template <class F> Span with(F change) const noexcept {
    Span copy = *this;
    change(copy.look_);
    return copy;
  }

  std::string_view text_;
  rw_text_span look_{};
};
inline Span bold(Span s) noexcept { return s.bold(); }
inline Span italic(Span s) noexcept { return s.italic(); }
inline Span underline(Span s) noexcept { return s.underline(); }
inline Span link(Span s) noexcept { return s.link(); }
inline Span colored(Color c, Span s) noexcept { return s.color(c); }

namespace detail {
/* Several of them, the way the library wants to have them. */
struct Spans {
  std::string text;
  std::vector<rw_text_span> looks;
  explicit Spans(std::span<const Span> parts) {
    looks.reserve(parts.size());
    for (const Span &part : parts) {
      text += part.text();
      looks.push_back(part.raw());
    }
  }
  int count() const noexcept { return static_cast<int>(looks.size()); }
};
} // namespace detail

/* Where everything in a text is, from ui.layout_text. Positions are byte offsets, places are
 * relative to its top left corner. Valid until the view returns; see text.h. */
class TextLayout {
public:
  explicit TextLayout(const rw_text_layout *t) noexcept : t_(t) {}
  const rw_text_layout *get() const noexcept { return t_; }

  Size size() const noexcept { return {t_->w, t_->h}; }
  int line_height() const noexcept { return t_->line_h; }
  std::string_view text() const noexcept { return {t_->text, static_cast<std::size_t>(t_->len)}; }
  std::span<const rw_text_row> rows() const noexcept {
    return {t_->rows, static_cast<std::size_t>(t_->row_count)};
  }

  int row_of(int pos) const { return rw_text_row_of(t_, pos); }
  Rect caret(int pos) const { return rw_text_caret(t_, pos); }
  /* Between which characters, and which character. */
  int nearest(Point p) const { return rw_text_at(t_, p.x, p.y); }
  std::optional<int> hit(Point p) const {
    const int pos = rw_text_hit(t_, p.x, p.y);
    return pos >= 0 ? std::optional(pos) : std::nullopt;
  }
  Rect range(int row, int from, int to) const { return rw_text_range(t_, row, from, to); }

private:
  const rw_text_layout *t_;
};

/* ---- Pictures of other programs -------------------------------------------------------------- */

/* See surface.h. Show it with ui.show(). */
class Surface {
public:
  Surface() noexcept = default;
  Surface(Surface &&other) noexcept : s_(std::exchange(other.s_, rw_surface{})) {}
  Surface &operator=(Surface &&other) noexcept {
    std::swap(s_, other.s_);
    return *this;
  }
  ~Surface() { rw_surface_free(&s_); }

  int width() const noexcept { return s_.w; }
  int height() const noexcept { return s_.h; }

  /* Takes over a whole picture, or what has changed in it. `stride` is in pixels. */
  void copy(int w, int h, std::span<const std::uint32_t> pixels) {
    copy(w, h, pixels.data(), w, {0, 0, w, h});
  }
  void copy(int w, int h, const std::uint32_t *pixels, int stride, const Rect &changed) {
    rw_surface_copy(&s_, w, h, pixels, stride, changed);
  }
  /* Or write to the pixels and say where. */
  void resize(int w, int h) { rw_surface_resize(&s_, w, h); }
  std::span<std::uint32_t> pixels() noexcept {
    return {s_.pixels, static_cast<std::size_t>(s_.w) * static_cast<std::size_t>(s_.h)};
  }
  void changed(const Rect &r) { rw_surface_changed(&s_, r); }

  const rw_surface *get() const noexcept { return &s_; }

private:
  rw_surface s_{};
};

/* ---- OpenGL ---------------------------------------------------------------------------------- */

struct GlFrame : rw_gl_frame {
  explicit GlFrame(const rw_gl_frame &f) noexcept : rw_gl_frame(f) {}
  /* auto clear = frame.function<void(GLbitfield)>("glClear"); */
  template <class F> F *function(const char *name) const noexcept {
    return reinterpret_cast<F *>(rw_gl_frame::function(name));
  }
};

/* A picture that is drawn with OpenGL ES 3.0, see gl.h. Show it with ui.show().
 *
 *   rw::Gl scene{[this](const rw::GlFrame &frame) { draw_cube(frame); }, 4};  */
class Gl {
public:
  /* `samples` smooths edges. `draw` is called while the window is painted. */
  explicit Gl(std::function<void(const GlFrame &)> draw, int samples = 0)
      : scene_(std::make_unique<Scene>(std::move(draw))) {
    scene_->gl.draw = [](const rw_gl_frame *frame, void *user) {
      detail::guard(nullptr, [&] { static_cast<Scene *>(user)->draw(GlFrame(*frame)); });
    };
    scene_->gl.user = scene_.get();
    scene_->gl.samples = samples;
  }

  void changed() { rw_gl_changed(&scene_->gl); } /* draws again when it is shown the next time */
  rw_gl *get() const noexcept { return &scene_->gl; }

private:
  struct Scene { /* the library remembers where it is */
    std::function<void(const GlFrame &)> draw;
    rw_gl gl{};
    explicit Scene(std::function<void(const GlFrame &)> d) : draw(std::move(d)) {}
    Scene(const Scene &) = delete;
    Scene &operator=(const Scene &) = delete;
    ~Scene() { rw_gl_free(&gl); }
  };
  std::unique_ptr<Scene> scene_;
};

/* ---- Drawing --------------------------------------------------------------------------------- */

/* What ui.draw() returns. Everything is recorded, clipped to the current container and painted
 * later. The functions can follow each other:
 *   ui.draw().panel(r, 4, theme.field).text({r.x + 8, r.y + 4}, theme.text, "Hello");  */
class Draw {
public:
  explicit Draw(rw_ui *ui) noexcept : ui_(ui) {}

  const Draw &rect(const Rect &r, Color color) const {
    return rw_draw_rect(ui_, r, color.argb()), *this;
  }
  const Draw &panel(const Rect &r, int radius, Color inside, Color border = {}) const {
    return rw_draw_panel(ui_, r, radius, inside.argb(), border.argb()), *this;
  }
  const Draw &line(Point from, Point to, Color color, int thickness = 1) const {
    return rw_draw_line(ui_, from.x, from.y, to.x, to.y, thickness, color.argb()), *this;
  }
  const Draw &icon(Point at, const Icon &i, Color color) const {
    return rw_draw_icon(ui_, at.x, at.y, &i, color.argb()), *this;
  }
  const Draw &image(const Rect &r, const Image &i) const {
    return rw_draw_image(ui_, r, &i), *this;
  }
  /* A part of it, multiplied by a color. */
  const Draw &image(const Rect &r, const Image &i, const Rect &part,
                    Color tint = 0xffffffffu) const {
    return rw_draw_image_part(ui_, r, &i, part, tint.argb()), *this;
  }
  const Draw &surface(const Rect &r, const Surface &s) const {
    return rw_draw_surface(ui_, r, s.get()), *this;
  }

  const Draw &text(Point at, Color color, std::string_view s) const {
    return rw_draw_text(ui_, at.x, at.y, color.argb(), s.data(), s.size()), *this;
  }
  const Draw &text(Point at, Color color, const TextLayout &t) const {
    return rw_draw_text_layout(ui_, at.x, at.y, color.argb(), t.get()), *this;
  }
  /* One line, shortened with "..."; and with as many lines as it takes. They return the width and
   * the height used. */
  int text_fit(Point at, int max_w, Color color, std::string_view s) const {
    return rw_draw_text_fit(ui_, at.x, at.y, max_w, color.argb(), s.data(), s.size());
  }
  int text_wrapped(Point at, int max_w, Color color, std::string_view s) const {
    return rw_draw_text_wrapped(ui_, at.x, at.y, max_w, color.argb(), s.data(), s.size());
  }
  /* The background of a part of a text, or a line below it. */
  const Draw &text_range(Point at, Color color, const TextLayout &t, int from, int to,
                         bool underline = false) const {
    return rw_draw_text_range(ui_, at.x, at.y, color.argb(), t.get(), from, to, underline), *this;
  }

  const Draw &fill(const Path &p, const Brush &b) const {
    return rw_draw_fill(ui_, p.get(), b), *this;
  }
  const Draw &stroke(const Path &p, Pen pen, const Brush &b) const {
    return rw_draw_stroke(ui_, p.get(), pen, b), *this;
  }

  /* Anything else. `paint` runs later, when what is around it now is gone. So it must not capture
   * anything, which the compiler checks; what it needs is copied:
   *
   *   ui.draw().custom(r, Noise{.seed = 3}, [](rw::Canvas canvas, rw::Rect r, const Noise &n) {
   *     canvas.shade(r, [&](int x, int y) { return n.at(x, y); });
   *   });
   *
   * It is only painted again when the data has changed. If there is a pointer in it, add a number
   * that changes with what is behind it. */
  template <detail::Stateless F>
    requires std::invocable<F &, Canvas, Rect>
  const Draw &custom(const Rect &r, F) const {
    return rw_draw_custom(ui_, r, &detail::paint<F, void>, nullptr, 0u), *this;
  }
  template <detail::Plain Data, detail::Stateless F>
    requires std::invocable<F &, Canvas, Rect, const Data &> && (alignof(Data) <= 16)
  const Draw &custom(const Rect &r, const Data &data, F) const {
    Data copy = data;
#if defined(__has_builtin)
#if __has_builtin(__builtin_clear_padding)
    __builtin_clear_padding(&copy); /* it is compared as well */
#endif
#endif
    return rw_draw_custom(ui_, r, &detail::paint<F, Data>, &copy, sizeof(copy)), *this;
  }

  /* Changes what is there already; the effect has to be static. */
  const Draw &effect(const Rect &r, const Effect<> &e) const {
    return rw_draw_effect(ui_, r, e.get(), nullptr, 0u), *this;
  }
  template <class Data>
  const Draw &effect(const Rect &r, const Effect<Data> &e,
                     const std::type_identity_t<Data> &data) const {
    return rw_draw_effect(ui_, r, e.get(), &data, sizeof(data)), *this;
  }
  const Draw &effect(const Rect &, Effect<> &&) const = delete;
  template <class Data>
  const Draw &effect(const Rect &, Effect<Data> &&,
                     const std::type_identity_t<Data> &) const = delete;

private:
  rw_ui *ui_;
};

} // namespace rw

#endif /* RAZORWINGS_DRAW_HPP */
