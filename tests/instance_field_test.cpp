
#define FMT_HEADER_ONLY
#define AFTER_HOURS_USE_NONE
#include <fmt/format.h>

#include <afterhours/ah.h>
#include <afterhours/src/plugins/instance_field.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <limits>
#include <string>

using namespace afterhours;

static int checks = 0, failures = 0;
static void check(bool c, const std::string &w) {
  ++checks;
  if (!c) { ++failures; std::printf("  FAIL: %s\n", w.c_str()); }
}
static bool near(float a, float b) { return std::fabs(a - b) < 1e-5f; }

int main() {
  {
    auto a = scatter_field({0, 2, 0}, {100, 2, 100}, 200, 42u, 0.5f, 1.5f);
    auto b = scatter_field({0, 2, 0}, {100, 2, 100}, 200, 42u, 0.5f, 1.5f);
    auto c = scatter_field({0, 2, 0}, {100, 2, 100}, 200, 7u, 0.5f, 1.5f);
    check(a == b, "same seed scatters identically");
    check(!(a == c), "different seed scatters differently");
    check(a.size() == 200, "scatter count");
    bool in = true;
    for (auto &t : a)
      in &= t.pos.x >= 0 && t.pos.x < 100 && t.pos.z >= 0 && t.pos.z < 100 &&
            near(t.pos.y, 2.f) && t.scale.x >= 0.5f && t.scale.x < 1.5f;
    check(in, "scatter stays in bounds at ground y with scale range");
    RNGStream r1(9), r2(9);
    check(scatter_field({0,0,0},{10,0,10},10,r1) == scatter_field({0,0,0},{10,0,10},10,r2),
          "stream overload is deterministic too");
    check(scatter_field({0,0,0},{1,0,1},0,1u).empty(), "zero count scatters nothing");
  }

  {
    check(field_chunk_key_for({0, 0, 0}, 16.f).x == 0, "origin in chunk 0");
    check(field_chunk_key_for({15.9f, 0, 0}, 16.f).x == 0, "just inside stays");
    check(field_chunk_key_for({16.f, 0, 0}, 16.f).x == 1, "on boundary goes next");
    check(field_chunk_key_for({-0.1f, 0, 0}, 16.f).x == -1, "negative floors down");
    check(field_chunk_key_for({-16.f, 0, -32.f}, 16.f).z == -2, "negative boundary exact");
  }

  InstanceField field;
  {
    std::vector<InstanceTransform> ts = {
        {{1, 0, 1}, 0, {1,1,1}}, {{20, 0, 1}, 0, {1,1,1}},
        {{2, 0, 2}, 0, {1,1,1}}, {{-1, 0, -1}, 0, {1,1,1}}};
    field.build(ts, 16.f);
    check(field.chunks.size() == 3, "three chunks");
    check(field.count() == 4, "all instances kept");
    check(field.chunk_at({1,0,1}) && field.chunk_at({1,0,1})->instances.size() == 2,
          "chunk holds its two");
    check(field.chunk_at({500,0,500}) == nullptr, "empty chunk is null");
    check(field.chunks[0].key.x == -1, "chunks sorted by (z,x)");
  }

  {
    check(field_lod_for(10.f, {.full=40.f,.reduced=90.f}) == FieldLod::Full, "near is full");
    check(field_lod_for(40.f, {.full=40.f,.reduced=90.f}) == FieldLod::Full, "full edge inclusive");
    check(field_lod_for(50.f, {.full=40.f,.reduced=90.f}) == FieldLod::Reduced, "mid is reduced");
    check(field_lod_for(90.f, {.full=40.f,.reduced=90.f}) == FieldLod::Reduced, "reduced edge inclusive");
    check(field_lod_for(91.f, {.full=40.f,.reduced=90.f}) == FieldLod::Skip, "far is skip");

    auto at_cam = field.selected({8, 0, 8}, {.full=40.f,.reduced=90.f,.density=0.25f});
    check(at_cam.size() == 4, "camera near: all three chunks within full band");
  }

  {
    std::vector<InstanceTransform> ts;
    for (int i = 0; i < 100; i++) ts.push_back({{1.f + (i % 10), 0, 1.f + (i / 10)}, 0, {1,1,1}});
    InstanceField f; f.build(ts, 16.f);
    auto full = f.selected({8,0,8}, {.full=40.f,.reduced=90.f,.density=0.25f});
    check(full.size() == 100, "full band keeps all");
    auto far = f.selected({1000,0,8}, {.full=40.f,.reduced=90.f,.density=0.25f});
    check(far.empty(), "skip band keeps none");
    auto mid1 = f.selected({58,0,8}, {.full=40.f,.reduced=90.f,.density=0.25f});
    auto mid2 = f.selected({60,0,9}, {.full=40.f,.reduced=90.f,.density=0.25f});
    check(mid1 == mid2, "reduced subset stable as camera moves in band");
    check(mid1.size() > 10 && mid1.size() < 40, "reduced subset near density");
    auto none = f.selected({58,0,8}, {.full=40.f,.reduced=90.f,.density=0.f});
    check(none.empty(), "density 0 keeps none");
    auto all = f.selected({58,0,8}, {.full=40.f,.reduced=90.f,.density=1.f});
    check(all.size() == 100, "density 1 keeps all");
  }

  // LOD distance is to the chunk AABB, not its centre: a camera standing
  // in a 64-wide chunk's corner is ~45 from the centre but distance 0.
  {
    check(near(field_chunk_distance_xz({1, 0, 1}, {0, 0}, 64.f), 0.f),
          "inside chunk corner is distance 0");
    check(near(field_chunk_distance_xz({15, 0, 15}, {0, 0}, 16.f), 0.f),
          "inside chunk is distance 0");
    check(near(field_chunk_distance_xz({18, 0, 8}, {0, 0}, 16.f), 2.f),
          "outside an edge is the edge distance");
    check(std::fabs(field_chunk_distance_xz({20, 0, 20}, {0, 0}, 16.f) -
                    std::sqrt(32.f)) < 1e-5f,
          "diagonal outside a corner is the corner distance");
    check(near(field_chunk_distance_xz({-20, 0, -8}, {-1, -1}, 16.f), 4.f),
          "negative chunk edge distance");

    std::vector<InstanceTransform> ts = {{{1, 0, 1}, 0, {1,1,1}}};
    InstanceField f; f.build(ts, 64.f);
    auto in_corner = f.selected({1, 0, 1}, {.full=10.f,.reduced=20.f,.density=0.f});
    check(in_corner.size() == 1, "camera in chunk corner gets the full chunk");
  }

  // Hysteresis: hovering across a band edge holds the current band.
  // Chunk [0,16] on x, camera z=8, so AABB distance is camera.x - 16.
  {
    std::vector<InstanceTransform> ts;
    for (int i = 0; i < 100; i++) ts.push_back({{1.f + (i % 10), 0, 1.f + (i / 10)}, 0, {1,1,1}});
    const FieldLodBands bands{.full=40.f,.reduced=90.f,.density=0.25f,.margin=0.15f};

    InstanceField fresh; fresh.build(ts, 16.f);
    check(fresh.lod({58, 0, 8}, fresh.chunks[0], bands) == FieldLod::Reduced,
          "first query seeds from the plain bands");

    InstanceField f; f.build(ts, 16.f);
    check(f.lod({56, 0, 8}, f.chunks[0], bands) == FieldLod::Full,
          "at the full edge is full");
    bool held_full = true;
    for (int i = 0; i < 50; i++)
      held_full &= f.selected(i % 2 ? Vector3Type{57, 0, 8} : Vector3Type{55, 0, 8},
                               bands).size() == 100;
    check(held_full, "hovering across the full edge does not flip-flop");
    check(f.lod({63, 0, 8}, f.chunks[0], bands) == FieldLod::Reduced,
          "past the margin goes reduced");
    bool held_reduced = true;
    for (int i = 0; i < 50; i++)
      held_reduced &= f.lod(i % 2 ? Vector3Type{57, 0, 8} : Vector3Type{55, 0, 8},
                            f.chunks[0], bands) == FieldLod::Reduced;
    check(held_reduced, "hovering back across the full edge stays reduced");
    check(f.lod({49, 0, 8}, f.chunks[0], bands) == FieldLod::Full,
          "inside the margin comes back to full");
    check(f.lod({120, 0, 8}, f.chunks[0], bands) == FieldLod::Skip,
          "past the reduced margin goes skip");
    bool held_skip = true;
    for (int i = 0; i < 50; i++)
      held_skip &= f.lod(i % 2 ? Vector3Type{107, 0, 8} : Vector3Type{105, 0, 8},
                         f.chunks[0], bands) == FieldLod::Skip;
    check(held_skip, "hovering across the reduced edge stays skip");
    check(f.lod({90, 0, 8}, f.chunks[0], bands) == FieldLod::Reduced,
          "inside the reduced margin comes back to reduced");

    f.reset_lod_hysteresis();
    check(f.lod({55, 0, 8}, f.chunks[0], bands) == FieldLod::Full,
          "reset reseeds from the plain bands");

    InstanceField m0; m0.build(ts, 16.f);
    const FieldLodBands no_margin{.full=40.f,.reduced=90.f,.density=0.25f,.margin=0.f};
    check(m0.lod({56, 0, 8}, m0.chunks[0], no_margin) == FieldLod::Full,
          "margin 0: edge is full");
    check(m0.lod({57, 0, 8}, m0.chunks[0], no_margin) == FieldLod::Reduced,
          "margin 0: just past the edge switches");
  }

  // scatter_field: flat y, and ranges guarded once.
  {
    auto ordered = scatter_field({0, 2, 0}, {100, 2, 100}, 50, 42u, 0.5f, 1.5f);
    auto inverted = scatter_field({100, 2, 100}, {0, 999, 0}, 50, 42u, 1.5f, 0.5f);
    check(inverted == ordered, "inverted ranges scatter like the ordered ones");
    auto tall_box = scatter_field({0, 2, 0}, {100, 500, 100}, 50, 42u, 0.5f, 1.5f);
    check(tall_box == ordered, "max.y does not change the flat scatter");
    bool flat = true;
    for (auto &t : tall_box) flat &= near(t.pos.y, 2.f);
    check(flat, "every instance sits at min.y");
    const float inf = std::numeric_limits<float>::infinity();
    const float nan = std::numeric_limits<float>::quiet_NaN();
    check(scatter_field({0,0,0},{inf,0,10},10,1u).empty(),
          "non-finite box scatters nothing");
    check(scatter_field({0,0,0},{10,0,10},10,1u,nan,1.f).empty(),
          "non-finite scale scatters nothing");
  }

  // build groups by chunk at scale: correct, sorted, input-ordered, fast.
  {
    const int n = 200000;
    std::vector<InstanceTransform> ts;
    ts.reserve(n);
    for (int i = 0; i < n; i++) {
      uint32_t h = static_cast<uint32_t>(i) * 2654435761u;
      float x = static_cast<float>(h % 40000u) / 100.f;
      float z = static_cast<float>((h >> 8) % 40000u) / 100.f;
      ts.push_back({{x, 0, z}, static_cast<float>(i), {1,1,1}});
    }
    InstanceField f;
    auto t0 = std::chrono::steady_clock::now();
    f.build(ts, 4.f);
    auto t1 = std::chrono::steady_clock::now();
    double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
    check(f.count() == static_cast<size_t>(n), "large build keeps every instance");
    check(f.chunks.size() > 1000, "large build spreads over many chunks");
    bool sorted = true, grouped = true, ordered = true;
    for (size_t ci = 0; ci < f.chunks.size(); ci++) {
      const FieldChunk &c = f.chunks[ci];
      if (ci > 0) {
        const FieldChunkKey &p = f.chunks[ci - 1].key;
        sorted &= p.z < c.key.z || (p.z == c.key.z && p.x < c.key.x);
      }
      for (size_t i = 0; i < c.instances.size(); i++) {
        grouped &= field_chunk_key_for(c.instances[i].pos, 4.f) == c.key;
        if (i > 0) ordered &= c.instances[i].yaw_deg > c.instances[i - 1].yaw_deg;
      }
    }
    check(sorted, "large build chunks sorted by (z,x)");
    check(grouped, "large build puts every instance in its chunk");
    check(ordered, "large build keeps input order within chunks");
    check(ms < 1000.0, "large build is not quadratic");
  }

  std::printf("instance_field_test: %d/%d checks passed\n", checks - failures, checks);
  return failures ? 1 : 0;
}
