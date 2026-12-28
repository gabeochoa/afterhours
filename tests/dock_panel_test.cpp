// dock_panel_test.cpp
// The four edges are where hand-rolled docks go wrong, usually the sign of
// a right or bottom drag, so every edge gets its geometry and its drag
// checked rather than one edge standing in for the rest. Collapse goes
// through ResolveHitTarget and HandleClicks, clipping through real pixels
// in both renderers, and the screenshot at the end is a nested editor whose
// panels were actually dragged before it rendered.

#include "ui_test_harness.h"

#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/ui/dock_panel.h>

#include <filesystem>
#include <fstream>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {

Entity &entity_for(UIComponent *cmp) {
  return UICollectionHolder::getEntityForID(cmp->id).asE();
}

struct Fixture {
  ImmTestHarness h;
  DockPanelState state{200.f, false};
  DockPanelConfig cfg{.edge = DockEdge::Left,
                      .title = "Outline",
                      .min_size = 140.f};
  ComponentConfig config = ComponentConfig{}.with_size(
      ComponentSize{pixels(600.f), pixels(400.f)});
  int body_builds = 0;

  // One call site for every frame: mk() hashes the source location, so a
  // dock written on two lines is two docks and drags wouldn't carry over.
  DockPanelResult frame() {
    auto result = dock_panel(
        h.context(), mk(h.root(), 0), state, cfg,
        [&](Entity &body) {
          body_builds++;
          div(h.context(), mk(body, 0),
              ComponentConfig{}
                  .with_size(ComponentSize{pixels(500.f), pixels(24.f)})
                  .with_label("A row far wider than any panel")
                  .with_debug_name("panel_row"));
        },
        [&](Entity &content) {
          div(h.context(), mk(content, 0),
              ComponentConfig{}
                  .with_size(ComponentSize{pixels(120.f), pixels(24.f)})
                  .with_label("Document")
                  .with_debug_name("content_row"));
        },
        config);
    h.layout_only();
    return result;
  }
  DockPanelResult again() {
    h.begin_frame();
    return frame();
  }
  Rectangle panel() { return h.find("dock_panel_panel")->rect(); }
  Rectangle bar() { return h.find("dock_panel_divider")->rect(); }
  Rectangle content() { return h.find("dock_panel_content")->rect(); }
  void hold_divider() {
    entity_for(h.find("dock_panel_divider")).get<HasDragListener>().down = true;
  }
  void release_divider() {
    entity_for(h.find("dock_panel_divider")).get<HasDragListener>().down =
        false;
    h.context().mouse.delta = {0.f, 0.f};
  }
  DockPanelResult drag(float x, float y) {
    // A real pointer: the divider remembers where the press landed and
    // reports how far the bar is from the cursor, not raw delta.
    const Rectangle b = bar();
    const float px = b.x + b.width / 2.f, py = b.y + b.height / 2.f;
    hold_divider();
    h.context().mouse.press_pos = {px, py};
    h.context().mouse.pos = {px + x, py + y};
    h.context().mouse.delta = {x, y};
    auto r = again();
    release_divider();
    again(); // the release frame a real loop would build
    return r;
  }
};

void press_at(ImmTestHarness &h, float x, float y) {
  h.context().mouse.pos = input::MousePosition{x, y};
  h.context().mouse.left_down = true;
  h.context().mouse.just_pressed = true;
  h.context().mouse.press_moved = false;
  h.context().set_hot(h.context().ROOT);
  h.context().set_active(h.context().ROOT);
  ResolveHitTarget<ui_test::TestInputAction> resolver;
  resolver.context = &h.context();
  resolver.resolve();
  HandleClicks<ui_test::TestInputAction> sys;
  sys.context = &h.context();
  for (const auto &e : UICollectionHolder::get().collection.get_entities()) {
    if (!e || !e->has<UIComponent>() || !e->has<HasClickListener>())
      continue;
    sys.for_each_with(*e, e->get<UIComponent>(), e->get<HasClickListener>(),
                      0.f);
  }
  h.context().mouse.left_down = false;
  h.context().mouse.just_pressed = false;
}

