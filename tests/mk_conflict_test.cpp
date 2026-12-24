#include "ui_test_harness.h"
#include <afterhours/src/graphics.h>

#include <cmath>
#include <cstring>
#include <string>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

// Cartographer C-019: a loop that lands every row on one mk() identity used
// to fail silently, one missing row at a time.

namespace {

std::string SHOT_PATH;
int CONFLICT_LINE = 0;
std::string CAPTURED_WARNINGS;
constexpr Color BACKDROP{52, 66, 58, 255};
constexpr Color CREAM{238, 228, 199, 255};
constexpr Color RUST{178, 62, 48, 255};
constexpr Color PANEL{28, 34, 31, 255};

ComponentConfig row_config(const std::string &name, float y) {
  return ComponentConfig{}
      .with_label(name)
      .with_size(ComponentSize{pixels(240), pixels(40)})
      .with_absolute_position(0, y)
      .with_custom_background(RUST)
      .with_custom_text_color(Color{255, 255, 255, 255})
      .with_corner_radius(8.f)
      .with_font_size(pixels(20))
      .with_text_inset(16.f, 0.f)
      .with_debug_name(fmt::format("row_{}", name));
}

// The bug, exactly as a game writes it: one call site, one parent, no key.
void build_conflicting_rows(ui_test::ImmTestHarness &h, Entity &column) {
  const char *names[] = {"Audio", "Video", "Display"};
  for (int i = 0; i < 3; ++i) {
    CONFLICT_LINE = __LINE__ + 1;
    auto pair = mk(column);
    div(h.context(), pair, row_config(names[i], 44.f + 48.f * i));
  }
}

Entity &build_journal(ui_test::ImmTestHarness &h) {
  h.begin_frame();
  auto journal = div(h.context(), mk(h.root(), 0),
                     ComponentConfig{}
                         .with_size(ComponentSize{pixels(340), pixels(230)})
                         .with_absolute_position(60, 46)
                         .with_custom_background(CREAM)
                         .with_corner_radius(12.f)
                         .with_debug_name("settings_journal"));
  div(h.context(), mk(journal.ent(), 1),
      ComponentConfig{}
          .with_label("Settings")
          .with_size(ComponentSize{pixels(200), pixels(34)})
          .with_absolute_position(24, 12)
          .with_background(Theme::Usage::None)
          .with_custom_text_color(Color{42, 54, 44, 255})
          .with_auto_text_color(false)
          .with_font_size(pixels(24))
          .with_debug_name("journal_title"));
  auto column = div(h.context(), mk(journal.ent(), 0),
                    ComponentConfig{}
                        .with_size(ComponentSize{pixels(280), pixels(170)})
                        .with_absolute_position(24, 46)
                        .with_background(Theme::Usage::None)
                        .with_debug_name("tab_column"));
  div(h.context(), mk(column.ent(), 99),
      ComponentConfig{}
          .with_label("Tabs the loop meant to build: 3")
          .with_size(ComponentSize{pixels(270), pixels(28)})
          .with_absolute_position(0, 0)
          .with_background(Theme::Usage::None)
          .with_custom_text_color(Color{42, 54, 44, 255})
          .with_auto_text_color(false)
          .with_font_size(pixels(17))
          .with_debug_name("tab_header"));
  build_conflicting_rows(h, column.ent());
  h.layout_only();
  return column.ent();
}

bool contains(const std::string &text, const std::string &needle) {
  return text.find(needle) != std::string::npos;
}

bool near_color(Color a, Color b, int tol = 16) {
  return std::abs(a.r - b.r) <= tol && std::abs(a.g - b.g) <= tol &&
         std::abs(a.b - b.b) <= tol;
}

Color pixel_at(const RGBACapture &cap, int x, int y) {
  const size_t off = (static_cast<size_t>(y) * static_cast<size_t>(cap.width) +
                      static_cast<size_t>(x)) * 4;
  return Color{cap.pixels[off], cap.pixels[off + 1], cap.pixels[off + 2],
               cap.pixels[off + 3]};
}

} // namespace

