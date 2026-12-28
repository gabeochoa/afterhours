#include "ui_test_harness.h"
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/ui/source_selection.h>

#include <filesystem>
#include <format>
#include <string>
#include <vector>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using namespace afterhours::ui::source_selection;

namespace {
ComponentConfig text(float x, float y, float w, const std::string &label,
                     Color color, float size = 16.f) {
  return ComponentConfig{}
      .with_size({pixels(w), pixels(24)})
      .with_absolute_position(x, y)
      .with_skip_grid_snap(true)
      .with_transparent_bg()
      .with_label(label)
      .with_font_size(pixels(size))
      .with_text_inset(0.f)
      .with_alignment(TextAlignment::Left)
      .with_custom_text_color(color);
}
} // namespace

TEST(selection_stays_painted_after_its_start_is_culled) {
  std::string source_text;
  const std::vector<std::string> code = {
      "const auto rows = visible_rows(viewport);",
      "if (!controller.dragging) return;",
      "controller.drag(rows, pointer, measure);",
      "const auto copy = controller.copy();",
      "if (copy.status == CopyStatus::TooLarge) refuse();",
      "paint(controller.rects(rows, measure));",
      "scroll_to_item(list, controller.head.line);",
      "return copy.text;"};
  for (size_t line = 0; line < 1000; ++line) {
    source_text += std::format("\t{}  // {}", code[line % code.size()], line);
    source_text += line % 2 ? "\r\n" : "\n";
  }

  Controller controller;
  controller.bind(memory_source("repo-a/large.cpp@abc", source_text));
  controller.anchor = {12, 5};
  controller.head = {487, 24};
  controller.has_caret = true;
  const CopyResult copy = controller.copy();
  CHECK(copy.status == CopyStatus::Ok);
  CHECK(copy.lines_read == 476);
  CHECK(copy.text.find("\r\n") != std::string::npos);
  CHECK(copy.text.find('\t') != std::string::npos);

  std::vector<Row> rows;
  for (size_t line = 480; line < 493; ++line) {
    const float y = 104.f + static_cast<float>(line - 480) * 24.f;
    rows.push_back(make_row(line, 0, controller.read_line(line)->text,
                            RectangleType{56, y, 648, 22}, 132));
  }
  const auto measure = [](const std::string &value) {
    return measure_text(get_default_font(), value.c_str(), 16.f, 1.f).x;
  };
  const auto highlights = controller.rects(rows, measure);
  CHECK(highlights.size() == 8);
  CHECK(highlights.front().line == 480);
  CHECK(highlights.back().line == 487);

  ui_test::ImmTestHarness h;
  h.context().screen_width = 760;
  h.context().screen_height = 480;
  h.begin_frame();
  div(h.context(), mk(h.root(), 0),
      ComponentConfig{}
          .with_size({pixels(704), pixels(424)})
          .with_absolute_position(28, 28)
          .with_skip_grid_snap(true)
          .with_custom_background(Color{20, 26, 37, 255})
          .with_corner_radius(12.f));
  div(h.context(), mk(h.root(), 1),
      text(56, 48, 360, "large.cpp", Color{226, 232, 240, 255}, 19));
  div(h.context(), mk(h.root(), 2),
      text(560, 50, 140, "1,000 lines", Color{148, 163, 184, 255}, 15));

  int slot = 10;
  for (const SelectionRect &highlight : highlights)
    div(h.context(), mk(h.root(), slot++),
        ComponentConfig{}
            .with_size({pixels(highlight.rect.width),
                        pixels(highlight.rect.height)})
            .with_absolute_position(highlight.rect.x, highlight.rect.y)
            .with_skip_grid_snap(true)
            .with_custom_background(Color{20, 83, 90, 255})
            .with_corner_radius(3.f));
  for (const Row &row : rows) {
    div(h.context(), mk(h.root(), slot++),
        text(72, row.rect.y + 1, 44, std::to_string(row.line + 1),
             Color{100, 116, 139, 255}, 14));
    div(h.context(), mk(h.root(), slot++),
        text(row.text_x, row.rect.y + 1, 560, row.display_text,
             row.line <= 487 ? Color{226, 232, 240, 255}
                             : Color{148, 163, 184, 255}));
  }
  div(h.context(), mk(h.root(), slot++),
      text(56, 424, 640,
           "Selected lines 13-488 - the start is 468 rows above this window",
           Color{94, 234, 212, 255}, 15));
  h.layout_only();

  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  graphics::begin_frame();
  graphics::clear_background(Color{13, 17, 23, 255});
  RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
      h.root(), h.context(), fonts, 0.f);
  graphics::end_frame();
  auto capture = capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(capture.has_value());
  if (!capture)
    return;
  int selected = 0;
  for (size_t o = 0; o + 3 < capture->pixels.size(); o += 4)
    if (capture->pixels[o] < 35 && capture->pixels[o + 1] > 65 &&
        capture->pixels[o + 1] < 100 && capture->pixels[o + 2] > 70 &&
        capture->pixels[o + 2] < 110)
      ++selected;
  CHECK(selected > 20000);
  raylib::Image img{const_cast<uint8_t *>(capture->pixels.data()),
                    capture->width, capture->height, 1,
                    raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
  CHECK(raylib::ExportImage(img, "/tmp/fh-084.png"));
  CHECK(std::filesystem::exists("/tmp/fh-084.png"));
  img.data = nullptr;
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 760;
  config.height = 480;
  if (!graphics::init(config))
    return 1;
  const int result = ui_test::run_registered_tests("source selection pixels");
  graphics::shutdown();
  return result;
}
