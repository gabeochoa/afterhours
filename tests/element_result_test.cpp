
#include "ui_test_harness.h"
#include <afterhours/src/graphics.h>

#include <array>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <type_traits>
#include <vector>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

static_assert(std::is_default_constructible_v<ElementResult>);
static_assert(std::is_copy_assignable_v<ElementResult>);
static_assert(std::is_move_assignable_v<ElementResult>);
static_assert(std::is_copy_constructible_v<ElementResult>);

namespace {

const char *kNames[] = {"Design", "Music", "Games",
                        "Cooking", "Travel", "Code"};
constexpr size_t kChips = 6;

std::array<ElementResult, kChips> build_chips(ImmTestHarness &h,
                                              int selected) {
  auto panel = div(h.context(), mk(h.root(), 0),
                   ComponentConfig{}
                       .with_size(ComponentSize{pixels(760), pixels(220)})
                       .with_absolute_position(20.f, 40.f)
                       .with_custom_background(Color{30, 37, 52, 255})
                       .with_corner_radius(14.f)
                       .with_debug_name("panel"));
  label(h.context(), mk(panel.ent(), 0), "Pick a few topics",
        ComponentConfig{}
            .with_size(ComponentSize{pixels(400), pixels(36)})
            .with_absolute_position(28.f, 24.f)
            .with_font_size(pixels(26))
            .with_custom_text_color(Color{235, 240, 250, 255}));
  auto row = div(h.context(), mk(panel.ent(), 1),
                 ComponentConfig{}
                     .with_size(ComponentSize{pixels(704), pixels(120)})
                     .with_absolute_position(28.f, 84.f)
                     .with_flex_direction(FlexDirection::Row)
                     .with_wrap()
                     .with_gap(pixels(12))
                     .with_transparent_bg());
  std::array<ElementResult, kChips> chips;
  for (size_t i = 0; i < kChips; i++) {
    const bool on = static_cast<int>(i) == selected || i == 0;
    chips[i] = button(
        h.context(), mk(row.ent(), static_cast<EntityID>(i)),
        ComponentConfig{}
            .with_size(ComponentSize{pixels(150), pixels(48)})
            .with_label(kNames[i])
            .with_font_size(pixels(18))
            .with_custom_background(on ? Color{94, 234, 212, 255}
                                       : Color{52, 64, 88, 255})
            .with_custom_text_color(on ? Color{10, 24, 28, 255}
                                       : Color{220, 228, 242, 255})
            .with_margin(Margin{.bottom = pixels(12)})
            .with_corner_radius(24.f)
            .with_debug_name(std::string("chip_") + kNames[i]));
  }
  return chips;
}

bool press_fires(ImmTestHarness &h, const ElementResult &target, float x,
                 float y) {
  auto &ctx = h.context();
  ctx.mouse.pos = input::MousePosition{x, y};
  ctx.mouse.left_down = true;
  ctx.mouse.just_pressed = true;
  ctx.mouse.press_moved = false;
  ctx.set_hot(ctx.ROOT);
  ctx.set_active(ctx.ROOT);
  ResolveHitTarget<ui_test::TestInputAction> resolver;
  resolver.context = &ctx;
  resolver.resolve();
  HandleClicks<ui_test::TestInputAction> clicks;
  clicks.context = &ctx;
  for (const auto &e : UICollectionHolder::get().collection.get_entities()) {
    if (!e || !e->has<UIComponent>() || !e->has<HasClickListener>())
      continue;
    clicks.for_each_with(*e, e->get<UIComponent>(),
                         e->get<HasClickListener>(), 0.f);
  }
  return target.ent().get<HasClickListener>().down;
}

} // namespace

TEST(chips_live_in_an_array_and_still_work) {
  ImmTestHarness h;
  h.begin_frame();
  auto chips = build_chips(h, 2);
  h.layout_only();

  CHECK(chips.size() == kChips);
  std::vector<EntityID> ids;
  for (size_t i = 0; i < kChips; i++) {
    CHECK(chips[i].live());
    CHECK(chips[i].id() == chips[i].ent().id);
    CHECK(chips[i].cmp().rect().width == 150.f);
    CHECK(chips[i].ent().get<UIComponentDebug>().name() ==
          std::string("chip_") + kNames[i]);
    ids.push_back(chips[i].id());
  }
  std::sort(ids.begin(), ids.end());
  CHECK(std::unique(ids.begin(), ids.end()) == ids.end());
  CHECK(chips[4].cmp().rect().y > chips[0].cmp().rect().y + 40.f);
  CHECK(chips[4].cmp().rect().x == chips[0].cmp().rect().x);

  const auto third = chips[2].cmp().rect();
  CHECK(press_fires(h, chips[2], third.x + third.width / 2,
                    third.y + third.height / 2));
  CHECK(!chips[1].ent().get<HasClickListener>().down);

  std::vector<ElementResult> grown;
  grown.resize(kChips);
  CHECK(!grown[0].live());
  for (size_t i = 0; i < kChips; i++)
    grown[i] = chips[i];
  CHECK(grown[5].id() == chips[5].id());
  std::map<std::string, ElementResult> by_name;
  for (size_t i = 0; i < kChips; i++)
    by_name[kNames[i]] = chips[i];
  CHECK(by_name["Games"].id() == chips[2].id());
  ElementResult later;
  later = chips[1];
  later = chips[3];
  CHECK(later.id() == chips[3].id());
  std::swap(grown[0], grown[1]);
  CHECK(grown[0].id() == chips[1].id());
}

