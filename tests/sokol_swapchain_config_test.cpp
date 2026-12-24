// One child per Metal config; headless, so no real window/drag is proven.
#if !defined(AFTER_HOURS_USE_RAYLIB) && !defined(AFTER_HOURS_USE_VULKAN) && \
    !defined(AFTER_HOURS_USE_SOKOL)
#define AFTER_HOURS_USE_SOKOL
#endif

#include <afterhours/src/drawing_helpers.h>
#include <afterhours/src/graphics.h>
#include <afterhours/src/low_level_draw.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <string>
#include <sys/wait.h>

namespace g = afterhours::graphics;
using afterhours::Color;
using Kind = g::GraphicsAllocationKind;

static int checks = 0;
static int failures = 0;

static void check(bool condition, const char *message) {
  ++checks;
  if (condition)
    return;
  ++failures;
  std::fprintf(stderr, "FAIL: %s\n", message);
}

static int finish_child() {
  std::printf("checks=%d\n", checks - failures);
  std::printf("checks_total=%d\n", checks);
  return failures == 0 ? 0 : 1;
}

static Color pixel_of(const g::RenderTextureType &rt, int x, int y) {
  const auto capture = afterhours::capture_render_texture_rgba(rt);
  if (!capture)
    return {};
  const std::size_t at =
      (static_cast<std::size_t>(y) * capture->width + x) * 4;
  if (at + 3 >= capture->pixels.size())
    return {};
  return Color{capture->pixels[at], capture->pixels[at + 1],
               capture->pixels[at + 2], capture->pixels[at + 3]};
}

static int lit_pixels(const g::RenderTextureType &rt, int channel) {
  const auto capture = afterhours::capture_render_texture_rgba(rt);
  if (!capture)
    return 0;
  int lit = 0;
  for (std::size_t i = static_cast<std::size_t>(channel);
       i < capture->pixels.size(); i += 4)
    lit += capture->pixels[i] > 180;
  return lit;
}

static bool is(Color got, Color want) {
  const auto near = [](int a, int b) { return a > b - 8 && a < b + 8; };
  return near(got.r, want.r) && near(got.g, want.g) && near(got.b, want.b);
}

static afterhours::Font load_test_font() {
  const auto path = std::filesystem::path(AFTERHOURS_TEST_FIXTURES) /
                    "AtkinsonHyperlegible-Regular.ttf";
  return afterhours::load_font_from_file(path.c_str());
}

static std::uint64_t image_bytes(const g::GraphicsCensus &census,
                                 const char *use) {
  std::uint64_t total = 0;
  for (const auto &a : census.allocations)
    if (a.kind == Kind::Image && a.use == use)
      total += a.allocated_bytes;
  return total;
}

static int count_kind(const g::GraphicsCensus &census,
                      g::GraphicsAllocationKind kind) {
  int n = 0;
  for (const auto &a : census.allocations)
    n += a.kind == kind;
  return n;
}

static g::Config headless(int w, int h) {
  g::Config c;
  c.display = g::DisplayMode::Headless;
  c.width = w;
  c.height = h;
  return c;
}
static void fill(int w, int h, Color c) {
  afterhours::draw_rectangle(
      {0, 0, static_cast<float>(w), static_cast<float>(h)}, c);
}
static void white_text(const afterhours::Font &font, const char *text, float x,
                       float y, float size = 32.f) {
  afterhours::draw_text_ex(font, text, {x, y}, size, 1.f,
                           Color{255, 255, 255, 255});
}
static void report(const char *name, std::uint64_t value) {
  std::printf("%s=%llu\n", name, static_cast<unsigned long long>(value));
}

