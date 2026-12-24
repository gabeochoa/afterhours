// core_hygiene_single_render_test.cpp
// Built with AFTERHOURS_SINGLE_RENDER_PASS (see tests/Makefile), because
// that's the configuration where things used to vanish: the define drops
// the const render pass, and LambdaRenderSystem only overrode the const
// once(), so flipping it deleted every lambda render system silently.
// Against main the lambda count here was 0.

#include <cstdio>
#include <string>

#include <afterhours/src/ecs.h>
#include <afterhours/src/plugins/lambda_system.h>

using namespace afterhours;

static int checks_run = 0;
static int checks_passed = 0;
static void check(bool cond, const std::string &what) {
  checks_run++;
  if (cond) checks_passed++;
  else fprintf(stderr, "  FAIL: %s\n", what.c_str());
}

struct Ball : BaseComponent { int drawn = 0; };

int main() {
#if !defined(AFTERHOURS_SINGLE_RENDER_PASS)
  fprintf(stderr, "this test must be built with the define\n");
  return 1;
#else
  EntityCollection ec;
  EntityHelper::set_default_collection(&ec);
  auto &e = ec.createEntity();
  e.addComponent<Ball>();
  ec.merge_entity_arrays();

  struct Passes : System<Ball> {
    int plain = 0, plain_each = 0;
    mutable int constant = 0, constant_each = 0;
    void once(float) override { plain++; }
    void once(float) const override { constant++; }
    void for_each_with(Entity &, Ball &, float) override { plain_each++; }
    void for_each_with(const Entity &, const Ball &, float) const override {
      constant_each++;
    }
  };
  auto passes = std::make_unique<Passes>();
  Passes &p = *passes;
  int lambda = 0;
  SystemManager sm;
  sm.register_render_system(std::move(passes));
  sm.register_render_system(make_render_system([&](float dt) {
    lambda++;
    check(dt > 0.f, "the lambda gets the frame's dt");
  }));
  sm.render_all(0.016f);
  check(lambda == 1, "a lambda render system survives the single pass");
  check(p.plain == 1 && p.plain_each == 1,
        "the non-const pass is the one that runs");
  check(p.constant == 0 && p.constant_each == 0,
        "const overrides really don't, which SystemBase now says out loud");
  sm.render_all(0.016f);
  check(lambda == 2 && p.plain == 2, "and it runs once per frame, not twice");
  EntityHelper::set_default_collection(nullptr);
  printf("core_hygiene_single_render_test: %d/%d checks passed\n",
         checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
#endif
}
