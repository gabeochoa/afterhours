#define AFTER_HOURS_USE_NONE
#include <afterhours/src/plugins/input_system.h>
#include <cstdio>
#include <string>
static int run = 0, passed = 0;
static void check(bool c, const std::string &w) {
  run++;
  if (c) passed++; else fprintf(stderr, "  FAIL: %s\n", w.c_str());
}
int main() {
  using namespace afterhours;
  using K = prompt_icons::ControllerKind;
  check(prompt_icons::kind_from_name("DualSense Wireless Controller") == K::PlayStation &&
        prompt_icons::kind_from_name("Xbox Series X Controller") == K::Xbox &&
        prompt_icons::kind_from_name("Nintendo Switch Pro Controller") == K::Switch &&
        prompt_icons::kind_from_name("8BitDo") == K::Generic,
        "pad names resolve to kinds");
  check(prompt_icons::name_for_button(7, K::PlayStation) == "Cross" &&
        prompt_icons::name_for_button(6, K::PlayStation) == "Circle" &&
        prompt_icons::name_for_button(8, K::PlayStation) == "Square" &&
        prompt_icons::name_for_button(7, K::Xbox) == "A" &&
        prompt_icons::name_for_button(7, K::Switch) == "B" &&
        prompt_icons::name_for_button(6, K::Switch) == "A",
        "face buttons are the ones under the thumb, Switch swap included");
  check(prompt_icons::icon_for_button(5, K::PlayStation) == "ps_triangle" &&
        prompt_icons::icon_for_button(10, K::PlayStation) == "ps_l2" &&
        prompt_icons::icon_for_button(7, K::Xbox) == "xbox_button_color_a" &&
        prompt_icons::icon_for_button(1, K::Switch) == "switch_dpad_up",
        "atlas names follow the Xbox convention");
  check(prompt_icons::icon_for_super_key(true) == "keyboard_command" &&
        prompt_icons::icon_for_super_key(false) == "keyboard_win",
        "a Mac gets Command, not a Windows key");
  // The none/sokol input backends used to log @notimplemented here.
  check(input::name_for_button(input::GamepadButton{7}, K::PlayStation) == "Cross" &&
        input::icon_for_button(input::GamepadButton{7}) == "xbox_button_color_a",
        "input answers on every backend");
  bool all_named = true;
  for (K kind : {K::Xbox, K::PlayStation, K::Switch, K::Generic})
    for (int b = 1; b <= 17; ++b)
      all_named &= !prompt_icons::name_for_button(b, kind).empty() &&
                   !prompt_icons::icon_for_button(b, kind).empty();
  check(all_named, "every button has a name and an icon on every pad");
  printf("\n%d/%d checks passed\n", passed, run);
  return passed == run ? 0 : 1;
}