TEST(an_empty_result_says_so) {
  ElementResult none;
  CHECK(!none);
  CHECK(!none.live());
  CHECK(!none.resolve().valid());
  CHECK(none.id() == -1);
  CHECK(none.handle().is_invalid());
  std::array<ElementResult, 3> slots;
  for (const auto &slot : slots)
    CHECK(!slot.live());
}

TEST(a_retired_widget_stops_resolving_even_when_its_id_comes_back) {
  ImmTestHarness h;
  h.begin_frame();
  auto chips = build_chips(h, 2);
  h.layout_only();
  const EntityID gone_id = chips[2].id();
  const EntityHandle gone_handle = chips[2].handle();
  CHECK(chips[2].live());

  chips[2].ent().cleanup = true;
  CHECK(!chips[2].live());
  CHECK(chips[2].resolve().valid());
  CHECK(chips[1].live());

  UICollectionHolder::get().collection.cleanup();
  CHECK(!chips[2].live());
  CHECK(chips[2].id() == gone_id); // historical, and named as such

  Entity &fresh = UICollectionHolder::get().collection.createEntity();
  fresh.addComponent<UIComponent>(fresh.id);
  std::printf("    retired id %d slot %u gen %u, fresh id %d slot %u gen %u\n",
              gone_id, gone_handle.slot, gone_handle.gen, fresh.id,
              UICollectionHolder::get()
                  .collection.handle_for(fresh)
                  .slot,
              UICollectionHolder::get().collection.handle_for(fresh).gen);
  CHECK(!chips[2].live());
  CHECK(!chips[2].resolve().valid());
  ElementResult now{true, fresh};
  CHECK(now.live());
  CHECK(&now.ent() == &fresh);
  CHECK(chips[0].live() && chips[5].live());
}

TEST(the_retirement_sweep_is_what_stored_results_are_about) {
  ImmTestHarness h;
  h.begin_frame();
  auto chips = build_chips(h, 2);
  h.layout_only();
  CHECK(chips[3].live());

  const size_t grace = ui_retire_grace_frames;
  for (size_t frame = 0; frame <= grace + 1; frame++)
    retire_unbuilt_ui_elements();
  UICollectionHolder::get().collection.cleanup();
  for (const auto &chip : chips)
    CHECK(!chip.live());
}

TEST(a_handle_knows_which_collection_it_came_from) {
  ImmTestHarness h;
  h.begin_frame();
  auto chips = build_chips(h, 2);
  h.layout_only();

  Entity &outside = EntityHelper::createEntity();
  outside.addComponent<UIComponent>(outside.id);
  ElementResult result{true, outside};
  CHECK(result.live());
  CHECK(&result.ent() == &outside);
  CHECK(result.id() == outside.id);
  for (const auto &chip : chips)
    CHECK(&chip.ent() != &outside);

  outside.cleanup = true;
  EntityHelper::get_default_collection().cleanup();
  CHECK(!result.live());
  CHECK(chips[0].live());
}

TEST(data_bool_decorate_and_restyle_keep_working) {
  ImmTestHarness h;
  h.begin_frame();
  auto chips = build_chips(h, 2);
  h.layout_only();

  std::vector<ElementResult> carried;
  carried.resize(4);
  carried[0] = ElementResult{true, chips[0].ent(), 0.5f};
  carried[1] = ElementResult{false, chips[1].ent(), 7};
  carried[2] = ElementResult{true, chips[2].ent(), true};
  carried[3] = ElementResult{true, chips[3].ent(), std::bitset<4>{0b1010}};
  CHECK(carried[0] && carried[0].as<float>() == 0.5f);
  CHECK(!carried[1] && carried[1].as<int>() == 7);
  CHECK(carried[2].as<bool>());
  CHECK(carried[3].as<unsigned long>() == 0b1010ul);
  chips[0].ent().cleanup = true;
  CHECK(!carried[0].live());
  CHECK(carried[0].as<float>() == 0.5f);

  int decorated = 0;
  chips[4].decorate([&](Entity &e) {
    decorated++;
    CHECK(e.id == chips[4].id());
  });
  CHECK(decorated == 1);
  chips[4].restyle(h.context(), ComponentConfig{}.with_custom_background(
                                    Color{200, 40, 40, 255}));
  CHECK(chips[4].ent().has<HasColor>());

  h.begin_frame();
  auto [title, body] = vsplit(h.context(), mk(h.root(), 9),
                              {pixels(36), expand(1.f)});
  CHECK(title.live() && body.live());
  CHECK(title.id() != body.id());
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 320;
  if (!graphics::init(config))
    return 1;
  const int result = ui_test::run_registered_tests("element result");
  graphics::shutdown();
  return result;
}
