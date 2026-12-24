// Seeded scalar noise (plant G7): the maths first, then the fields
// themselves rendered through raylib, because a noise function can pass
// every range check and still look like a checkerboard.
#include <afterhours/src/noise.h>
#include <afterhours/src/graphics.h>
#include <afterhours/src/drawing_helpers.h>
#include <afterhours/src/image.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <set>

using namespace afterhours;
namespace g = afterhours::graphics;
static int run = 0, passed = 0;
static void check(bool ok, const char *what) {
  run++;
  if (ok) passed++; else std::fprintf(stderr, "  FAIL: %s\n", what);
}
static bool near(float a, float b, float tol = 1e-5f) { return std::abs(a - b) <= tol; }

int main() {
  const noise::Noise world{7};

  // Golden values. A seed has to keep meaning the same world, so a
  // refactor that quietly rehashes the lattice should fail here rather
  // than in somebody's saved game.
  std::printf("golden: value=%.7f perlin=%.7f simplex=%.7f fbm=%.7f\n",
              world.value(1.25f, -2.5f), world.perlin(1.25f, -2.5f),
              world.simplex(1.25f, -2.5f), world.fbm(1.25f, -2.5f));
  check(near(world.value(1.25f, -2.5f), 0.3308663f), "value golden");
  check(near(world.perlin(1.25f, -2.5f), -0.6339102f), "perlin golden");
  check(near(world.simplex(1.25f, -2.5f), -0.3614013f), "simplex golden");
  check(near(world.fbm(1.25f, -2.5f), -0.2047521f), "fbm golden");
  check(near(world.height(1.25f, -2.5f), 0.3976240f), "height golden");
  check(world.value(3.5f, 4.5f) == random::value_noise(3.5f, 4.5f, 7),
        "value is the field that already existed, byte for byte");
  check(noise::Noise{7}.perlin(2.f, 3.f) == world.perlin(2.f, 3.f) &&
            noise::Noise{8}.perlin(2.25f, 3.5f) != world.perlin(2.25f, 3.5f),
        "the seed decides the world, and only the seed");

  // Range and continuity over a wide sweep that crosses the origin,
  // since negative coordinates are where lattice noise usually breaks.
  for (const auto kind : {noise::Kind::Value, noise::Kind::Perlin,
                          noise::Kind::Simplex}) {
    float lo = 9, hi = -9, step = 0;
    for (int y = -300; y < 300; y += 3)
      for (int x = -300; x < 300; x++) {
        const float v = noise::sample(kind, x / 29.f, y / 29.f, 11);
        lo = std::min(lo, v); hi = std::max(hi, v);
        // A tiny step, so this measures a jump rather than a slope:
        // simplex is steep, and steep is fine.
        step = std::max(step, std::abs(noise::sample(kind, x / 29.f + 0.001f,
                                                     y / 29.f, 11) - v));
      }
    std::printf("kind %d: [%.4f, %.4f], worst 0.001 step %.4f\n",
                static_cast<int>(kind), lo, hi, step);
    const float floor_ = kind == noise::Kind::Value ? 0.f : -1.f;
    check(lo >= floor_ && hi <= 1.f, "field stays in its documented range");
    check(hi - lo > 0.9f, "and it uses the range, rather than huddling at zero");
    check(step < 0.02f, "and it doesn't jump across lattice cells");
  }
  check(near(world.perlin(3.f, -5.f), 0.f, 1e-6f),
        "perlin is zero on lattice points");

  // Octaves add detail, not brightness.
  check(world.fbm(1.f, 2.f, 0) == 0.f && world.fbm(1.f, 2.f, -3) == 0.f,
        "zero octaves is zero");
  check(near(world.fbm(1.25f, -2.5f, 1), world.perlin(1.25f, -2.5f), 1e-6f),
        "one octave is the base field");
  // Detail as the part a local average can't explain, at a fine scale.
  // Total variation is the wrong measure here: normalising by amplitude
  // means octaves trade base height for texture, which is the point.
  const auto detail = [&](int octaves) {
    double energy = 0;
    int n = 0;
    for (int y = 0; y < 200; y++)
      for (int x = 0; x < 200; x++) {
        const float cx = x / 20.f, cy = y / 20.f;
        const float here = world.fbm(cx, cy, octaves);
        const float around =
            (world.fbm(cx - .02f, cy, octaves) + world.fbm(cx + .02f, cy, octaves) +
             world.fbm(cx, cy - .02f, octaves) + world.fbm(cx, cy + .02f, octaves)) / 4;
        energy += (here - around) * (here - around);
        n++;
      }
    return std::sqrt(energy / n);
  };
  const double smooth = detail(1), detailed = detail(6);
  std::printf("fbm fine detail rms: 1 octave %.5f, 6 octaves %.5f\n", smooth, detailed);
  check(detailed > smooth * 5, "more octaves really do add detail");
  float lo = 9, hi = -9;
  for (int y = -200; y < 200; y += 2)
    for (int x = -200; x < 200; x++) {
      const float v = world.fbm(x / 23.f, y / 23.f, 8);
      lo = std::min(lo, v); hi = std::max(hi, v);
    }
  check(lo >= -1.f && hi <= 1.f && hi - lo > 0.8f,
        "eight octaves keep the range and still vary");
  check(world.fbm(1.f, 1.f, 4, 2.f, 0.5f, noise::Kind::Value) >= 0.f,
        "fbm over value noise stays non-negative");
  check(world.perlin(std::nanf(""), 0) == 0.f && world.simplex(1e30f, 0) == 0.f &&
            world.fbm(0, std::numeric_limits<float>::infinity()) == 0.f,
        "absurd coordinates answer zero instead of casting them");

  // ---- pixels ----
  g::Config cfg;
  cfg.display = g::DisplayMode::Headless;
  cfg.width = 664; cfg.height = 190;
  if (!g::init(cfg)) {
    std::printf("SKIP: headless raylib init failed; maths only\n");
    std::printf("%d/%d checks passed\n", passed, run);
    return passed == run ? 0 : 1;
  }
  const auto terrain = [](float t) {
    t = std::clamp(t, 0.f, 1.f);
    if (t < 0.42f) return Color{28, 74, 120, 255};        // water
    if (t < 0.48f) return Color{206, 188, 132, 255};      // shore
    if (t < 0.72f) return Color{62, 128, 66, 255};        // lowland
    if (t < 0.86f) return Color{96, 104, 84, 255};        // highland
    return Color{238, 240, 244, 255};                     // snow
  };
  constexpr int panel = 150, gap = 14, top = 20;
  const auto scene = [&](bool after) {
    g::begin_frame();
    draw_rectangle(RectangleType{0, 0, 664, 190}, Color{16, 18, 26, 255});
    for (int p = 0; p < 4; p++) {
      const float ox = static_cast<float>(gap + p * (panel + gap));
      draw_rectangle(RectangleType{ox - 2, top - 2, panel + 4, panel + 4},
                     Color{70, 76, 92, 255});
      if (!after && p > 0) {
        // What you could ask for before: nothing. An empty panel is the
        // honest before, and it's rendered rather than mocked.
        draw_rectangle(RectangleType{ox, top, panel, panel}, Color{30, 33, 45, 255});
        continue;
      }
      for (int y = 0; y < panel; y += 2)
        for (int x = 0; x < panel; x += 2) {
          const float nx = x / 34.f, ny = y / 34.f;
          float t = 0;
          if (p == 0) t = world.value(nx, ny);
          else if (p == 1) t = world.perlin(nx, ny) * 0.5f + 0.5f;
          else if (p == 2) t = world.simplex(nx, ny) * 0.5f + 0.5f;
          else t = world.height(nx, ny, 6);
          draw_rectangle(RectangleType{ox + x, static_cast<float>(top + y), 2, 2},
                         terrain(t));
        }
    }
    g::end_frame();
  };
  namespace fs = std::filesystem;
  const fs::path dir = fs::temp_directory_path() / "afh_noise_test";
  fs::remove_all(dir); fs::create_directories(dir);
  scene(false);
  check(g::capture_frame(dir / "before.png"), "before scene captures");
  scene(true);
  check(g::capture_frame(dir / "after.png"), "after scene captures");
  const auto before = load_image(dir / "before.png");
  const auto after = load_image(dir / "after.png");
  check(before.has_value() && after.has_value(), "both scenes decode");
  if (before && after) {
    const auto colours = [&](const Image &im, int p) {
      std::set<std::uint32_t> seen;
      const int ox = gap + p * (panel + gap);
      for (int y = top; y < top + panel; y += 2)
        for (int x = ox; x < ox + panel; x += 2) {
          const Color c = im.pixel(x, y);
          seen.insert((std::uint32_t(c.r) << 16) | (std::uint32_t(c.g) << 8) | c.b);
        }
      return seen.size();
    };
    std::printf("panel colours before: %zu %zu %zu %zu; after: %zu %zu %zu %zu\n",
                colours(*before,0), colours(*before,1), colours(*before,2), colours(*before,3),
                colours(*after,0), colours(*after,1), colours(*after,2), colours(*after,3));
    check(colours(*before, 1) == 1 && colours(*before, 3) == 1,
          "before, the new panels really are empty");
    check(colours(*after, 0) == colours(*before, 0),
          "the value panel didn't change");
    check(colours(*after, 1) >= 4 && colours(*after, 2) >= 4 &&
              colours(*after, 3) >= 4,
          "perlin, simplex and fbm each render real terrain");
    check(before->rgba != after->rgba, "the scenes differ");
  }
  if (const char *shots = std::getenv("AFTERHOURS_SHOT_DIR")) {
    fs::create_directories(shots);
    for (const char *n : {"before.png", "after.png"})
      fs::copy_file(dir / n, fs::path(shots) / n, fs::copy_options::overwrite_existing);
  }
  g::shutdown();
  fs::remove_all(dir);
  std::printf("%d/%d checks passed\n", passed, run);
  return passed == run ? 0 : 1;
}
