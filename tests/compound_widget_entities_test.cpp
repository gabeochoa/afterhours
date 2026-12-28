// compound_widget_entities_test.cpp
// A compound widget's boxes are painted by the widget, not built as child
// entities.
//
// The counts are the point, so they're asserted exactly. So is the geometry
// the children used to have, because "one entity now" is only a win if the
// knob stayed where it was. The pixel scene at the bottom renders through
// headless GL in both renderers; set SHOT_DIR to keep the PNGs.

#include "ui_test_harness.h"
#include <afterhours/src/graphics.h>

#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {

// UI entities under the root, which is what a widget costs the pipeline.
std::size_t widget_entities(ImmTestHarness &h) {
  std::size_t n = 0;
  for (auto &e : h.coll.get_entities())
    if (e && e->has<UIComponent>() && e->id != h.root().id)
      ++n;
  return n;
}

bool near(float a, float b) { return std::fabs(a - b) < 0.05f; }

} // namespace

TEST(a_progress_bar_is_one_entity) {
  ImmTestHarness h;
  h.begin_frame();
  auto result = progress_bar(
      h.context(), mk(h.root(), 0), 0.37f,
      ComponentConfig{}.with_size({pixels(360), pixels(28)}).with_label("XP"));
  h.layout_only();
  CHECK(widget_entities(h) == 1); // was root, track, fill, label
  CHECK(result.ent().get<HasLabel>().label == "XP: 37%");
  CHECK(result.ent().get<HasAccessibility>().role ==
        AccessibleRole::ProgressBar);
  CHECK(result.ent().get<HasAccessibility>().value == "37%");
  const auto track = widget_part_rect(result.ent(), "progress_track");
  const auto fill = widget_part_rect(result.ent(), "progress_fill");
  CHECK(track && fill);
  if (track && fill) {
    CHECK(near(track->width, 360.f) && near(track->height, 28.f));
    CHECK(near(fill->width, 360.f * 0.37f));
    CHECK(near(fill->height, track->height));
  }
  // Empty and full have no fill box, the way they had no fill entity.
  for (float value : {0.f, 1.f}) {
    ImmTestHarness other;
    other.begin_frame();
    auto bar = progress_bar(other.context(), mk(other.root(), 0), value,
                            ComponentConfig{}.with_size({pixels(200), pixels(24)}));
    other.layout_only();
    CHECK(!widget_part_rect(bar.ent(), "progress_fill"));
  }
}

TEST(sliders_keep_only_the_entities_a_person_touches) {
  struct Case { const char *name; bool label; bool styled;
                SliderHandleValueLabelPosition where; std::size_t entities; };
  const Case cases[] = {
      {"compact", false, false, SliderHandleValueLabelPosition::None, 2},
      {"labelled", true, false, SliderHandleValueLabelPosition::None, 3},
      {"styled", true, true, SliderHandleValueLabelPosition::None, 3},
      {"styled, value on knob", true, true,
       SliderHandleValueLabelPosition::OnHandle, 4},
  };
  for (const Case &c : cases) {
    ImmTestHarness h;
    float value = 0.7f;
    auto emit = [&] {
      h.begin_frame();
      ComponentConfig config =
          ComponentConfig{}.with_size({pixels(360), pixels(36)});
      if (c.label) config.with_label("Volume");
      if (c.styled) config.with_slider_style(SliderStyle{});
      return slider(h.context(), mk(h.root(), 0), value, config, c.where);
    };
    emit();
    h.layout_only();
    auto result = emit();
    h.layout_only();
    printf("    %s: %zu entities\n", c.name, widget_entities(h));
    CHECK(widget_entities(h) == c.entities);
    CHECK(result.ent().get<HasAccessibility>().role == AccessibleRole::Slider);
    // The background still owns the listeners and the state.
    UIComponent *bg = h.find("slider_background");
    CHECK(bg != nullptr);
    if (!bg) continue;
    Entity &bg_ent = UICollectionHolder::getEntityForID(bg->id).asE();
    CHECK(bg_ent.has<HasDragListener>() && bg_ent.has<HasLeftRightListener>() &&
          bg_ent.has<HasSliderState>());
    CHECK(widget_part_rect(bg_ent, "slider_handle").has_value());
    CHECK(widget_part_rect(bg_ent, "slider_track").has_value() == c.styled);
  }
}

