// dropdown_indicator_test.cpp
// A dropdown draws its triangle by default and layout reserves the room for
// it. These cases render the real widget and read pixels back, in both
// renderers where the paint could drift apart.

#include "ui_test_harness.h"
#include <afterhours/src/graphics.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {

bool same(Color a, Color b) {
  return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

Color pixel(const RGBACapture &img, int x, int y) {
  const size_t o =
      (static_cast<size_t>(y) * static_cast<size_t>(img.width) +
       static_cast<size_t>(x)) *
      4;
  return {img.pixels[o], img.pixels[o + 1], img.pixels[o + 2],
          img.pixels[o + 3]};
}

int count_color(const RGBACapture &img, const RectangleType &r, Color want,
                int tolerance = 24) {
  int n = 0;
  for (int y = static_cast<int>(r.y); y < static_cast<int>(r.y + r.height);
       ++y)
    for (int x = static_cast<int>(r.x); x < static_cast<int>(r.x + r.width);
         ++x) {
      if (x < 0 || y < 0 || x >= img.width || y >= img.height)
        continue;
      const Color c = pixel(img, x, y);
      if (std::abs(int(c.r) - want.r) <= tolerance &&
          std::abs(int(c.g) - want.g) <= tolerance &&
          std::abs(int(c.b) - want.b) <= tolerance)
        ++n;
    }
  return n;
}

// Ink in the top third against the bottom third of the mark's own box. A
// down triangle is wide at the top; an up one isn't.
std::pair<int, int> halves(const RGBACapture &img, const RectangleType &r,
                           Color ink) {
  const float third = r.height / 3.f;
  return {count_color(img, {r.x - 1, r.y - 1, r.width + 2, third + 1}, ink),
          count_color(
              img, {r.x - 1, r.y + r.height - third, r.width + 2, third + 1},
              ink)};
}

struct Painted {
  RGBACapture img;
  std::vector<capture::DrawnCall> triangles;
};

std::optional<Painted> paint(ImmTestHarness &h, bool batched = false) {
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  capture::enable();
  capture::clear();
  graphics::begin_frame();
  graphics::clear_background(Color{16, 22, 31, 255});
  if (batched)
    RenderBatched<ui_test::TestInputAction>{}.for_each_with_derived(
        h.root(), h.context(), fonts, 0.f);
  else
    RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
        h.root(), h.context(), fonts, 0.f);
  graphics::end_frame();
  auto img = capture_render_texture_rgba(graphics::get_render_texture());
  Painted out;
  // Rounded borders are tessellated into triangles too, so the mark is the
  // one the indicator entity itself drew.
  std::vector<EntityID> marks;
  for (const auto &e : UICollectionHolder::get().collection.get_entities())
    if (e && e->has<UIComponentDebug>() &&
        e->get<UIComponentDebug>().name() == "dropdown_indicator")
      marks.push_back(e->id);
  for (const auto &call : capture::calls())
    if (call.op == "triangle" &&
        std::find(marks.begin(), marks.end(), call.entity_id) != marks.end())
      out.triangles.push_back(call);
  capture::disable();
  if (!img)
    return std::nullopt;
  out.img = *img;
  return out;
}

// A real app renders every frame, which is what empties render_cmds. A
// test that builds several frames and paints only the last has to say so,
// or it paints the widget once per frame it built.
void next_frame(ImmTestHarness &h) {
  h.begin_frame();
  h.context().render_cmds.clear();
}

Entity *ent(ImmTestHarness &h, const char *name) {
  UIComponent *cmp = h.find(name);
  return cmp ? &UICollectionHolder::getEntityForID(cmp->id).asE() : nullptr;
}

} // namespace

