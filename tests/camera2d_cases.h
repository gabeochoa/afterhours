// Shared by camera2d_test (raylib) and sokol_camera2d_test (Metal), because
// "works on both backends" is the whole claim and two test bodies would let
// it quietly become true of one of them.
#pragma once

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>

inline int camera2d_cases() {
  using namespace afterhours;
  int checks = 0, failures = 0;
  auto check = [&](bool ok, const char *what) {
    ++checks;
    if (!ok) { ++failures; std::fprintf(stderr, "FAIL: %s\n", what); }
  };
  auto near = [](float a, float b, float e = 0.51f) {
    return std::fabs(a - b) < e;
  };
  constexpr int W = 640, H = 400;
  const Vector2Type screen{float(W), float(H)};
  const RectangleType world{0, 0, 1280, 720};

  // --- the maths plant asked for ---------------------------------------
  camera::View2D view;
  Camera3D cam3d{};
  cam3d.projection = camera::PERSPECTIVE;
  check(cam3d.projection == 0 && camera::ORTHOGRAPHIC == 1 &&
            camera::THIRD_PERSON == 4,
        "the 3D constants share the plugin's name in this TU");
  check(near(view.zoom, 0.75f), "default zoom is the one HasCamera had");
  view.centre_on({640, 360}, screen);
  view.zoom = 1.5f;
  view.rotation = 30.f;
  const auto there = view.world_to_screen({700, 300});
  const auto back = view.screen_to_world(there);
  check(near(back.x, 700) && near(back.y, 300),
        "screen and world round trip at an angle");
  view.rotation = 0.f;

  view.fit(world, screen, 20.f);
  check(near(view.zoom, 600.f / 1280.f, 0.001f), "fit is limited by width");
  check(near(view.world_to_screen({0, 360}).x, 20) &&
            near(view.world_to_screen({1280, 360}).x, 620),
        "fit leaves the padding it was given");

  // Zoom to cursor: the world under it stays under it, including at the
  // limit, where correcting-then-clamping would slide the camera.
  view.centre_on({640, 360}, screen);
  view.zoom = 1.f;
  const Vector2Type cursor{480, 280};
  const auto under = view.screen_to_world(cursor);
  view.zoom_to_cursor(cursor, 2.f, 0.25f, 4.f);
  check(near(view.zoom, 2.f), "zoom doubled");
  check(near(view.world_to_screen(under).x, cursor.x) &&
            near(view.world_to_screen(under).y, cursor.y),
        "the cursor is still over the same world");
  view.zoom_to_cursor(cursor, 100.f, 0.25f, 4.f);
  check(near(view.zoom, 4.f), "zoom stops at its limit");
  check(near(view.world_to_screen(under).x, cursor.x),
        "and doesn't slide while pinned there");
  const auto pinned = view.offset;
  view.zoom_to_cursor(cursor, 100.f, 0.25f, 4.f);
  check(near(view.offset.x, pinned.x) && near(view.offset.y, pinned.y),
        "more wheel at the limit moves nothing");
  view.zoom_to_cursor(cursor, 0.f, 0.25f, 4.f);
  check(near(view.zoom, 4.f), "a zero factor is ignored");

  // Clamp, both ways round.
  view.centre_on({1260, 700}, screen);
  view.zoom = 1.f;
  view.clamp_to(world, screen);
  auto v = view.visible_rect(screen);
  check(near(v.x + v.width, 1280) && near(v.y + v.height, 720),
        "clamped to the far corner");
  view.centre_on({-100, -100}, screen);
  view.clamp_to(world, screen);
  v = view.visible_rect(screen);
  check(near(v.x, 0) && near(v.y, 0), "clamped to the near corner");
  view.centre_on({0, 0}, screen);
  view.zoom = 0.25f; // sees far more than there is
  view.clamp_to(world, screen);
  v = view.visible_rect(screen);
  check(near(v.x + v.width / 2, 640, 1.f) && near(v.y + v.height / 2, 360, 1.f),
        "a world smaller than the view gets centred, not cornered");

  // Follow doesn't change feel with the frame rate.
  camera::View2D fast, slow;
  fast.centre_on({0, 0}, screen);
  slow.centre_on({0, 0}, screen);
  for (int i = 0; i < 60; ++i) fast.follow({500, 200}, 1.f / 60.f, 4.f);
  for (int i = 0; i < 6; ++i) slow.follow({500, 200}, 1.f / 6.f, 4.f);
  check(near(fast.target.x, slow.target.x, 1.f) &&
            near(fast.target.y, slow.target.y, 1.f),
        "a second of following lands in the same place either way");
  check(fast.target.x > 480 && fast.target.x < 500,
        "and it's most of the way there, not on top of it");
  const auto before_dt0 = fast.target;
  fast.follow({0, 0}, 0.f, 4.f);
  check(near(fast.target.x, before_dt0.x), "dt 0 doesn't move it");
  fast.pan_screen({30, -10});
  check(near(fast.offset.x, 350) && near(fast.offset.y, 190), "pan is screen px");

  // --- pixels ----------------------------------------------------------
  auto draw_world = [&] {
    draw_rectangle({0, 0, 1280, 720}, {238, 196, 132, 255});
    draw_rectangle({0, 430, 1280, 290}, {196, 140, 92, 255});
    for (int x = 0; x <= 1280; x += 80)
      draw_rectangle({float(x), 0, 3, 720}, {214, 172, 114, 255});
    for (int y = 0; y <= 720; y += 80)
      draw_rectangle({0, float(y), 1280, 3}, {214, 172, 114, 255});
    for (int i = 0; i < 12; ++i) {
      const float x = 70.f + i * 105.f, y = 340.f + (i % 3) * 90.f;
      draw_rectangle({x - 4, y, 8, 70}, {74, 104, 62, 255});
      draw_circle(int(x), int(y - 24), 30, {96, 142, 76, 255});
      draw_circle(int(x) - 20, int(y - 4), 19, {120, 166, 88, 255});
    }
    draw_rectangle_outline({6, 6, 1268, 708}, {38, 42, 54, 255}, 8.f);
    draw_rectangle({1000, 500, 56, 56}, {228, 48, 40, 255}); // the marker
    draw_circle(1130, 580, 22, {38, 92, 168, 255});          // the player
    draw_text("SALT FLAT", 30, 30, 40, {52, 44, 38, 255});
    draw_text("cistern", 990, 460, 30, {52, 44, 38, 255});
  };
  // Raylib draws into its own target; sokol's headless pass is the target.
  auto render = [&](auto &&draw) {
#ifdef AFTER_HOURS_USE_RAYLIB
    static auto rt = load_render_texture(W, H);
    begin_texture_mode(rt);
    graphics::clear_background(Color{16, 18, 24, 255});
    draw();
    end_texture_mode();
    return capture_render_texture_rgba(rt);
#else
    graphics::begin_drawing();
    graphics::clear_background(Color{16, 18, 24, 255});
    draw();
    graphics::end_drawing();
    return capture_render_texture_rgba(graphics::metal_detail::g_headless_rt);
#endif
  };
  auto red_count = [](const RGBACapture &c) {
    int n = 0;
    for (size_t i = 0; i + 3 < c.pixels.size(); i += 4)
      if (c.pixels[i] > 200 && c.pixels[i + 1] < 90 && c.pixels[i + 2] < 90)
        ++n;
    return n;
  };
  auto px = [](const RGBACapture &c, int x, int y) {
    const auto *p = &c.pixels[(static_cast<size_t>(y) * c.width + x) * 4];
    return Color{p[0], p[1], p[2], p[3]};
  };
  auto write_shot = [](const RGBACapture &c, const char *name) {
#ifdef AFTER_HOURS_USE_RAYLIB
    const char *dir = std::getenv("AFTERHOURS_SHOT_DIR");
    if (!dir) return;
    std::filesystem::create_directories(dir);
    raylib::Image img{const_cast<uint8_t *>(c.pixels.data()), c.width,
                      c.height, 1, raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
    raylib::ExportImage(img,
                        (std::filesystem::path(dir) / name).string().c_str());
#else
    (void)c; (void)name;
#endif
  };

  camera::View2D identity;
  identity.zoom = 1.f;
  auto before = render([&] {
    camera::begin(identity);
    draw_world();
    camera::end();
  });
  check(before.has_value(), "captured the world at identity");
  write_shot(*before, "before.png");
  check(red_count(*before) == 0, "the marker is off-screen at identity");

  // A lazy camera chasing a player near the far corner, zoomed in on the
  // cursor and then clamped, which is plant's actual use.
  camera::View2D chase;
  chase.centre_on({640, 360}, screen);
  chase.zoom = 1.f;
  for (int i = 0; i < 120; ++i) chase.follow({1130, 580}, 1.f / 60.f, 4.f);
  chase.zoom_to_cursor({430, 260}, 1.6f, 0.25f, 4.f);
  chase.clamp_to(world, screen);
  auto after = render([&] {
    camera::begin(chase);
    draw_world();
    camera::end();
  });
  check(after.has_value(), "captured the followed view");
  write_shot(*after, "after.png");
  const auto marker = chase.world_to_screen({1028, 528});
  const auto player = chase.world_to_screen({1130, 580});
  const RectangleType seen = chase.visible_rect(screen);
  std::printf("  zoom %.2f target %.0f,%.0f visible %.0f,%.0f %.0fx%.0f  "
              "marker at %.0f,%.0f  red %d -> %d\n",
              chase.zoom, chase.target.x, chase.target.y, seen.x, seen.y,
              seen.width, seen.height, marker.x, marker.y, red_count(*before),
              red_count(*after));
  check(red_count(*after) > 3000, "the marker is on screen and zoomed");
  check(px(*after, int(marker.x), int(marker.y)).r > 200,
        "world_to_screen points at the marker the backend drew");
  check(px(*after, int(player.x), int(player.y)).b > 130,
        "and at the player it followed");
  check(seen.x + seen.width <= 1280.5f && seen.y + seen.height <= 720.5f,
        "the clamped view shows no void past the world");
  check(near(seen.x + seen.width, 1280, 1.f),
        "it's pinned to the far edge, because that's where the player went");

  // Fit, in pixels: the whole world, borders and all.
  camera::View2D fitted;
  fitted.fit(world, screen, 16.f);
  auto fit_shot = render([&] {
    camera::begin(fitted);
    draw_world();
    camera::end();
  });
  write_shot(*fit_shot, "fitted.png");
  check(red_count(*fit_shot) > 200, "fit shows the marker");
  check(px(*fit_shot, 4, 200).r < 60, "and leaves its padding clear");

  // The plugin tetr actually uses, on whichever backend this is.
  Entity &e = EntityHelper::createPermanentEntity();
  camera::add_singleton_components(e);
  auto *cam = EntityHelper::get_singleton_cmp<camera::HasCamera>();
  check(cam != nullptr, "HasCamera registered");
  cam->camera = chase;
  camera::BeginCameraMode begin_system;
  camera::EndCameraMode end_system;
  auto via_plugin = render([&] {
    begin_system.once(0.f);
    draw_world();
    end_system.once(0.f);
  });
  check(via_plugin.has_value() && via_plugin->pixels == after->pixels,
        "BeginCameraMode draws exactly what the plain view drew");

  std::printf("camera2d %d/%d\n", checks - failures, checks);
  return failures ? 1 : 0;
}
