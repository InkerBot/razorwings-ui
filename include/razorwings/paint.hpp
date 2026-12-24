/* RazorWings-UI for C++20: fonts, pictures, shapes, and the canvas for painting them pixel by
 * pixel. Like canvas.h and path.h this can be used without the rest.
 *
 *   rw::Path p;
 *   p.move(10, 60).cubic(40, 0, 80, 120, 110, 60);
 *   canvas.stroke(p, {.width = 2}, 0xffc800_rgb);
 *
 * What owns something, such as a path or a font, gives it back by itself. It can be moved but not
 * copied. */
#ifndef RAZORWINGS_PAINT_HPP
#define RAZORWINGS_PAINT_HPP

#include <razorwings/types.hpp>

#include <memory>
#include <span>

namespace rw {

/* ---- Themes ---------------------------------------------------------------------------------- */

using Theme = rw_theme;
using Swatch = rw_swatch;
namespace themes {
inline const Theme &dark = rw_theme_dark;
inline const Theme &light = rw_theme_light;
} // namespace themes

/* ---- Fonts ----------------------------------------------------------------------------------- */

/* {.family = "Inter, sans-serif", .size = 15}; see rw_font_desc, which says what each means. */
struct FontDesc {
  const rw_font_data *data = nullptr; /* embedded, see RW_FONT */
  const char *path = nullptr;
  const char *family = nullptr;
  float size = 0.0f;
  int weight = 0;
  bool italic = false;
  const rw_font_data *fallback = nullptr;
  const char *language = nullptr;
  bool no_system_fonts = false;

  operator rw_font_desc() const noexcept {
    return {data, path, family, size, weight, italic, fallback, language, no_system_fonts};
  }
};

/* The current font in another size, weight or slant. */
struct FontStyle {
  float scale = 1.0f;
  int weight = 0; /* 0 = its own, 700 = bold */
  bool italic = false;
};

class Font {
public:
  Font() noexcept = default; /* the built-in one */
  /* Look whether it is there: if (rw::Font font{{.family = "Inter"}}) ... */
  explicit Font(const rw_font_desc &desc) : font_(rw_font_create(&desc)) {}
  explicit Font(const FontDesc &desc) : Font(static_cast<rw_font_desc>(desc)) {}
  explicit operator bool() const noexcept { return font_ != nullptr; }