TEST(a_slider_drag_and_arrows_still_move_the_value) {
  ImmTestHarness h;
  float value = 0.25f;
  auto emit = [&] {
    h.begin_frame();
    return slider(h.context(), mk(h.root(), 0), value,
                  ComponentConfig{}.with_size({pixels(360), pixels(36)}),
                  SliderHandleValueLabelPosition::OnHandle);
  };
  emit();
  h.layout_only();
  UIComponent *bg = h.find("slider_background");
  CHECK(bg != nullptr);
  if (!bg) return;
  Entity &bg_ent = UICollectionHolder::getEntityForID(bg->id).asE();
  const RectangleType track = bg->rect();
  h.context().mouse.pos = {track.x + track.width * 0.9f, track.y + 18.f};
  h.context().mouse.just_pressed = true;
  bg_ent.get<HasDragListener>().cb(bg_ent);
  // The on-handle text updates in the drag frame, as the label entity did.
  UIComponent *label = h.find("slider_handle_label");
  CHECK(label != nullptr);
  if (label) {
    Entity &label_ent = UICollectionHolder::getEntityForID(label->id).asE();
    CHECK(label_ent.get<HasLabel>().label ==
          std::to_string(std::lround(bg_ent.get<HasSliderState>().value * 100)));
  }
  emit();
  h.layout_only();
  CHECK(value > 0.8f);
  const float dragged = value;
  bg_ent.get<HasLeftRightListener>().cb(bg_ent, -1);
  emit();
  h.layout_only();
  CHECK(near(value, dragged - 0.01f));
  // And the knob followed, from the value the widget built with.
  const auto knob = widget_part_rect(bg_ent, "slider_handle");
  CHECK(knob && near(knob->x, track.x + track.width * value * 0.75f));
}

TEST(switch_and_radio_marks_are_painted) {
  {
    ImmTestHarness h;
    h.begin_frame();
    bool on = true;
    toggle_switch(h.context(), mk(h.root(), 0), on,
                  ComponentConfig{}.with_size({pixels(220), pixels(36)}).with_label("Music"));
    h.layout_only();
    CHECK(widget_entities(h) == 3); // row, label, track
    const auto knob = h.part_rect("toggle_track", "toggle_knob");
    UIComponent *track = h.find("toggle_track");
    CHECK(knob && track);
    if (knob && track) {
      CHECK(near(knob->width, 20.f));
      CHECK(knob->x >= track->rect().x && knob->x + knob->width <=
                                               track->rect().x + track->rect().width + 0.05f);
    }
    // The track is still the button.
    Entity &track_ent = UICollectionHolder::getEntityForID(track->id).asE();
    CHECK(track_ent.has<HasClickListener>());
  }
  {
    // Indicators are text inside the track and the knob has to cover the
    // one it sits on, so that opt-in case keeps the knob entity.
    ImmTestHarness h;
    h.begin_frame();
    bool off = false;
    toggle_switch(h.context(), mk(h.root(), 0), off,
                  ComponentConfig{}.with_size({pixels(220), pixels(36)})
                      .with_label("SFX").with_toggle_indicators("I", "O"));
    h.layout_only();
    CHECK(h.find("toggle_knob") != nullptr);
  }
  {
    ImmTestHarness h;
    h.begin_frame();
    size_t selected = 1;
    std::array<std::string_view, 3> options{"Low", "Medium", "High"};
    radio_group(h.context(), mk(h.root(), 0), options, selected,
                ComponentConfig{}.with_size({pixels(220), pixels(40)}));
    h.layout_only();
    CHECK(widget_entities(h) == 7); // tray plus a button and label per option
    for (int i = 0; i < 3; ++i) {
      const std::string row = "radio_" + std::to_string(i);
      CHECK(h.part_rect(row, "radio_ring").has_value());
      CHECK(h.part_rect(row, "radio_dot").has_value() == (i == 1));
      CHECK(h.part_rect(row, "radio_dash").has_value() == (i != 1));
      // The label didn't move when the ring stopped taking space in the row.
      UIComponent *label = h.find("radio_label_" + std::to_string(i));
      UIComponent *row_cmp = h.find(row);
      CHECK(label && row_cmp);
      if (label && row_cmp)
        CHECK(near(label->rect().x - row_cmp->rect().x, 40.f));
      Entity &row_ent = UICollectionHolder::getEntityForID(row_cmp->id).asE();
      CHECK(row_ent.has<HasClickListener>());
    }
  }
}

