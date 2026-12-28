#include "ui_test_harness.h"
#include <afterhours/src/plugins/ui/source_selection.h>

#include <format>
#include <map>
#include <string>
#include <vector>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using namespace afterhours::ui::source_selection;

namespace {
float measure(const std::string &text) {
  size_t graphemes = 0;
  for (size_t at = 0; at < text.size();) {
    at = next_grapheme_end(text, at);
    ++graphemes;
  }
  return static_cast<float>(graphemes) * 8.f;
}
} // namespace

TEST(copy_is_byte_exact_bounded_and_refuses_instead_of_truncating) {
  Controller controller;
  controller.bind(memory_source(
      "repo-a/src/main.cpp@abc",
      "alpha_éλ\tvalue\r\nsecond\tline\n\nthird"));
  controller.read_chunk_lines = 1;
  controller.anchor = {0, 6};
  controller.head = {3, 3};
  controller.has_caret = true;

  const CopyResult copy = controller.copy();
  CHECK(copy.status == CopyStatus::Ok);
  CHECK(copy.text == "éλ\tvalue\r\nsecond\tline\n\nthi");
  CHECK(copy.lines_read == 4);

  controller.copy_limit = copy.text.size();
  CHECK(controller.copy().status == CopyStatus::Ok);
  controller.copy_limit = copy.text.size() - 1;
  const CopyResult refused = controller.copy();
  CHECK(refused.status == CopyStatus::TooLarge);
  CHECK(refused.text.empty());

  controller.copy_limit = 1024;
  std::stop_source stop;
  stop.request_stop();
  CHECK(controller.copy(stop.get_token()).status == CopyStatus::Cancelled);

  bool open = true;
  controller.source.still_valid = [&] { return open; };
  open = false;
  CHECK(controller.copy().status == CopyStatus::Unavailable);
}

TEST(a_broken_source_is_invalid_not_a_shorter_copy) {
  Controller controller;
  controller.source.identity = "broken";
  controller.source.line_count = 3;
  controller.source.read_lines = [](size_t first, size_t) {
    return ReadResult{{{first + 1, "wrong", "\n"}}, {}};
  };
  controller.anchor = {0, 0};
  controller.head = {2, 1};
  controller.has_caret = true;
  const CopyResult copy = controller.copy();
  CHECK(copy.status == CopyStatus::Invalid);
  CHECK(copy.text.empty());
}

TEST(tabs_soft_wraps_and_multi_click_share_source_positions) {
  Controller controller;
  controller.bind(memory_source("one", "a\tbeta_gamma delta\nnext"));
  const std::vector<Row> rows = {
      make_row(0, 0, "a\tbeta_", RectangleType{0, 0, 300, 20}, 40),
      make_row(0, 7, "gamma delta", RectangleType{0, 20, 300, 20}, 40),
      make_row(1, 0, "next", RectangleType{0, 40, 300, 20}, 40)};
  CHECK(rows[0].display_text == "a   beta_");
  const auto after_tab = position_at(rows, {72, 10}, measure);
  CHECK((after_tab && *after_tab == Position{0, 2}));

  controller.anchor = {0, 2};
  controller.head = {0, 15};
  controller.has_caret = true;
  const auto rects = controller.rects(rows, measure);
  CHECK(rects.size() == 2);
  CHECK(rects[0].rect.x == 72.f);
  CHECK(rects[1].rect.x == 40.f);
  CHECK(rects[1].rect.width == 64.f);

  CHECK(controller.press(rows, {56, 30}, measure, 1.f));
  CHECK(controller.press(rows, {56, 30}, measure, 1.1f));
  CHECK((controller.anchor == Position{0, 2}));
  CHECK((controller.head == Position{0, 12}));
  CHECK(controller.press(rows, {56, 30}, measure, 1.2f));
  CHECK((controller.anchor == Position{0, 0}));
  CHECK((controller.head == Position{0, 18}));

  CHECK(controller.press(rows, {56, 50}, measure, 2.f, true));
  CHECK((controller.anchor == Position{0, 0}));
  CHECK((controller.head == Position{1, 2}));
}

TEST(empty_intermediate_lines_still_show_a_selection) {
  Controller controller;
  controller.bind(memory_source("empty", "a\n\nb"));
  controller.anchor = {0, 0};
  controller.head = {2, 1};
  controller.has_caret = true;
  const std::vector<Row> rows = {
      make_row(0, 0, "a", RectangleType{0, 0, 200, 20}, 20),
      make_row(1, 0, "", RectangleType{0, 20, 200, 20}, 20),
      make_row(2, 0, "b", RectangleType{0, 40, 200, 20}, 20)};
  const auto rects = controller.rects(rows, measure);
  CHECK(rects.size() == 3);
  CHECK(rects[1].line == 1);
  CHECK(rects[1].rect.width == 4.f);
}

