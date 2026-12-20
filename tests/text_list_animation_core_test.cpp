// Lite item 46: text, virtual-list and animation cores behind borrowed
// callbacks. These pin the spellings the adapters have to keep working
// (a free function, a stateful functor, a container the widget did not
// accept before, a custom storage, a six-component track) and the
// behaviour that would change first if a core stopped being the same
// algorithm: line breaks, paste breaks, a dropdown's copied options, a
// measured list asking only for the rows it invalidated.

#include "ui_test_harness.h"

#include <afterhours/src/plugins/animation.h>
#include <afterhours/src/plugins/ui/curved_text.h>
#include <afterhours/src/plugins/ui/text_input/utils.h>

#include <array>
#include <bitset>
#include <cmath>
#include <deque>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;
namespace ti = afterhours::text_input;
namespace uid = afterhours::ui::detail;

namespace {

float ten_px(const std::string &s) { return static_cast<float>(s.size()) * 10.f; }

float ten_px_view(std::string_view s) {
  return static_cast<float>(s.size()) * 10.f;
}

struct CountingMeasure {
  int calls = 0;
  float operator()(const std::string &s) {
    calls++;
    return static_cast<float>(s.size()) * 10.f;
  }
};

struct CountingViewMeasure {
  int calls = 0;
  float operator()(std::string_view s) {
    calls++;
    return static_cast<float>(s.size()) * 10.f;
  }
};

Entity &child(Entity &parent, size_t i) {
  return UICollectionHolder::getEntityForID(
             parent.get<UIComponent>().children[i])
      .asE();
}

std::vector<std::string> child_labels(Entity &parent) {
  std::vector<std::string> out;
  for (EntityID id : parent.get<UIComponent>().children) {
    Entity &e = UICollectionHolder::getEntityForID(id).asE();
    out.push_back(e.has<HasLabel>() ? e.get<HasLabel>().label : "");
  }
  return out;
}

bool near(float a, float b) { return std::fabs(a - b) < 0.01f; }

template <typename Track> void run(Track &track, float total) {
  for (float t = 0.f; t < total - 1e-6f; t += 1.f / 60.f)
    track.advance(std::min(1.f / 60.f, total - t));
}

} // namespace

TEST(function_ref_borrows_rather_than_copies) {
  FunctionRef<float(const std::string &)> free_fn = ten_px;
  CHECK(free_fn("abcd") == 40.f);

  auto *pointer = &ten_px;
  FunctionRef<float(const std::string &)> through_pointer = pointer;
  CHECK(through_pointer("ab") == 20.f);

  CountingMeasure counting;
  FunctionRef<float(const std::string &)> borrowed = counting;
  CHECK(borrowed("a") == 10.f);
  CHECK(borrowed("ab") == 20.f);
  CHECK(counting.calls == 2);

  const auto constant = [](std::string_view s) {
    return static_cast<double>(s.size());
  };
  FunctionRef<float(const std::string &)> converted = constant;
  CHECK(converted("abc") == 3.f);

  std::function<float(const std::string &)> owned = ten_px;
  FunctionRef<float(const std::string &)> from_function = owned;
  CHECK(from_function("abc") == 30.f);

  int hits = 0;
  auto returns_a_value = [&](int by) { return hits += by; };
  FunctionRef<void(int)> discarding = returns_a_value;
  discarding(3);
  CHECK(hits == 3);

  int value = 1;
  FunctionRef<void(int &)> mutating = [](int &v) { v++; };
  mutating(value);
  CHECK(value == 2);

  FunctionRef<void()> empty;
  CHECK(!empty);
  FunctionRef<void()> nothing = nullptr;
  CHECK(!nothing);
}

