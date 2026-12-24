#include "ui_test_harness.h"
#include <afterhours/src/plugins/settings_table.h>

using namespace afterhours;

// Deliberately not 0,1,2 in declaration order: the whole point is that the
// file does not care.
enum struct Step { Intro = 10, Rope = 4, Summit = 27 };
enum struct Quality { Low, High };

struct Save {
  Step step = Step::Intro;
  Quality quality = Quality::High;
  int width = 1280;
};

static const auto kFields = settings_fields<Save>(
    setting_field("step", &Save::step, Step::Intro),
    setting_field("quality", &Save::quality),
    setting_field("width", &Save::width));

TEST(enums_save_as_names) {
  json j = settings_to_json(Save{Step::Summit, Quality::Low, 800}, kFields);
  CHECK(j["step"] == "Summit");
  CHECK(j["quality"] == "Low");
  Save out;
  CHECK(settings_from_json(out, kFields, j));
  CHECK(out.step == Step::Summit && out.quality == Quality::Low);
  CHECK(out.width == 800);
}

TEST(unknown_name_lands_on_the_fallback_not_a_refused_file) {
  Save out{Step::Summit, Quality::High, 1280};
  // "Ladder" was renamed away; width in the same file must still load.
  CHECK(settings_from_json(
      out, kFields, json::parse(R"({"step":"Ladder","width":640})")));
  CHECK(out.step == Step::Intro);
  CHECK(out.width == 640);
  // No fallback named: the lowest-valued enumerator.
  CHECK(settings_from_json(out, kFields,
                           json::parse(R"({"quality":"Ultra"})")));
  CHECK(out.quality == Quality::Low);
}

TEST(legacy_numbers_load_once_and_save_as_names) {
  Save out;
  CHECK(settings_from_json(out, kFields, json::parse(R"({"step":4})")));
  CHECK(out.step == Step::Rope);
  CHECK(settings_to_json(out, kFields)["step"] == "Rope");
  CHECK(settings_from_json(out, kFields, json::parse(R"({"step":99})")));
  CHECK(out.step == Step::Intro);
}

TEST(wrong_json_type_is_still_a_typed_error) {
  Save out{Step::Rope, Quality::High, 1280};
  std::string err;
  CHECK(!settings_from_json(out, kFields, json::parse(R"({"step":true})"),
                            &err));
  CHECK(err == "setting 'step': expected enum name, got boolean");
  CHECK(out.step == Step::Rope);
}

TEST(scripts_are_strict_where_files_are_tolerant) {
  const auto *field = find_setting(kFields, "step");
  CHECK(field && field->kind == SettingKind::Enum);
  Save out;
  std::string err;
  CHECK(field->set_string(out, "Summit", err));
  CHECK(out.step == Step::Summit);
  CHECK(field->to_string(out) == "Summit");
  CHECK(!field->set_string(out, "Ladder", err));
  CHECK(err.find("valid: Rope, Intro, Summit") != std::string::npos);
  CHECK(out.step == Step::Summit);
  CHECK(!field->set_string(out, "4", err));
}

TEST(invalid_in_memory_value_saves_the_fallback) {
  Save out;
  out.step = static_cast<Step>(99);
  CHECK(settings_to_json(out, kFields)["step"] == "Intro");
  CHECK(enum_from_saved_name<Step>("nope", Step::Rope) == Step::Rope);
  CHECK(enum_name_or_empty(Step::Rope) == "Rope");
}

int main() { return ui_test::run_registered_tests("settings_enum_test"); }
