#include <afterhours/src/plugins/collision3d.h>

#include <cmath>
#include <cstdio>
#include <string>

using namespace afterhours::collision3d;

static int checks = 0, failures = 0;
static void check(bool c, const std::string &w) {
  ++checks;
  if (!c) { ++failures; std::printf("  FAIL: %s\n", w.c_str()); }
}

static bool near(float a, float b, float eps = 1e-3f) { return std::fabs(a - b) <= eps; }
static bool near3(Vector3Type a, Vector3Type b, float eps = 1e-3f) {
  return near(a.x, b.x, eps) && near(a.y, b.y, eps) && near(a.z, b.z, eps);
}

int main() {
  {
    World w;
    w.add(AABB{{2, -1, -1}, {3, 1, 1}, 7});
    w.add(Sphere{{0, 0, 5}, 1.f, 9});
    auto hit = raycast(w, {0, 0, 0}, {1, 0, 0});
    check(hit && near(hit->t, 2.f) && hit->material == 7 && hit->kind == Kind::AABB, "ray hits aabb front face + material");
    check(hit && near3(hit->normal, {-1, 0, 0}), "aabb hit normal faces ray");
    auto miss = raycast(w, {0, 5, 0}, {1, 0, 0});
    check(!miss, "ray above boxes misses");
    auto sh = raycast(w, {0, 0, 0}, {0, 0, 1});
    check(sh && near(sh->t, 4.f) && sh->material == 9 && sh->kind == Kind::Sphere, "ray hits sphere + material");
    auto capped = raycast(w, {0, 0, 0}, {1, 0, 0}, 1.f);
    check(!capped, "max_dist caps the ray");
  }
  {
    World w;
    w.add(Capsule{{5, 0, 0}, 0.5f, 1.f, 3});
    auto side = raycast(w, {0, 0, 0}, {1, 0, 0});
    check(side && near(side->t, 4.5f) && side->material == 3 && side->kind == Kind::Capsule, "ray hits capsule side");
    auto cap = raycast(w, {5, 5, 0}, {0, -1, 0});
    check(cap && near(cap->t, 3.5f) && cap->kind == Kind::Capsule, "ray hits capsule top cap");
    auto miss = raycast(w, {0, 3, 0}, {1, 0, 0});
    check(!miss, "ray over capsule misses");
  }
  {
    World w;
    w.add(Heightfield{[](float x, float) { return 0.1f * x; }, -10, 10, -10, 10, 5});
    auto down = raycast(w, {2, 5, 0}, {0, -1, 0});
    check(down && near(down->point.y, 0.2f, 0.05f) && down->material == 5 && down->kind == Kind::Heightfield, "ray hits heightfield + material");
    check(down && down->normal.y > 0.9f, "heightfield normal points up");
    auto up = raycast(w, {2, 5, 0}, {0, 1, 0});
    check(!up, "ray away from heightfield misses");
    auto g = ground_height(w, 3.f, 0.f);
    check(g && near(*g, 0.3f), "ground_height samples the field");
  }

  {
    World w;
    w.add(AABB{{0, 0, 0}, {1, 1, 1}, 1});
    w.add(AABB{{5, 5, 5}, {6, 6, 6}, 2});
    w.add(Sphere{{1.4f, 0.5f, 0.5f}, 0.5f, 3});
    w.add(Capsule{{10, 0, 0}, 0.5f, 1.f, 4});
    auto box = overlap_aabb(w, {-1, -1, -1}, {2, 2, 2});
    check(box.size() == 2 && box[0].material == 1 && box[1].material == 3, "overlap_aabb returns exact set");
    auto sph = overlap_sphere(w, {0.5f, 0.5f, 0.5f}, 1.f);
    check(sph.size() == 2, "overlap_sphere returns exact set");
    auto far = overlap_sphere(w, {100, 100, 100}, 1.f);
    check(far.empty(), "overlap far away is empty");
  }

  {
    World w;
    w.add(AABB{{0, 0, 0}, {2, 2, 2}, 1});
    Vector3Type c{2.2f, 1, 1};
    Vector3Type push = push_out_sphere(w, c, 0.5f);
    Vector3Type resolved{c.x + push.x, c.y + push.y, c.z + push.z};
    check(near(resolved.x, 2.5f), "push-out vs aabb lands on surface");
    check(near3(push_out_sphere(w, resolved, 0.5f), {0, 0, 0}), "resolved sphere no longer penetrates aabb");
    Vector3Type inside = push_out_sphere(w, {1.9f, 1, 1}, 0.5f);
    check(near(1.9f + inside.x, 2.5f), "push-out from inside aabb exits nearest face");
  }
  {
    World w;
    w.add(Sphere{{0, 0, 0}, 1.f, 1});
    Vector3Type push = push_out_sphere(w, {1.2f, 0, 0}, 0.5f);
    check(near(1.2f + push.x, 1.5f), "push-out vs sphere lands on surface");
  }
  {
    World w;
    w.add(Heightfield{[](float, float) { return 2.f; }, -10, 10, -10, 10, 1});
    Vector3Type push = push_out_sphere(w, {0, 1.8f, 0}, 0.5f);
    check(near3(push, {0, 0.7f, 0}), "push-out vs heightfield lifts sphere to ground+radius");
    check(near3(push_out_sphere(w, {0, 2.5f, 0}, 0.5f), {0, 0, 0}), "sphere resting on heightfield needs no push");
  }

  {
    // Nearest of many: shapes added far-to-near, the closest surface wins.
    World w;
    w.add(AABB{{8, -1, -1}, {9, 1, 1}, 81});
    w.add(Sphere{{12, 0, 0}, 1.f, 84});
    w.add(Capsule{{5, 0, 0}, 0.5f, 1.f, 82});
    w.add(Sphere{{2, 0, 0}, 0.5f, 83});
    auto hit = raycast(w, {0, 0, 0}, {1, 0, 0});
    check(hit && near(hit->t, 1.5f) && hit->kind == Kind::Sphere && hit->index == 1 && hit->material == 83,
          "raycast returns the nearest of many shapes");
    auto mid = raycast(w, {0, 0.9f, 0}, {1, 0, 0});
    check(mid && near(mid->t, 4.5f) && mid->kind == Kind::Capsule && mid->material == 82,
          "raycast nearest skips shapes the ray misses");
  }
  {
    // Capsule vs AABB corner: exact segment-to-box distance, not the
    // radius-expanded box (which reports box-corner false positives).
    World w;
    w.add(Capsule{{1.4f, 0.5f, 1.4f}, 0.5f, 0.5f, 1});  // dist sqrt(0.32) > 0.5 past the corner
    w.add(Capsule{{1.35f, 1.85f, 1.35f}, 0.5f, 0.5f, 2}); // endpoint dist sqrt(3*0.35^2) > 0.5
    auto corner = overlap_aabb(w, {0, 0, 0}, {1, 1, 1});
    check(corner.empty(), "capsule past aabb corner does not overlap");
    World w2;
    w2.add(Capsule{{1.3f, 0.5f, 1.3f}, 0.5f, 0.5f, 3}); // dist sqrt(0.18) < 0.5
    w2.add(Capsule{{1.5f, 0.5f, 0.5f}, 0.5f, 0.5f, 4}); // exactly radius from the face
    auto near_corner = overlap_aabb(w2, {0, 0, 0}, {1, 1, 1});
    check(near_corner.size() == 2 && near_corner[0].material == 3 && near_corner[1].material == 4,
          "capsule within radius of aabb corner/face overlaps");
  }
  {
    // Heightfields are solid below the surface, for both overlap queries.
    World w;
    w.add(Heightfield{[](float x, float z) { return (x > 0.3f && x < 0.7f && z > -0.2f && z < 0.2f) ? 5.f : 0.f; },
                      -10, 10, -10, 10, 6});
    auto peak = overlap_aabb(w, {-1, 3, -1}, {1, 4, 1});
    check(peak.size() == 1 && peak[0].kind == Kind::Heightfield, "overlap_aabb finds heightfield peak between coarse samples");
    check(overlap_aabb(w, {-3.f, 1, -1}, {-2, 2, 1}).empty(), "overlap_aabb above flat heightfield misses");
    check(overlap_aabb(w, {-3.f, -2, -1}, {-2, -1, 1}).size() == 1, "overlap_aabb below heightfield surface overlaps (solid below)");
    check(overlap_sphere(w, {0, 5.2f, 0}, 1.f).size() == 1, "overlap_sphere reaches heightfield peak under its edge");
    check(overlap_sphere(w, {-3, 1, 0}, 0.5f).empty(), "overlap_sphere above heightfield misses");
    check(overlap_sphere(w, {-3, -0.5f, 0}, 0.4f).size() == 1, "overlap_sphere underground overlaps (solid below)");
  }
  {
    // Inside-origin policy, every shape: t = 0, point = origin, normal = -dir.
    World wa;
    wa.add(AABB{{-1, -1, -1}, {1, 1, 1}, 1});
    auto ha = raycast(wa, {0, 0, 0}, {1, 0, 0});
    check(ha && near(ha->t, 0.f) && near3(ha->point, {0, 0, 0}) && near3(ha->normal, {-1, 0, 0}) && ha->kind == Kind::AABB,
          "inside aabb: t=0, normal=-dir");
    World ws;
    ws.add(Sphere{{0, 0, 0}, 2.f, 2});
    auto hs = raycast(ws, {0.5f, 0, 0}, {0, 0, 1});
    check(hs && near(hs->t, 0.f) && near3(hs->normal, {0, 0, -1}) && hs->kind == Kind::Sphere,
          "inside sphere: t=0, not the exit root");
    World wc;
    wc.add(Capsule{{5, 0, 0}, 0.5f, 1.f, 3});
    auto hc = raycast(wc, {5, 0, 0}, {1, 0, 0});
    check(hc && near(hc->t, 0.f) && near3(hc->normal, {-1, 0, 0}) && hc->kind == Kind::Capsule,
          "inside capsule shaft: t=0");
    auto hcap = raycast(wc, {5, 1.2f, 0}, {0, -1, 0});
    check(hcap && near(hcap->t, 0.f) && near3(hcap->normal, {0, 1, 0}), "inside capsule cap: t=0");
    World wh;
    wh.add(Heightfield{[](float, float) { return 2.f; }, -10, 10, -10, 10, 4});
    auto hh = raycast(wh, {0, 1, 0}, {1, 0, 0});
    check(hh && near(hh->t, 0.f) && near3(hh->normal, {-1, 0, 0}) && hh->kind == Kind::Heightfield,
          "below heightfield surface: t=0, normal=-dir");
    auto hon = raycast(wh, {0, 2, 0}, {1, 0, 0});
    check(hon && near(hon->t, 0.f), "on heightfield surface: t=0");
    World wm;
    wm.add(AABB{{3, -1, -1}, {4, 1, 1}, 5});
    wm.add(Sphere{{0, 0, 0}, 2.f, 6});
    auto hm = raycast(wm, {0, 0, 0}, {1, 0, 0});
    check(hm && near(hm->t, 0.f) && hm->material == 6, "inside hit wins over shapes ahead");
    auto side = raycast(wh, {-20, 1, 0}, {1, 0, 0});
    check(side && near(side->t, 10.f) && near3(side->normal, {-1, 0, 0}), "ray enters heightfield solid through its side");
  }
  {
    // Horizontal ray vs a peak, with a huge max_dist: marching must scale
    // with the terrain, not tunnel in max_dist-sized steps.
    World w;
    w.add(Heightfield{[](float x, float) { float h = 2.f - 2.f * std::fabs(x - 5.f); return h > 0 ? h : 0.f; },
                      -10, 10, -10, 10, 7});
    auto peak = raycast(w, {-5, 1, 0}, {1, 0, 0}, 10000.f);
    check(peak && near(peak->t, 9.5f, 0.05f) && near(peak->point.y, 1.f, 0.05f) && peak->kind == Kind::Heightfield,
          "horizontal ray hits heightfield peak at max_dist=1e4");
    check(peak && peak->normal.x < -0.5f && peak->normal.y > 0.f, "peak hit normal faces the ray");
    check(!raycast(w, {-5, 3, 0}, {1, 0, 0}, 10000.f), "horizontal ray above the peak misses");
  }

  std::printf("collision3d_test: %d/%d checks passed\n", checks - failures, checks);
  return failures ? 1 : 0;
}