TEST(every_measure_spelling_breaks_the_same_lines) {
  const std::string text = "aaa bbb ccc\ndddddddddd ee";
  const auto want = uid::wrap_text_to_width(text, 70.f, ten_px);
  CHECK(want.size() == 4);

  CountingMeasure counting;
  CHECK(uid::wrap_text_to_width(text, 70.f, counting) == want);
  CHECK(counting.calls > 0);

  const auto lambda = [](const std::string &s) {
    return static_cast<float>(s.size()) * 10.f;
  };
  CHECK(uid::wrap_text_to_width(text, 70.f, lambda) == want);
  CHECK(uid::wrap_text_to_width(text, 70.f, std::function<float(
                                                 const std::string &)>(ten_px)) ==
        want);
  // A generic lambda, which is what the renderers build so one measure
  // answers both a string and a view.
  CHECK(uid::wrap_text_to_width(
            text, 70.f,
            [](const auto &s) { return static_cast<float>(s.size()) * 10.f; }) ==
        want);

  const auto lines = uid::wrap_lines(text, 70.f, counting);
  CHECK(lines.size() == want.size());
  for (size_t i = 0; i < lines.size(); i++)
    CHECK(text.substr(lines[i].begin, lines[i].end - lines[i].begin) ==
          want[i]);

  CHECK(ellipsize_text("hello world", 60.f, ten_px) == "hel...");
  CHECK(fit_text_prefix("hello", 25.f, counting) == 2);

  const auto metrics = uid::measure_wrapped(
      "one two three", 50.f, [](const std::string &s) {
        return Vector2Type{static_cast<float>(s.size()) * 10.f, 20.f};
      });
  CHECK(metrics.line_count == 3);
  CHECK(metrics.height == 60.f);
}

TEST(weighted_runs_and_selection_go_through_the_core) {
  using colors::FontWeight;
  const auto weighted = [](const std::string &s, FontWeight w) {
    return static_cast<float>(s.size()) * (w == FontWeight::Bold ? 20.f : 10.f);
  };
  const std::vector<TextSpan> runs{
      {"AB ", Color{255, 0, 0, 255}, FontWeight::Regular, std::nullopt},
      {"CDEFGH", Color{0, 0, 255, 255}, FontWeight::Bold, std::nullopt}};

  const auto cut = uid::ellipsize_runs(runs, 110.f, weighted);
  std::string joined;
  for (const auto &run : cut)
    joined += run.text;
  CHECK(joined == "AB C...");
  CHECK(cut.size() == 2 && cut[1].weight == FontWeight::Bold);

  const auto wrapped = uid::wrap_runs_to_width(runs, 70.f, weighted);
  CHECK(wrapped.size() > 1);
  float width = 0.f;
  const auto offsets = uid::text_run_offsets(wrapped[0], weighted, width);
  CHECK(offsets.size() == wrapped[0].size());
  CHECK(width <= 70.f);

  const auto metrics = uid::measure_wrapped_runs(runs, 70.f, weighted, 16.f, 20.f);
  CHECK(metrics.line_count == static_cast<int>(wrapped.size()));
  CHECK(metrics.height == 20.f * static_cast<float>(wrapped.size()));

  const auto block = uid::wrap_runs_to_width(
      std::vector<TextSpan>{{"abcd\nefgh", Color{255, 255, 255, 255},
                                  FontWeight::Regular, std::nullopt}},
      1e9f,
      [](const std::string &s, FontWeight) { return ten_px(s); });
  CHECK(text_selection::byte_offset_at(block, Vector2Type{20.f, 30.f}, 20.f,
                                       ten_px) == 7);
  const auto rects = text_selection::selection_rects(
      block, text_selection::Range{2, 7}, Vector2Type{5.f, 5.f}, 20.f, ten_px);
  CHECK(rects.size() == 2);
  CHECK(rects[0].x == 25.f && rects[0].width == 20.f);
  CHECK(rects[1].x == 5.f && rects[1].width == 20.f);
}