static void check_default(bool batched) {
  ImmTestHarness h;
  std::vector<std::string> options{"Helvetica", "Georgia", "Courier"};
  size_t selected = 0;
  next_frame(h);
  dropdown(h.context(), mk(h.root(), 0), options, selected,
           ComponentConfig{}
               .with_size({pixels(280), pixels(52)})
               .with_absolute_position(80, 80)
               .with_font_size(pixels(20)));
  h.layout_only();

  Entity *trigger = ent(h, "option 1");
  Entity *value = ent(h, "dropdown_value");
  Entity *mark = ent(h, "dropdown_indicator");
  CHECK(trigger && value && mark);
  if (!trigger || !value || !mark)
    return;
  // No glyph glued to the value any more.
  CHECK(value->get<HasLabel>().label == "Helvetica");
  CHECK(trigger->get<HasLabel>().label.empty());
  CHECK(value->get<HasLabel>().alignment == TextAlignment::Center);
  const auto t = trigger->get<UIComponent>().rect();
  const auto v = value->get<UIComponent>().rect();
  const auto m = mark->get<UIComponent>().rect();
  CHECK(v.x + v.width <= m.x);
  CHECK(m.x > t.x + t.width * 0.7f);
  CHECK(m.x + m.width <= t.x + t.width);
  CHECK(m.width > 10.f && m.height > 30.f);

  auto p = paint(h, batched);
  CHECK(p.has_value());
  if (!p)
    return;
  CHECK(p->triangles.size() == 1);
  if (p->triangles.empty())
    return;
  const auto tri = p->triangles.front();
  CHECK(tri.rect.x >= m.x - 1.f && tri.rect.x + tri.rect.width <= m.x + m.width + 1.f);
  CHECK(count_color(p->img, m, tri.color) > 25);
  const auto [top, bottom] = halves(p->img, tri.rect, tri.color);
  CHECK(top > bottom); // closed points down
}

TEST(the_default_triangle_paints_immediately) { check_default(false); }
TEST(the_default_triangle_paints_batched) { check_default(true); }

TEST(an_open_dropdown_points_up) {
  ImmTestHarness h;
  std::vector<std::string> options{"Helvetica", "Georgia", "Courier"};
  size_t selected = 0;
  auto emit = [&] {
    return dropdown(h.context(), mk(h.root(), 0), options, selected,
                    ComponentConfig{}
                        .with_size({pixels(280), pixels(52)})
                        .with_absolute_position(80, 80)
                        .with_font_size(pixels(20)));
  };
  next_frame(h);
  auto holder = emit();
  h.layout_only();
  holder.ent().get<HasDropdownState>().on = true;
  next_frame(h);
  emit();
  h.layout_only();
  CHECK(h.find("dropdown_options_tray") != nullptr);
  auto p = paint(h);
  CHECK(p.has_value() && p->triangles.size() == 1);
  if (!p || p->triangles.empty())
    return;
  const auto [top, bottom] =
      halves(p->img, p->triangles.front().rect, p->triangles.front().color);
  CHECK(bottom > top);
}

TEST(choosing_an_option_updates_the_value_and_closes_the_mark) {
  ImmTestHarness h;
  std::vector<std::string> options{"Helvetica", "Georgia", "Courier"};
  size_t selected = 0;
  auto emit = [&] {
    return dropdown(h.context(), mk(h.root(), 0), options, selected,
                    ComponentConfig{}
                        .with_size({pixels(280), pixels(52)})
                        .with_absolute_position(80, 80)
                        .with_font_size(pixels(20)));
  };
  next_frame(h);
  auto holder = emit();
  h.layout_only();
  holder.ent().get<HasDropdownState>().on = true;
  next_frame(h);
  emit();
  h.layout_only();
  Entity *option = ent(h, "dropdown_opt_1");
  CHECK(option != nullptr);
  if (!option)
    return;
  option->get<HasClickListener>().down = true;
  next_frame(h);
  emit();
  // The choice lands in the same frame's tree, and the mark reads the
  // closed state when it paints rather than the state it was built under.
  CHECK(selected == 1);
  CHECK(!holder.ent().get<HasDropdownState>().on);
  CHECK(ent(h, "dropdown_value")->get<HasLabel>().label == "Georgia");
  h.layout_only();
  auto p = paint(h);
  CHECK(p.has_value() && p->triangles.size() == 1);
  if (!p || p->triangles.empty())
    return;
  const auto [top, bottom] =
      halves(p->img, p->triangles.front().rect, p->triangles.front().color);
  CHECK(top > bottom);
}