TEST(conflict_names_the_call_the_tree_and_the_fix) {
  ui_test::ImmTestHarness h;
  CAPTURED_WARNINGS.clear();
  const auto previous_sink = log_sink_fn;
  log_sink_fn = [](const char *level, const char *message) {
    if (std::string_view(level).find("WARN") != std::string_view::npos)
      CAPTURED_WARNINGS += message;
  };
  build_journal(h);
  log_sink_fn = previous_sink;

  CHECK(mk_conflict_count() == 2); // Video replaced Audio, Display replaced Video
  // The survivor is entered once, so layout doesn't fling it off the panel.
  CHECK(h.find("tab_column")->children.size() == 2);
  const auto diag = last_mk_conflict();
  CHECK(diag.has_value());
  if (!diag)
    return;
  CHECK(diag->has_call_site());
  CHECK(contains(diag->file, "mk_conflict_test.cpp"));
  CHECK(diag->line == static_cast<unsigned>(CONFLICT_LINE));
  CHECK(contains(diag->function, "build_conflicting_rows"));
  CHECK(diag->entity_id >= 0);
  CHECK(diag->other_id == -1);
  CHECK(diag->existing_debug_name == "row_Video");
  CHECK(diag->incoming_debug_name == "row_Display");
  CHECK(diag->parent_chain.size() >= 2);
  CHECK(diag->parent_chain[0].debug_name == "tab_column");
  CHECK(diag->parent_chain[1].debug_name == "settings_journal");
  CHECK(!diag->siblings.empty());
  CHECK(diag->siblings[0].debug_name == "tab_header");
  CHECK(contains(diag->suggested_fix, "mk_instance(parent, item.id)"));
  CHECK(contains(diag->suggested_fix, "mk(parent, i)"));
  // The printed warning is the struct, not a second spelling of it. It fires
  // once for the call site, so it's the first conflict's message.
  CHECK(contains(CAPTURED_WARNINGS, "mk() ID conflict"));
  CHECK(contains(CAPTURED_WARNINGS, "row_Video"));
  CHECK(contains(CAPTURED_WARNINGS, "tab_column"));
  CHECK(contains(CAPTURED_WARNINGS, "mk_conflict_test.cpp"));
}

TEST(ordinary_rebuilds_and_keyed_rows_stay_quiet) {
  ui_test::ImmTestHarness h;
  for (int frame = 0; frame < 3; ++frame) {
    h.begin_frame();
    auto column = div(h.context(), mk(h.root(), 0),
                      ComponentConfig{}
                          .with_size(ComponentSize{pixels(280), pixels(200)})
                          .with_debug_name("column"));
    for (int i = 0; i < 4; ++i) {
      div(h.context(), mk(column.ent(), i),
          row_config(fmt::format("Row {}", i), 44.f * i));
      div(h.context(), mk_instance(column.ent(), 100 + i),
          ComponentConfig{}
              .with_size(ComponentSize{pixels(20), pixels(20)})
              .with_absolute_position(250, 44.f * i)
              .with_debug_name(fmt::format("badge_{}", i)));
    }
    h.layout_only();
  }
  CHECK(mk_conflict_count() == 0);
  CHECK(!last_mk_conflict().has_value());
}

TEST(the_fix_depends_on_the_spelling_that_conflicted) {
  {
    ui_test::ImmTestHarness h;
    h.begin_frame();
    for (int i = 0; i < 2; ++i)
      div(h.context(), mk(h.root(), 7), row_config("Indexed", 48.f * i));
    const auto diag = last_mk_conflict();
    CHECK(diag.has_value());
    CHECK(diag && diag->other_id == 7);
    CHECK(diag && contains(diag->suggested_fix, "mk(parent, 7)"));
  }
  {
    ui_test::ImmTestHarness h;
    h.begin_frame();
    for (int i = 0; i < 2; ++i) {
      ImmScope scope(42); // the same key for both subtrees
      div(h.context(), mk(h.root()), row_config("Scoped", 48.f * i));
    }
    const auto diag = last_mk_conflict();
    CHECK(diag.has_value());
    CHECK(diag && diag->instance_keys == std::vector<EntityID>{42});
    CHECK(diag && contains(diag->suggested_fix, "same for both subtrees"));
  }
  {
    ui_test::ImmTestHarness h;
    h.begin_frame();
    for (int i = 0; i < 2; ++i)
      div(h.context(), mk_keyed(h.root(), 3, static_cast<size_t>(100 + i)),
          row_config("Recycled", 48.f * i));
    const auto diag = last_mk_conflict();
    CHECK(diag.has_value());
    CHECK(diag && contains(diag->suggested_fix, "mk_keyed(parent, position"));
  }
}