static int depth_child(g::DepthFormat format, bool exercise_targets) {
  auto config = headless(1024, 768);
  config.depth_format = format;
  config.drawable_count = 2;
  if (!g::init(config))
    return 77;

  const auto &rt = g::get_render_texture();
  const bool want_depth = format != g::DepthFormat::None;
  check((rt.depth_img_id != 0) == want_depth,
        "the headless target has the depth attachment that was asked for");
  check((rt.depth_view_id != 0) == want_depth, "and the view to match");
  const auto expected = format == g::DepthFormat::None ? SG_PIXELFORMAT_NONE
                        : format == g::DepthFormat::Depth ? SG_PIXELFORMAT_DEPTH
                                                           : SG_PIXELFORMAT_DEPTH_STENCIL;
  if (want_depth)
    check(sg_query_image_desc({rt.depth_img_id}).pixel_format == expected,
          "the depth texture is the format that was asked for");
  check(sg_query_desc().environment.defaults.depth_format == expected,
        "the environment defaults say the same thing");

  const auto font = load_test_font();
  g::begin_frame();
  fill(1024, 768, Color{20, 20, 30, 255});
  afterhours::draw_rectangle({400, 300, 224, 168}, Color{0, 200, 0, 255});
  white_text(font, "depth declined", 40, 40);
  g::end_frame();
  check(is(pixel_of(rt, 512, 384), Color{0, 200, 0, 255}),
        "the frame drew into the target");
  check(lit_pixels(rt, 0) > 200, "including its text");
  check(sgl_get_context().id == sgl_default_context().id,
        "the frame ended back in the default context");

  auto second = afterhours::load_render_texture(512, 384);
  check((second.depth_img_id != 0) == want_depth,
        "a render texture the backend creates follows the same answer");
  g::begin_frame();
  afterhours::begin_texture_mode(second);
  fill(512, 384, Color{0, 0, 200, 255});
  white_text(font, "target", 20, 20);
  afterhours::end_texture_mode();
  g::end_frame();
  check(is(pixel_of(second, 256, 192), Color{0, 0, 200, 255}), "and draws");
  check(lit_pixels(second, 0) > 100, "with text in its own context");

  const auto census = g::graphics_census();
  check(census.available, "the census is available on Metal");
  check(census.device_allocated_bytes > 0, "the device reports a total");
  check(!census.allocations.empty(), "and the backend can name allocations");
  check(count_kind(census, Kind::Buffer) > 0,
        "buffers are in it");
  check(count_kind(census, Kind::Image) > 0,
        "images are in it");
  check(count_kind(census, Kind::UniformBuffer) == 2,
        "both uniform rings are in it, because leaving them out would make "
        "the sum lie by megabytes");
  check(census.bytes(Kind::UniformBuffer) >=
            8ull * 1024 * 1024,
        "the uniform rings carry their real size");
  check(census.drawable_count == 0 &&
            count_kind(census, Kind::WindowDrawable) ==
                0,
        "a headless census claims no window textures and no drawable count");
  check(census.named_bytes() > 0 &&
            census.named_bytes() <= census.device_allocated_bytes,
        "the named allocations fit inside the device total");
  bool labelled = false;
  bool sized = true;
  bool identified = true;
  for (const auto &a : census.allocations) {
    labelled |= a.label.rfind("sgl-vertex-buffer", 0) == 0;
    sized &= a.allocated_bytes > 0;
    identified &= !a.use.empty();
    if (a.kind == Kind::Image)
      identified &= a.width > 0 && a.height > 0;
  }
  check(labelled, "a debug build's vertex buffers are named by their label");
  check(sized, "every allocation carries a size");
  check(identified, "and says what it is for, with dimensions on images");

  report("depth_bytes", image_bytes(census, "depth attachment"));
  report("image_bytes", census.bytes(Kind::Image));
  report("buffer_bytes", census.bytes(Kind::Buffer));
  report("device_bytes", census.device_allocated_bytes);
  report("allocations", census.allocations.size());

  if (exercise_targets) {
    auto blurred = afterhours::load_render_texture(512, 384);
    g::begin_frame();
    afterhours::begin_texture_mode(blurred);
    afterhours::blur_render_texture(second, blurred, 0.002f, 0.f);
    afterhours::end_texture_mode();
    g::end_frame();
    check(lit_pixels(blurred, 2) > 1000,
          "a textured quad draws into a target with no depth");
    afterhours::unload_render_texture(blurred);

    auto msaa = afterhours::load_msaa_render_texture(256, 128, 4);
    check(msaa.depth_img_id == 0, "an MSAA target declines depth too");
    g::begin_frame();
    afterhours::begin_texture_mode(msaa);
    fill(256, 128, Color{0, 0, 0, 255});
    white_text(font, "msaa text", 20, 40);
    afterhours::end_texture_mode();
    g::end_frame();
    check(lit_pixels(msaa, 0) > 100,
          "text draws in an MSAA target with its own pipeline");
    afterhours::unload_render_texture(msaa);

    auto color = afterhours::load_render_texture(128, 128);
    auto fb = afterhours::load_framebuffer();
    auto depth = afterhours::load_texture_depth(128, 128);
    afterhours::framebuffer_attach(fb, afterhours::texture_of(color),
                                   afterhours::FramebufferAttach::Color);
    afterhours::framebuffer_attach(fb, depth,
                                   afterhours::FramebufferAttach::Depth);
    check(afterhours::framebuffer_complete(fb),
          "an explicit framebuffer with depth completes");
    g::begin_frame();
    afterhours::enable_framebuffer(fb);
    fill(128, 128, Color{200, 0, 0, 255});
    white_text(font, "depth", 10, 50, 24.f);
    afterhours::disable_framebuffer();
    g::end_frame();
    check(is(pixel_of(color, 120, 120), Color{200, 0, 0, 255}),
          "and draws beside a window that has none");
    check(lit_pixels(color, 1) > 50, "text included");
    afterhours::unload_framebuffer(fb);
    afterhours::unload_render_texture(color);
  }

  afterhours::unload_render_texture(second);
  g::shutdown();
  return finish_child();
}

