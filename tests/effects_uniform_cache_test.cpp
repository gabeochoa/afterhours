
#include <cstdio>
#include <fstream>
#include <string>

#include <afterhours/ah.h>
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/effects.h>

using namespace afterhours;

static int checks_run = 0;
static int checks_passed = 0;

static void check(bool cond, const std::string &what) {
  checks_run++;
  if (cond) {
    checks_passed++;
  } else {
    fprintf(stderr, "  FAIL: %s\n", what.c_str());
  }
}

static const char *VS = R"(#version 330
in vec3 vertexPosition;
in vec2 vertexTexCoord;
out vec2 fragTexCoord;
void main() { fragTexCoord = vertexTexCoord; gl_Position = vec4(vertexPosition, 1.0); })";
static const char *FS = R"(#version 330
in vec2 fragTexCoord;
uniform float uFloat;
uniform vec2 uVec2;
uniform vec4 uColor;
out vec4 finalColor;
void main() { finalColor = uColor * uFloat + vec4(uVec2, 0.0, 1.0); })";

int main() {
  raylib::SetTraceLogLevel(raylib::LOG_ERROR);
  afterhours::graphics::Config cfg;
  cfg.display = afterhours::graphics::DisplayMode::Headless;
  cfg.width = 64;
  cfg.height = 64;
  if (!afterhours::graphics::init(cfg)) {
    fprintf(stderr, "effects_uniform_cache_test: headless graphics init failed\n");
    return 1;
  }

  effects::Effect e;
  e.shader = raylib::LoadShaderFromMemory(VS, FS);
  e.loaded = e.shader.id != 0;
  check(e.loaded, "test shader compiles");

  for (int i = 0; i < 10; i++) e.set("uFloat", 1.5f);
  printf("  float x10 uploads=%d\n", e.upload_count);
  check(e.upload_count == 1, "unchanged float uploads once");

  e.set("uFloat", 2.5f);
  e.set("uFloat", 2.5f);
  printf("  float changed+repeat uploads=%d\n", e.upload_count);
  check(e.upload_count == 2, "changed float uploads, repeat skips");

  for (int i = 0; i < 10; i++) e.set("uVec2", Vector2Type{3.f, 4.f});
  printf("  vec2 x10 uploads=%d\n", e.upload_count);
  check(e.upload_count == 3, "unchanged vec2 uploads once");

  for (int i = 0; i < 10; i++) e.set("uColor", ColorType{10, 20, 30, 255});
  printf("  color x10 uploads=%d\n", e.upload_count);
  check(e.upload_count == 4, "unchanged colour uploads once");

  check(e.locations.size() == 3, "location cache holds one entry per uniform");

  {
    const std::string path = "/tmp/effects_uniform_cache_test.fs";
    { std::ofstream out(path); out << FS; }
    e.path = path;
    e.reload();
    check(e.ok(), "reload loads the written shader");
    check(e.locations.empty(), "reload clears the location cache");
    const int before = e.upload_count;
    e.set("uFloat", 2.5f);
    printf("  after reload uploads=%d (before=%d)\n", e.upload_count, before);
    check(e.upload_count == before + 1, "same value re-uploads after reload");
  }

  {
    // A blur rect half off the left edge keeps only its visible half.
    RectangleType half = effects::BlurPass::clamp_to({-50.f, 0.f, 100.f, 40.f}, 100.f, 100.f);
    check(half.x == 0.f && half.width == 50.f && half.height == 40.f,
          "blur clamp shrinks a rect that hangs off the left");
    RectangleType corner = effects::BlurPass::clamp_to({-10.f, -20.f, 30.f, 50.f}, 100.f, 100.f);
    check(corner.x == 0.f && corner.y == 0.f && corner.width == 20.f &&
              corner.height == 30.f,
          "blur clamp shrinks both axes at a corner");
    RectangleType gone = effects::BlurPass::clamp_to({-100.f, 0.f, 50.f, 50.f}, 100.f, 100.f);
    check(gone.width == 0.f, "a rect entirely offscreen clamps to nothing");
    RectangleType past = effects::BlurPass::clamp_to({80.f, 90.f, 50.f, 50.f}, 100.f, 100.f);
    check(past.width == 20.f && past.height == 10.f,
          "blur clamp still trims the far edges");
  }
  {
    const size_t before = effects::Effect::registry().size();
    effects::Effect unregistered;
    effects::Effect moved = std::move(unregistered);
    check(effects::Effect::registry().size() == before,
          "moving a default Effect does not register it for reload");
    effects::Effect loaded = effects::Effect::load_from_memory("move-test", {"", FS});
    effects::Effect transferred = std::move(loaded);
    check(effects::Effect::registry().size() == before + 1 &&
              effects::Effect::registry().back() == &transferred,
          "moving a loaded Effect transfers its one registry entry");
  }

  afterhours::graphics::shutdown();
  printf("effects_uniform_cache_test: %d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}