TEST(layout_cache_and_selectable_text_keep_their_mapping) {
  ti::TextLayoutCache cache;
  CountingViewMeasure counting;
  cache.rebuild("aaa bbb ccc", 70.f, 20.f, counting);
  // rebuild takes its measure by value, as it always has, so the copy is
  // the one that was asked.
  CHECK(counting.calls == 0);
  CHECK(cache.line_count() == 2);
  CHECK(cache.line(1).source_offset == 8);
  CHECK(cache.line_text("aaa bbb ccc", 1) == "ccc");

  CHECK(ti::offset_at_point(cache, "aaa bbb ccc", Vector2Type{10.f, 25.f},
                            20.f, ten_px) == 9);
  const auto rects = ti::selection_rects(cache, "aaa bbb ccc", 2, 9,
                                         Vector2Type{0.f, 0.f}, 20.f,
                                         ten_px_view);
  CHECK(rects.size() == 2);

  HasSelectableText selectable;
  CHECK(selectable_text::refresh_layout(selectable, "aaa bbb ccc", 70.f, 16.f,
                                        20.f, 1.f, ten_px_view));
  CHECK(!selectable_text::refresh_layout(selectable, "aaa bbb ccc", 70.f,
                                         16.f, 20.f, 1.f, ten_px_view));
  CHECK(selectable_text::offset_at(selectable.layout, "aaa bbb ccc",
                                   Vector2Type{10.f, 25.f}, 20.f,
                                   TextAlignment::Left, 70.f, ten_px) == 9);
  CHECK(selectable_text::selection_rects(
            selectable.layout, "aaa bbb ccc", text_selection::Range{2, 9},
            Vector2Type{0.f, 0.f}, 20.f, TextAlignment::Left, 70.f, ten_px)
            .size() == 2);

  const auto glyphs = layout_text_on_arc(
      "abc", 0.f, 0.f, ArcText{.radius = 100.f}, ten_px_view);
  CHECK(glyphs.size() == 3);
  CHECK(glyphs[1].angle_deg > glyphs[0].angle_deg);
}

namespace {

struct CountingStorage {
  std::string data;
  int inserts = 0;
  int erases = 0;

  CountingStorage() = default;
  explicit CountingStorage(const std::string &s) : data(s) {}

  std::string str() const { return data; }
  size_t size() const { return data.size(); }
  void insert(size_t pos, const std::string &s) {
    inserts++;
    data.insert(pos, s);
  }
  void erase(size_t pos, size_t len) {
    erases++;
    data.erase(pos, len);
  }
  void clear() { data.clear(); }
};

} // namespace

TEST(default_editing_is_one_core_for_a_field_and_an_area) {
  ti::HasTextInputState field;
  field.storage.insert(0, "one two three");
  field.cursor_position = 7;
  CHECK(ti::delete_word_before_cursor(field));
  CHECK(field.text() == "one  three");
  CHECK(field.cursor_position == 4);

  ti::HasTextAreaState area;
  area.storage.insert(0, "one two three");
  area.cursor_position = 7;
  area.rebuild_line_index();
  CHECK(ti::delete_word_before_cursor(area));
  CHECK(area.text() == field.text());
  CHECK(area.cursor_position == field.cursor_position);

  // A paste is where they part: a break becomes a space in a field and
  // stays a break in an area, with CRLF counting once either way.
  ti::HasTextInputState pasted;
  ti::insert_pasted_text(pasted, "a\r\nb\tc");
  CHECK(pasted.text() == "a b c");

  ti::HasTextAreaState multiline;
  ti::insert_pasted_text(multiline, "a\r\nb\tc");
  CHECK(multiline.text() == "a\nb\tc");
  CHECK(multiline.line_count() == 2);

  ti::HasTextAreaState single;
  single.area_config.single_line = true;
  ti::insert_pasted_text(single, "a\nb");
  CHECK(single.text() == "a b");

  // Replacing the text under an area rebuilds its line index; under a
  // field there is nothing to rebuild and the caret is only clamped.
  ti::replace_text_externally(multiline, "x\ny\nz");
  CHECK(multiline.line_count() == 3);
  pasted.cursor_position = 99;
  ti::replace_text_externally(pasted, "xy");
  CHECK(pasted.cursor_position == 2);

  ti::HasTextAreaState rows;
  rows.storage.insert(0, "aaa bbb ccc ddd");
  rows.rebuild_line_index();
  rows.layout_cache.rebuild(rows.text(), 70.f, 20.f, ten_px_view);
  rows.cursor_position = 2;
  ti::move_cursor_visual_row(rows, 1, ten_px_view);
  CHECK(rows.cursor_position == 10);
  ti::move_cursor_visual_row(rows, -1, ten_px_view);
  CHECK(rows.cursor_position == 2);

  CHECK(ti::apply_edit_command(rows, ti::EditCommand::SelectAll));
  CHECK(rows.selection_start() == 0);
  CHECK(rows.selection_end() == rows.text_size());
  CHECK(ti::apply_edit_command(rows, ti::EditCommand::DeleteBack));
  CHECK(rows.text().empty());
  CHECK(ti::apply_edit_command(rows, ti::EditCommand::Undo));
  CHECK(rows.text() == "aaa bbb ccc ddd");
}