void press_toggle(Fixture &f) {
  auto *toggle = f.h.find("dock_panel_toggle");
  press_at(f.h, toggle->rect().x + toggle->rect().width / 2.f,
           toggle->rect().y + toggle->rect().height / 2.f);
}

} // namespace

TEST(every_edge_tiles_the_container) {
  for (DockEdge edge :
       {DockEdge::Left, DockEdge::Right, DockEdge::Top, DockEdge::Bottom}) {
    Fixture f;
    f.cfg.edge = edge;
    auto r = f.frame();
    CHECK_APPROX(r.size, 200.f);
    CHECK(!r.collapsed && !r);
    if (edge == DockEdge::Left) {
      CHECK_APPROX(f.panel().x, 0.f);
      CHECK_APPROX(f.panel().width, 200.f);
      CHECK_APPROX(f.bar().x, 200.f);
      CHECK_APPROX(f.content().x, 204.f);
      CHECK_APPROX(f.content().width, 396.f);
      CHECK_APPROX(f.panel().height, 400.f);
    } else if (edge == DockEdge::Right) {
      CHECK_APPROX(f.content().x, 0.f);
      CHECK_APPROX(f.content().width, 396.f);
      CHECK_APPROX(f.bar().x, 396.f);
      CHECK_APPROX(f.panel().x, 400.f);
      CHECK_APPROX(f.panel().width, 200.f);
    } else if (edge == DockEdge::Top) {
      CHECK_APPROX(f.panel().y, 0.f);
      CHECK_APPROX(f.panel().height, 200.f);
      CHECK_APPROX(f.bar().y, 200.f);
      CHECK_APPROX(f.content().y, 204.f);
      CHECK_APPROX(f.content().height, 196.f);
      CHECK_APPROX(f.panel().width, 600.f);
    } else {
      CHECK_APPROX(f.content().y, 0.f);
      CHECK_APPROX(f.content().height, 196.f);
      CHECK_APPROX(f.bar().y, 196.f);
      CHECK_APPROX(f.panel().y, 200.f);
      CHECK_APPROX(f.panel().height, 200.f);
    }
    CHECK(entity_for(f.h.find("dock_panel_body")).has<HasClipChildren>());
    CHECK(!entity_for(f.h.find("dock_panel_content"))
               .has<HasClipChildren>());
  }
}

TEST(drags_grow_the_panel_the_way_the_edge_says) {
  {
    Fixture f;
    f.frame();
    auto r = f.drag(60.f, 999.f); // vertical travel isn't this bar's business
    CHECK(r.resized);
    CHECK_APPROX(f.state.size, 260.f);
    CHECK_APPROX(f.panel().width, 260.f); // same frame, not the next
    CHECK_APPROX(f.bar().x, 260.f);
  }
  {
    Fixture f;
    f.cfg.edge = DockEdge::Right;
    f.frame();
    f.drag(-60.f, 0.f);
    CHECK_APPROX(f.state.size, 260.f);
    CHECK_APPROX(f.panel().x, 340.f);
    f.drag(20.f, 0.f);
    CHECK_APPROX(f.state.size, 240.f);
  }
  {
    Fixture f;
    f.cfg.edge = DockEdge::Top;
    f.frame();
    f.drag(999.f, 50.f);
    CHECK_APPROX(f.state.size, 250.f);
    CHECK_APPROX(f.panel().height, 250.f);
  }
  {
    Fixture f;
    f.cfg.edge = DockEdge::Bottom;
    f.frame();
    f.drag(0.f, -50.f);
    CHECK_APPROX(f.state.size, 250.f);
    CHECK_APPROX(f.panel().y, 150.f);
  }
}