TEST(keyboard_motion_uses_graphemes_words_and_source_lines) {
  Controller controller;
  controller.bind(memory_source("keys", "éλ alpha_beta\nxy\nlast line"));
  controller.set_caret({0, 0});
  CHECK(controller.move(Motion::Right));
  CHECK((controller.head == Position{0, 2}));
  CHECK(controller.move(Motion::Down));
  CHECK((controller.head == Position{1, 1}));
  CHECK(controller.move(Motion::LineEnd));
  CHECK(controller.move(Motion::Right));
  CHECK((controller.head == Position{2, 0}));
  CHECK(controller.move(Motion::WordRight));
  CHECK((controller.head == Position{2, 4}));
  CHECK(controller.move(Motion::WordLeft));
  CHECK((controller.head == Position{2, 0}));
  controller.set_caret({0, 8});
  CHECK(controller.move(Motion::Down));
  CHECK((controller.head == Position{1, 2}));
  CHECK(controller.move(Motion::Down));
  CHECK((controller.head == Position{2, 6}));
  CHECK(controller.move(Motion::DocumentStart));
  CHECK(controller.move(Motion::DocumentEnd, true));
  CHECK((controller.anchor == Position{0, 0}));
  CHECK((controller.head == Position{2, 9}));
  CHECK(controller.copy().text == "éλ alpha_beta\nxy\nlast line");
}

TEST(edge_drag_scrolls_only_inside_the_edge_zones) {
  Controller controller;
  controller.dragging = true;
  HasScrollView scroll;
  scroll.viewport_size = Vector2Type{500, 200};
  scroll.content_size = {500, 20000};
  scroll.scroll_to({0, 1000});
  const RectangleType viewport{0, 100, 500, 200};
  CHECK(!controller.edge_autoscroll(scroll, viewport, {100, 200}, .05f));
  CHECK(scroll.scroll_offset.y == 1000.f);
  CHECK(controller.edge_autoscroll(scroll, viewport, {100, 292}, .05f));
  CHECK(scroll.scroll_offset.y == 1030.f);
  CHECK(controller.edge_autoscroll(scroll, viewport, {100, 108}, .025f));
  CHECK(scroll.scroll_offset.y == 1015.f);
  controller.release();
  CHECK(!controller.edge_autoscroll(scroll, viewport, {100, 292}, .05f));
}

TEST(selection_survives_a_real_virtual_list_window) {
  std::string text;
  std::vector<size_t> starts;
  for (size_t line = 0; line < 1000; ++line) {
    starts.push_back(text.size());
    text += std::format("line {:04} alpha_beta\tvalue", line);
    text += line % 2 ? "\r\n" : "\n";
  }
  Controller controller;
  controller.bind(memory_source("repo-a/large.cpp@abc", text));
  controller.read_chunk_lines = 64;

  ui_test::ImmTestHarness h;
  std::map<size_t, Entity *> built;
  Entity *list = nullptr;
  const auto build = [&] {
    built.clear();
    auto result = virtual_list(
        h.context(), mk(h.root(), 0), 1000, 20.f,
        [&](size_t line, Entity &row) { built[line] = &row; },
        ComponentConfig{}
            .with_size(ComponentSize{pixels(560), pixels(200)})
            .with_virtual_list_overscan(2)
            .with_debug_name("source_rows"));
    list = &result.ent();
  };
  const auto geometry = [&] {
    std::vector<Row> rows;
    const float offset = list->get<HasScrollView>().scroll_offset.y;
    for (const auto &[line, entity] : built) {
      RectangleType rect = entity->get<UIComponent>().rect();
      rect.y -= offset;
      const auto source_line = controller.read_line(line);
      rows.push_back(make_row(line, 0, source_line->text, rect, rect.x + 60));
    }
    return rows;
  };
  const auto row_at = [](const std::vector<Row> &rows, size_t line) {
    return std::find_if(rows.begin(), rows.end(),
                        [&](const Row &row) { return row.line == line; });
  };

  h.begin_frame();
  build();
  h.layout_only();
  list->get<HasScrollView>().viewport_size = Vector2Type{560, 200};
  auto rows = geometry();
  CHECK(rows.size() < 40);
  const auto first = row_at(rows, 2);
  CHECK(first != rows.end());
  CHECK(controller.press(
      rows, {first->text_x + 40, first->rect.y + 10}, measure, 1.f));
  CHECK((controller.anchor == Position{2, 5}));

  auto &scroll = list->get<HasScrollView>();
  scroll.scroll_offset.y = scroll.scroll_target.y = 900.f * 20.f;
  h.begin_frame();
  build();
  h.layout_only();
  rows = geometry();
  CHECK(rows.size() < 40);
  CHECK(row_at(rows, 2) == rows.end());
  const auto last = row_at(rows, 905);
  CHECK(last != rows.end());
  CHECK(controller.drag(rows, {last->text_x + 80, last->rect.y + 10},
                        measure));
  controller.release();
  CHECK((controller.head == Position{905, 10}));

  const CopyResult copy = controller.copy();
  const size_t begin = starts[2] + 5;
  const size_t end = starts[905] + 10;
  CHECK(copy.status == CopyStatus::Ok);
  CHECK(copy.text == text.substr(begin, end - begin));
  CHECK(copy.lines_read == 904);

  scroll.scroll_offset.y = scroll.scroll_target.y = 0.f;
  h.begin_frame();
  build();
  h.layout_only();
  rows = geometry();
  const auto rects = controller.rects(rows, measure);
  CHECK(!rects.empty());
  CHECK(rects.front().line == 2);
  CHECK(rects.front().rect.x == row_at(rows, 2)->text_x + 40.f);
}

TEST(binding_another_source_clears_the_old_selection) {
  Controller controller;
  controller.bind(memory_source("a", "one\ntwo"));
  controller.set_caret({0, 1});
  controller.bind(memory_source("a", "one\ntwo"));
  CHECK(controller.has_caret);
  controller.bind(memory_source("b", "other"));
  CHECK(!controller.has_caret);
  CHECK(!controller.has_selection());
}

int main() { return ui_test::run_registered_tests("source selection"); }
