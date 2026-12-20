// Raster canvas: fast strokes without gaps, dirty rectangles, texture
// sync that uploads only what changed, signature PNG export, and a real
// headless render of stroke/lasso/undo states. Pass a path to keep the
// render as a PNG.


#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "../src/graphics.h"
#include "../src/plugins/canvas_texture.h"
#include "../src/plugins/files.h"

using namespace afterhours;
using namespace afterhours::canvas;
namespace g = afterhours::graphics;

static int checks = 0;
static int failures = 0;

static void check(bool cond, const char *what) {
  checks++;
  if (!cond) {
    failures++;
    std::printf("  FAIL: %s\n", what);
  }
}

static RasterCanvas scene() {
  RasterCanvas canvas(256, 270, 2);
  canvas.layers[0].pixels = PixelBuffer(256, 270, {243, 231, 205, 255});
  canvas.set_active_layer(1);
  canvas.begin_stroke(Brush{{52, 96, 140, 255}, 7.f}, {8, 82}, 1.f);
  for (int x = 8; x <= 248; x += 16)
    canvas.extend_stroke({static_cast<float>(x),
                          82.f + 26.f * std::sin(x / 34.f)});
  canvas.end_stroke();
  canvas.begin_stroke(Brush{{74, 116, 72, 255}, 5.f}, {14, 48}, 1.f);
  for (int x = 14; x <= 150; x += 8)
    canvas.extend_stroke({static_cast<float>(x),
                          48.f - 22.f * std::abs(std::sin(x / 22.f))});
  canvas.end_stroke();
  canvas.begin_stroke(Brush{{130, 94, 60, 255}, 4.f}, {20, 240}, 1.f);
  canvas.extend_stroke({236, 130});
  canvas.end_stroke();
  for (Brush brush : {Brush{{40, 36, 30, 255}, 5.f}}) {
    canvas.begin_stroke(brush, {206, 22}, 1.f);
    canvas.extend_stroke({238, 54});
    canvas.end_stroke();
    canvas.begin_stroke(brush, {238, 22}, 1.f);
    canvas.extend_stroke({206, 54});
    canvas.end_stroke();
  }
  for (int y = 196; y < 228; y++)
    for (int x = 34; x < 76; x++)
      canvas.layers[1].pixels.set_pixel(x, y, {178, 62, 48, 255});
  canvas.begin_stroke(Brush{{90, 48, 36, 255}, 7.f}, {30, 198}, 1.f);
  canvas.extend_stroke({55, 178});
  canvas.extend_stroke({80, 198});
  canvas.end_stroke();
  canvas.mark_dirty(1, {0, 0, 256, 270});
  return canvas;
}

static std::vector<RasterCanvas> states() {
  std::vector<RasterCanvas> out;
  out.push_back(scene());
  RasterCanvas moved = scene();
  std::vector<CanvasPoint> loop = {
      {26, 172}, {84, 172}, {84, 232}, {26, 232}};
  moved.lift_selection(loop);
  moved.move_selection(96, -6);
  out.push_back(moved);
  moved.commit_selection();
  moved.begin_stroke(Brush{{122, 62, 168, 255}, 9.f}, {12, 150}, 1.f);
  moved.extend_stroke({244, 252});
  moved.end_stroke();
  out.push_back(moved);
  moved.undo();
  out.push_back(std::move(moved));
  return out;
}