TEST(minima_and_maxima_stop_the_drag) {
  {
  Fixture f;
  f.cfg.min_content_size = 100.f;
  f.frame();
  f.drag(-1000.f, 0.f);
  CHECK_APPROX(f.state.size, 140.f);
  CHECK_APPROX(f.panel().width, 140.f);
  // 600 of container, less the bar and the content's floor.
  f.drag(10000.f, 0.f);
  CHECK_APPROX(f.state.size, 496.f);
  CHECK_APPROX(f.content().width, 100.f);
  auto stuck = f.drag(50.f, 0.f);
  CHECK(!stuck.resized);
  }
  Fixture g;
  g.cfg.max_size = 240.f;
  g.state.size = 20.f; // a stale setting below the floor
  g.frame();
  CHECK_APPROX(g.state.size, 140.f);
  g.drag(1000.f, 0.f);
  CHECK_APPROX(g.state.size, 240.f);
}

TEST(collapse_and_expand_by_clicking_the_chevron) {
  {
  Fixture f;
  f.frame();
  press_toggle(f);
  auto r = f.again();
  CHECK(r.toggled && r.collapsed && r);
  CHECK_APPROX(f.panel().width, 32.f);
  CHECK_APPROX(f.content().x, 32.f);
  CHECK_APPROX(f.content().width, 568.f); // no divider left standing
  CHECK(f.h.find("dock_panel")->children.size() == 2);
  CHECK(f.body_builds == 1); // the body callback never ran collapsed
  CHECK_APPROX(f.state.size, 200.f);

  press_toggle(f);
  auto back = f.again();
  CHECK(back.toggled && !back.collapsed);
  CHECK_APPROX(f.panel().width, 200.f);
  CHECK(f.body_builds == 2);
  }
  // A bottom strip keeps its title, and a press there still lands the same
  // frame even though the content builds before the panel.
  Fixture g;
  g.cfg.edge = DockEdge::Bottom;
  g.cfg.title = "Problems";
  g.state.collapsed = true;
  g.frame();
  CHECK_APPROX(g.panel().height, 32.f);
  CHECK(g.h.find("dock_panel_title") != nullptr);
  press_toggle(g);
  auto opened = g.again();
  CHECK(opened.toggled && !opened.collapsed);
  CHECK_APPROX(g.panel().height, 200.f);
  CHECK(g.h.find("dock_panel")->children.size() == 3);
}

TEST(a_small_container_squeezes_without_forgetting) {
  Fixture f;
  f.cfg.min_content_size = 100.f;
  f.state.size = 240.f;
  f.frame();
  f.config.with_size(ComponentSize{pixels(300.f), pixels(400.f)});
  f.again();            // extent is last frame's, like split_pane
  auto squeezed = f.again();
  CHECK_APPROX(squeezed.size, 196.f);
  CHECK_APPROX(f.panel().width, 196.f);
  CHECK_APPROX(f.state.size, 240.f); // preference survives the squeeze
  f.config.with_size(ComponentSize{pixels(600.f), pixels(400.f)});
  f.again();
  auto restored = f.again();
  CHECK_APPROX(restored.size, 240.f);
  CHECK_APPROX(f.panel().width, 240.f);
}

TEST(fixed_panels_have_no_header_or_drag) {
  Fixture f;
  f.cfg.title = "";
  f.cfg.collapsible = false;
  f.cfg.resizable = false;
  f.state.collapsed = true; // nothing to collapse with, so it doesn't
  auto r = f.frame();
  CHECK(!r.collapsed);
  CHECK(f.body_builds == 1);
  CHECK(f.h.find("dock_panel_panel")->children.size() == 1);
  CHECK(!entity_for(f.h.find("dock_panel_divider")).has<HasDragListener>());
  CHECK_APPROX(f.panel().width, 200.f);
}

