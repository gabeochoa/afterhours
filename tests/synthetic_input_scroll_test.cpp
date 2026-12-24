// Synthetic wheel through real HandleScrollInput, no e2e.
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
#error "this test is the non-e2e proof; do not compile it with the e2e macro"
#endif
#define AFTER_HOURS_USE_NONE 1
#define FMT_HEADER_ONLY
#include <fmt/format.h>

#include <afterhours/ah.h>
#include <afterhours/src/plugins/autolayout.h>
#include <afterhours/src/plugins/ui/imm_components.h>
#include <afterhours/src/plugins/ui/systems.h>

#include <cstdio>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
namespace synth = afterhours::synthetic_input;

static int checks_run = 0;
static int checks_passed = 0;
static void check(bool cond, const char *expr, int line) {
  ++checks_run;
  if (cond)
    ++checks_passed;
  else
    std::fprintf(stderr, "  FAIL: %s (line %d)\n", expr, line);
}
#define CHECK(expr) check((expr), #expr, __LINE__)

int main() {
  std::printf("=== synthetic wheel through HandleScrollInput ===\n\n");
  auto &coll = UICollectionHolder::get().collection;

  Entity &tm = EntityHelper::createPermanentEntity();
  tm.addComponent<TextMeasureCache>().set_measure_function(
      [](std::string_view text, std::string_view, float font_size, float) {
        return Vector2Type{static_cast<float>(text.size()) * font_size * 0.5f,
                           font_size};
      });
  EntityHelper::registerSingleton<TextMeasureCache>(tm);
  Entity &res = EntityHelper::createPermanentEntity();
  res.addComponent<window_manager::ProvidesCurrentResolution>(
      window_manager::Resolution{800, 600});
  EntityHelper::registerSingleton<window_manager::ProvidesCurrentResolution>(
      res);

  Entity &ctx_entity = coll.createEntity();
  auto &ctx = ctx_entity.addComponent<DefaultUIContext>();
  ctx.screen_width = 800;
  ctx.screen_height = 600;
  Entity &root = coll.createEntity();
  root.addComponent<UIComponent>(root.id);
  root.addComponent<AutoLayoutRoot>();
  root.get<UIComponent>().set_desired_width(pixels(800));
  root.get<UIComponent>().set_desired_height(pixels(600));

  auto view = div(ctx, mk(root, 0),
                  ComponentConfig{}
                      .with_size({pixels(200), pixels(200)})
                      .with_absolute_position(0, 0)
                      .with_overflow(Overflow::Scroll));
  coll.merge_entity_arrays();
  EntityID max_id = 0;
  for (const auto &e : coll.get_entities())
    if (e)
      max_id = std::max(max_id, e->id);
  std::vector<Entity *> mapping(static_cast<size_t>(max_id) + 1, nullptr);
  for (const auto &e : coll.get_entities())
    if (e)
      mapping[static_cast<size_t>(e->id)] = e.get();
  AutoLayout::autolayout(root.get<UIComponent>(), {800, 600}, mapping, false,
                         1.f);
  for (const auto &e : coll.get_entities())
    if (e && e->has<UIComponent>())
      e->get<UIComponent>().was_rendered_to_screen = true;

  auto &scroll = view.ent().get<HasScrollView>();
  scroll.content_size = {800, 2000};
  HandleScrollInput<DefaultAction> handler;
  handler.context = &ctx;
  const auto frame = [&] {
    ctx.mouse.pos = input::get_mouse_position();
    handler.for_each_with(view.ent(), view.ent().get<UIComponent>(), scroll,
                          1.f / 60.f);
  };

  CHECK(!synth::post(synth::MouseWheel{0.f, -1.f}));
  CHECK(scroll.scroll_target.y == 0.f);

  synth::arm();
  CHECK(synth::begin_frame());
  CHECK(synth::post(synth::MouseMove{50.f, 50.f}));
  CHECK(synth::post(synth::MouseWheel{0.f, -1.f}));
  frame();
  CHECK(scroll.scroll_target.y == 20.f); // one notch, natural direction

  CHECK(synth::begin_frame());
  frame();
  CHECK(scroll.scroll_target.y == 20.f);

  for (int i = 0; i < 200; ++i) {
    synth::begin_frame();
    synth::post(synth::MouseWheel{0.f, -1.f});
    frame();
  }
  CHECK(scroll.scroll_target.y == 1800.f); // content 2000 - viewport 200
  for (int i = 0; i < 200; ++i) {
    synth::begin_frame();
    synth::post(synth::MouseWheel{0.f, 1.f});
    frame();
  }
  CHECK(scroll.scroll_target.y == 0.f);

  CHECK(synth::begin_frame());
  CHECK(synth::post(synth::Key{keys::LEFT_SHIFT, true, true}));
  CHECK(synth::post(synth::MouseWheel{0.f, -1.f}));
  frame();
  CHECK(scroll.scroll_target.x == 20.f);
  CHECK(scroll.scroll_target.y == 0.f);

  CHECK(synth::begin_frame());
  CHECK(synth::post(synth::Key{keys::LEFT_SHIFT, false}));
  CHECK(synth::post(synth::MouseMove{500.f, 500.f}));
  CHECK(synth::post(synth::MouseWheel{0.f, -1.f}));
  frame();
  CHECK(scroll.scroll_target.y == 0.f);

  synth::disarm();
  std::printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}
