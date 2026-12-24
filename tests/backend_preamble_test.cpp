// A game main.cpp in miniature, built twice from this one source: raylib,
// where the preamble has real work to do, and none, where it must not
// explode for want of a raylib that isn't there. The backend arrives from
// the Makefile the way a game's does (-DAFTER_HOURS_USE_RAYLIB or
// -DAFTER_HOURS_USE_NONE), because choosing it isn't the preamble's job.
//
// Both targets also carry -Wshadow -Wconversion -Werror on top of the usual
// -Wall -Wextra. Afterhours reaches this file through -isystem, as it does
// every other test, so what those flags are really grading is this file and
// the C headers the preamble pulls in through -I.
#define FMT_HEADER_ONLY
#include <afterhours/src/backend_preamble.h>

#include <afterhours/ah.h>
#include <afterhours/src/drawing_helpers.h>
#ifdef AFTER_HOURS_USE_RAYLIB
#include <afterhours/src/graphics.h> // none has no graphics API, by design
#endif
#include <afterhours/src/plugins/input_system.h>
#include <afterhours/src/plugins/timer.h>
#include <afterhours/src/plugins/window_manager.h>

#include <cmath>
#include <cstdio>
#include <map>
#include <string>

using namespace afterhours;

static int checks = 0;
static int failures = 0;

static void check(bool cond, const std::string &what) {
  ++checks;
  if (!cond) {
    ++failures;
    std::printf("  FAIL: %s\n", what.c_str());
  }
}

enum struct GameKey { Escape = 256, Enter = 257, Menu = 348 };

struct Piece : BaseComponent {
  float y = 0.f;
};

int main() {
#ifdef AFTER_HOURS_USE_RAYLIB
  const char *backend = "raylib";
#else
  const char *backend = "none";
#endif

  // The range fix, which is the part that silently did nothing when a game
  // got the order wrong: magic_enum stops at 128 by default and answers an
  // empty name past it, and every interesting key code is past it.
  check(MAGIC_ENUM_RANGE_MAX == 400, "the enum range was raised in time");
  check(magic_enum::enum_name(GameKey::Escape) == "Escape" &&
            magic_enum::enum_name(GameKey::Menu) == "Menu",
        "keys at 256 and 348 have names");
  check(magic_enum::enum_cast<GameKey>(257).value_or(GameKey::Escape) ==
            GameKey::Enter,
        "a code past 128 casts back to the enum");

  // Ordinary game code below the preamble, unchanged.
  EntityCollection collection;
  Entity &piece = collection.createEntity();
  piece.addComponent<Piece>().y = 12.f;
  piece.addComponent<timer::HasTimer>(2.f);
  collection.cleanup();
  check(std::fabs(piece.get<Piece>().y - 12.f) < 1e-5f,
        "the ECS works below the preamble");
  const input::ProvidesInputMapping mapping(std::map<int, input::ValidInputs>{
      {1, {keys::SPACE,
           static_cast<input::GamepadButton>(gamepad_buttons::RIGHT_FACE_DOWN)}}});
  check(mapping.mapping.at(1).size() == 2, "an input map still binds");
  check(keys::KB_MENU == 348, "key codes match the range the preamble set");

#ifdef AFTER_HOURS_USE_RAYLIB
  // Raylib and rlgl both landed in the namespace, in the order the backend
  // headers wanted, so their include guards found the work already done.
  const raylib::Vector2 at{3.f, 4.f};
  const raylib::Rectangle box{0.f, 0.f, 32.f, 32.f};
  check(std::fabs(at.x - 3.f) < 1e-5f && std::fabs(box.width - 32.f) < 1e-5f,
        "raylib types are in namespace raylib");
  check(&raylib::rlBegin != nullptr && &raylib::DrawRectangleRec != nullptr,
        "rlgl came along with raylib, not instead of it");
  check(magic_enum::enum_name(raylib::KEY_KB_MENU) == "KEY_KB_MENU",
        "raylib's own 348 has a name too");
  check(Vector2Type{1.f, 2.f}.y > 1.f,
        "afterhours took raylib's types, as it does without the preamble");
#if AFTERHOURS_PREAMBLE_HAS_GLFW
  const bool glfw_ok = GLFW_PRESS == 1 && GLFW_KEY_ESCAPE == keys::ESCAPE &&
                       static_cast<GLFWwindow *>(nullptr) == nullptr;
  const char *glfw = "present";
#else
  // CI brews raylib and fmt and nothing else, and a raylib build that never
  // calls GLFW shouldn't have to install it to use this header.
  const bool glfw_ok = AFTERHOURS_PREAMBLE_HAS_GLFW == 0;
  const char *glfw = "absent, and that was fine";
#endif
  check(glfw_ok, "GLFW is there when it's installed and skipped when it isn't");
  std::printf("backend_preamble (%s, GLFW %s): %d/%d checks passed\n", backend,
              glfw, checks - failures, checks);
#else
  check(AFTERHOURS_PREAMBLE_HAS_GLFW == 0,
        "no GLFW and no raylib were arranged for a backend that has neither");
  const auto presented = graphics::presented_frame(640, 360, 1280, 1000);
  check(std::fabs(presented.scale - 0.5f) < 1e-5f,
        "graphics math works below the preamble on none");
  std::printf("backend_preamble (%s): %d/%d checks passed\n", backend,
              checks - failures, checks);
#endif
  return failures == 0 ? 0 : 1;
}