  const rw_font *get() const noexcept { return font_.get(); }
  /* Belongs to this font. */
  const rw_font *variant(FontStyle s) const {
    return rw_font_variant(get(), s.scale, s.weight, s.italic);
  }
  int text_height() const { return rw_font_text_height(get()); }
  int line_height() const { return rw_font_line_height(get()); }
  bool has(char32_t c) const { return rw_font_has(get(), static_cast<std::uint32_t>(c)); }

private:
  struct Free {
    void operator()(rw_font *f) const noexcept { rw_font_free(f); }
  };
  std::unique_ptr<rw_font, Free> font_;
};

/* ---- Pictures -------------------------------------------------------------------------------- */

/* Borrows its pixels, which are 0xAARRGGBB. When they change, change `version` as well. */
struct Image : rw_image {
  constexpr Image(const std::uint32_t *data, int width, int height,
                  std::uint32_t change = 0u) noexcept
      : rw_image{data, width, height, change} {}
  constexpr Image(const rw_image &other) noexcept : rw_image(other) {}
};
using Icon = rw_icon;

/* An icon of one color, drawn in the source. Mistakes are found by the compiler.
 *
 *   constexpr rw::Icon heart = rw::icon(R"(
 *     .##.##.
 *     #######
 *     .#####.
 *     ..###..
 *     ...#...
 *   )");  */
consteval Icon icon(std::string_view art) {
  Icon out{};
  while (!art.empty()) {
    const std::size_t end = art.find('\n');
    std::string_view line = art.substr(0, end);
    art.remove_prefix(end == std::string_view::npos ? art.size() : end + 1);
    const std::size_t first = line.find_first_of("#.");
    if (first == std::string_view::npos)
      continue;
    line = line.substr(first, line.find_last_of("#.") + 1 - first);
    if (line.size() > 16 || out.h == 16)
      detail::an_icon_has_at_most_16_by_16_pixels();
    if (out.h > 0 && line.size() != out.w)
      detail::all_lines_of_an_icon_have_the_same_length();
    out.w = static_cast<std::uint16_t>(line.size());
    std::uint16_t row = 0;
    for (std::size_t x = 0; x < line.size(); ++x) {
      if (line[x] != '#' && line[x] != '.')
        detail::an_icon_consists_of_hashes_and_dots();
      if (line[x] == '#')
        row = static_cast<std::uint16_t>(row | 0x8000u >> x);
    }
    out.rows[out.h++] = row;
  }
  return out;
}

namespace icons {
inline const Icon &check = rw_icon_check, &close = rw_icon_close, &plus = rw_icon_plus,
                  &minus = rw_icon_minus, &menu = rw_icon_menu, &search = rw_icon_search,
                  &chevron_right = rw_icon_chevron_right, &chevron_down = rw_icon_chevron_down,
                  &chevron_up = rw_icon_chevron_up, &chevron_left = rw_icon_chevron_left,
                  &copy = rw_icon_copy, &refresh = rw_icon_refresh, &calendar = rw_icon_calendar;
} // namespace icons

/* ---- Shapes ---------------------------------------------------------------------------------- */

struct Brush : rw_brush {
  Brush(rw_color c) noexcept : rw_brush(rw_solid(c)) {}
  Brush(Color c) noexcept : rw_brush(rw_solid(c.argb())) {}
  Brush(const rw_brush &other) noexcept : rw_brush(other) {}
};
inline Brush linear(PointF from, Color color, PointF to, Color end) noexcept {
  return rw_linear(from.x, from.y, color.argb(), to.x, to.y, end.argb());
}
inline Brush radial(PointF center, float radius, Color color, Color end) noexcept {
  return rw_radial(center.x, center.y, radius, color.argb(), end.argb());
}

struct Pen {
  float width = 1.0f;
  float dash = 0.0f, gap = 0.0f; /* 0 = one continuous line */
  bool round = false;            /* ends */
  operator rw_pen() const noexcept { return {width, dash, gap, round}; }
};

/* All functions that add something return the path, so that they can follow each other. */
class Path {
public:
  Path() noexcept = default;
  Path(Path &&other) noexcept : p_(std::exchange(other.p_, rw_path{})) {}
  Path &operator=(Path &&other) noexcept {
    std::swap(p_, other.p_);
    return *this;
  }
  ~Path() { rw_path_free(&p_); }

  Path &crisp(bool on = true) { return p_.crisp = on, *this; }       /* no smoothing */
  Path &even_odd(bool on = true) { return p_.even_odd = on, *this; } /* holes, see path.h */
  Path &clear() { return rw_path_clear(&p_), *this; }                /* keeps the memory */

  Path &move(float x, float y) { return rw_path_move(&p_, x, y), *this; }
  Path &line(float x, float y) { return rw_path_line(&p_, x, y), *this; }
  Path &quad(float cx, float cy, float x, float y) {
    return rw_path_quad(&p_, cx, cy, x, y), *this;
  }
  Path &cubic(float ax, float ay, float bx, float by, float x, float y) {
    return rw_path_cubic(&p_, ax, ay, bx, by, x, y), *this;
  }
  /* In degrees: 0 is to the right, 90 is below. */
  Path &arc(float cx, float cy, float radius, float from, float to) {
    return rw_path_arc(&p_, cx, cy, radius, from, to), *this;
  }
  Path &close() { return rw_path_close(&p_), *this; }

  Path &rect(float x, float y, float w, float h, float radius = 0.0f) {
    return rw_path_rrect(&p_, x, y, w, h, radius), *this;
  }
  Path &rect(const Rect &r, float radius = 0.0f) {
    return rect(static_cast<float>(r.x), static_cast<float>(r.y), static_cast<float>(r.w),
                static_cast<float>(r.h), radius);
  }
  Path &ellipse(float cx, float cy, float rx, float ry) {
    return rw_path_ellipse(&p_, cx, cy, rx, ry), *this;
  }
  Path &circle(float cx, float cy, float radius) { return ellipse(cx, cy, radius, radius); }

