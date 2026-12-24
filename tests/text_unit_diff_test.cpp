// text_unit_diff_test.cpp
// Per-unit text motion compared units by index, so inserting a word at
// the front re-animated everything after it, a deleted word vanished
// between frames, the easing was a hard-coded quad, and two thousand
// characters needed eighty seconds of stagger before the last one
// started.
//
// The state cases drive update_text_units directly; the pixel cases
// render the real batched path at a frozen mid-crossfade, since "the old
// word is still on screen" is a claim about paint. AH_UNIT_SHOT=<path>
// writes that frame as a PNG.

#define AFTER_HOURS_ENABLE_E2E_TESTING
#include "ui_test_harness.h"

#include <afterhours/src/graphics.h>

#include <cmath>
#include <cstdlib>
#include <string>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {
const Color kBg{236, 238, 242, 255};
const Color kInk{18, 22, 30, 255};
bool near(float a, float b, float eps = 1e-3f) {
  return std::fabs(a - b) < eps;
}

// A bare entity with unit motion, for the cases that are about identity
// and timing rather than paint.
struct Units {
  Entity *e;
  explicit Units(TextUnitMotion cfg) : e(&EntityHelper::createEntity()) {
    EntityHelper::merge_entity_arrays();
    e->addComponent<HasTextUnitMotion>().cfg = cfg;
  }
  ~Units() {
    e->cleanup = true;
    EntityHelper::cleanup();
  }
  HasTextUnitMotion &st() { return e->get<HasTextUnitMotion>(); }
  void show(const std::string &s) { update_text_units(*e, s); }
  void advance(float dt) { e->get<motion::HasTracks>().advance(dt); }
  void settle() {
    for (auto &[k, tr] : e->get<motion::HasTracks>().floats)
      tr.advance(10.f);
  }
  bool active(size_t i) {
    auto &f = e->get<motion::HasTracks>().floats;
    auto it = f.find(unit_key(i, UnitProp::Opacity));
    return it != f.end() && it->second.active();
  }
};

TextUnitMotion words() {
  TextUnitMotion m;
  m.unit = TextUnit::Word;
  m.stagger = 0.f;
  m.duration = 0.4f;
  return m;
}
} // namespace

// The inventory's own check. Index comparison called every one of these
// units changed, because each had moved one place to the right.
TEST(an_inserted_prefix_remaps_the_suffix) {
  Units u(words());
  u.show("two three four");
  u.settle();
  u.show("one two three four");
  CHECK(u.st().exits.empty());
  CHECK(u.active(0));                       // "one" is new
  CHECK(!u.active(1) && !u.active(2) && !u.active(3));
  CHECK(near(unit_draw(*u.e, 3).opacity, 1.f));

  // And a suffix that's still arriving carries on from where it was,
  // rather than starting again under its new index.
  Units v(words());
  v.show("two three");
  v.advance(0.1f);
  const float before = unit_draw(*v.e, 1).opacity;
  CHECK(before > 0.f && before < 1.f);
  v.show("one two three");
  CHECK(near(unit_draw(*v.e, 2).opacity, before));
  CHECK(v.active(2));
  v.advance(0.1f);
  CHECK(unit_draw(*v.e, 2).opacity > before);
}

// Prefix and suffix alone can't see a kept word in a changed middle.
TEST(the_middle_is_diffed_not_replaced_wholesale) {
  Units u(words());
  u.show("alpha bravo charlie delta echo");
  u.settle();
  u.show("alpha xray charlie yankee echo");
  CHECK(!u.active(0) && !u.active(2) && !u.active(4)); // charlie stayed
  CHECK(u.active(1) && u.active(3));
  CHECK(u.st().exits.size() == 2);
  if (u.st().exits.size() == 2)
    CHECK(u.st().exits[0].text == "bravo" && u.st().exits[1].text == "delta");

  // Reordering keeps a common subsequence rather than nothing.
  Units v(words());
  v.show("one two three four");
  v.settle();
  v.show("one three two four");
  int kept = 0;
  for (size_t i = 0; i < 4; i++)
    kept += v.active(i) ? 0 : 1;
  CHECK(kept == 3);
}

TEST(a_removed_unit_fades_and_then_leaves) {
  Units u(words());
  u.show("score 1240 points");
  u.settle();
  u.show("score 1860 points");
  CHECK(u.st().exits.size() == 1);
  if (u.st().exits.empty())
    return;
  const size_t key = u.st().exits[0].key;
  CHECK(u.st().exits[0].text == "1240");
  CHECK(near(unit_draw_at(*u.e, key).opacity, 1.f));
  u.advance(0.2f); // half of the duration
  const float leaving = unit_draw_at(*u.e, key).opacity;
  const float arriving = unit_draw(*u.e, 1).opacity;
  printf("    mid-crossfade: old %.2f, new %.2f\n", leaving, arriving);
  CHECK(leaving > 0.f && leaving < 0.5f);
  CHECK(arriving > 0.5f && arriving < 1.f);
  CHECK(text_units_active(*u.e));
  u.settle();
  u.show("score 1860 points"); // same text still prunes the ghost
  CHECK(u.st().exits.empty());
  CHECK(u.e->get<motion::HasTracks>().floats.count(key) == 0);
}