TEST(string_indicators_are_the_opt_out) {
  for (const auto &[closed, open] :
       {std::pair{" v", " ^"}, std::pair{"", ""}}) {
    ImmTestHarness h;
    std::vector<std::string> options{"Helvetica", "Georgia"};
    size_t selected = 0;
    auto emit = [&] {
      return dropdown(
          h.context(), mk(h.root(), 0), options, selected,
          ComponentConfig{}
              .with_size({pixels(280), pixels(52)})
              .with_absolute_position(80, 80)
              .with_dropdown_indicators(closed, open));
    };
    next_frame(h);
    auto holder = emit();
    h.layout_only();
    CHECK(h.find("dropdown_indicator") == nullptr);
    CHECK(h.find("dropdown_value") == nullptr);
    CHECK(ent(h, "option 1")->get<HasLabel>().label ==
          std::string("Helvetica") + closed);
    auto p = paint(h);
    CHECK(p.has_value() && p->triangles.empty());

    holder.ent().get<HasDropdownState>().on = true;
    next_frame(h);
    emit();
    h.layout_only();
    CHECK(ent(h, "option 1")->get<HasLabel>().label ==
          std::string("Helvetica") + open);
  }
}

TEST(a_long_option_cannot_take_the_indicators_room) {
  RectangleType short_value{}, short_mark{};
  for (const std::string current :
       {"A", "A considerably longer font family name than fits"}) {
    ImmTestHarness h;
    std::vector<std::string> options{current, "Georgia"};
    size_t selected = 0;
    next_frame(h);
    dropdown(h.context(), mk(h.root(), 0), options, selected,
             ComponentConfig{}
                 .with_size({pixels(200), pixels(48)})
                 .with_absolute_position(80, 80)
                 .with_font_size(pixels(20)));
    h.layout_only();
    const auto v = h.find("dropdown_value")->rect();
    const auto m = h.find("dropdown_indicator")->rect();
    if (current == "A") {
      short_value = v;
      short_mark = m;
    } else {
      CHECK_APPROX(v.width, short_value.width);
      CHECK_APPROX(m.x, short_mark.x);
      CHECK_APPROX(m.width, short_mark.width);
      auto p = paint(h);
      CHECK(p.has_value() && p->triangles.size() == 1);
      if (p && !p->triangles.empty())
        CHECK(count_color(p->img, m, p->triangles.front().color) > 25);
    }
  }
}

TEST(a_content_sized_dropdown_keeps_its_floor_and_grows_past_it) {
  float short_width = 0.f;
  for (const std::string current :
       {"A", "A font family with a very long name indeed, plus a foundry"}) {
    ImmTestHarness h;
    std::vector<std::string> options{current, "Georgia"};
    size_t selected = 0;
    next_frame(h);
    // No size at all: the default is children(200), which used to be a
    // floor only because the trigger was a leaf.
    dropdown(h.context(), mk(h.root(), 0), options, selected,
             ComponentConfig{}.with_absolute_position(40, 80));
    h.layout_only();
    const auto t = h.find("option 1")->rect();
    const auto m = h.find("dropdown_indicator")->rect();
    CHECK(m.x + m.width <= t.x + t.width + 1.f);
    CHECK(m.x > t.x + t.width * 0.6f);
    if (current == "A") {
      short_width = t.width;
      CHECK(t.width >= 199.f);
    } else {
      CHECK(t.width > short_width + 40.f);
    }
  }
}