TEST(first_frame_and_tooltip_are_not_collateral) {
  {
    // A styled knob used to be positioned from last frame's rect, so its
    // first frame was wrong and tests built it twice to get a real answer.
    ImmTestHarness h;
    h.begin_frame();
    float value = 0.5f;
    slider(h.context(), mk(h.root(), 0), value,
           ComponentConfig{}.with_size({pixels(300), pixels(36)})
               .with_slider_style(SliderStyle{.handle_size = pixels(16.f),
                                              .track_thickness = pixels(8.f)}));
    h.layout_only();
    const auto knob = h.part_rect("slider_background", "slider_handle");
    UIComponent *bg = h.find("slider_background");
    CHECK(knob && bg);
    if (knob && bg)
      CHECK(near(knob->x - bg->rect().x, 0.5f * (bg->rect().width - 16.f)));
  }
  {
    ImmTestHarness h;
    h.begin_frame();
    auto bar = progress_bar(
        h.context(), mk(h.root(), 0), 0.5f,
        ComponentConfig{}.with_size({pixels(200), pixels(24)})
            .with_label("XP").with_tooltip("Experience"));
    h.layout_only();
    CHECK(bar.ent().has<HasTooltip>());
    if (bar.ent().has<HasTooltip>())
      CHECK(bar.ent().get<HasTooltip>().text == "Experience");
  }
}

TEST(widgets_whose_children_are_controls_keep_them) {
  // Named here so the boundary is a decision rather than an oversight:
  // stepper arrows and rating stars are buttons, a checkbox label is a hit
  // target, and stepper and rating text sizes the widget.
  {
    ImmTestHarness h;
    h.begin_frame();
    size_t index = 1;
    std::vector<std::string> options{"Low", "Medium", "High"};
    stepper(h.context(), mk(h.root(), 0), options, index,
            ComponentConfig{}.with_size({pixels(220), pixels(36)}));
    h.layout_only();
    CHECK(widget_entities(h) == 5);
  }
  {
    ImmTestHarness h;
    h.begin_frame();
    bool on = true;
    checkbox(h.context(), mk(h.root(), 0), on,
             ComponentConfig{}.with_size({pixels(220), pixels(36)}).with_label("Subtitles"));
    h.layout_only();
    CHECK(widget_entities(h) == 3);
  }
  {
    ImmTestHarness h;
    h.begin_frame();
    int value = 3;
    rating(h.context(), mk(h.root(), 0), value, 5,
           ComponentConfig{}.with_size({pixels(220), pixels(36)}));
    h.layout_only();
    CHECK(widget_entities(h) == 6);
  }
}