TEST(the_stagger_is_capped_however_long_the_label_is) {
  for (auto order : {StaggerOrder::Forward, StaggerOrder::Reverse,
                     StaggerOrder::CenterOut, StaggerOrder::Random}) {
    float worst = 0.f;
    for (size_t i = 0; i < 2000; i++)
      worst = std::max(worst, stagger_delay(i, 2000, 0.04f, order, 0, 1.f));
    CHECK(worst <= 1.f + 1e-4f);
    CHECK(worst > 0.9f); // capped, not collapsed to nothing
  }
  // Short labels keep the step they asked for, and no cap means no cap.
  CHECK(near(stagger_delay(4, 5, 0.04f, StaggerOrder::Forward, 0, 1.f), 0.16f));
  CHECK(near(stagger_delay(1999, 2000, 0.04f, StaggerOrder::Forward, 0, 0.f),
             79.96f, 0.01f));

  Units u(TextUnitMotion{}); // defaults: chars, 0.04 step, 1s cap
  u.show(std::string(2000, 'x'));
  CHECK(u.st().units.size() == 2000);
  u.advance(1.f + 0.35f + 0.01f);
  CHECK(!text_units_active(*u.e));
  CHECK(near(unit_draw(*u.e, 1999).opacity, 1.f));
}

TEST(the_mode_decides_how_a_unit_travels) {
  // Unset is the timeline this always used: ease_out_quad puts a unit
  // three quarters of the way there at half time.
  Units d(words());
  d.show("hello");
  d.advance(0.2f);
  CHECK(near(unit_draw(*d.e, 0).opacity, 0.75f));

  // A timeline plays as written, and duration stops applying.
  TextUnitMotion slow = words();
  slow.mode = motion::Timeline{.keys = {{0.f, 0.f}, {2.f, 1.f}}};
  Units t(slow);
  t.show("hello");
  t.advance(0.4f);
  CHECK(near(unit_draw(*t.e, 0).opacity, 0.2f));

  // A bouncy spring overshoots the travel, which no quad ever did, while
  // the opacity stays inside its ends.
  TextUnitMotion bouncy = words();
  bouncy.from_y = 20.f;
  bouncy.mode = motion::Spring::bouncy();
  Units s(bouncy);
  s.show("hello");
  bool overshot = false, opacity_sane = true;
  for (int i = 0; i < 200; i++) {
    s.advance(0.01f);
    overshot |= unit_draw(*s.e, 0).y < -0.5f;
    const float o = unit_draw(*s.e, 0).opacity;
    opacity_sane &= o >= 0.f && o <= 1.f;
  }
  CHECK(overshot);
  CHECK(opacity_sane);
  CHECK(near(unit_draw(*s.e, 0).y, 0.f, 0.05f));
}

TEST(instant_leaves_no_ghosts) {
  Units u(words());
  u.show("score 1240 points");
  u.settle();
  motion::set_instant(true);
  u.show("score 1860 points");
  motion::set_instant(false);
  CHECK(u.st().exits.empty());
  CHECK(near(unit_draw(*u.e, 1).opacity, 1.f));
}

TEST(empty_text_at_both_ends) {
  Units u(words());
  u.show("");
  CHECK(u.st().units.empty());
  u.show("hello there");
  CHECK(u.active(0) && u.active(1));
  u.settle();
  u.show("");
  CHECK(u.st().units.empty());
  CHECK(u.st().exits.size() == 2); // the line fades out rather than cutting
}

