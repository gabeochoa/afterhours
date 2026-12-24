#include "ui_test_harness.h"

#include <string>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {

Entity *find_entity(ImmTestHarness &h, const std::string &name) {
  UIComponent *cmp = h.find(name);
  if (!cmp)
    return nullptr;
  auto opt = UICollectionHolder::getEntityForID(cmp->id);
  if (!opt.valid())
    return nullptr;
  return &opt.asE();
}

bool same_color(Color a, Color b) {
  return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

bool icon_color_is(ImmTestHarness &h, Color expected) {
  Entity *icon = find_entity(h, "alert_icon");
  if (!icon)
    return false;
  for (const auto &call : h.drawn("rectangle_rounded")) {
    if (call.entity_id == icon->id && same_color(call.color, expected))
      return true;
  }
  return false;
}

// A titled alert answers to "<title> alert" now, so the caller says which
// alert it means. Finding a bare "alert" only worked while every alert on
// a screen shared that name.
void check_inside_root(ImmTestHarness &h, const std::string &name,
                       const std::string &root_name = "alert") {
  UIComponent *root = h.find(root_name);
  UIComponent *child = h.find(name);
  CHECK(root != nullptr);
  CHECK(child != nullptr);
  if (!root || !child)
    return;
  const RectangleType rr = root->rect();
  const RectangleType cr = child->rect();
  CHECK(cr.width > 0.f && cr.height > 0.f);
  CHECK(cr.x >= rr.x - 1.f && cr.y >= rr.y - 1.f);
  CHECK(cr.x + cr.width <= rr.x + rr.width + 1.f);
  CHECK(cr.y + cr.height <= rr.y + rr.height + 1.f);
}

} // namespace

TEST(levels_render_distinct_icon_colors) {
  const std::array<std::pair<AlertLevel, Color>, 4> LEVELS{{
      {AlertLevel::Info, Color{130, 179, 255, 255}},
      {AlertLevel::Success, Color{43, 126, 87, 255}},
      {AlertLevel::Warning, Color{178, 116, 23, 255}},
      {AlertLevel::Error, Color{192, 57, 71, 255}},
  }};
  for (const auto &[level, expected] : LEVELS) {
    ImmTestHarness h;
    h.begin_frame();
    alert(h.context(), mk(h.root(), 0), "Body text", ComponentConfig{}, level);
    h.render();
    CHECK(icon_color_is(h, expected));
    Entity *root = find_entity(h, "alert");
    CHECK(root != nullptr);
    if (root) {
      CHECK(root->has<HasAccessibility>());
      if (root->has<HasAccessibility>()) {
        const auto &acc = root->get<HasAccessibility>();
        CHECK(acc.role == AccessibleRole::Text);
        CHECK(acc.value.find("info") != std::string::npos ||
              acc.value.find("success") != std::string::npos ||
              acc.value.find("warning") != std::string::npos ||
              acc.value.find("error") != std::string::npos);
        CHECK(acc.value.find("Body text") != std::string::npos);
      }
    }
  }
}

TEST(title_and_message) {
  ImmTestHarness h;
  h.begin_frame();
  alert(h.context(), mk(h.root(), 0), "Body text",
        ComponentConfig{}.with_label("Saved").with_debug_name("my_alert"),
        AlertLevel::Success);
  h.layout_only();
  Entity *title = find_entity(h, "alert_title");
  Entity *message = find_entity(h, "alert_message");
  CHECK(title != nullptr);
  CHECK(message != nullptr);
  if (title)
    CHECK(title->get<HasLabel>().label == "Saved");
  if (message)
    CHECK(message->get<HasLabel>().label == "Body text");
  CHECK(h.find("my_alert") != nullptr);
}

TEST(message_only_and_empty_shell) {
  ImmTestHarness h;
  h.begin_frame();
  alert(h.context(), mk(h.root(), 0), "Only message");
  h.layout_only();
  CHECK(h.find("alert_title") == nullptr);
  Entity *message = find_entity(h, "alert_message");
  CHECK(message != nullptr);
  if (message)
    CHECK(message->get<HasLabel>().label == "Only message");

  ImmTestHarness empty;
  empty.begin_frame();
  alert(empty.context(), mk(empty.root(), 0), "");
  empty.layout_only();
  CHECK(empty.find("alert") != nullptr);
  CHECK(empty.find("alert_icon") != nullptr);
  CHECK(empty.find("alert_message") != nullptr);
  UIComponent *root = empty.find("alert");
  CHECK(root != nullptr);
  if (root) {
    const RectangleType rr = root->rect();
    CHECK(rr.width > 0.f && rr.height > 0.f);
  }
}

