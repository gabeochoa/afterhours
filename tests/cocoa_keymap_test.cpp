#include "ui_test_harness.h"

#include <afterhours/src/plugins/e2e_testing/input_injector.h>
#include "bare_text_harness.h"
#include <afterhours/src/plugins/ui/text_input/component.h>
#include <afterhours/src/plugins/ui/text_input/text_area.h>
#include <afterhours/src/plugins/ui/utilities.h>

#include <algorithm>
#include <string>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using namespace afterhours::testing;
namespace ti = afterhours::text_input;
using KC = input::KeyChord;
using namespace bare_text;

namespace {

bool contains(const std::vector<std::string> &v, const std::string &s) {
  return std::find(v.begin(), v.end(), s) != v.end();
}

struct InputField {
  BareHarness h;
  std::string value;
  Entity *entity = nullptr;
  explicit InputField(std::string v) : value(std::move(v)) {
    emit();
    h.ctx->set_focus(entity->id);
    emit();
  }
  void emit() {
    h.begin_frame();
    entity = &imm::text_input(*h.ctx, mk(*h.root_entity, 0), value,
                              ComponentConfig{}.with_size(
                                  {pixels(300), pixels(40)}))
                  .ent();
    h.layout_only();
  }
  void chord(KC c) {
    press_chord(c);
    emit();
    input_injector::reset_all();
  }
  ti::HasTextInputState &state() { return entity->get<ti::HasTextInputState>(); }
  void place(size_t at) {
    state().cursor_position = at;
    state().clear_selection();
  }
};

struct AreaField {
  BareHarness h;
  std::string value;
  Entity *entity = nullptr;
  explicit AreaField(std::string v) : value(std::move(v)) {
    emit();
    if (Entity *f = h.find("text_area_field")) h.ctx->focus_id = f->id;
    emit();
  }
  void emit() {
    h.begin_frame();
    entity = &text_area(*h.ctx, mk(*h.root_entity, 0), value,
                        ComponentConfig{}
                            .with_size({pixels(200), pixels(100)})
                            .with_line_height(pixels(20))
                            .with_word_wrap(false))
                  .ent();
    h.layout_only();
  }
  void chord(KC c) {
    press_chord(c);
    emit();
    input_injector::reset_all();
  }
  ti::HasTextAreaState &state() { return entity->get<ti::HasTextAreaState>(); }
  void place(size_t at) {
    state().cursor_position = at;
    state().clear_selection();
  }
};

} // namespace

TEST(both_readings_come_from_one_table) {
  const auto mapping = ui::default_keymap<DefaultAction>();
  for (const auto &binding : ui::default_text_bindings()) {
    const auto action = magic_enum::enum_cast<DefaultAction>(binding.name);
    CHECK(action.has_value());
    if (!action || binding.chords.empty()) continue;
    const auto it = mapping.find(static_cast<int>(*action));
    CHECK(it != mapping.end());
    if (it == mapping.end()) continue;
    CHECK(it->second.size() == binding.chords.size());
    for (size_t i = 0; i < binding.chords.size() && i < it->second.size(); ++i) {
      const auto *chord = std::get_if<KC>(&it->second[i]);
      CHECK(chord && chord->key == binding.chords[i].key &&
            chord->required_modifiers ==
                binding.chords[i].required_modifiers);
      if (chord && binding.chords[i].required_modifiers == 0)
        CHECK(!chord->has_explicit_modifiers);
    }
    CHECK(ti::has_default_text_chord(binding.name));
  }
}

enum struct HostAction { None, TextCopy, TextPaste, TextHome };

TEST(a_report_tells_forgotten_from_deliberate) {
  input::ProvidesInputMapping::GameMapping mapping;
  mapping[static_cast<int>(HostAction::TextHome)] = {keys::HOME};
  CHECK(ui::leave_unbound<HostAction>(mapping, "TextPaste"));
  CHECK(!ui::leave_unbound<HostAction>(mapping, "TextBogus"));
  const auto report = ui::keymap_report<HostAction>(mapping);
  CHECK(contains(report.bound, "TextHome"));
  CHECK(contains(report.deliberately_unbound, "TextPaste"));
  CHECK(contains(report.forgotten, "TextCopy"));
  CHECK(contains(report.defaulted, "TextDocumentStart"));
  CHECK(!contains(report.forgotten, "TextPaste"));
#if !defined(__APPLE__)
  CHECK(contains(report.platform_unbound, "TextTranspose"));
#endif
}

