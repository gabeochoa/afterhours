// compiled_residual_test.cpp
// The bodies lite/40 and lite/46 left between them, exercised the same
// way in both modes by tests/compiled_ui_check.py: the modal panel and
// its presets (the prompt's field arriving as a function pointer),
// toast creation and layout, the windowed list, and wrap and selection
// geometry. The harness context is its own action enum, not the
// library's, which is the consumer shape that matters: none of these
// bodies may be instantiated for it in compiled mode, and the check
// script reads the object to prove they were not.

#include "ui_test_harness.h"

#include <afterhours/src/plugins/modal.h>
#include <afterhours/src/plugins/toast.h>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {
void ensure_modal_singleton() {
  if (!EntityHelper::has_singleton<modal::ModalRoot>()) {
    Entity &e = EntityHelper::createPermanentEntity();
    modal::detail::init_singleton(e);
  }
}
} // namespace

TEST(modal_presets_build_through_the_core) {
  ImmTestHarness h;
  ensure_modal_singleton();
  bool open = true;
  auto result = modal::confirm(h.context(), mk(h.root(), 0), open, "Delete?",
                               "This cannot be undone.", "Delete", "Keep");
  h.layout_only(false, {800, 600});
  CHECK(result.ent().has<modal::Modal>());
  CHECK(result.dialog_result == DialogResult::Pending);
  CHECK(h.find("modal") != nullptr);
  CHECK(h.find("dialog_buttons") != nullptr);

  ImmTestHarness prompt;
  ensure_modal_singleton();
  bool asking = true;
  std::string value = "before";
  auto asked = modal::prompt(prompt.context(), mk(prompt.root(), 0), asking,
                             value, "Rename", "A new name");
  prompt.layout_only(false, {800, 600});
  CHECK(asked.ent().has<modal::Modal>());
  CHECK(value == "before");
}

TEST(toast_and_virtual_list_and_text) {
  ImmTestHarness h;
  auto notice = toast::send_success(h.context(), "Saved");
  CHECK(notice.ent().has<toast::Toast>());
  CHECK(notice.ent().get<toast::Toast>().message == "Saved");
  toast::ToastLayoutSystem<ui_test::TestInputAction> layout;
  layout.once(0.f);
  CHECK(notice.cmp().computed[Axis::X] > 0.f);

  int rows_built = 0;
  auto list = virtual_list(
      h.context(), mk(h.root(), 0), 500, 24.f,
      [&](size_t i, Entity &row) {
        rows_built++;
        div(h.context(), mk(row, 0),
            ComponentConfig{}.with_label("row " + std::to_string(i)).with_size(ComponentSize{pixels(200), pixels(20)}));
      },
      ComponentConfig{}.with_size(ComponentSize{pixels(300), pixels(240)}));
  h.layout_only(false, {800, 600});
  CHECK(list.ent().has<UIComponent>());
  CHECK(rows_built > 0 && rows_built < 500);

  const auto measure = [](const std::string &s) {
    return static_cast<float>(s.size()) * 10.f;
  };
  const auto lines = ui::detail::wrap_text_to_width(
      "the quick brown fox jumps over the lazy dog", 120.f, measure);
  CHECK(lines.size() > 2);
  CHECK(ellipsize_text("a very long folder name indeed", 100.f, measure)
            .ends_with("..."));
  std::vector<UnitSpan> graphemes;
  split_graphemes("a\xF0\x9F\x91\xA8\xF0\x9F\x8F\xBD\xE2\x80\x8D\xF0\x9F\x92\xBB" "b",
                  graphemes);
  CHECK(graphemes.size() == 3);
  CHECK(is_valid_utf8("caf\xC3\xA9"));
  CHECK(!is_valid_utf8("caf\xC3"));
  CHECK(text_selection::find_word_start("hello world", 8) == 6);
}

int main() { return ui_test::run_registered_tests("compiled_residual_test"); }
