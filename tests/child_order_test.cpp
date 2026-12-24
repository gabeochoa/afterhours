#include "ui_test_harness.h"

#include <afterhours/src/graphics.h>


using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {

ComponentConfig box(float w, float h, const char *name) {
  return ComponentConfig{}
      .with_size(ComponentSize{pixels(w), pixels(h)})
      .with_padding(Padding::all(pixels(0)))
      .with_debug_name(name);
}
ComponentConfig stack(float w, float h, FlexDirection dir) {
  return ComponentConfig{}
      .with_size(ComponentSize{pixels(w), pixels(h)})
      .with_padding(Padding::all(pixels(0)))
      .with_flex_direction(dir)
      .with_absolute_position(0, 0);
}

EntityID hit_at(ImmTestHarness &h, float x, float y) {
  h.context().mouse.pos = {x, y};
  ResolveHitTarget<ui_test::TestInputAction> resolver;
  resolver.context = &h.context();
  resolver.resolve();
  return h.context().hot_id;
}

void emit_composer(ImmTestHarness &h) {
  auto col = div(h.context(), mk(h.root(), 0),
                 stack(340, 230, FlexDirection::Column)
                     .with_absolute_position(40, 40)
                     .with_padding(Padding::all(pixels(16)))
                     .with_gap(pixels(12)));
  div(h.context(), mk(col.ent(), 0),
      box(308, 76, "input_b").with_custom_background(Color{22, 24, 30, 255}));
  div(h.context(), mk(col.ent(), 1),
      box(308, 34, "meter_b").with_order(-1)
          .with_custom_background(Color{64, 170, 120, 255}));
  div(h.context(), mk(col.ent(), 2),
      box(308, 34, "chips_b").with_order(-1)
          .with_custom_background(Color{235, 170, 70, 255}));
}
struct Frame {
  std::optional<RGBACapture> capture;
  Color pixel(int x, int y) const {
    const size_t i =
        (static_cast<size_t>(y) * capture->width + static_cast<size_t>(x)) * 4;
    return Color{capture->pixels[i], capture->pixels[i + 1],
                 capture->pixels[i + 2], capture->pixels[i + 3]};
  }
};

Frame render_frame(ImmTestHarness &h, bool batched) {
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  h.layout_only();
  graphics::begin_frame();
  graphics::clear_background(Color{20, 22, 27, 255});
  if (batched)
    RenderBatched<ui_test::TestInputAction>{}.for_each_with_derived(
        h.root(), h.context(), fonts, 0.f);
  else
    RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
        h.root(), h.context(), fonts, 0.f);
  graphics::end_frame();
  Frame frame;
  frame.capture = capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(frame.capture.has_value());
  return frame;
}

} // namespace

TEST(a_row_built_after_the_input_can_sit_above_it) {
  ImmTestHarness h;
  h.begin_frame();
  auto col = div(h.context(), mk(h.root(), 0),
                 stack(300, 200, FlexDirection::Column).with_gap(pixels(10)));
  div(h.context(), mk(col.ent(), 0), box(300, 60, "input"));
  div(h.context(), mk(col.ent(), 1), box(300, 30, "meter").with_order(-1));
  div(h.context(), mk(col.ent(), 2), box(300, 30, "chips").with_order(-1));
  div(h.context(), mk(col.ent(), 3), box(300, 20, "foot").with_order(5));
  h.layout_only();
  CHECK_APPROX(h.find("meter")->rect().y, 0.f);
  CHECK_APPROX(h.find("chips")->rect().y, 40.f);
  CHECK_APPROX(h.find("input")->rect().y, 80.f);
  CHECK_APPROX(h.find("foot")->rect().y, 150.f);
}

TEST(the_default_changes_nothing_and_mk_still_names_identity) {
  ImmTestHarness h;
  EntityID ids[3] = {};
  auto emit = [&](int lift) {
    auto row = div(h.context(), mk(h.root(), 0), stack(300, 40, FlexDirection::Row));
    const char *names[3] = {"a", "b", "c"};
    for (int i = 0; i < 3; ++i) {
      auto el = div(h.context(), mk(row.ent(), i),
                    box(50, 40, names[i]).with_order(i == 2 ? lift : 0));
      if (lift == 0)
        ids[i] = el.ent().id;
      else
        CHECK(el.ent().id == ids[i]); // moved, not recreated
    }
    return row.ent().id;
  };
  h.begin_frame();
  const EntityID row = emit(0);
  h.layout_only();
  CHECK_APPROX(h.find("a")->rect().x, 0.f);
  CHECK_APPROX(h.find("b")->rect().x, 50.f);
  CHECK_APPROX(h.find("c")->rect().x, 100.f);
  const auto &kids =
      UICollectionHolder::getEntityForID(row).asE().get<UIComponent>().children;
  CHECK(kids.size() == 3 && kids[0] == ids[0] && kids[1] == ids[1] &&
        kids[2] == ids[2]);

  h.begin_frame();
  emit(-1);
  h.layout_only();
  CHECK_APPROX(h.find("c")->rect().x, 0.f);
  CHECK_APPROX(h.find("a")->rect().x, 50.f);
  CHECK_APPROX(h.find("b")->rect().x, 100.f);
}