TEST(dismiss_click_returns_true) {
  ImmTestHarness h;
  bool dismissed = false;
  for (int frame = 0; frame < 2; frame++) {
    h.begin_frame();
    if (frame == 1) {
      Entity *close = find_entity(h, "alert_close");
      CHECK(close != nullptr);
      if (close)
        close->get<HasClickListener>().down = true;
    }
    dismissed = alert(h.context(), mk(h.root(), 0), "Dismiss me",
                      ComponentConfig{}, AlertLevel::Info, true);
    h.layout_only();
    if (frame == 0)
      CHECK(!dismissed);
  }
  CHECK(dismissed);
}

TEST(non_dismissible_has_no_close) {
  ImmTestHarness h;
  h.begin_frame();
  bool dismissed = alert(h.context(), mk(h.root(), 0), "Stay",
                         ComponentConfig{}, AlertLevel::Warning, false);
  h.layout_only();
  CHECK(!dismissed);
  CHECK(h.find("alert_close") == nullptr);
}

TEST(disabled_close_is_noop) {
  ImmTestHarness h;
  h.begin_frame();
  bool dismissed = alert(
      h.context(), mk(h.root(), 0), "Disabled",
      ComponentConfig{}.with_disabled(true), AlertLevel::Error, true);
  h.layout_only();
  CHECK(!dismissed);
  Entity *close = find_entity(h, "alert_close");
  CHECK(close != nullptr);
  if (close)
    CHECK(!close->has<HasClickListener>());
}

TEST(geometry_within_root) {
  ImmTestHarness h;
  h.begin_frame();
  alert(h.context(), mk(h.root(), 0), "Body text",
        ComponentConfig{}.with_label("Title"), AlertLevel::Error, true);
  h.layout_only();
  check_inside_root(h, "alert_icon", "Title alert");
  check_inside_root(h, "alert_title", "Title alert");
  check_inside_root(h, "alert_message", "Title alert");
  check_inside_root(h, "alert_close", "Title alert");
}

TEST(custom_colors_and_size_respected) {
  ImmTestHarness h;
  const Color CUSTOM{10, 20, 30, 255};
  h.begin_frame();
  alert(h.context(), mk(h.root(), 0), "Custom",
        ComponentConfig{}
            .with_size(ComponentSize{pixels(400), pixels(100)})
            .with_custom_background(CUSTOM)
            .with_padding(Padding::all(pixels(20.f))),
        AlertLevel::Info, false);
  h.render();
  UIComponent *root = h.find("alert");
  CHECK(root != nullptr);
  if (root) {
    const RectangleType rr = root->rect();
    CHECK_APPROX(rr.width, 400.f);
    CHECK_APPROX(rr.height, 100.f);
  }
  Entity *root_entity = find_entity(h, "alert");
  CHECK(root_entity != nullptr);
  if (root_entity) {
    bool found = false;
    for (const auto &call : h.drawn("rectangle_rounded")) {
      if (call.entity_id == root_entity->id &&
          same_color(call.color, CUSTOM))
        found = true;
    }
    CHECK(found);
  }
}

TEST(caller_font_reaches_text_and_long_messages_wrap) {
  ImmTestHarness h;
  h.begin_frame();
  alert(h.context(), mk(h.root(), 0),
        "This message is much too long to fit on one line inside a narrow "
        "alert, so the alert has to grow taller instead of clipping it.",
        ComponentConfig{}
            .with_label("Heads up")
            .with_size(ComponentSize{pixels(320), children()})
            .with_font("probe-font", 18.f),
        AlertLevel::Warning, true);
  h.layout_only();
  Entity *title = find_entity(h, "alert_title");
  Entity *message = find_entity(h, "alert_message");
  Entity *close = find_entity(h, "alert_close");
  CHECK(title && message && close);
  if (!title || !message || !close)
    return;
  CHECK(title->get<UIComponent>().font_name == "probe-font");
  CHECK(message->get<UIComponent>().font_name == "probe-font");
  CHECK(message->get<HasLabel>().text_overflow == TextOverflow::Wrap);
  // Short text used to pin both labels at 50px, while long text clipped.
  CHECK(h.find("alert_title")->rect().height < 40.f);
  CHECK(h.find("alert_message")->rect().height > 36.f);
  CHECK(close->has<HasAccessibility>());
  if (close->has<HasAccessibility>()) {
    CHECK(close->get<HasAccessibility>().role == AccessibleRole::Button);
    CHECK(close->get<HasAccessibility>().name == "Dismiss alert");
  }
  check_inside_root(h, "alert_message", "Heads up alert");
  check_inside_root(h, "alert_close", "Heads up alert");
}

TEST(alert_chrome_scales_with_resolution) {
  const auto icon_at = [](window_manager::Resolution res) {
    ImmTestHarness h;
    h.context().screen_width = res.width;
    h.context().screen_height = res.height;
    h.begin_frame();
    alert(h.context(), mk(h.root(), 0), "Scaled");
    h.layout_only(false, res);
    return h.find("alert_icon")->rect().width;
  };
  const float small = icon_at({854, 480});
  const float large = icon_at({1920, 1080});
  CHECK(large > small * 1.8f);
}

int main() { return ui_test::run_registered_tests("alert_test"); }