static void paint_frame(int width, int height) {
  g::begin_frame();
  fill(width, height, Color{10, 10, 10, 255});
  afterhours::draw_rectangle({20, 20, 60, 60}, Color{0, 200, 0, 255});
  g::end_frame();
}

static void resize_and_paint(int w, int h) {
  g::set_window_size(w, h);
  paint_frame(w, h);
  paint_frame(w, h);
}

static int area_child() {
  auto config = headless(800, 600);
  config.depth_format = g::DepthFormat::None;
  config.draw_buffer_sizing = g::DrawBufferSizing::WindowArea;
  if (!g::init(config))
    return 77;

  paint_frame(800, 600);
  auto stats = g::frame_draw_stats();
  check(stats.max_vertices == 32768 && stats.max_commands == 4096,
        "an 800x600 window gets buffers for 800x600");
  const auto small = g::graphics_census();
  report("small_buffer_bytes", small.bytes(Kind::Buffer));

  resize_and_paint(1600, 1200);
  stats = g::frame_draw_stats();
  check(stats.max_vertices == 131072 && stats.max_commands == 8192,
        "a window that grew gets bigger segments");
  check(is(pixel_of(g::get_render_texture(), 50, 50), Color{0, 200, 0, 255}),
        "and the resized buffers draw");
  const auto big = g::graphics_census();
  report("big_buffer_bytes", big.bytes(Kind::Buffer));
  check(big.bytes(Kind::Buffer) >
            small.bytes(Kind::Buffer),
        "which the census can see on the device");

  resize_and_paint(800, 600);
  stats = g::frame_draw_stats();
  check(stats.max_vertices == 32768 && stats.max_commands == 4096,
        "going back to the laptop gives the tall display's buffers back");
  const auto back = g::graphics_census();
  report("back_buffer_bytes", back.bytes(Kind::Buffer));
  check(back.bytes(Kind::Buffer) ==
            small.bytes(Kind::Buffer),
        "all of them, including the ones a flush made");

  resize_and_paint(820, 610);
  stats = g::frame_draw_stats();
  check(stats.max_vertices == 32768 && stats.max_commands == 4096,
        "a resize inside a size bucket changes nothing");

  g::shutdown();
  return finish_child();
}

static void big_primitive() {
  sgl_begin_triangles();
  sgl_c4b(40, 40, 90, 255);
  for (int i = 0; i < 299; i++) {
    sgl_v2f(0.f, 0.f);
    sgl_v2f(2.f, 0.f);
    sgl_v2f(0.f, 2.f);
  }
  sgl_c4b(0, 255, 0, 255);
  sgl_v2f(64.f, 20.f);
  sgl_v2f(110.f, 80.f);
  sgl_v2f(18.f, 80.f);
  sgl_end();
}