TEST(a_custom_storage_still_edits_through_its_own_type) {
  ti::HasTextInputStateT<CountingStorage> field;
  field.storage.insert(0, "one two");
  field.cursor_position = 7;
  const int before = field.storage.erases;
  CHECK(ti::delete_word_before_cursor(field));
  CHECK(field.text() == "one ");
  CHECK(field.storage.erases == before + 1);
  CHECK(ti::insert_char(field, 'x'));
  CHECK(field.text() == "one x");
  ti::insert_pasted_text(field, "a\nb");
  CHECK(field.text() == "one xa b");

  ti::HasTextAreaStateT<CountingStorage> area;
  ti::insert_pasted_text(area, "a\nb");
  CHECK(area.text() == "a\nb");
  CHECK(area.line_count() == 2);
  CHECK(area.storage.inserts > 0);
  ti::replace_text_externally(area, "x\ny\nz");
  CHECK(area.line_count() == 3);
  area.cursor_position = 5;
  CHECK(ti::delete_before_cursor_multiline(area));
  CHECK(area.text() == "x\ny\n");
  CHECK(ti::apply_edit_command(area, ti::EditCommand::SelectAll));
  CHECK(area.selection_end() == area.text_size());
}

struct Trio {
  float a = 0.f;
  float b = 0.f;
  float c = 0.f;
};

struct Six {
  std::array<float, 6> v{};
};

namespace afterhours {
namespace motion {

template <> struct Components<::Trio> {
  static constexpr size_t N = 3;
  static std::array<float, 3> to(::Trio t) { return {t.a, t.b, t.c}; }
  static ::Trio from(const std::array<float, 3> &a) {
    return {a[0], a[1], a[2]};
  }
};

template <> struct Components<::Six> {
  static constexpr size_t N = 6;
  static std::array<float, 6> to(::Six s) { return s.v; }
  static ::Six from(const std::array<float, 6> &a) { return {a}; }
};

} // namespace motion
} // namespace afterhours