TEST(the_mark_tracks_the_font_and_the_fill_it_sits_on) {
  float small = 0.f;
  for (const float font : {16.f, 32.f}) {
    ImmTestHarness h;
    std::vector<std::string> options{"Helvetica", "Georgia"};
    size_t selected = 0;
    next_frame(h);
    dropdown(h.context(), mk(h.root(), 0), options, selected,
             ComponentConfig{}
                 .with_size({pixels(320), pixels(font * 2.4f)})
                 .with_absolute_position(60, 80)
                 .with_font_size(pixels(font))
                 // Nearly white, with no text colour named. A transparent
                 // child judging contrast against nothing would paint
                 // light-on-light here.
                 .with_custom_background(Color{242, 244, 248, 255}));
    h.layout_only();
    auto p = paint(h);
    CHECK(p.has_value() && p->triangles.size() == 1);
    if (!p || p->triangles.empty())
      continue;
    const Color ink = p->triangles.front().color;
    CHECK(int(ink.r) + ink.g + ink.b < 300);
    CHECK(same(ink, *ent(h, "dropdown_value")
                        ->get<HasLabel>()
                        .explicit_text_color));
    if (font == 16.f)
      small = p->triangles.front().rect.width;
    else
      CHECK(p->triangles.front().rect.width > small * 1.7f);
  }
}

TEST(opacity_and_disabled_reach_the_mark) {
  ImmTestHarness h;
  std::vector<std::string> options{"Helvetica", "Georgia"};
  size_t selected = 0;
  next_frame(h);
  dropdown(h.context(), mk(h.root(), 0), options, selected,
           ComponentConfig{}
               .with_size({pixels(280), pixels(52)})
               .with_absolute_position(80, 80)
               .with_custom_text_color(Color{255, 80, 40, 255})
               .with_opacity(0.5f));
  h.layout_only();
  auto p = paint(h);
  CHECK(p.has_value() && p->triangles.size() == 1);
  if (p && !p->triangles.empty()) {
    CHECK(p->triangles.front().color.r == 255);
    CHECK(p->triangles.front().color.a >= 120 &&
          p->triangles.front().color.a <= 136);
  }

  ImmTestHarness off;
  size_t other = 0;
  next_frame(off);
  dropdown(off.context(), mk(off.root(), 0), options, other,
           ComponentConfig{}
               .with_size({pixels(280), pixels(52)})
               .with_absolute_position(80, 80)
               .with_custom_text_color(Color{255, 80, 40, 255})
               .with_disabled(true));
  off.layout_only();
  auto dim = paint(off);
  CHECK(dim.has_value() && dim->triangles.size() == 1);
  if (dim && !dim->triangles.empty())
    CHECK(dim->triangles.front().color.r < 200);
}

TEST(a_labelled_dropdown_keeps_the_mark_in_its_trigger) {
  for (const bool content_sized : {false, true}) {
    ImmTestHarness h;
    std::vector<std::string> options{"Helvetica", "Georgia"};
    size_t selected = 0;
    ComponentConfig config =
        ComponentConfig{}.with_label("Font").with_absolute_position(60, 80);
    if (!content_sized)
      config.with_size({pixels(420), pixels(52)});
    next_frame(h);
    auto holder = dropdown(h.context(), mk(h.root(), 0), options, selected, config);
    h.layout_only();
    const auto label = h.find("dropdown_label")->rect();
    const auto t = h.find("option 1")->rect();
    const auto m = h.find("dropdown_indicator")->rect();
    CHECK(label.x + label.width <= t.x + 1.f);
    CHECK(m.x >= t.x && m.x + m.width <= t.x + t.width + 1.f);
    CHECK(holder.cmp().rect().width > 0.f);
    auto p = paint(h);
    CHECK(p.has_value() && p->triangles.size() == 1);
  }
}