static int grow_child() {
  auto config = headless(128, 96);
  config.depth_format = g::DepthFormat::None;
  config.draw_buffer_vertices = 512;
  config.draw_buffer_commands = 64;
  config.grow_draw_buffers_on_overrun = true;
  if (!g::init(config))
    return 77;

  g::begin_frame();
  for (int i = 0; i < 300; i++)
    fill(4, 4, Color{40, 40, 90, 255});
  afterhours::draw_rectangle({44, 34, 40, 28}, Color{0, 255, 0, 255});
  g::end_frame();
  auto stats = g::frame_draw_stats();
  check(stats.flushes >= 2 && !stats.overran(),
        "a big frame flushes without overrunning");
  paint_frame(128, 96);
  check(g::frame_draw_stats().max_vertices == 512,
        "and the buffers stay the size they were");

  g::begin_frame();
  fill(128, 96, Color{255, 0, 0, 255});
  check(!sgl_resize_buffers(4096, 256),
        "resizing with work recorded is refused");
  check(sgl_max_vertices() == 512, "and nothing changed size on the way");
  big_primitive();
  g::end_frame();
  stats = g::frame_draw_stats();
  check(stats.vertices_full && stats.overran(),
        "one primitive bigger than a segment overruns it");
  check(stats.max_vertices == 512,
        "the stats describe the frame that overran, not the next one");

  g::begin_frame();
  fill(128, 96, Color{255, 0, 0, 255});
  big_primitive();
  g::end_frame();
  stats = g::frame_draw_stats();
  check(stats.max_vertices == 1024,
        "the buffer that ran out doubled at the frame boundary");
  check(stats.max_commands == 64, "the one that did not, did not");
  check(!stats.any_error(), "the same frame now fits");
  check(stats.vertices >= 900, "with the primitive whole");
  check(is(pixel_of(g::get_render_texture(), 64, 60), Color{0, 255, 0, 255}),
        "including the triangle at the end of it");

  g::shutdown();
  return finish_child();
}

static int run_child_mode() {
  g::RunConfig config;
  config.display = g::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  config.title = "swapchain run test";
  config.depth_format = g::DepthFormat::None;
  config.drawable_count = 2;
  config.draw_buffer_sizing = g::DrawBufferSizing::WindowArea;
  config.grow_draw_buffers_on_overrun = true;
  int frames = 0;
  config.frame = [&] {
    frames++;
    paint_frame(800, 600);
    check(g::get_render_texture().depth_img_id == 0,
          "run() kept the declined depth attachment");
    check(g::frame_draw_stats().max_vertices == 32768 &&
              g::frame_draw_stats().max_commands == 4096,
          "and the buffers its window asked for");
    check(g::graphics_census().available, "and a device the census can ask");
    g::request_quit();
  };
  g::run(config);
  if (frames == 0)
    return 77;
  check(frames == 1, "run() drew the frame and came back");
  return finish_child();
}

struct Child {
  int status = -1;
  std::map<std::string, long long> numbers;
};

static Child run_child(const std::string &exe, const char *mode) {
  Child child;
  const std::string command = "\"" + exe + "\" " + mode;
  std::FILE *pipe = popen(command.c_str(), "r");
  if (!pipe)
    return child;
  char line[256];
  while (std::fgets(line, sizeof(line), pipe)) {
    std::fprintf(stderr, "  [%s] %s", mode, line);
    const std::string text(line);
    const auto equals = text.find('=');
    if (equals != std::string::npos)
      child.numbers[text.substr(0, equals)] =
          std::strtoll(text.c_str() + equals + 1, nullptr, 10);
  }
  const int status = pclose(pipe);
  child.status = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
  return child;
}