namespace {
// The real label, through config and the batched renderer.
struct Scene {
  ImmTestHarness h;
  std::string label;
  Entity *ent = nullptr;
  explicit Scene(std::string s) : label(std::move(s)) {}
  void frame() {
    h.begin_frame();
    div(h.context(), mk(h.root(), 9),
        ComponentConfig{}
            .with_size(ComponentSize{pixels(520), pixels(30)})
            .with_absolute_position(40, 42)
            .with_transparent_bg()
            .with_label("the number changed, half way through")
            .with_font(UIComponent::DEFAULT_FONT, pixels(19))
            .with_custom_text_color(kInk)
            .with_alignment(TextAlignment::Left));
    ent = &div(h.context(), mk(h.root(), 0),
               ComponentConfig{}
                   .with_size(ComponentSize{pixels(520), pixels(70)})
                   .with_absolute_position(40, 90)
                   .with_transparent_bg()
                   .with_label(label)
                   .with_font(UIComponent::DEFAULT_FONT, pixels(40))
                   .with_custom_text_color(kInk)
                   .with_alignment(TextAlignment::Left)
                   .with_unit_motion(words()))
               .ent();
    h.layout_only();
  }
  void advance(float dt) { ent->get<motion::HasTracks>().advance(dt); }
  RGBACapture render() {
    auto *fonts = EntityHelper::get_singleton_cmp<FontManager>();
    graphics::begin_frame();
    graphics::clear_background(kBg);
    RenderBatched<ui_test::TestInputAction>{}.for_each_with_derived(
        h.root(), h.context(), *fonts, 0.f);
    graphics::end_frame();
    auto c = capture_render_texture_rgba(graphics::get_render_texture());
    return c ? *c : RGBACapture{};
  }
};

// Ink, and pixels that differ, inside the label's own band.
int dark(const RGBACapture &c) {
  int n = 0;
  for (int y = 85; y < 175; y++)
    for (int x = 35; x < 580; x++) {
      const size_t i = (static_cast<size_t>(y) * c.width + x) * 4;
      if (c.pixels[i] < 190)
        n++;
    }
  return n;
}
int differing(const RGBACapture &a, const RGBACapture &b) {
  int n = 0;
  for (int y = 85; y < 175; y++)
    for (int x = 35; x < 580; x++) {
      const size_t i = (static_cast<size_t>(y) * a.width + x) * 4;
      if (std::abs(int(a.pixels[i]) - int(b.pixels[i])) > 12)
        n++;
    }
  return n;
}
void dump_shot(const RGBACapture &c) {
  const char *path = std::getenv("AH_UNIT_SHOT");
  if (!path || c.width == 0)
    return;
  RGBACapture out;
  out.width = 560;
  out.height = 230;
  out.pixels.resize(static_cast<size_t>(out.width) * out.height * 4);
  for (int y = 0; y < out.height; y++)
    for (int x = 0; x < out.width; x++)
      for (int k = 0; k < 4; k++)
        out.pixels[(static_cast<size_t>(y) * out.width + x) * 4 + k] =
            c.pixels[(static_cast<size_t>(y) * c.width + x) * 4 + k];
  raylib::Image img{out.pixels.data(), out.width, out.height, 1,
                    raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
  raylib::ExportImage(img, path);
}
} // namespace

// Mid-crossfade the frame is neither the old text nor the new one, which
// only happens if both numbers are actually being painted.
TEST(the_crossfade_paints_both_numbers) {
  Scene s("Score 1240 points");
  s.frame();
  s.advance(10.f);
  s.frame();
  const RGBACapture before = s.render();

  s.label = "Score 1860 points";
  s.frame();
  s.advance(0.10f);
  const RGBACapture mid = s.render();
  dump_shot(mid);

  s.advance(10.f);
  s.frame(); // prunes the ghost
  const RGBACapture after = s.render();

  printf("    ink before %d, mid %d, after %d; mid differs from before "
         "in %d px and from after in %d px\n",
         dark(before), dark(mid), dark(after), differing(before, mid),
         differing(after, mid));
  CHECK(dark(before) > 500 && dark(after) > 500);
  CHECK(differing(before, after) > 200); // the numbers really are different
  CHECK(differing(before, mid) > 200);
  CHECK(differing(after, mid) > 200);
  CHECK(s.ent->get<HasTextUnitMotion>().exits.empty());
}

// Clearing a label fades it out instead of cutting to blank.
TEST(a_cleared_label_still_paints_its_ghosts) {
  Scene s("Score 1240 points");
  s.frame();
  s.advance(10.f);
  s.label = "";
  s.frame();
  s.advance(0.08f);
  const RGBACapture mid = s.render();
  CHECK(dark(mid) > 200);
  s.advance(10.f);
  s.frame();
  CHECK(dark(s.render()) == 0);
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!graphics::init(config))
    return 1;
  auto &fonts_entity = EntityHelper::createPermanentEntity();
  auto &fonts = fonts_entity.addComponent<FontManager>();
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  EntityHelper::registerSingleton<FontManager>(fonts_entity);
  auto &cache = fonts_entity.addComponent<TextMeasureCache>();
  cache.set_measure_function([](std::string_view text,
                                std::string_view font_name, float font_size,
                                float spacing) {
    auto *fm = EntityHelper::get_singleton_cmp<FontManager>();
    return measure_text(fm->get_font(std::string(font_name)),
                        std::string(text).c_str(), font_size, spacing);
  });
  EntityHelper::registerSingleton<TextMeasureCache>(fonts_entity);
  const int result = ui_test::run_registered_tests("text unit diff");
  graphics::shutdown();
  return result;
}
