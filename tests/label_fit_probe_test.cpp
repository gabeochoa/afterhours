#include "ui_test_harness.h"
#include <afterhours/src/plugins/e2e_testing/command_handlers.h>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using namespace afterhours::testing::ui_commands;
using ui_test::ImmTestHarness;

int main() { return ui_test::run_registered_tests("label fit probe"); }

namespace {
struct Scene {
  ImmTestHarness h;
  Entity *tab = nullptr;
  Entity *wide = nullptr;

  Scene() {
    auto made = div(h.context(), mk(h.root(), 0),
                    ComponentConfig{}
                        .with_size({pixels(120), pixels(30)})
                        .with_label("a really quite long parent path")
                        .with_font_size(pixels(20))
                        .with_text_inset(12.f, 4.f)
                        .with_text_overflow(TextOverflow::Ellipsis)
                        .with_debug_name("tab"));
    tab = &made.ent();
    auto other = div(h.context(), mk(h.root(), 1),
                     ComponentConfig{}
                         .with_size({pixels(400), pixels(30)})
                         .with_label("short")
                         .with_font_size(pixels(20))
                         .with_text_inset(12.f, 4.f)
                         .with_text_overflow(TextOverflow::Ellipsis)
                         .with_debug_name("wide"));
    wide = &other.ent();
  }
};

void check_scene(Scene &s) {
  const auto &tab = s.tab->get<HasLabel>();
  CHECK(tab.truncated);
  CHECK_APPROX(tab.measured_text_width, 310.f);
  CHECK_APPROX(tab.measured_font_size, 20.f);
  CHECK_APPROX(tab.measured_text_inset.x, 12.f);
  CHECK_APPROX(tab.measured_text_inset.y, 4.f);
  CHECK(!s.wide->get<HasLabel>().truncated);
  CHECK_APPROX(s.wide->get<HasLabel>().measured_text_width, 50.f);

  std::string xml;
  dump_ui_node(xml, *s.tab, 0);
  CHECK(xml.find("truncated=\"true\"") != std::string::npos);
  CHECK(xml.find("text_width=\"310\"") != std::string::npos);
  CHECK(xml.find("font_size=\"20\"") != std::string::npos);
  CHECK(xml.find("text_inset_x=\"12\"") != std::string::npos);
  CHECK(xml.find("text_inset_y=\"4\"") != std::string::npos);

  CHECK(check_ui_property(*s.tab, "truncated", "true").empty());
  CHECK(check_ui_property(*s.tab, "text_width", "310").empty());
  CHECK(check_ui_property(*s.tab, "font_size", "20").empty());
  CHECK(check_ui_property(*s.tab, "text_inset_x", "12").empty());
  CHECK(check_ui_property(*s.wide, "truncated", "false").empty());
  const std::string failure = check_ui_property(*s.tab, "truncated", "false");
  CHECK(failure.find("text_width=310") != std::string::npos);
  CHECK(failure.find("w=120") != std::string::npos);
  CHECK(!check_ui_property(*s.tab, "text_width", "100").empty());
}
} // namespace

TEST(immediate_renderer_records_label_fit) {
  Scene s;
  s.h.render();
  check_scene(s);
}

TEST(batched_renderer_records_the_same_label_fit) {
  Scene s;
  s.h.render_batched();
  check_scene(s);
}

TEST(fit_properties_name_a_missing_label) {
  ImmTestHarness h;
  auto plain = div(h.context(), mk(h.root(), 0),
                   ComponentConfig{}.with_size({pixels(80), pixels(20)}));
  h.layout_only();
  CHECK(check_ui_property(plain.ent(), "truncated", "false")
            .find("no label") != std::string::npos);
  CHECK(check_ui_property(plain.ent(), "text_width", "0")
            .find("no label") != std::string::npos);
}


TEST(containment_uses_the_renderers_measured_width) {
  ImmTestHarness h;
  if (!EntityHelper::has_singleton<FontManager>()) {
    Entity &e = EntityHelper::createPermanentEntity();
    auto &fm = e.addComponent<FontManager>();
    fm.load_font(UIComponent::DEFAULT_FONT, get_default_font());
    fm.load_font(UIComponent::UNSET_FONT, get_default_font());
    EntityHelper::registerSingleton<FontManager>(e);
  }
  auto made = div(h.context(), mk(h.root(), 0),
                  ComponentConfig{}
                      .with_size({pixels(200), pixels(30)})
                      .with_absolute_position(10, 10)
                      .with_label("a really quite long parent path")
                      .with_font_size(pixels(20))
                      .with_debug_name("tracked"));
  h.render();
  // The mock face can't show a narrower weighted face, so record what a
  // real renderer would: the laid-out tier fits, the base face doesn't.
  made.ent().get<HasLabel>().measured_text_width = 190.f;
  testing::PendingE2ECommand cmd;
  cmd.name = "assert_within_parents";
  testing::HandleAssertNoOverflowCommand{}.for_each_with(h.root(), cmd, 0.f);
  CHECK(cmd.is_consumed() && cmd.succeeded());
}