TEST(panel_content_clips_in_both_renderers) {
  ImmTestHarness h;
  DockPanelState state{180.f, false};
  const Color red{220, 40, 40, 255};
  const Color editor{18, 22, 32, 255};
  auto frame = [&] {
    dock_panel(
        h.context(), mk(h.root(), 0), state,
        DockPanelConfig{.edge = DockEdge::Left, .title = "Outline"},
        [&](Entity &body) {
          div(h.context(), mk(body, 0),
              ComponentConfig{}
                  .with_size(ComponentSize{pixels(500.f), pixels(40.f)})
                  .with_custom_background(red)
                  .with_debug_name("wide_row"));
        },
        [&](Entity &) {},
        ComponentConfig{}
            .with_size(ComponentSize{pixels(600.f), pixels(300.f)})
            .with_custom_background(editor));
    h.layout_only();
  };
  frame();
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  auto sample = [](const auto &rgba, float x, float y) {
    const size_t i =
        (static_cast<size_t>(y) * rgba.width + static_cast<size_t>(x)) * 4;
    return Color{rgba.pixels[i], rgba.pixels[i + 1], rgba.pixels[i + 2],
                 rgba.pixels[i + 3]};
  };
  auto check_pixels = [&](const char *) {
    auto rgba = capture_render_texture_rgba(graphics::get_render_texture());
    CHECK(rgba.has_value());
    if (!rgba)
      return;
    // Inside the panel the wide row paints; past the divider it doesn't.
    CHECK(sample(*rgba, 60.f, 56.f).r > 180);
    Color outside = sample(*rgba, 260.f, 56.f);
    CHECK(outside.r == editor.r && outside.g == editor.g);
  };
  graphics::begin_frame();
  graphics::clear_background(editor);
  RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
      h.root(), h.context(), fonts, 0.f);
  graphics::end_frame();
  check_pixels("imm");
  h.begin_frame();
  frame();
  graphics::begin_frame();
  graphics::clear_background(editor);
  RenderBatched<ui_test::TestInputAction>{}.for_each_with_derived(
      h.root(), h.context(), fonts, 0.f);
  graphics::end_frame();
  check_pixels("batched");
}

