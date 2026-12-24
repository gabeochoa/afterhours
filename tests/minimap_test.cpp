#include "ui_test_harness.h"

#include <afterhours/src/graphics.h>

#include <filesystem>
#include <fstream>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;
using ui_test::TestInputAction;

namespace {
struct Rig {
  ImmTestHarness h;
  float offset = 0;
  std::optional<float> answer;
  bool scrubbing = false;
  UIContext<TestInputAction> &ctx() { return h.context(); }
  template <typename Build>
  void frame(Build &&build, float x, float y, bool down = false) {
    h.begin_frame();
    ctx().set_hot(ctx().ROOT);
    build();
    h.layout_only();
    auto &m = ctx().mouse;
    const bool was_down = m.left_down;
    m.pos = {x, y};
    m.left_down = down;
    m.just_pressed = !was_down && down;
    m.just_released = was_down && !down;
    if (m.just_pressed)
      m.press_pos = m.pos;
    ResolveHitTarget<TestInputAction> resolve;
    resolve.context = &ctx();
    resolve.resolve();
    HandleStrips<TestInputAction> strips;
    strips.context = &ctx();
    for (const auto &e : UICollectionHolder::get().collection.get_entities())
      if (e && e->has<UIComponent>() && e->has<HasStrip>())
        strips.for_each_with(*e, e->get<UIComponent>(), e->get<HasStrip>(), 0.f);
    EndUIContextManager<TestInputAction> end;
    end.for_each_with(h.context_entity(), ctx(), 0.f);
  }
  // Input lands after layout, so the next build is the one that reads it.
  template <typename Build>
  void settle(Build &build, float x, float y, bool down = false) {
    frame(build, x, y, down);
    frame(build, x, y, down);
  }
};

std::vector<StripItem<int>> lines(int n = 40, float h = 30) {
  std::vector<StripItem<int>> out;
  for (int i = 0; i < n; ++i)
    out.push_back({i * h, h, i});
  return out;
}
ComponentConfig map_config(float x = 100, float y = 50) {
  return ComponentConfig{}
      .with_size({pixels(90), pixels(400)})
      .with_absolute_position(x, y)
      .with_skip_grid_snap(true)
      .disable_rounded_corners()
      .with_custom_background(Color{32, 36, 46, 255});
}
void draw_doc_line(const StripDraw &d, const StripItem<int> &line, size_t) {
  const bool heading = line.payload % 9 == 0;
  draw_rectangle({d.rect.x + 8, d.rect.y + 1,
                  heading ? 46.f : 34.f + (line.payload * 17) % 36,
                  std::max(1.5f, d.rect.height * (heading ? 0.5f : 0.3f))},
                 heading ? Color{130, 190, 255, 255}
                         : Color{165, 172, 190, 255});
}
MinimapResult<int> show_map(Rig &r, const std::vector<StripItem<int>> &items,
                            MinimapView view) {
  auto m = minimap(r.ctx(), mk(r.h.root(), 0), Axis::Y, items, draw_doc_line,
                   view, {}, map_config());
  r.answer = m.scroll_to;
  r.scrubbing = m.scrubbing;
  if (r.answer)
    r.offset = *r.answer;
  return m;
}
void render(ImmTestHarness &h, bool batched) {
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  capture::enable();
  graphics::begin_frame();
  graphics::clear_background(Color{0, 0, 0, 255});
  if (batched)
    RenderBatched<TestInputAction>{}.for_each_with_derived(h.root(),
                                                            h.context(), fonts, 0.f);
  else
    RenderImm<TestInputAction>{}.for_each_with_derived(h.root(), h.context(),
                                                        fonts, 0.f);
  graphics::end_frame();
}
} // namespace