namespace {

static void build_scene(ui_test::ImmTestHarness &h) {
  h.begin_frame();
  auto &ctx = h.context();
  auto P = [&](int id, float v, float y, const char *label, ProgressBarLabelStyle st=ProgressBarLabelStyle::Percentage) {
    progress_bar(ctx, mk(h.root(), id), v, ComponentConfig{}.with_size({pixels(360),pixels(28)}).with_absolute_position(20,y).with_label(label).with_debug_name("pb"), st);
  };
  P(0,0.0f,20,"Empty");
  P(1,0.37f,60,"XP");
  P(2,0.82f,100,"Health");
  P(3,1.0f,140,"Done");
  P(4,0.55f,180,"",ProgressBarLabelStyle::None);
  float a=0.62f,b=0.25f,c=0.7f,d=0.45f,e=0.9f;
  slider(ctx, mk(h.root(),10), a, ComponentConfig{}.with_size({pixels(360),pixels(36)}).with_absolute_position(20,230).with_label("Volume").with_debug_name("sl1"));
  slider(ctx, mk(h.root(),11), b, ComponentConfig{}.with_size({pixels(360),pixels(36)}).with_absolute_position(20,280).with_debug_name("sl2"), SliderHandleValueLabelPosition::OnHandle);
  slider(ctx, mk(h.root(),12), c, ComponentConfig{}.with_size({pixels(360),pixels(36)}).with_absolute_position(20,330).with_label("Music").with_slider_style(SliderStyle{.track=Color{70,74,90,255},.fill=Color{80,170,255,255},.handle=Color{240,240,245,255},.handle_size=pixels(20.f),.track_thickness=pixels(8.f)}).with_debug_name("sl3"));
  slider(ctx, mk(h.root(),13), d, ComponentConfig{}.with_size({pixels(360),pixels(36)}).with_absolute_position(20,380).with_slider_style(SliderStyle{}).with_debug_name("sl4"), SliderHandleValueLabelPosition::OnHandle);
  slider(ctx, mk(h.root(),14), e, ComponentConfig{}.with_size({pixels(360),pixels(36)}).with_absolute_position(20,430).with_label("Bordered").with_border(Color{255,200,60,255},pixels(2)).with_debug_name("sl5"));
  progress_bar(ctx, mk(h.root(),15), 0.5f, ComponentConfig{}.with_size({pixels(360),pixels(28)}).with_absolute_position(20,490).with_label("Bordered").with_border(Color{255,200,60,255},pixels(2)).with_debug_name("pbb"));
  progress_bar(ctx, mk(h.root(),16), 0.5f, ComponentConfig{}.with_size({pixels(360),pixels(28)}).with_absolute_position(420,20).with_label("Disabled").with_disabled(true).with_debug_name("pbd"));
  float f=0.5f; slider(ctx, mk(h.root(),17), f, ComponentConfig{}.with_size({pixels(360),pixels(36)}).with_absolute_position(420,60).with_label("Disabled").with_disabled(true).with_debug_name("sld"));
  float g=0.5f; slider(ctx, mk(h.root(),18), g, ComponentConfig{}.with_size({pixels(360),pixels(36)}).with_absolute_position(420,110).with_custom_background(Color{200,30,90,255}).with_debug_name("slc"));
  progress_bar(ctx, mk(h.root(),19), 0.5f, ComponentConfig{}.with_size({pixels(360),pixels(28)}).with_absolute_position(420,160).with_label("Custom").with_custom_background(Color{200,30,90,255}).with_debug_name("pbc"));
  bool on=true, off=false;
  toggle_switch(ctx, mk(h.root(),20), on, ComponentConfig{}.with_size({pixels(220),pixels(36)}).with_absolute_position(420,220).with_label("Music"));
  toggle_switch(ctx, mk(h.root(),21), off, ComponentConfig{}.with_size({pixels(220),pixels(36)}).with_absolute_position(420,270).with_label("SFX").with_toggle_indicators("I","O"));
  size_t sel=1; std::array<std::string_view,3> opts{"Low","Medium","High"};
  auto radio_box = div(ctx, mk(h.root(),22), ComponentConfig{}.with_size({pixels(220),pixels(150)}).with_absolute_position(420,330));
  radio_group(ctx, mk(radio_box.ent(),0), opts, sel, ComponentConfig{}.with_size({pixels(220),pixels(40)}));
  bool chk=true; checkbox(ctx, mk(h.root(),23), chk, ComponentConfig{}.with_size({pixels(220),pixels(36)}).with_absolute_position(20,540).with_label("Subtitles"));
  size_t idx=1; std::vector<std::string> sopts{"Low","Medium","High"};
  stepper(ctx, mk(h.root(),24), sopts, idx, ComponentConfig{}.with_size({pixels(220),pixels(36)}).with_absolute_position(300,540));
  progress_bar(ctx, mk(h.root(),25), 0.65f, ComponentConfig{}.with_size({pixels(240),pixels(24)}).with_absolute_position(450,500).with_label("Tilted").with_rotation(12.f));
  float op=0.5f; slider(ctx, mk(h.root(),26), op, ComponentConfig{}.with_size({pixels(240),pixels(32)}).with_absolute_position(450,550).with_opacity(0.45f).with_slider_style(SliderStyle{}));
  auto clip = div(ctx, mk(h.root(),27), ComponentConfig{}.with_size({pixels(130),pixels(50)}).with_absolute_position(650,220).with_overflow(Overflow::Hidden, Axis::X).with_overflow(Overflow::Hidden, Axis::Y));
  progress_bar(ctx, mk(clip.ent(),0), 0.75f, ComponentConfig{}.with_size({pixels(300),pixels(28)}).with_label("Clipped"));
}
struct Frame {
  std::optional<RGBACapture> capture;
  std::size_t entities = 0;
  Color pixel(int x, int y) const {
    const std::size_t i = (static_cast<std::size_t>(y) * capture->width + x) * 4;
    return Color{capture->pixels[i], capture->pixels[i + 1],
                 capture->pixels[i + 2], capture->pixels[i + 3]};
  }
};

void write_shot(const Frame &frame, const char *name) {
  const char *dir = std::getenv("SHOT_DIR");
  if (!dir || !frame.capture)
    return;
  std::filesystem::create_directories(dir);
  auto png = capture_render_texture_png(graphics::get_render_texture());
  if (!png)
    return;
  std::ofstream out(std::filesystem::path(dir) / name, std::ios::binary);
  out.write(reinterpret_cast<const char *>(png->bytes.data()),
            static_cast<std::streamsize>(png->bytes.size()));
}

Frame render_scene(bool batched, const char *shot) {
  ImmTestHarness h;
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  // Steady state, so this measures the widgets and not their first frame.
  for (int i = 0; i < 3; ++i) {
    build_scene(h);
    h.layout_only();
    if (i < 2)
      h.context().render_cmds.clear();
  }
  Frame frame;
  frame.entities = widget_entities(h) + 1; // plus the root
  graphics::begin_frame();
  graphics::clear_background(Color{24, 26, 34, 255});
  if (batched)
    RenderBatched<ui_test::TestInputAction>{}.for_each_with_derived(
        h.root(), h.context(), fonts, 0.f);
  else
    RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
        h.root(), h.context(), fonts, 0.f);
  graphics::end_frame();
  frame.capture = capture_render_texture_rgba(graphics::get_render_texture());
  write_shot(frame, shot);
  return frame;
}

} // namespace