#if defined(__APPLE__)
TEST(control_is_the_emacs_set_in_a_field) {
  InputField f("alpha beta");
  f.place(10);
  f.chord({keys::B, KC::MOD_CTRL});
  CHECK(f.state().cursor_position == 9);
  f.chord({keys::F, KC::MOD_CTRL});
  CHECK(f.state().cursor_position == 10);
  f.chord({keys::H, KC::MOD_CTRL});
  CHECK(f.value == "alpha bet");
  f.place(5);
  f.chord({keys::D, KC::MOD_CTRL});
  CHECK(f.value == "alphabet");
  f.place(f.value.size());
  f.chord({keys::W, KC::MOD_CTRL}); // word back
  CHECK(f.value.find("bet") == std::string::npos);
  f.chord({keys::U, KC::MOD_CTRL}); // line back
  CHECK(f.state().cursor_position == 0);
}

TEST(cmd_delete_and_ctrl_k_both_kill_the_line_forward) {
  for (KC chord : {KC{keys::DELETE_KEY, KC::MOD_SUPER}, KC{keys::K, KC::MOD_CTRL}}) {
    InputField f("alpha beta");
    f.place(5);
    f.chord(chord);
    CHECK(f.value == "alpha");
  }
}

TEST(transpose_walks_a_character_and_undoes) {
  InputField f("ab");
  f.place(1);
  f.chord({keys::T, KC::MOD_CTRL});
  CHECK(f.value == "ba");
  CHECK(f.state().cursor_position == 2);
  f.chord({keys::T, KC::MOD_CTRL}); // at the end: last two, caret stays
  CHECK(f.value == "ab");
  CHECK(f.state().cursor_position == 2);
  CHECK(f.state().undo());
  CHECK(f.state().text() == "ba");
  ti::HasTextInputState s{std::string("a\xc3\xa9")};
  s.cursor_position = 1;
  CHECK(ti::transpose_at_cursor(s));
  CHECK(s.text() == "\xc3\xa9"
                    "a");
  s.cursor_position = 0;
  CHECK(!ti::transpose_at_cursor(s));
  ti::HasTextInputState sel{std::string("ab")};
  sel.selection_anchor = 0;
  sel.cursor_position = 1;
  CHECK(!ti::transpose_at_cursor(sel));
}

TEST(document_motion_and_shift_extension) {
  InputField f("alpha beta");
  f.place(5);
  f.chord({keys::DOWN, KC::MOD_SUPER});
  CHECK(f.state().cursor_position == 10);
  f.chord({keys::UP, static_cast<uint8_t>(KC::MOD_SUPER | KC::MOD_SHIFT)});
  CHECK(f.state().cursor_position == 0);
  CHECK(f.state().has_selection());
  CHECK(f.state().selection_end() == 10);
}

TEST(a_composer_pages_and_walks_lines) {
  std::string text;
  for (int i = 0; i < 30; ++i) text += "x\n";
  AreaField f(text);
  f.place(0);
  f.chord({keys::N, KC::MOD_CTRL});
  CHECK(f.state().cursor_position == 2);
  f.chord({keys::P, KC::MOD_CTRL});
  CHECK(f.state().cursor_position == 0);
  f.chord({keys::PAGE_DOWN, 0});
  const size_t paged = f.state().cursor_position;
  std::printf("  page down landed at byte %zu\n", paged);
  CHECK(paged >= 4 && paged <= 12); // rows on screen less one, not one row
  f.chord({keys::PAGE_UP, 0});
  CHECK(f.state().cursor_position == 0); // clamped, never wrapped
  f.chord({keys::DOWN, KC::MOD_SUPER});
  CHECK(f.state().cursor_position == text.size());
  f.chord({keys::UP, KC::MOD_SUPER});
  CHECK(f.state().cursor_position == 0);
  f.chord({keys::V, KC::MOD_CTRL}); // Cocoa's page down
  CHECK(f.state().cursor_position == paged);
}
#endif

int main() { return ui_test::run_registered_tests("cocoa_keymap_test"); }