TEST(the_viewport_rect_is_the_visible_share) {
  const RectangleType map{100, 50, 90, 400};
  auto r = minimap_viewport_rect(map, Axis::Y, {1200, 0, 300});
  CHECK_APPROX(r.y, 50.f);
  CHECK_APPROX(r.height, 100.f);
  r = minimap_viewport_rect(map, Axis::Y, {1200, 900, 300});
  CHECK_APPROX(r.y + r.height, 450.f);
  r = minimap_viewport_rect(map, Axis::Y, {1200, 5000, 300});
  CHECK_APPROX(r.y + r.height, 450.f);
  r = minimap_viewport_rect(map, Axis::Y, {200, 0, 300});
  CHECK_APPROX(r.height, 400.f);
  CHECK(minimap_viewport_rect(map, Axis::Y, {0, 0, 300}).height == 0.f);
  CHECK(minimap_viewport_rect(map, Axis::Y, {1200, 0, 0}).height == 0.f);
  r = minimap_viewport_rect({10, 20, 400, 40}, Axis::X, {1200, 600, 300});
  CHECK_APPROX(r.x, 210.f);
  CHECK_APPROX(r.width, 100.f);
  HasScrollView s;
  s.content_size = {500, 1200};
  s.viewport_size = {200, 300};
  s.scroll_offset = {40, 600};
  const auto v = minimap_view(s, Axis::Y);
  CHECK_APPROX(v.content, 1200.f);
  CHECK_APPROX(v.offset, 600.f);
  apply_minimap_scroll(s, Axis::Y, 900);
  CHECK_APPROX(s.scroll_offset.y, 900.f);
  CHECK_APPROX(s.scroll_offset.x, 40.f);
}

TEST(a_press_outside_jumps_and_the_drag_scrubs) {
  Rig r;
  auto items = lines();
  const auto build = [&] { show_map(r, items, {1200, r.offset, 300}); };
  r.settle(build, 140, 350, true);
  CHECK(r.answer.has_value());
  CHECK_APPROX(r.offset, 750.f);
  CHECK(r.scrubbing);
  r.settle(build, 140, 250, true);
  CHECK_APPROX(r.offset, 450.f);
  r.settle(build, 140, 900, true);
  CHECK_APPROX(r.offset, 900.f);
  r.settle(build, 140, -400, true);
  CHECK_APPROX(r.offset, 0.f);
  r.settle(build, 140, 250, false);
  CHECK(!r.scrubbing);
  CHECK_APPROX(r.offset, 0.f);
}

TEST(a_press_inside_grabs_where_it_took_hold) {
  Rig r;
  auto items = lines();
  r.offset = 300;
  const auto build = [&] { show_map(r, items, {1200, r.offset, 300}); };
  r.settle(build, 140, 200, true);
  CHECK_APPROX(r.offset, 300.f);
  r.settle(build, 140, 250, true);
  CHECK_APPROX(r.offset, 450.f);
}

TEST(gaps_are_not_dead_and_an_unmeasured_view_answers_nothing) {
  Rig r;
  std::vector<StripItem<int>> sparse{{0, 30, 0}, {1170, 30, 39}};
  const auto build = [&] { show_map(r, sparse, {1200, r.offset, 300}); };
  r.settle(build, 140, 250, true);
  CHECK_APPROX(r.offset, 450.f);

  Rig r2;
  const auto unmeasured = [&] {
    CHECK(show_map(r2, sparse, {0, 0, 0}).strip.ent().has<HasStrip>());
  };
  r2.settle(unmeasured, 140, 250, true);
  CHECK(!r2.answer.has_value());
}