TEST(tab_order_and_clicks_follow_the_screen) {
  ImmTestHarness h;
  h.begin_frame();
  auto col = div(h.context(), mk(h.root(), 0), stack(200, 200, FlexDirection::Column));
  EntityID send = 0, attach = 0, mic = 0;
  send = button(h.context(), mk(col.ent(), 0),
                box(200, 40, "send").with_label("Send")).ent().id;
  attach = button(h.context(), mk(col.ent(), 1),
                  box(200, 40, "attach").with_order(-2).with_label("Attach"))
               .ent().id;
  mic = button(h.context(), mk(col.ent(), 2),
               box(200, 40, "mic").with_order(-1).with_label("Mic")).ent().id;
  h.layout_only();

  CHECK(h.context().build_tab_order() ==
        std::vector<EntityID>({attach, mic, send}));
  CHECK(hit_at(h, 100, 20) == attach);
  CHECK(hit_at(h, 100, 60) == mic);
  CHECK(hit_at(h, 100, 100) == send);
}

TEST(absolute_siblings_keep_their_place_and_change_who_is_on_top) {
  auto scene = [](int order_a, int layer_b) {
    ImmTestHarness *h = new ImmTestHarness();
    h->begin_frame();
    auto col = div(h->context(), mk(h->root(), 0), stack(300, 200, FlexDirection::Column));
    EntityID a = button(h->context(), mk(col.ent(), 0),
                        box(100, 60, "a").with_absolute_position(10, 10)
                            .with_order(order_a).with_label("A")).ent().id;
    EntityID b = button(h->context(), mk(col.ent(), 1),
                        box(100, 60, "b").with_absolute_position(10, 10)
                            .with_render_layer(layer_b).with_label("B")).ent().id;
    h->layout_only();
    struct Out { ImmTestHarness *h; EntityID a, b, hit; float ax, bx; };
    return Out{h, a, b, hit_at(*h, 60, 40), h->find("a")->rect().x,
               h->find("b")->rect().x};
  };
  auto plain = scene(0, 0);
  CHECK(plain.hit == plain.b); // later sibling paints on top, as always
  delete plain.h;
  auto lifted = scene(1, 0);
  CHECK(lifted.hit == lifted.a);
  CHECK_APPROX(lifted.ax, 10.f); // position didn't move
  CHECK_APPROX(lifted.bx, 10.f);
  delete lifted.h;
  auto layered = scene(10, 5);
  CHECK(layered.hit == layered.b); // render layer still outranks order
  delete layered.h;
}

TEST(wrapping_groups_the_ordered_children) {
  ImmTestHarness h;
  h.begin_frame();
  auto row = div(h.context(), mk(h.root(), 0),
                 stack(250, 200, FlexDirection::Row).with_flex_wrap(FlexWrap::Wrap));
  div(h.context(), mk(row.ent(), 0), box(120, 40, "a"));
  div(h.context(), mk(row.ent(), 1), box(120, 40, "b"));
  div(h.context(), mk(row.ent(), 2), box(120, 40, "c").with_order(-1));
  h.layout_only();
  CHECK_APPROX(h.find("c")->rect().x, 0.f);
  CHECK_APPROX(h.find("c")->rect().y, 0.f);
  CHECK_APPROX(h.find("a")->rect().x, 120.f);
  CHECK(h.find("b")->rect().y > 0.f);
  CHECK_APPROX(h.find("b")->rect().x, 0.f);
}

TEST(order_survives_overrides_and_is_never_inherited) {
  ComponentConfig base = box(10, 10, "x");
  CHECK(base.apply_overrides(ComponentConfig{}.with_order(-3)).order == -3);
  CHECK(ComponentConfig::inherit_from(ComponentConfig{}.with_order(-3), "child")
            .order == 0);
}

TEST(both_renderers_paint_the_ordered_panel) {
  for (const bool batched : {false, true}) {
    ImmTestHarness h;
    h.begin_frame();
    emit_composer(h);
    Frame frame = render_frame(h, batched);
    if (!frame.capture)
      continue;
    CHECK(h.find("meter_b")->rect().y < h.find("chips_b")->rect().y);
    CHECK(h.find("chips_b")->rect().y < h.find("input_b")->rect().y);
    const auto centre = [&](const char *name) {
      const RectangleType r = h.find(name)->rect();
      return frame.pixel(static_cast<int>(r.x + r.width - 24),
                         static_cast<int>(r.y + r.height / 2));
    };
    const Color meter = centre("meter_b");
    const Color chips = centre("chips_b");
    const Color input = centre("input_b");
    CHECK(meter.g > 130 && meter.r < 100);  // green, on top
    CHECK(chips.r > 200 && chips.g > 130);  // amber under it
    CHECK(input.r < 50 && input.g < 50);    // dark input last
  }
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 480;
  if (!graphics::init(config))
    return 1;
  const int result = ui_test::run_registered_tests("child order");
  graphics::shutdown();
  return result;
}