  bool contains(float x, float y) const { return rw_path_contains(&p_, x, y); }
  bool contains(Point p) const {
    return contains(static_cast<float>(p.x) + 0.5f, static_cast<float>(p.y) + 0.5f);
  }
  Rect bounds(float margin = 0.0f) const { return rw_path_bounds(&p_, margin); }

  const rw_path *get() const noexcept { return &p_; }
  rw_path *get() noexcept { return &p_; }

private:
  rw_path p_{};
};

/* ---- Canvas ---------------------------------------------------------------------------------- */

/* What has been painted so far, to look at. Positions are physical pixels of the window; those that
 * are not there, or too far away for the `reach` of the effect, mean the nearest one that is. */
class Picture {
public:
  explicit Picture(const rw_canvas *cv) noexcept : cv_(cv) {}
  int scale() const noexcept { return cv_->scale; }
  Color at(int x, int y) const noexcept {
    /* There is no memory for more than the clip. */
    x = std::clamp(x, cv_->clip_x0, cv_->clip_x1 - 1);
    y = std::clamp(y, cv_->clip_y0, cv_->clip_y1 - 1);
    return cv_->pixels[static_cast<std::ptrdiff_t>(y) * cv_->stride + x];
  }

private:
  const rw_canvas *cv_;
};

/* Somebody else's buffer to paint into. Sizes are logical pixels, except for the functions about
 * single pixels at the end. */
class Canvas {
public:
  explicit Canvas(rw_canvas *cv) noexcept : cv_(cv) {}
  rw_canvas *get() const noexcept { return cv_; }
  int scale() const noexcept { return cv_->scale; } /* physical pixels in a logical one */

  /* Nothing is painted outside of it, nor outside of what has to be painted at all. */
  void set_clip(const Rect &r) const { rw_canvas_set_clip(cv_, r); }

  void rect(const Rect &r, Color color) const { rw_canvas_rect(cv_, r, color.argb()); }
  void panel(const Rect &r, int radius, Color inside, Color border = {}) const {
    rw_canvas_rrect(cv_, r, radius, inside.argb(), border.argb());
  }
  void line(Point from, Point to, Color color, int thickness = 1) const {
    rw_canvas_line(cv_, from.x, from.y, to.x, to.y, thickness, color.argb());
  }
  void text(Point at, Color color, std::string_view s) const {
    rw_canvas_text(cv_, at.x, at.y, s.data(), s.size(), color.argb());
  }
  void icon(Point at, const Icon &i, Color color) const {
    rw_canvas_icon(cv_, at.x, at.y, &i, color.argb());
  }
  void image(const Rect &r, const Image &i) const { rw_canvas_image(cv_, r, &i); }
  void image(const Rect &r, const Image &i, const Rect &part, Color tint = 0xffffffffu) const {
    rw_canvas_image_part(cv_, r, &i, part, tint.argb());
  }
  void fill(const Path &p, const Brush &b) const { rw_canvas_fill(cv_, p.get(), b); }
  void stroke(const Path &p, Pen pen, const Brush &b) const {
    rw_canvas_stroke(cv_, p.get(), pen, b);
  }

  /* The part of `r` that has to be painted, row by row, in the format of the buffer: write native()
   * into it. Positions are physical pixels. */
  struct Row {
    int x, y;
    std::span<std::uint32_t> pixels;
  };
  auto rows(const Rect &r) const {
    return std::views::iota(r.y * scale(), std::max(r.y, r.bottom()) * scale()) |
           std::views::transform(
               [cv = cv_, left = r.x * scale(), right = r.right() * scale()](int y) {
                 int x0 = 0, x1 = 0;
                 std::uint32_t *row = rw_canvas_row(cv, y, &x0, &x1);
                 x0 = std::max(x0, left);
                 x1 = std::min(x1, right);
                 return row && x0 < x1 ? Row{x0, y, {row + x0, static_cast<std::size_t>(x1 - x0)}}
                                       : Row{x0, y, {}};
               });
  }
  /* The same, but asks for the color of each pixel: Color f(int x, int y). */
  template <class F>
    requires std::convertible_to<std::invoke_result_t<F &, int, int>, Color>
  void shade(const Rect &r, F &&f) const {
    for (const Row &row : rows(r))
      for (std::size_t i = 0; i < row.pixels.size(); ++i) {
        const Color c = std::invoke(f, row.x + static_cast<int>(i), row.y);
        rw_canvas_blend(&row.pixels[i], rw_canvas_native(cv_, c.argb()),
                        static_cast<std::uint32_t>(c.alpha()));
      }
  }