TEST(the_map_and_viewport_render_in_both) {
  for (int batched = 0; batched < 2; ++batched) {
    ImmTestHarness h;
    h.begin_frame();
    minimap(h.context(), mk(h.root(), 0), Axis::Y, lines(), draw_doc_line,
            MinimapView{1200, 600, 300},
            MinimapOptions{.viewport_fill = Color{9, 200, 120, 90},
                           .viewport_border = Color{9, 200, 120, 255}},
            map_config());
    h.layout_only();
    render(h, batched != 0);
    int fills = 0, marks = 0;
    for (auto &c : capture::calls()) {
      if (c.op == "rectangle" && c.color.g == 200 && c.color.a == 90) {
        ++fills;
        CHECK_APPROX(c.rect.y, 250.f);
        CHECK_APPROX(c.rect.height, 100.f);
      }
      if (c.op == "rectangle" && c.color.r == 165)
        ++marks;
    }
    CHECK(fills >= 1);
    CHECK(marks >= 30);
  }
}

TEST(render_two_viewport_positions_to_png) {
  ImmTestHarness h;
  h.begin_frame();
  auto screen = div(h.context(), mk(h.root(), 0),
                    ComponentConfig{}
                        .with_size({pixels(800), pixels(600)})
                        .with_custom_background(Color{18, 20, 26, 255}));
  const auto items = lines(48, 30);
  int key = 1;
  for (const auto &[title, offset, x] :
       {std::tuple{"Near the top", 120.f, 36.f},
        std::tuple{"After scrubbing down", 1040.f, 430.f}}) {
    div(h.context(), mk(screen.ent(), key++),
        ComponentConfig{}
            .with_size({pixels(340), pixels(34)})
            .with_absolute_position(x, 28)
            .with_skip_grid_snap(true)
            .with_label(title)
            .with_custom_text_color(Color{228, 232, 242, 255})
            .with_font_size(pixels(20)));
    auto doc = div(h.context(), mk(screen.ent(), key++),
                   ComponentConfig{}
                       .with_size({pixels(250), pixels(480)})
                       .with_absolute_position(x, 72)
                       .with_skip_grid_snap(true)
                       .disable_rounded_corners()
                       .with_custom_background(Color{28, 31, 40, 255})
                       .with_overflow(Overflow::Scroll, Axis::Y)
                       .with_scrollbar_gutter(true));
    for (int i = 0; i < 48; ++i) {
      const bool heading = i % 9 == 0;
      div(h.context(), mk(doc.ent(), i),
          ComponentConfig{}
              .with_size({pixels(240), pixels(30)})
              .with_skip_grid_snap(true)
              .with_label(heading ? "  Chapter " + std::to_string(i / 9 + 1)
                                  : "  a line of the document " +
                                        std::to_string(i + 1))
              .with_custom_text_color(heading ? Color{150, 200, 255, 255}
                                              : Color{195, 200, 214, 255})
              .with_font_size(pixels(heading ? 18 : 16)));
    }
    auto &s = doc.ent().get<HasScrollView>();
    s.viewport_size = {250, 480};
    s.content_size = {250, 1440};
    s.scroll_offset = s.scroll_target = {0, offset};
    s.show_scrollbar = false;
    minimap(h.context(), mk(screen.ent(), key++), Axis::Y, items, draw_doc_line,
            MinimapView{1440, offset, 480},
            MinimapOptions{.viewport_fill = Color{120, 180, 255, 46},
                           .viewport_border = Color{150, 200, 255, 220},
                           .border_thickness = 1.5f},
            map_config(x + 258, 72).with_size({pixels(86), pixels(480)}));
  }
  h.layout_only();
  render(h, false);
  auto png = capture_render_texture_png(graphics::get_render_texture());
  CHECK(png.has_value());
  if (!png)
    return;
  std::ofstream file("/tmp/wordproc-wp-p09-minimap.png", std::ios::binary);
  file.write(reinterpret_cast<const char *>(png->bytes.data()),
             static_cast<std::streamsize>(png->bytes.size()));
  file.close();
  CHECK(std::filesystem::file_size("/tmp/wordproc-wp-p09-minimap.png") > 1000);
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!graphics::init(config))
    return 1;
  const int result = ui_test::run_registered_tests("minimap");
  graphics::shutdown();
  return result;
}
