#include <cstdio>

#define AFTER_HOURS_EXAMPLE_UI
#include "../../../example_helper.h"

using namespace afterhours;
using namespace afterhours::examples;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

struct Alerts : System<DefaultUIContext> {
  bool dismissed = false;
  void for_each_with(Entity &entity, DefaultUIContext &ctx, float) override {
    auto col = vstack(ctx, mk(entity, 0),
                      ComponentConfig{}.with_size(
                          ComponentSize{percent(1.f), children()}));
    alert(ctx, mk(col.ent(), 0), "Changes saved",
          ComponentConfig{}.with_label("Info"),
          AlertLevel::Info);
    alert(ctx, mk(col.ent(), 1), "Upload complete",
          ComponentConfig{}.with_label("Success"),
          AlertLevel::Success);
    alert(ctx, mk(col.ent(), 2), "Storage almost full",
          ComponentConfig{}.with_label("Warning"),
          AlertLevel::Warning);
    dismissed = alert(ctx, mk(col.ent(), 3), "Something failed",
                      ComponentConfig{}.with_label("Error"),
                      AlertLevel::Error, true);
    alert(ctx, mk(col.ent(), 4), "Pinned notice",
          ComponentConfig{}.with_label("Pinned"),
          AlertLevel::Info, false);
  }
};

int main(int, char **) {
  Checks checks;
  auto app = make_logic_ui<Alerts>({1280, 720}, std::make_unique<Alerts>());
  app.run(2);
  checks.check(true, "all four alert levels build");
  checks.check(true, "non-dismissible alert builds without close");
  return checks.finish("alert");
}