TEST(render_closed_and_open_at_two_scales) {
  ImmTestHarness h;
  std::vector<std::string> options{"Helvetica", "Georgia", "Courier"};
  size_t a = 0, b = 0, c = 1, d = 1;
  auto emit = [&] {
    div(h.context(), mk(h.root(), 0),
        ComponentConfig{}
            .with_size({pixels(800), pixels(600)})
            .with_absolute_position(0, 0)
            .with_custom_background(Color{16, 22, 31, 255}));
    div(h.context(), mk(h.root(), 1),
        ComponentConfig{}
            .with_size({pixels(700), pixels(44)})
            .with_absolute_position(50, 30)
            .with_label("Drawn dropdown triangle")
            .with_custom_text_color(Color{235, 240, 247, 255})
            .with_font_size(pixels(32))
            .with_transparent_bg());
    div(h.context(), mk(h.root(), 2),
        ComponentConfig{}
            .with_size({pixels(720), pixels(28)})
            .with_absolute_position(52, 80)
            .with_label("Layout reserves its room. String indicators opt out.")
            .with_custom_text_color(Color{179, 190, 205, 255})
            .with_font_size(pixels(18))
            .with_transparent_bg());
    const auto caption = [&](int slot, float x, float y, const char *text) {
      div(h.context(), mk(h.root(), slot),
          ComponentConfig{}
              .with_size({pixels(320), pixels(26)})
              .with_absolute_position(x, y)
              .with_label(text)
              .with_custom_text_color(Color{179, 190, 205, 255})
              .with_font_size(pixels(17))
              .with_transparent_bg());
    };
    caption(3, 50, 128, "Small, closed");
    caption(4, 430, 128, "Large, closed");
    caption(5, 50, 238, "Small, open");
    caption(6, 430, 238, "Large, open");
    dropdown(h.context(), mk(h.root(), 7), options, a,
             ComponentConfig{}
                 .with_size({pixels(300), pixels(42)})
                 .with_absolute_position(50, 160)
                 .with_font_size(pixels(18)));
    dropdown(h.context(), mk(h.root(), 8), options, b,
             ComponentConfig{}
                 .with_size({pixels(320), pixels(66)})
                 .with_absolute_position(430, 160)
                 .with_font_size(pixels(29)));
    auto open_small = dropdown(h.context(), mk(h.root(), 9), options, c,
                               ComponentConfig{}
                                   .with_size({pixels(300), pixels(42)})
                                   .with_absolute_position(50, 272)
                                   .with_font_size(pixels(18)));
    auto open_large = dropdown(h.context(), mk(h.root(), 10), options, d,
                               ComponentConfig{}
                                   .with_size({pixels(320), pixels(60)})
                                   .with_absolute_position(430, 272)
                                   .with_font_size(pixels(29)));
    return std::pair{open_small.ent().id, open_large.ent().id};
  };
  next_frame(h);
  const auto [small_id, large_id] = emit();
  h.layout_only();
  UICollectionHolder::getEntityForIDEnforce(small_id)
      .get<HasDropdownState>()
      .on = true;
  UICollectionHolder::getEntityForIDEnforce(large_id)
      .get<HasDropdownState>()
      .on = true;
  next_frame(h);
  emit();
  h.layout_only();

  auto p = paint(h);
  CHECK(p.has_value());
  if (!p)
    return;
  CHECK(p->triangles.size() == 4);
  // Closed points down, open points up, at both sizes. Paint order is the
  // order they were built in.
  if (p->triangles.size() == 4) {
    for (const size_t i : {0u, 1u, 2u, 3u}) {
      const auto [top, bottom] =
          halves(p->img, p->triangles[i].rect, p->triangles[i].color);
      if (i < 2)
        CHECK(top > bottom);
      else
        CHECK(bottom > top);
    }
    CHECK(p->triangles[1].rect.width > p->triangles[0].rect.width * 1.3f);
  }
  const auto png = capture_render_texture_png(graphics::get_render_texture());
  CHECK(png.has_value());
  if (!png)
    return;
  const std::filesystem::path out =
      "/tmp/wordproc-wp-fr04b-dropdown-triangle.png";
  std::ofstream file(out, std::ios::binary);
  file.write(reinterpret_cast<const char *>(png->bytes.data()),
             static_cast<std::streamsize>(png->bytes.size()));
  file.close();
  CHECK(std::filesystem::file_size(out) > 1000);
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!graphics::init(config))
    return 1;
  const int result = ui_test::run_registered_tests("dropdown indicator");
  graphics::shutdown();
  return result;
}