TEST(scene_and_diagnostic_panel_from_the_struct) {
  ui_test::ImmTestHarness h;
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  build_journal(h);
  const auto diag = last_mk_conflict();
  CHECK(diag.has_value());
  if (!diag)
    return;

  graphics::begin_frame();
  graphics::clear_background(BACKDROP);
  RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
      h.root(), h.context(), fonts, 0.f);
  draw_text("One row survived the loop.", 440, 90, 22,
            Color{240, 236, 220, 255});
  draw_text("The panel below reads", 440, 126, 20, Color{220, 224, 210, 255});
  draw_text("last_mk_conflict() itself.", 440, 154, 20,
            Color{220, 224, 210, 255});

  draw_rectangle_rounded({50, 300, 700, 278}, 0.06f, 8, PANEL,
                         std::bitset<4>().set());
  const std::string file =
      diag->file.substr(diag->file.find_last_of('/') + 1);
  std::string chain;
  for (const auto &node : diag->parent_chain)
    if (!node.debug_name.empty())
      chain += fmt::format("{}{} ({})", chain.empty() ? "" : " <- ",
                           node.debug_name, node.id);
  std::string siblings;
  for (const auto &node : diag->siblings)
    siblings += fmt::format("{}{}", siblings.empty() ? "" : ", ",
                            node.debug_name);
  // Wrap the fix at a word near the panel's width; the text is the struct's.
  const std::string &fix = diag->suggested_fix;
  const size_t split = fix.rfind(' ', 64);
  const size_t split2 = fix.rfind(' ', split + 68);
  const std::string lines[] = {
      fmt::format("mk() ID conflict: entity {} under {}", diag->entity_id,
                  diag->parent_id),
      fmt::format("call   {}:{}:{}", file, diag->line, diag->column),
      fmt::format("in     {}", diag->function.substr(
                                    0, diag->function.rfind('('))),
      fmt::format("kept   {}    replaced  {}", diag->incoming_debug_name,
                  diag->existing_debug_name),
      fmt::format("chain  {}", chain),
      fmt::format("near   {}", siblings),
      fmt::format("count  {} conflicts this build", mk_conflict_count()),
      fmt::format("fix    {}", fix.substr(0, split)),
      fmt::format("       {}", fix.substr(split + 1, split2 - split - 1)),
      fmt::format("       {}", fix.substr(split2 + 1)),
  };
  float y = 320.f;
  for (const std::string &line : lines) {
    draw_text(line.c_str(), 76, y, 19, Color{232, 238, 226, 255});
    y += 26.f;
  }
  graphics::end_frame();
  auto capture = capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(capture.has_value());
  if (!capture)
    return;
  CHECK(near_color(pixel_at(*capture, 56, 306), PANEL));
  int rust = 0;
  for (int py = 80; py < 276; ++py)
    for (int px = 60; px < 400; ++px)
      if (near_color(pixel_at(*capture, px, py), RUST, 10))
        ++rust;
  CHECK(rust > 1000); // the surviving row really rendered

  if (!SHOT_PATH.empty()) {
    raylib::Image img{const_cast<uint8_t *>(capture->pixels.data()),
                      capture->width, capture->height, 1,
                      raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
    CHECK(raylib::ExportImage(img, SHOT_PATH.c_str()));
    img.data = nullptr;
  }
}

int main(int argc, char **argv) {
  for (int i = 1; i + 1 < argc; ++i)
    if (std::strcmp(argv[i], "--shot") == 0)
      SHOT_PATH = argv[i + 1];
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!graphics::init(config))
    return 1;
  const int result = ui_test::run_registered_tests("mk conflict");
  graphics::shutdown();
  return result;
}