int main(int argc, char **argv) {
  if (argc > 1) {
    const std::string mode = argv[1];
    if (mode == "depth-stencil")
      return depth_child(g::DepthFormat::DepthStencil, false);
    if (mode == "depth")
      return depth_child(g::DepthFormat::Depth, false);
    if (mode == "no-depth")
      return depth_child(g::DepthFormat::None, true);
    if (mode == "area")
      return area_child();
    if (mode == "grow")
      return grow_child();
    if (mode == "run")
      return run_child_mode();
    return 2;
  }

  const auto small = g::draw_buffer_sizes_for_window(320, 200);
  const struct { int w, h, v, c; const char *msg; } areas[] = {
      {1710, 1074, 131072, 8192, "laptop buffers"},
      {1890, 3360, 262144, 32768, "tall display gets commands"},
      {320, 200, 32768, 4096, "small window floor"},
      {7680, 4320, 262144, 65536, "nothing above the old fixed default"}};
  for (const auto &a : areas) {
    const auto sizes = g::draw_buffer_sizes_for_window(a.w, a.h);
    check(sizes.vertices == a.v && sizes.commands == a.c, a.msg);
  }
  check(g::draw_buffer_sizes_for_window(0, 0) == small &&
            g::draw_buffer_sizes_for_window(-5, 100) == small,
        "a size that is not a size gets the floor rather than nothing");
  check(g::draw_buffer_sizes_for_window(800, 600) ==
            g::draw_buffer_sizes_for_window(820, 610),
        "nearby sizes share a bucket, so a drag does not reallocate");

  check(metal_drawable_count_policy(2, false, true) == 2,
        "two drawables at rest");
  check(metal_drawable_count_policy(2, true, true) == 3,
        "the third comes back for the length of a live resize");
  check(metal_drawable_count_policy(2, true, false) == 2,
        "unless the caller said not to");
  check(metal_drawable_count_policy(3, true, true) == 3 &&
            metal_drawable_count_policy(3, false, true) == 3,
        "three stays three");
  check(metal_drawable_count_policy(0, true, true) == 0,
        "the layer's own default needs no policy");
  check(metal_drawable_count_policy(4, true, true) == 0 &&
            metal_drawable_count_policy(1, false, true) == 0,
        "a count CAMetalLayer would throw over never reaches it");

  const g::Config config;
  const g::RunConfig run;
  check(config.depth_format == g::DepthFormat::DepthStencil &&
            config.drawable_count == 0 &&
            config.draw_buffer_sizing == g::DrawBufferSizing::Fixed &&
            !config.grow_draw_buffers_on_overrun &&
            config.draw_buffer_vertices == (1 << 18) &&
            config.draw_buffer_commands == (1 << 16),
        "a config that says nothing changes nothing");
  check(run.depth_format == config.depth_format &&
            run.drawable_count == config.drawable_count &&
            run.draw_buffer_sizing == config.draw_buffer_sizing &&
            run.grow_draw_buffers_on_overrun ==
                config.grow_draw_buffers_on_overrun &&
            run.third_drawable_during_live_resize ==
                config.third_drawable_during_live_resize,
        "RunConfig defaults to the same thing as Config");

  const auto before_init = g::graphics_census();
  check(!before_init.available && !before_init.unavailable_reason.empty() &&
            before_init.allocations.empty(),
        "a census with no device says why instead of reading as empty");

  std::map<std::string, Child> children;
  for (const char *mode : {"depth-stencil", "depth", "no-depth", "area",
                           "grow", "run"}) {
    children[mode] = run_child(argv[0], mode);
    if (children[mode].status == 77) {
      std::printf("SKIP: headless Metal init failed (no GPU available)\n");
      return 0;
    }
    check(children[mode].status == 0, "a child configuration passed");
    check(children[mode].numbers["checks_total"] > 0,
          "and it ran checks rather than none");
  }

  const auto &with = children["depth-stencil"].numbers;
  const auto &without = children["no-depth"].numbers;
  const auto &depth = children["depth"].numbers;
  check(with.at("depth_bytes") > 0, "the default allocates depth textures");
  check(without.at("depth_bytes") == 0, "declining depth allocates none");
  check(depth.at("depth_bytes") > 0 &&
            depth.at("depth_bytes") <= with.at("depth_bytes"),
        "depth without stencil costs no more than both");
  check(with.at("image_bytes") - without.at("image_bytes") ==
            with.at("depth_bytes"),
        "the images a no-depth window saves are exactly the depth textures");
  check(without.at("allocations") < with.at("allocations"),
        "and there are fewer allocations to name");

  int child_checks = 0;
  int child_passed = 0;
  for (const auto &[mode, child] : children) {
    child_checks += static_cast<int>(child.numbers.at("checks_total"));
    child_passed += static_cast<int>(child.numbers.at("checks"));
  }
  std::printf("%d/%d checks passed (%d here, %d in the configurations)\n",
              checks - failures + child_passed, checks + child_checks, checks,
              child_checks);
  return failures == 0 ? 0 : 1;
}