namespace {

TEST(four_track_types_and_two_custom_ones_share_the_engine) {
  motion::Track<float> scalar;
  std::vector<int> steps;
  scalar.from(0.f)
      .to(10.f, motion::Timeline{.keys = {{0.f, 0.f}, {0.5f, 1.f}}})
      .on_step(2.5f, [&](int step) { steps.push_back(step); });
  run(scalar, 0.6f);
  CHECK(near(scalar.value(), 10.f));
  CHECK(!steps.empty() && steps.back() == 4);
  CHECK(!scalar.active());

  // Reversing a finished timeline starts it again at the far end.
  scalar.reverse();
  CHECK(scalar.reversed() && scalar.active());
  run(scalar, 0.6f);
  CHECK(near(scalar.value(), 0.f));

  motion::Track<RectangleType> rect;
  rect.from({0.f, 0.f, 100.f, 50.f})
      .to({10.f, 20.f, 200.f, 80.f}, motion::Spring{})
      .then({10.f, 20.f, 40.f, 80.f}, motion::Spring{});
  CHECK(near(rect.target().width, 40.f));
  run(rect, 4.f);
  CHECK(near(rect.value().x, 10.f) && near(rect.value().width, 40.f));

  motion::Track<ColorType> colour;
  colour.from(ColorType{255, 0, 0, 255})
      .to(ColorType{0, 0, 255, 128},
          motion::Timeline{.keys = {{0.f, 0.f}, {1.f, 1.f}}});
  colour.seek(0.5f);
  CHECK(colour.value().g > 40); // through Oklab, not the sRGB midpoint
  run(colour, 1.f);
  CHECK(colour.value().b == 255 && colour.value().a == 128);

  motion::Track<Vector2Type> point;
  int completions = 0;
  point.from({0.f, 0.f})
      .to({5.f, -5.f}, motion::Spring{.response = 0.2f})
      .delay(0.2f)
      .on_complete([&] { completions++; });
  point.advance(0.1f);
  CHECK(near(point.value().x, 0.f));
  run(point, 2.f);
  CHECK(near(point.value().y, -5.f) && completions == 1);

  // A copy carries its component count with it, rather than restarting as
  // a four-wide track that happens to hold a vec2.
  motion::Track<Vector2Type> copied = point;
  copied.to({1.f, 2.f}, motion::Spring{});
  run(copied, 2.f);
  CHECK(near(copied.value().x, 1.f) && near(copied.value().y, 2.f));

  motion::Track<Trio> trio;
  trio.from({0.f, 0.f, 0.f}).to({1.f, 2.f, 3.f}, motion::Spring{});
  run(trio, 2.f);
  CHECK(near(trio.value().a, 1.f) && near(trio.value().c, 3.f));

  motion::Track<Six> six;
  six.from(Six{}).to(Six{{1.f, 2.f, 3.f, 4.f, 5.f, 6.f}}, motion::Spring{});
  run(six, 2.f);
  CHECK(near(six.value().v[0], 1.f) && near(six.value().v[5], 6.f));

  motion::set_instant(true);
  motion::Track<ColorType> instant;
  instant.from(ColorType{0, 0, 0, 255})
      .to(ColorType{10, 20, 30, 255}, motion::Spring{});
  CHECK(instant.value().r == 10 && instant.value().b == 30);
  motion::set_instant(false);
}

TEST(virtual_list_callbacks_are_borrowed_not_the_body) {
  ImmTestHarness h;
  struct Heights {
    int asked = 0;
    float operator()(size_t i) {
      asked++;
      return i % 2 == 0 ? 10.f : 40.f;
    }
  };
  Heights heights;
  std::vector<size_t> built;
  auto build = [&] {
    built.clear();
    return virtual_list(
        h.context(), mk(h.root(), 0), 2000, heights,
        [&](size_t i, Entity &) { built.push_back(i); },
        ComponentConfig{}
            .with_size(ComponentSize{pixels(300), pixels(200)})
            .with_debug_name("vl_core"));
  };

  h.begin_frame();
  auto list = build();
  h.layout_only();
  CHECK(!built.empty() && built.size() < 100);
  CHECK(heights.asked == 2000);

  // The retained index is the point of a measured list: a second build
  // asks nothing, and invalidating three rows asks three.
  h.begin_frame();
  build();
  CHECK(heights.asked == 2000);
  invalidate_virtual_rows(list.ent(), 10, 13);
  h.begin_frame();
  build();
  CHECK(heights.asked == 2003);
  CHECK(virtual_row_offset(list.ent(), 2) == 50.f);

  // A key may be an enum, and rows keep their identity by it.
  enum struct RowKey : size_t {};
  ImmTestHarness keyed;
  std::vector<size_t> keyed_rows;
  virtual_list_keyed(
      keyed.context(), mk(keyed.root(), 0), 50, 20.f,
      [](size_t i) { return RowKey{i + 10}; },
      [&](size_t i, Entity &) { keyed_rows.push_back(i); },
      ComponentConfig{}.with_size(ComponentSize{pixels(300), pixels(200)}));
  keyed.layout_only();
  CHECK(!keyed_rows.empty() && keyed_rows.size() < 50);

  ImmTestHarness measured_keyed;
  int measured_rows = 0;
  virtual_list_keyed(
      measured_keyed.context(), mk(measured_keyed.root(), 0), 50,
      [](size_t i) { return static_cast<int>(i); },
      [](size_t i) { return i % 2 == 0 ? 10.f : 30.f; },
      [&](size_t, Entity &) { measured_rows++; },
      ComponentConfig{}.with_size(ComponentSize{pixels(300), pixels(200)}));
  measured_keyed.layout_only();
  CHECK(measured_rows > 0 && measured_rows < 50);
}

TEST(the_same_labels_in_any_container_build_the_same_widget) {
  const std::vector<std::string> want{"One", "Two", "Three"};

  ImmTestHarness strings;
  size_t active = 0;
  auto tabs = tab_container(
      strings.context(), mk(strings.root(), 0),
      std::vector<std::string>{"One", "Two", "Three"}, active,
      ComponentConfig{}.with_size(ComponentSize{pixels(600), pixels(44)}));
  CHECK(child_labels(tabs.ent()) == want);

  ImmTestHarness views;
  active = 0;
  auto view_tabs = tab_container(
      views.context(), mk(views.root(), 0),
      std::array<std::string_view, 3>{"One", "Two", "Three"}, active,
      ComponentConfig{}.with_size(ComponentSize{pixels(600), pixels(44)}));
  CHECK(child_labels(view_tabs.ent()) == want);

  ImmTestHarness pointers;
  active = 0;
  auto pointer_tabs = tab_container(
      pointers.context(), mk(pointers.root(), 0),
      std::vector<const char *>{"One", "Two", "Three"}, active,
      ComponentConfig{}.with_size(ComponentSize{pixels(600), pixels(44)}));
  CHECK(child_labels(pointer_tabs.ent()) == want);

  ImmTestHarness queued;
  active = 0;
  auto deque_tabs = tab_container(
      queued.context(), mk(queued.root(), 0),
      std::deque<std::string_view>{"One", "Two", "Three"}, active,
      ComponentConfig{}.with_size(ComponentSize{pixels(600), pixels(44)}));
  CHECK(child_labels(deque_tabs.ent()) == want);

  ImmTestHarness segmented;
  size_t selected = 9; // stale, so the core clamps it rather than reading past
  auto control = segmented_control(
      segmented.context(), mk(segmented.root(), 0),
      std::vector<std::string_view>{"Day", "Week"}, selected,
      ComponentConfig{}.with_size(ComponentSize{pixels(300), pixels(40)}));
  CHECK(selected == 1);
  CHECK(child_labels(control.ent()) ==
        (std::vector<std::string>{"Day", "Week"}));
}

TEST(dropdown_state_copies_its_options_once) {
  ImmTestHarness h;
  std::vector<std::string> options{"First", "Second"};
  size_t selected = 0;
  auto build = [&] {
    h.begin_frame();
    return dropdown(
        h.context(), mk(h.root(), 0), options, selected,
        ComponentConfig{}.with_size(ComponentSize{pixels(240), pixels(40)}));
  };

  auto holder = build();
  CHECK(holder.ent().get<HasDropdownState>().options == options);
  CHECK(child_labels(holder.ent())[0].rfind("First", 0) == 0);

  // The widget reads the caller's options every build, as it always did;
  // the state keeps the ones it was made with.
  options[0] = "Changed";
  auto rebuilt = build();
  CHECK(rebuilt.ent().get<HasDropdownState>().options[0] == "First");
  CHECK(child_labels(rebuilt.ent())[0].rfind("Changed", 0) == 0);

  // A container the state constructor never accepted.
  ImmTestHarness other;
  size_t index = 1;
  auto second = dropdown(
      other.context(), mk(other.root(), 0),
      std::vector<const char *>{"Red", "Green"}, index,
      ComponentConfig{}.with_size(ComponentSize{pixels(240), pixels(40)}));
  CHECK(second.ent().get<HasDropdownState>().options ==
        (std::vector<std::string>{"Red", "Green"}));
  CHECK(index == 1);
}

TEST(navigation_bar_growth_and_group_sizes) {
  ImmTestHarness h;
  std::vector<std::string> options{"Only"};
  size_t selected = 0;
  auto build = [&] {
    h.begin_frame();
    return navigation_bar(
        h.context(), mk(h.root(), 0), options, selected,
        ComponentConfig{}.with_size(ComponentSize{pixels(300), pixels(40)}));
  };
  auto bar = build();
  CHECK(bar.ent().get<HasNavigationBarState>().options.size() == 1);

  options = {"One", "Two", "Three"};
  selected = 2;
  auto grown = build();
  CHECK(grown.ent().get<HasNavigationBarState>().options == options);
  CHECK(selected == 2);
  CHECK(child_labels(grown.ent())[1] == "Three");

  ImmTestHarness groups;
  std::bitset<3> three = 0b001;
  auto small = checkbox_group(
      groups.context(), mk(groups.root(), 0), three,
      std::array<std::string_view, 3>{"A", "B", "C"}, {1, 2},
      ComponentConfig{}.with_size(ComponentSize{pixels(200), pixels(44)}));
  CHECK(small.cmp().children.size() == 3);
  CHECK(child(small.ent(), 0).get<HasCheckboxState>().on);
  CHECK(small.as<unsigned long>() == 1);

  std::bitset<5> five = 0b10010;
  auto large = checkbox_group(
      groups.context(), mk(groups.root(), 1), five,
      std::array<std::string_view, 5>{"A", "B", "C", "D", "E"}, {-1, -1},
      ComponentConfig{}.with_size(ComponentSize{pixels(200), pixels(44)}));
  CHECK(large.cmp().children.size() == 5);
  CHECK(large.as<unsigned long>() == 0b10010);

  size_t radio = 9;
  auto radios = radio_group(
      groups.context(), mk(groups.root(), 2),
      std::array<std::string_view, 2>{"Left", "Right"}, radio,
      ComponentConfig{}.with_size(ComponentSize{pixels(200), pixels(44)}));
  CHECK(radio == 1);
  CHECK(radios.cmp().children.size() == 2);

  size_t more = 0;
  auto more_radios = radio_group(
      groups.context(), mk(groups.root(), 3),
      std::array<std::string_view, 4>{"A", "B", "C", "D"}, more,
      ComponentConfig{}.with_size(ComponentSize{pixels(200), pixels(44)}));
  CHECK(more_radios.cmp().children.size() == 4);
}

TEST(button_group_click_still_reports_its_index) {
  ImmTestHarness h;
  auto build = [&] {
    h.begin_frame();
    return button_group(
        h.context(), mk(h.root(), 0),
        std::array<std::string_view, 3>{"A", "B", "C"},
        ComponentConfig{}.with_size(ComponentSize{pixels(300), pixels(40)}));
  };
  auto group = build();
  CHECK(!group);
  child(group.ent(), 2).get<HasClickListener>().down = true;
  auto clicked = build();
  CHECK(clicked);
  CHECK(clicked.as<int>() == 2);
}

TEST(clipboard_and_undo_with_nothing_pressed_does_nothing) {
  ImmTestHarness h;
  ti::HasTextInputState field;
  field.storage.insert(0, "text");
  CHECK(!ti::handle_clipboard_and_undo(h.context(), field, true));
  CHECK(field.text() == "text");

  ti::HasTextAreaState area;
  area.storage.insert(0, "a\nb");
  area.rebuild_line_index();
  CHECK(!ti::handle_clipboard_and_undo(h.context(), area, true));
  CHECK(area.text() == "a\nb");
}

} // namespace

int main() {
  return ui_test::run_registered_tests("text list animation cores");
}