TEST(render_left_and_bottom_docks_to_png) {
  ImmTestHarness h;
  const Color bg{13, 17, 26, 255};
  const Color editor{22, 28, 40, 255};
  const Color panel_bg{31, 40, 58, 255};
  const Color ink{214, 224, 238, 255};
  const Color muted{158, 172, 194, 255};
  DockPanelState outline{200.f, false};
  DockPanelState problems{120.f, true};
  DockPanelState console{84.f, false};

  auto rows = [&](Entity &parent, const char *const *lines, int count,
                  float height, Color color, int first = 0) {
    for (int i = 0; i < count; i++)
      div(h.context(), mk(parent, first + i),
          ComponentConfig{}
              .with_label(lines[i])
              .with_size(ComponentSize{percent(1.f), pixels(height)})
              .with_alignment(TextAlignment::Left)
              .with_text_inset(14.f, 0.f)
              .with_font_size(pixels(15.f))
              .with_custom_text_color(color)
              .with_auto_text_color(false)
              .with_transparent_bg()
              .with_skip_tabbing(true));
  };

  auto frame = [&] {
    auto screen = div(h.context(), mk(h.root(), 0),
                      ComponentConfig{}
                          .with_size(ComponentSize{pixels(800.f), pixels(600.f)})
                          .with_custom_background(bg)
                          .with_flex_direction(FlexDirection::Column)
                          .with_padding(Padding::all(pixels(28.f)))
                          .with_gap(pixels(14.f)));
    div(h.context(), mk(screen.ent(), 9),
        ComponentConfig{}
            .with_label("Docked panels, dragged and collapsed")
            .with_size(ComponentSize{children(), pixels(30.f)})
            .with_custom_text_color(ink)
            .with_font_size(pixels(23.f)));

    // An editor with its outline pulled wider and Problems put away.
    static const char *outline_rows[] = {
        "The harbour office", "  November", "  The frozen ink",
        "  A letter arrives", "  What the tide took", "December"};
    static const char *doc_rows[] = {
        "The harbour office kept its ledger by hand long",
        "after the rest of the port had given in. Every",
        "tide got a line, and every line got a number.",
        "",
        "Maren read the numbers first. They told her how",
        "far the winter had got, and whether the page in",
        "front of her was the one the letter meant."};
    dock_panel(
        h.context(), mk(screen.ent(), 0), outline,
        DockPanelConfig{.edge = DockEdge::Left,
                        .title = "Outline",
                        .min_size = 150.f,
                        .min_content_size = 240.f,
                        .panel_color = panel_bg},
        [&](Entity &body) { rows(body, outline_rows, 6, 26.f, muted); },
        [&](Entity &content) {
          dock_panel(
              h.context(), mk(content, 0), problems,
              DockPanelConfig{.edge = DockEdge::Bottom,
                              .title = "Problems",
                              .min_size = 70.f,
                              .panel_color = panel_bg},
              [&](Entity &body) {
                static const char *none[] = {"No problems"};
                rows(body, none, 1, 24.f, muted);
              },
              [&](Entity &doc) { rows(doc, doc_rows, 7, 24.f, ink); },
              ComponentConfig{}
                  .with_size(ComponentSize{percent(1.f), percent(1.f)})
                  .with_custom_background(editor)
                  .with_debug_name("problems"));
        },
        ComponentConfig{}
            .with_size(ComponentSize{percent(1.f), pixels(282.f)})
            .with_custom_background(editor)
            .with_border(Color{58, 70, 92, 255}, pixels(1.f))
            .with_debug_name("outline"));

    // The same helper on the bottom edge, opened taller than it started.
    static const char *short_doc[] = {"A gutter that scrolls with the page",
                                      "is a small thing."};
    static const char *console_rows[] = {
        "outline: 6 headings, no orphans",
        "spelling: 2 words to look at",
        "export: ledger.pdf written, 148 pages"};
    dock_panel(
        h.context(), mk(screen.ent(), 1), console,
        DockPanelConfig{.edge = DockEdge::Bottom,
                        .title = "Console",
                        .min_size = 64.f,
                        .min_content_size = 60.f,
                        .panel_color = panel_bg},
        [&](Entity &body) { rows(body, console_rows, 3, 24.f, muted); },
        [&](Entity &doc) { rows(doc, short_doc, 2, 24.f, ink); },
        ComponentConfig{}
            .with_size(ComponentSize{percent(1.f), pixels(182.f)})
            .with_custom_background(editor)
            .with_border(Color{58, 70, 92, 255}, pixels(1.f))
            .with_debug_name("console"));
    h.layout_only();
  };

  frame();
  auto drag = [&](const char *bar, float x, float y) {
    const Rectangle b = h.find(bar)->rect();
    const float px = b.x + b.width / 2.f, py = b.y + b.height / 2.f;
    entity_for(h.find(bar)).get<HasDragListener>().down = true;
    h.context().mouse.press_pos = {px, py};
    h.context().mouse.pos = {px + x, py + y};
    h.context().mouse.delta = {x, y};
    h.begin_frame();
    frame();
    entity_for(h.find(bar)).get<HasDragListener>().down = false;
    h.context().mouse.delta = {0.f, 0.f};
    h.begin_frame();
    frame();
  };
  drag("outline_divider", 56.f, 0.f);
  drag("console_divider", 0.f, -28.f);
  h.begin_frame();
  frame();
  CHECK_APPROX(outline.size, 256.f);
  CHECK_APPROX(console.size, 112.f);
  CHECK(problems.collapsed);
  CHECK_APPROX(h.find("outline_panel")->rect().width, 256.f);
  CHECK_APPROX(h.find("problems_panel")->rect().height, 32.f);
  CHECK_APPROX(h.find("console_panel")->rect().height, 112.f);

  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  graphics::begin_frame();
  graphics::clear_background(bg);
  RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
      h.root(), h.context(), fonts, 0.f);
  graphics::end_frame();
  auto png = capture_render_texture_png(graphics::get_render_texture());
  CHECK(png.has_value());
  if (png) {
    std::ofstream file("/tmp/wordproc-wp-p02-dock-panel.png",
                       std::ios::binary);
    file.write(reinterpret_cast<const char *>(png->bytes.data()),
               static_cast<std::streamsize>(png->bytes.size()));
    file.close();
    CHECK(std::filesystem::file_size("/tmp/wordproc-wp-p02-dock-panel.png") >
          1000);
  }
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!graphics::init(config))
    return 1;
  const int result = ui_test::run_registered_tests("dock panel");
  graphics::shutdown();
  return result;
}