  std::uint32_t native(Color c) const noexcept { return rw_canvas_native(cv_, c.argb()); }

private:
  rw_canvas *cv_;
};

/* A canvas on pixels of your own, for painting without a UI. */
class Bitmap {
public:
  Bitmap(int width, int height, int scale = 1, PixelFormat format = PixelFormat::bgrx)
      : pixels_(static_cast<std::size_t>(width) * static_cast<std::size_t>(height), 0xff000000u),
        cv_(rw_canvas_make(pixels_.data(), width, height, width, scale, detail::raw(format))) {}
  Bitmap(const Bitmap &) = delete;
  Bitmap &operator=(const Bitmap &) = delete;

  Canvas canvas() noexcept { return Canvas(&cv_); }
  std::span<const std::uint32_t> pixels() const noexcept { return pixels_; }
  int width() const noexcept { return cv_.width; }
  int height() const noexcept { return cv_.height; }

private:
  std::vector<std::uint32_t> pixels_;
  rw_canvas cv_;
};

/* ---- Painting later -------------------------------------------------------------------------- */

namespace detail {
template <class F, class Data> void paint(rw_canvas *cv, rw_rect r, const void *data) {
  guard(nullptr, [&] {
    if constexpr (std::is_void_v<Data>)
      std::invoke(F{}, Canvas(cv), Rect(r));
    else
      std::invoke(F{}, Canvas(cv), Rect(r), *static_cast<const Data *>(data));
  });
}
template <class F, class Data>
void change(rw_canvas *out, const rw_canvas *below, rw_rect r, const void *data) {
  guard(nullptr, [&] {
    if constexpr (std::is_void_v<Data>)
      std::invoke(F{}, Canvas(out), Picture(below), Rect(r));
    else
      std::invoke(F{}, Canvas(out), Picture(below), Rect(r), *static_cast<const Data *>(data));
  });
}
} // namespace detail

struct EffectOpts {
  int reach = 0; /* how far outside of the rectangle it looks, in logical pixels */
  rw_shader shaders[RW_EFFECT_SHADERS] = {}; /* the same for the GPU, see component.h */
};

/* Changes what has been drawn below it. `Data` is what it can be adjusted with. */
template <class Data = void> class Effect {
public:
  template <class F>
  constexpr Effect(F, const EffectOpts &opts) noexcept
      : effect_{&detail::change<F, Data>, opts.reach, {}} {
    for (int i = 0; i < RW_EFFECT_SHADERS; ++i)
      effect_.shaders[i] = opts.shaders[i];
  }
  constexpr const rw_effect *get() const noexcept { return &effect_; }

private:
  rw_effect effect_;
};

/* It has to stay where it is, so make it static:
 *
 *   static constexpr auto invert = rw::effect(
 *       [](rw::Canvas out, rw::Picture below, rw::Rect r) {
 *         out.shade(r, [&](int x, int y) { return below.at(x, y).argb() ^ 0xffffffu; });
 *       });
 *   ui.draw().effect(r, invert);
 *
 * With data, which has to consist of floats: rw::effect<Settings>([](..., const Settings &s) ... */
template <class Data = void, detail::Stateless F>
constexpr Effect<Data> effect(F f, const EffectOpts &opts = {}) noexcept {
  if constexpr (!std::is_void_v<Data>)
    static_assert(detail::Plain<Data> && sizeof(Data) % sizeof(float) == 0 &&
                      sizeof(Data) <= 64 * sizeof(float),
                  "the data of an effect consists of up to 64 floats");
  return Effect<Data>(f, opts);
}

} // namespace rw

#endif /* RAZORWINGS_PAINT_HPP */