int main(int argc, char **argv) {
  {
    RasterCanvas canvas(320, 120);
    canvas.layers[0].dirty.reset();
    PixelBuffer before = canvas.layers[0].pixels;
    check(canvas.begin_stroke(Brush{{200, 30, 30, 255}, 6.f}, {10, 100}, 1.f),
          "stroke begins");
    canvas.extend_stroke({310, 16});
    auto points = canvas.end_stroke();
    bool gap = false;
    for (int i = 0; i <= 600; i++) {
      float t = i / 600.f;
      int x = static_cast<int>(10 + 300 * t);
      int y = static_cast<int>(100 - 84 * t);
      gap |= canvas.layers[0].pixels.pixel(x, y).a == 0;
    }
    check(!gap, "one fast sample pair paints a line with no gaps");
    check(points.size() == 2 && points[1].x == 310,
          "the session captures the raw points");
    PixelRect changed =
        PixelHistory::changed_rect(before, canvas.layers[0].pixels);
    check(canvas.layers[0].dirty && *canvas.layers[0].dirty == changed,
          "dirty rectangle is exactly the stroke bounds");
    PixelBuffer after = canvas.layers[0].pixels;
    check(canvas.undo() && canvas.layers[0].pixels.rgba == before.rgba,
          "undoing a fast stroke restores every byte");
    check(canvas.redo() && canvas.layers[0].pixels.rgba == after.rgba,
          "redo repaints it exactly");
  }

  {
    RasterCanvas a(200, 80), b(200, 80);
    for (RasterCanvas *c : {&a, &b}) {
      c->begin_stroke(Brush{{0, 0, 0, 110}, 8.f}, {10, 40}, 0.3f);
      for (int i = 0; i < 12; i++)
        c->extend_stroke({10.f + i * 15, 40.f + (i % 2) * 8});
      c->end_stroke();
    }
    check(a.layers[0].pixels.rgba == b.layers[0].pixels.rgba,
          "mouse and gamepad points run one smoothed sequence");
    check(a.history.undo_stack.size() == 1, "the stroke is one undo step");

    RasterCanvas wash(200, 40);
    wash.begin_stroke(Brush{{0, 0, 0, 110}, 10.f}, {10, 20}, 1.f);
    wash.extend_stroke({190, 20});
    wash.end_stroke();
    bool beaded = false;
    for (int x = 40; x < 170; x++)
      beaded |= wash.layers[0].pixels.pixel(x, 20).a != 110;
    check(!beaded, "overlapping stamps don't bead a translucent brush");
    wash.begin_stroke(Brush{{}, 12.f, true}, {90, 20}, 1.f);
    wash.extend_stroke({110, 20});
    wash.end_stroke();
    check(wash.layers[0].pixels.pixel(100, 20).a == 0 &&
              wash.layers[0].pixels.pixel(50, 20).a == 110,
          "the eraser clears only its own pass");
  }

  {
    RasterCanvas canvas(60, 40, 2);
    canvas.layers[0].pixels = PixelBuffer(60, 40, {255, 255, 255, 255});
    canvas.set_active_layer(1);
    canvas.begin_stroke(Brush{{255, 0, 0, 255}, 6.f}, {10, 20}, 1.f);
    canvas.extend_stroke({50, 20});
    canvas.end_stroke();
    check(canvas.flattened().pixel(30, 20) == Pixel{255, 0, 0, 255},
          "flattening puts the top layer over the base");
    canvas.layers[1].visible = false;
    check(canvas.flattened().pixel(30, 20) == Pixel{255, 255, 255, 255},
          "a hidden layer stays out of the flatten");
    canvas.layers[1].visible = true;
    auto undone = canvas.undo();
    check(undone && undone->layer == 1 &&
              canvas.layers[1].pixels.pixel(30, 20).a == 0 &&
              canvas.layers[0].pixels.pixel(30, 20).r == 255,
          "undo touches the layer the stroke was on");
    check(canvas.add_layer() == 2 && !canvas.set_active_layer(9),
          "layers add, and a bad active layer refuses");

    std::size_t entries = canvas.history.undo_stack.size();
    canvas.begin_stroke(Brush{{0, 0, 255, 255}, 8.f}, {12, 12}, 1.f);
    canvas.extend_stroke({24, 12});
    canvas.end_stroke();
    std::vector<CanvasPoint> loop = {{6, 6}, {30, 6}, {30, 18}, {6, 18}};
    check(canvas.lift_selection(loop), "canvas lasso lifts");
    canvas.move_selection(20, 14);
    canvas.cancel_selection();
    check(canvas.history.undo_stack.size() == entries + 1,
          "a cancelled lasso leaves no undo entry");
    canvas.lift_selection(loop);
    canvas.move_selection(20, 14);
    canvas.commit_selection();
    check(canvas.layers[1].pixels.pixel(38, 26).b == 255,
          "a committed lasso lands at its offset");
    canvas.undo();
    check(canvas.layers[1].pixels.pixel(18, 12).b == 255 &&
              canvas.layers[1].pixels.pixel(38, 26).a == 0,
          "one undo puts the lasso back");
  }

  if (std::filesystem::exists("../resources/shaders/blur.fs"))
    std::filesystem::current_path("..");
  files::init("raster_canvas_test");
  g::Config cfg;
  cfg.display = g::DisplayMode::Headless;
  cfg.width = 1088;
  cfg.height = 330;
  cfg.title = "raster canvas test";
  if (!g::init(cfg)) {
    std::printf("SKIP: headless init failed (%d checks so far)\n", checks);
    return failures == 0 ? 0 : 1;
  }

  {
    RasterCanvas canvas(64, 48, 2);
    CanvasTextures textures;
    CanvasSync first = textures.sync(canvas);
    check(first.ok && first.full_uploads == 2 && first.rect_uploads == 0,
          "the first sync uploads each layer whole");
    canvas.set_active_layer(1);
    canvas.begin_stroke(Brush{{20, 180, 60, 255}, 6.f}, {10, 24}, 1.f);
    canvas.extend_stroke({30, 24});
    canvas.end_stroke();
    PixelRect dirty = *canvas.layers[1].dirty;
    CanvasSync second = textures.sync(canvas);
    check(second.ok && second.full_uploads == 0 && second.rect_uploads == 1 &&
              second.bytes_uploaded ==
                  static_cast<std::size_t>(dirty.width) * dirty.height * 4,
          "the next sync uploads only the dirty rectangle");
    auto readback = textures.layers[1].readback();
    check(readback && readback->pixels[(24 * 64 + 20) * 4 + 1] == 180 &&
              readback->pixels[(2 * 64 + 60) * 4 + 3] == 0,
          "the GPU texture holds the stroke and nothing else");
    CanvasSync third = textures.sync(canvas);
    check(third.bytes_uploaded == 0, "a clean canvas uploads nothing");
  }

  {
    RasterCanvas pad(320, 96);
    std::vector<std::vector<std::pair<float, float>>> signature = {
        {{0.06f, 0.78f}, {0.12f, 0.25f}, {0.18f, 0.72f}, {0.24f, 0.30f},
         {0.30f, 0.70f}, {0.42f, 0.55f}, {0.50f, 0.75f}},
        {{0.55f, 0.72f}, {0.63f, 0.28f}, {0.70f, 0.70f}, {0.80f, 0.45f},
         {0.94f, 0.62f}},
        {{std::nanf(""), 0.5f}, {1.4f, -0.2f}, {0.90f, 0.15f}}};
    check(draw_normalized_strokes(pad, signature,
                                  Brush{{30, 30, 70, 255}, 3.f}) == 3,
          "saved signature strokes replay through the stroke session");
    auto dir = std::filesystem::temp_directory_path() / "raster_canvas_test";
    std::filesystem::create_directories(dir);
    auto path = dir / "signature.png";
    check(export_canvas_png(pad, path, {255, 255, 255, 255}),
          "the signature exports as PNG");
    auto loaded = load_image(path);
    int ink = 0;
    if (loaded)
      for (std::size_t i = 0; i < loaded->rgba.size(); i += 4)
        ink += loaded->rgba[i] == 30 && loaded->rgba[i + 2] == 70;
    check(loaded && loaded->width == 320 && loaded->height == 96 && ink > 400,
          "the PNG round-trips at size with the ink in it");
    check(loaded && loaded->rgba[0] == 255,
          "the corrupt point didn't paint the corner");
    auto bytes = canvas_png_bytes(pad);
    check(bytes && bytes->size() > 8 && (*bytes)[1] == 'P',
          "PNG bytes come from the same code");
    std::filesystem::remove_all(dir);
  }

  {
    std::vector<RasterCanvas> panels = states();
    std::vector<CanvasTextures> textures(panels.size());
    for (std::size_t i = 0; i < panels.size(); i++)
      check(textures[i].sync(panels[i]).ok, "panel textures sync");
    g::begin_frame();
    g::clear_background(Color{38, 36, 34, 255});
    const char *labels[] = {"1 strokes", "2 lasso moved",
                            "3 one more stroke", "4 undo"};
    for (std::size_t i = 0; i < panels.size(); i++) {
      float x = 12.f + i * 270;
      textures[i].draw(panels[i], x, 42.f);
      draw_text(labels[i], x + 2, 14.f, 20.f, Color{240, 236, 228, 255});
    }
    draw_rectangle_lines_ex(RectangleType{12 + 270 + 122, 42 + 166, 58, 60}, 2.f,
                         Color{200, 40, 140, 255});
    g::end_frame();
    auto frame = capture_render_texture_rgba(g::get_render_texture());
    check(frame && frame->width >= 1088, "headless render reads back");
    if (frame) {
      auto at = [&](int x, int y) {
        const std::uint8_t *p =
            frame->pixels.data() +
            (static_cast<std::size_t>(y) * frame->width + x) * 4;
        return Pixel{p[0], p[1], p[2], p[3]};
      };
      check(at(12 + 55, 42 + 212) == Pixel{178, 62, 48, 255},
            "render: the house starts on the left");
      check(at(12 + 270 + 151, 42 + 206) == Pixel{178, 62, 48, 255} &&
                at(12 + 270 + 55, 42 + 212).r > 200,
            "render: the lasso moved the house and cleared its origin");
      Pixel purple = at(12 + 540 + 128, 42 + 201);
      check(purple.r == 122 && purple.b == 168,
            "render: the extra fast stroke shows");
      check(at(12 + 810 + 128, 42 + 201) != purple,
            "render: undo took that stroke away");
    }
    if (argc > 1) {
      auto png = capture_render_texture_png(g::get_render_texture());
      if (png) {
        std::FILE *f = std::fopen(argv[1], "wb");
        std::fwrite(png->bytes.data(), 1, png->bytes.size(), f);
        std::fclose(f);
        std::printf("wrote %s (%zu bytes)\n", argv[1], png->bytes.size());
      }
    }
  }

  g::shutdown();
  std::printf("%d/%d checks passed\n", checks - failures, checks);
  return failures == 0 ? 0 : 1;
}