TEST(compound_widgets_render_the_same_in_both_renderers) {
  const Frame imm = render_scene(false, "after.png");
  const Frame batched = render_scene(true, "after-batched.png");
  CHECK(imm.capture.has_value() && batched.capture.has_value());
  if (!imm.capture || !batched.capture)
    return;
  printf("    scene: %zu UI entities\n", imm.entities);
  CHECK(imm.entities == batched.entities);
  // Not "close": the parts come from one geometry function, so a renderer
  // that drops or shifts a box shows up as a differing pixel. The one
  // exclusion is the tilted bar's label, where the two renderers already
  // disagreed about rotated text on main -- its boxes are inside that
  // window too, so the before/after captures are what prove those.
  std::size_t different = 0, tilted_text = 0;
  for (int y = 0; y < imm.capture->height; ++y)
    for (int x = 0; x < imm.capture->width; ++x) {
      const std::size_t i =
          (static_cast<std::size_t>(y) * imm.capture->width + x) * 4;
      if (!std::memcmp(&imm.capture->pixels[i], &batched.capture->pixels[i], 4))
        continue;
      if (x >= 440 && x <= 545 && y >= 440 && y <= 525)
        ++tilted_text;
      else
        ++different;
    }
  printf("    imm vs batched: %zu differing pixels (%zu in the tilted label)\n",
         different, tilted_text);
  CHECK(different == 0);

  // The boxes themselves, sampled where the scene puts them.
  const Color fill = imm.pixel(100, 74);   // progress fill, 37% of 360
  const Color track = imm.pixel(300, 74);  // past it
  CHECK(fill.b > 150 && fill.r < 100);
  CHECK(track.b < 110);
  const Color knob = imm.pixel(322, 348);  // styled slider knob
  CHECK(knob.r > 200 && knob.g > 200 && knob.b > 200);
  const Color switch_knob = imm.pixel(626, 238);
  CHECK(switch_knob.r > 200 && switch_knob.g > 200);
  const Color dot = imm.pixel(438, 396);   // selected radio
  CHECK(dot.b > 150);
  const Color clipped = imm.pixel(790, 234); // outside the clip box
  CHECK(clipped.r < 40 && clipped.g < 40);
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!graphics::init(config))
    return 1;
  const int result = ui_test::run_registered_tests("compound widget entities");
  graphics::shutdown();
  return result;
}
