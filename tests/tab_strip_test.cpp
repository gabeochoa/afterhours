// Editor tab strips, driven the way an app drives them: rebuild each
// frame, run the real hit, click and drag systems in their real order,
// and let the callbacks edit the model. Poking the state directly would
// miss the parts most likely to break, which are a close box nested in a
// draggable tab and a drop that has to be translated against the window
// it was dropped in.
#include "ui_test_harness.h"

#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/ui/tab_strip.h>

#include <filesystem>
#include <fstream>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;
using ui_test::TestInputAction;

namespace {
struct Env {
  ImmTestHarness h;
  DragGroupState *state = nullptr;
  HandleDragGroupsPreLayout<TestInputAction> pre;
  HandleDragGroupsPostLayout<TestInputAction> post;
  std::vector<TabItem> tabs;
  std::vector<std::string> labels;
  size_t active = 0;
  float x = 20, y = 20, width = 640, height = 40;
  bool can_close = true, can_reorder = true, erase_on_close = false;
  bool labels_only = false, motion = false, chrome = false;
  float font_size = 0;
  bool detachable = false;
  std::string host_mode; // empty = no host; accept, refuse, throw
  std::vector<TabDetachRequest> host_calls;
  std::vector<std::pair<TabDetachRequest, TabDetachResult>> detach_results;
  std::vector<TabCloseRequest> closes;
  std::vector<TabReorder> moves;
  float px = 0, py = 0;

  Env() {
    EntityHelper::registerSingleton<UIContext<TestInputAction>>(
        h.context_entity());
    Entity &e = EntityHelper::createPermanentEntity();
    state = &e.addComponent<DragGroupState>();
    EntityHelper::registerSingleton<DragGroupState>(e);
  }

  void reset(std::vector<TabItem> documents, size_t active_tab = 0) {
    motion::set_reduced(false);
    motion::set_instant(false);
    post.clear_all_drag_tags(state);
    state->settling = false;
    state->glides.clear();
    state->active_motion.reset();
    imm::clear_existing_ui_elements();
    h.coll.cleanup();
    h.coll.merge_entity_arrays();
    state->reset_drag();
    state->events.clear();
    state->drag_outs.clear();
    tabs = std::move(documents);
    labels.clear();
    active = active_tab;
    x = 20; y = 20; width = 640; height = 40;
    can_close = can_reorder = true;
    erase_on_close = labels_only = motion = chrome = false;
    font_size = 0;
    detachable = false;
    host_mode.clear();
    host_calls.clear();
    detach_results.clear();
    closes.clear();
    moves.clear();
    auto &ctx = h.context();
    ctx.last_action = TestInputAction::None;
    ctx.set_hot(ctx.ROOT);
    ctx.set_active(ctx.ROOT);
    ctx.set_focus(ctx.ROOT);
    ctx.mouse = {};
  }

  void build() {
    h.begin_frame();
    h.context().render_cmds.clear();
    if (chrome) {
      div(h.context(), mk(h.root(), 10),
          ComponentConfig{}
              .with_size({pixels(800), pixels(600)})
              .with_absolute_position(0, 0)
              .with_custom_background(Color{13, 18, 26, 255})
              .with_debug_name("shot_bg"));
      div(h.context(), mk(h.root(), 11),
          ComponentConfig{}
              .with_label("Documents")
              .with_size({pixels(300), pixels(34)})
              .with_absolute_position(32, 28)
              .with_custom_text_color(Color{235, 242, 252, 255})
              .with_transparent_bg()
              .with_font_size(pixels(26))
              .with_debug_name("shot_title"));
      auto page = div(h.context(), mk(h.root(), 12),
                      ComponentConfig{}
                          .with_size({pixels(736), pixels(408)})
                          .with_absolute_position(32, 144)
                          .with_custom_background(Color{25, 34, 47, 255})
                          .with_debug_name("shot_page"));
      const char *lines[] = {
          "Chapter four", "",
          "The harbour lights came on one at a time, and Maren counted",
          "them the way she always did, as if the total might change.",
          "", "  She had written the letter three times by then."};
      for (int i = 0; i < 6; i++)
        div(h.context(), mk(page.ent(), i),
            ComponentConfig{}
                .with_label(lines[i])
                .with_size({pixels(640), pixels(i == 0 ? 40.f : 28.f)})
                .with_absolute_position(36, 28.f + i * 34.f)
                .with_transparent_bg()
                .with_custom_text_color(i == 0 ? Color{235, 242, 252, 255}
                                               : Color{179, 190, 205, 255})
                .with_font_size(pixels(i == 0 ? 24.f : 17.f))
                .with_debug_name(fmt::format("shot_line_{}", i)));
    }
    auto cfg = ComponentConfig{}
                   .with_size({pixels(width), pixels(height)})
                   .with_absolute_position(x, y)
                   .with_debug_name(labels_only ? "tabs" : "strip");
    if (font_size > 0) cfg.with_font_size(pixels(font_size));
    if (labels_only) {
      tab_container(h.context(), mk(h.root(), 0), labels, active, cfg);
      return;
    }
    if (motion) cfg.with_drag_motion();
    TabStripConfig strip;
    if (can_close)
      strip.on_close = [this](const TabCloseRequest &r) {
        closes.push_back(r);
        if (erase_on_close && r.index < tabs.size())
          tabs.erase(tabs.begin() + static_cast<long>(r.index));
      };
    if (can_reorder)
      strip.on_reorder = [this](const TabReorder &m) {
        moves.push_back(m);
        apply_tab_reorder(tabs, active, m);
      };
    strip.detachable = detachable;
    if (!host_mode.empty())
      strip.detach_host = [this](const TabDetachRequest &r) -> TabDetachResult {
        host_calls.push_back(r);
        if (host_mode == "refuse")
          return TabDetachRefused{"that document stays here"};
        if (host_mode == "throw")
          throw std::runtime_error("the window server said no");
        return TabDetached{};
      };
    strip.on_detach_result =
        [this](const TabDetachRequest &r, const TabDetachResult &result) {
          detach_results.push_back({r, result});
          if (std::holds_alternative<TabDetached>(result))
            std::erase_if(tabs, [&](const TabItem &t) { return t.id == r.id; });
        };
    tab_strip(h.context(), mk(h.root(), 0), tabs, active, strip, cfg);
  }

  // Input edges first, then the build that reads them, then the systems
  // in the order utilities.h runs them.
  void frame(float mx, float my, bool down = false, bool just = false,
             bool released = false, bool moved = false) {
    px = mx; py = my;
    auto &m = h.context().mouse;
    m.pos = {mx, my};
    m.left_down = down;
    m.just_pressed = just;
    m.just_released = released;
    m.press_moved = moved;
    if (just) {
      m.press_pos = m.pos;
      h.context().set_hot(h.context().ROOT);
      h.context().set_active(h.context().ROOT);
    }
    build();
    const float dt = 1.f / 60.f;
    pre.once(dt);
    h.layout_only();
    ResolveHitTarget<TestInputAction> resolve;
    resolve.context = &h.context();
    resolve.resolve();
    HandleClicks<TestInputAction> clicks;
    clicks.context = &h.context();
    for (const auto &e : h.coll.get_entities())
      if (e && e->has<UIComponent>() && e->has<HasClickListener>())
        clicks.for_each_with(*e, e->get<UIComponent>(),
                             e->get<HasClickListener>(), dt);
    post.once(dt);
    h.coll.merge_entity_arrays();
  }

  void idle(int n = 2) { for (int i = 0; i < n; i++) frame(0, 0); }
  void click(float cx, float cy) {
    frame(cx, cy, true, true);
    frame(cx, cy, false, false, true);
    frame(cx, cy);
  }
  void drag_to(float dx, float dy, int frames = 12) {
    const float sx = px, sy = py;
    for (int i = 1; i <= frames; i++)
      frame(sx + (dx - sx) * i / frames, sy + (dy - sy) * i / frames, true,
            false, false, true);
  }

  void hold_tab_at(const std::string &name, float dx, float dy) {
    const auto r = rect(name);
    frame(r.x + 60, r.y + r.height * 0.5f, true, true);
    frame(r.x + 76, r.y + r.height * 0.5f, true, false, false, true);
    CHECK(state->dragging);
    drag_to(dx, dy, 16);
    frame(dx, dy, true, false, false, true);
  }
  void drag_tab_to(const std::string &name, float dx, float dy) {
    hold_tab_at(name, dx, dy);
    frame(dx, dy, false, false, true);
    idle();
  }
  RectangleType rect(const std::string &name) {
    UIComponent *c = h.find(name);
    CHECK(c != nullptr);
    return c ? c->rect() : RectangleType{};
  }
  void click_named(const std::string &name) {
    const auto r = rect(name);
    click(r.x + r.width * 0.5f, r.y + r.height * 0.5f);
  }
  // What's actually in the row this frame. Retired entities linger in the
  // collection, so a debug-name lookup alone can't say a tab is gone.
  std::vector<std::string> row_names() {
    std::vector<std::string> out;
    UIComponent *row = h.find("tab_strip_row");
    if (!row) return out;
    for (EntityID id : row->children) {
      auto e = UICollectionHolder::getEntityForID(id);
      if (e.has_value() && e.asE().has<UIComponentDebug>())
        out.push_back(e.asE().get<UIComponentDebug>().name());
    }
    return out;
  }
  std::vector<std::string> ids() {
    std::vector<std::string> out;
    for (auto &t : tabs) out.push_back(t.id);
    return out;
  }
};
Env &env() { static Env e; return e; }

std::vector<TabItem> documents(int n) {
  std::vector<TabItem> out;
  for (int i = 0; i < n; i++)
    out.push_back({fmt::format("doc{}", i), fmt::format("chapter-{}.rtf", i),
                   i % 3 == 1, true});
  return out;
}
bool has(const std::vector<std::string> &v, const std::string &s) {
  return std::find(v.begin(), v.end(), s) != v.end();
}
} // namespace

TEST(labels_only_tabs_keep_their_old_geometry) {
  Env &f = env();
  f.reset({});
  f.labels_only = true;
  f.labels = {"One", "Two", "Ten"};
  f.width = 600;
  f.idle();
  CHECK_APPROX(f.rect("tab_0").width, f.rect("tab_1").width);
  CHECK_APPROX(f.rect("tab_1").width, f.rect("tab_2").width);
  CHECK_APPROX(f.rect("tab_0").width, 200.f);
  CHECK(f.h.find("tab_strip_overflow") == nullptr);
  CHECK(f.h.find("tab_strip_close_0") == nullptr);
}

TEST(tabs_that_fit_show_every_document_and_no_menu) {
  Env &f = env();
  f.reset({{"a", "Outline", false, true},
           {"b", "chapter-1.rtf", true, true},
           {"c", "Notes", false, false}});
  f.idle();
  CHECK(f.row_names().size() == 3);
  CHECK(f.h.find("tab_strip_overflow") == nullptr);
  // Two documents' worth of room doesn't stretch three tabs to fill it.
  CHECK_APPROX(f.rect("tab_strip_tab_0").width, 196.f);
  // The dirty column is reserved either way, so typing can't move a label.
  CHECK_APPROX(f.rect("tab_strip_label_0").x - f.rect("tab_strip_tab_0").x,
               f.rect("tab_strip_label_1").x - f.rect("tab_strip_tab_1").x);
  CHECK(f.h.find("tab_strip_close_0") != nullptr);
  CHECK(f.h.find("tab_strip_close_2") == nullptr); // not closable
  // Selecting still works through the children the tab now carries.
  f.click_named("tab_strip_label_1");
  CHECK(f.active == 1);
  CHECK(f.closes.empty());
}

TEST(no_callback_means_no_affordance) {
  Env &f = env();
  f.reset(documents(3));
  f.can_close = f.can_reorder = false;
  f.idle();
  CHECK(f.h.find("tab_strip_close_0") == nullptr);
  UIComponent *row = f.h.find("tab_strip_row");
  CHECK(row != nullptr);
  if (row) {
    auto e = UICollectionHolder::getEntityForID(row->id);
    CHECK(e.has_value() && !e.asE().hasTag(DragTag::Group));
  }
}

TEST(closing_is_a_request_and_does_not_select) {
  Env &f = env();
  f.reset(documents(4), 0);
  f.idle();
  f.click_named("tab_strip_close_1"); // dirty, inactive
  CHECK(f.closes.size() == 1);
  if (f.closes.size() == 1) {
    CHECK(f.closes[0].index == 1);
    CHECK(f.closes[0].id == "doc1");
    CHECK(f.closes[0].dirty);
  }
  CHECK(f.tabs.size() == 4); // the app decides, the strip only asked
  CHECK(f.active == 0);
  // And when the app does erase, the next frame is the smaller strip.
  f.erase_on_close = true;
  f.click_named("tab_strip_close_1");
  f.idle();
  CHECK(f.ids() == std::vector<std::string>({"doc0", "doc2", "doc3"}));
  CHECK(f.row_names().size() == 3);
}

TEST(duplicate_labels_keep_separate_documents) {
  Env &f = env();
  f.reset({{"a/notes.md", "notes.md", false, true},
           {"b/notes.md", "notes.md", true, true}});
  f.idle();
  CHECK(f.h.find("tab_strip_tab_0")->id != f.h.find("tab_strip_tab_1")->id);
  f.click_named("tab_strip_close_1");
  CHECK(f.closes.size() == 1 && f.closes[0].id == "b/notes.md");
}

TEST(overflow_hides_the_rest_and_the_menu_brings_one_back) {
  Env &f = env();
  f.reset(documents(8), 0);
  f.width = 620;
  f.idle(3);
  auto row = f.row_names();
  CHECK(row.size() == 4);
  CHECK(has(row, "tab_strip_tab_3") && !has(row, "tab_strip_tab_4"));
  const auto menu_button = f.rect("tab_strip_overflow");
  CHECK(menu_button.x + menu_button.width <= 20 + 620 + 0.5f);
  CHECK(f.rect("tab_strip_tab_3").x + f.rect("tab_strip_tab_3").width <=
        menu_button.x + 0.5f);

  f.click_named("tab_strip_overflow");
  f.idle(2);
  // Four hidden documents, listed under the button.
  for (int i = 0; i < 4; i++)
    CHECK(f.h.find(fmt::format("menu_item_{}", i)) != nullptr);
  f.click_named("menu_item_3"); // doc7
  f.idle(2);
  CHECK(f.active == 7);
  row = f.row_names();
  CHECK(row.size() == 4);
  CHECK(has(row, "tab_strip_tab_7")); // the window slid to show it
  CHECK(has(row, "tab_strip_tab_4"));
  CHECK(!has(row, "tab_strip_tab_0"));
}

TEST(an_active_tab_starts_in_view_and_a_narrow_bar_still_works) {
  Env &f = env();
  f.reset(documents(8), 7);
  f.width = 620;
  f.idle(3);
  CHECK(has(f.row_names(), "tab_strip_tab_7"));

  f.reset(documents(5), 2);
  f.width = 140; // less than one floor-width tab plus the menu
  f.idle(3);
  CHECK(f.row_names().size() == 1);
  CHECK(has(f.row_names(), "tab_strip_tab_2"));
  CHECK(f.rect("tab_strip_overflow").x + f.rect("tab_strip_overflow").width <=
        20 + 140 + 1.f);
  CHECK(f.rect("tab_strip_tab_2").width > 40.f);
}

TEST(dragging_a_tab_reorders_the_model_and_active_follows) {
  Env &f = env();
  f.reset(documents(4), 0);
  f.idle(3);
  const auto first = f.rect("tab_strip_tab_0");
  f.frame(first.x + 60, first.y + 20, true, true);
  f.frame(first.x + 76, first.y + 20, true, false, false, true);
  CHECK(f.state->dragging);
  f.drag_to(630, 40);
  f.frame(630, 40, false, false, true);
  f.idle();
  CHECK(f.moves.size() == 1);
  if (f.moves.size() == 1)
    CHECK(f.moves[0].from == 0 && f.moves[0].to == 3 &&
          f.moves[0].id == "doc0");
  CHECK(f.ids() == std::vector<std::string>({"doc1", "doc2", "doc3", "doc0"}));
  CHECK(f.active == 3);
  CHECK(f.state->events.empty()); // consumed, not left for the screen
}

TEST(a_drop_in_the_overflow_window_names_model_indices) {
  Env &f = env();
  f.reset(documents(8), 7); // window is doc4..doc7
  f.width = 620;
  f.idle(3);
  const auto first = f.rect("tab_strip_tab_4");
  f.frame(first.x + 60, first.y + 20, true, true);
  f.frame(first.x + 76, first.y + 20, true, false, false, true);
  CHECK(f.state->dragging);
  f.drag_to(580, 40);
  f.frame(580, 40, false, false, true);
  f.idle();
  CHECK(f.moves.size() == 1);
  if (f.moves.size() == 1)
    CHECK(f.moves[0].from == 4 && f.moves[0].to == 7);
  CHECK(f.ids() == std::vector<std::string>(
                       {"doc0", "doc1", "doc2", "doc3", "doc5", "doc6",
                        "doc7", "doc4"}));
}

TEST(drag_motion_reaches_the_tab_preview) {
  Env &f = env();
  f.reset(documents(4), 0);
  f.motion = true;
  f.idle(3);
  const auto first = f.rect("tab_strip_tab_0");
  f.frame(first.x + 60, first.y + 20, true, true);
  f.frame(first.x + 76, first.y + 20, true, false, false, true);
  f.drag_to(420, 44, 16);
  HasDragPreview *preview = nullptr;
  for (const auto &e : f.h.coll.get_entities())
    if (e && e->hasTag(DragTag::Overlay) && e->has<HasDragPreview>())
      preview = &e->get<HasDragPreview>();
  CHECK(preview != nullptr);
  if (preview) {
    CHECK(preview->scale > 1.01f);
    CHECK(preview->shadow);
  }
  // The held tab keeps its insides: layout gives a hidden subtree no
  // space to expand into, which collapsed the preview's label once.
  CHECK(f.rect("tab_strip_label_0").width > 60.f);
  CHECK(f.rect("tab_strip_close_0").x >
        f.rect("tab_strip_tab_0").x + f.rect("tab_strip_tab_0").width - 34.f);
  f.frame(420, 44, false, false, true);
  f.idle(90);
  CHECK(f.moves.size() == 1);
}

TEST(empty_stale_and_refused_reorders) {
  Env &f = env();
  f.reset({}, 5);
  f.idle();
  CHECK(f.tabs.empty());
  f.reset(documents(2), 9);
  f.idle();
  CHECK(f.active == 1);
  auto tabs = documents(3);
  size_t active = 0;
  CHECK(!apply_tab_reorder(tabs, active, {9, 0, "x"}));
  CHECK(tabs.size() == 3 && tabs[0].id == "doc0");
  // Active keeps its document when another tab steps over it.
  active = 1;
  CHECK(apply_tab_reorder(tabs, active, {0, 2, "doc0"}));
  CHECK(tabs[active].id == "doc1");
  CHECK(apply_tab_reorder(tabs, active, {2, 0, "doc0"}));
  CHECK(tabs[active].id == "doc1");
}

TEST(the_batched_renderer_paints_the_same_strip) {
  Env &f = env();
  f.reset(documents(3));
  f.idle(3);
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  graphics::begin_frame();
  graphics::clear_background(Color{13, 18, 26, 255});
  RenderBatched<TestInputAction>{}.for_each_with_derived(
      f.h.root(), f.h.context(), fonts, 0.f);
  graphics::end_frame();
  auto capture = capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(capture.has_value());
  if (!capture) return;
  const auto dot = f.rect("tab_strip_dirty_1");
  const int dx = static_cast<int>(dot.x + dot.width * 0.5f + 2);
  const int dy = static_cast<int>(dot.y + dot.height * 0.5f);
  // Accent blue at the dirty dot, through the other painter.
  CHECK(capture->pixels[(static_cast<size_t>(dy) * capture->width + dx) * 4 + 2] > 180);
}

TEST(render_many_documents_with_the_overflow_menu_open) {
  Env &f = env();
  f.reset({{"outline", "Outline", false, true},
           {"ch3", "Chapter 3", false, true},
           {"ch4", "Chapter 4", true, true},
           {"letters", "Letters", false, true},
           {"ch5", "Chapter 5", true, true},
           {"notes-a", "Notes", false, true},
           {"notes-b", "Notes", true, true},
           {"epilogue", "Epilogue", false, true},
           {"appendix", "Appendix", true, true}},
          2);
  f.chrome = true;
  f.x = 32; f.y = 82; f.width = 736; f.height = 44; f.font_size = 16;
  f.idle(3);
  CHECK(f.row_names().size() == 5);
  f.click_named("tab_strip_overflow");
  f.idle(3);

  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  graphics::begin_frame();
  graphics::clear_background(Color{13, 18, 26, 255});
  RenderImm<TestInputAction>{}.for_each_with_derived(f.h.root(), f.h.context(),
                                                     fonts, 0.f);
  graphics::end_frame();
  auto capture = capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(capture.has_value());
  if (!capture) return;
  const auto pixel = [&](int px, int py, int c) {
    return capture->pixels[(static_cast<size_t>(py) * capture->width + px) * 4 + c];
  };
  // The dirty dot on the active tab paints accent blue, not the tab fill.
  const auto dot = f.rect("tab_strip_dirty_2");
  const int dx = static_cast<int>(dot.x + dot.width * 0.5f + 2);
  const int dy = static_cast<int>(dot.y + dot.height * 0.5f);
  CHECK(pixel(dx, dy, 2) > 180 && pixel(dx, dy, 0) > 90);
  // A clean tab's reserved column stays the tab's own colour.
  const auto clean = f.rect("tab_strip_dirty_0");
  CHECK(pixel(static_cast<int>(clean.x + clean.width * 0.5f + 2),
              static_cast<int>(clean.y + clean.height * 0.5f), 2) < 80);
  // The close box draws light strokes somewhere in its square.
  const auto close = f.rect("tab_strip_close_2");
  int light = 0;
  for (int py = static_cast<int>(close.y); py < close.y + close.height; py++)
    for (int px = static_cast<int>(close.x); px < close.x + close.width; px++)
      if (pixel(px, py, 0) > 140) light++;
  CHECK(light > 8);
  // The menu is a panel over the page, with rows in it.
  const auto menu = f.rect("menu_list");
  CHECK(menu.width > 150 && menu.height > 80);
  CHECK(menu.x + menu.width <= 800.5f);

  auto png = capture_render_texture_png(graphics::get_render_texture());
  CHECK(png.has_value());
  if (!png) return;
  const std::filesystem::path out = "/tmp/wordproc-wp-p07b-editor-tabs.png";
  std::ofstream file(out, std::ios::binary);
  file.write(reinterpret_cast<const char *>(png->bytes.data()),
             static_cast<std::streamsize>(png->bytes.size()));
  file.close();
  CHECK(std::filesystem::file_size(out) > 100);
}

TEST(a_host_takes_the_tab_the_user_dragged_out) {
  Env &f = env();
  f.reset(documents(4), 0);
  f.detachable = true;
  f.host_mode = "accept";
  f.idle(3);
  f.hold_tab_at("tab_strip_tab_1", 300, 260);
  // The card is up while the tab is still held, not after the release.
  CHECK(f.h.find("tab_strip_detach_card") != nullptr);
  f.frame(300, 260, false, false, true);
  f.idle();
  CHECK(f.host_calls.size() == 1);
  if (f.host_calls.size() == 1) {
    const auto &r = f.host_calls[0];
    CHECK(r.index == 1 && r.id == "doc1" && r.dirty);
    CHECK(r.label == "chapter-1.rtf");
    CHECK_APPROX(r.release_pointer.x, 300.f);
    CHECK_APPROX(r.release_pointer.y, 260.f);
    CHECK(r.release_rect.y > 150.f);   // the floating tab, not the bar
    CHECK(r.source_rect.y < 60.f);
    CHECK(r.release_rect.width > 80.f);
  }
  CHECK(f.detach_results.size() == 1);
  if (f.detach_results.size() == 1)
    CHECK(std::holds_alternative<TabDetached>(f.detach_results[0].second));
  // The app took it out on Detached; the strip never edited the model.
  CHECK(f.ids() == std::vector<std::string>({"doc0", "doc2", "doc3"}));
  CHECK(f.state->drag_outs.empty());
}

TEST(without_a_host_the_answer_is_unsupported_not_a_window) {
  Env &f = env();
  f.reset(documents(4), 0);
  f.detachable = true;
  f.idle(3);
  f.hold_tab_at("tab_strip_tab_1", 300, 260);
  CHECK(f.h.find("tab_strip_detach_card") != nullptr); // "can't detach here"
  f.frame(300, 260, false, false, true);
  f.idle();
  CHECK(f.host_calls.empty());
  CHECK(f.detach_results.size() == 1);
  if (f.detach_results.size() == 1) {
    const auto &result = f.detach_results[0].second;
    CHECK(std::holds_alternative<TabDetachUnsupported>(result));
    if (std::holds_alternative<TabDetachUnsupported>(result))
      CHECK(std::get<TabDetachUnsupported>(result).reason.find("one root") !=
            std::string::npos);
  }
  CHECK(f.tabs.size() == 4); // nothing pretended to leave
  CHECK(tab_detach_backend_support().reason.find("one root") !=
        std::string::npos);
}

TEST(a_host_can_refuse_or_fail_and_the_tab_stays) {
  Env &f = env();
  f.reset(documents(4), 0);
  f.detachable = true;
  f.host_mode = "refuse";
  f.idle(3);
  f.drag_tab_to("tab_strip_tab_2", 320, 280);
  CHECK(f.detach_results.size() == 1);
  if (f.detach_results.size() == 1)
    CHECK(std::holds_alternative<TabDetachRefused>(f.detach_results[0].second));
  CHECK(f.tabs.size() == 4);

  f.reset(documents(4), 0);
  f.detachable = true;
  f.host_mode = "throw";
  f.idle(3);
  f.drag_tab_to("tab_strip_tab_2", 320, 280);
  CHECK(f.detach_results.size() == 1);
  if (f.detach_results.size() == 1) {
    const auto &result = f.detach_results[0].second;
    CHECK(std::holds_alternative<TabDetachError>(result));
    if (std::holds_alternative<TabDetachError>(result))
      CHECK(std::get<TabDetachError>(result).message.find("window server") !=
            std::string::npos);
  }
  CHECK(f.tabs.size() == 4);
}

TEST(letting_go_just_under_the_bar_is_not_a_detach) {
  Env &f = env();
  f.reset(documents(4), 0);
  f.detachable = true;
  f.host_mode = "accept";
  f.idle(3);
  // The bar ends at y=60. Ten pixels below it is a reorder that missed.
  f.hold_tab_at("tab_strip_tab_1", 300, 70);
  CHECK(f.h.find("tab_strip_detach_card") == nullptr);
  f.frame(300, 70, false, false, true);
  f.idle();
  CHECK(f.host_calls.empty());
  CHECK(f.detach_results.empty());
  CHECK(f.tabs.size() == 4);
  CHECK(f.state->drag_outs.empty());
}

TEST(detach_names_the_model_tab_and_needs_no_reorder_callback) {
  Env &f = env();
  f.reset(documents(8), 7); // window is doc4..doc7
  f.width = 620;
  f.detachable = true;
  f.host_mode = "accept";
  f.can_reorder = false; // dragging still has somewhere to go
  f.idle(3);
  f.drag_tab_to("tab_strip_tab_4", 300, 280);
  CHECK(f.host_calls.size() == 1);
  if (f.host_calls.size() == 1)
    CHECK(f.host_calls[0].index == 4 && f.host_calls[0].id == "doc4");
  CHECK(f.tabs.size() == 7);
  // A drop inside the strip with nobody reordering leaves no queue behind.
  f.drag_tab_to("tab_strip_tab_5", 560, 40);
  CHECK(f.state->events.empty());
  CHECK(f.moves.empty());
}

TEST(a_strip_that_did_not_ask_for_detach_never_offers_it) {
  Env &f = env();
  f.reset(documents(4), 0);
  f.idle(3);
  f.hold_tab_at("tab_strip_tab_1", 300, 260);
  CHECK(f.h.find("tab_strip_detach_card") == nullptr);
  f.frame(300, 260, false, false, true);
  f.idle();
  CHECK(f.detach_results.empty());
  CHECK(f.state->drag_outs.empty());
  CHECK(f.tabs.size() == 4);
}

TEST(render_a_tab_held_clear_of_the_strip) {
  Env &f = env();
  f.reset({{"outline", "Outline", false, true},
           {"ch3", "Chapter 3", false, true},
           {"ch4", "Chapter 4", true, true},
           {"letters", "Letters", false, true},
           {"ch5", "Chapter 5", true, true},
           {"notes-a", "Notes", false, true},
           {"notes-b", "Notes", true, true},
           {"epilogue", "Epilogue", false, true},
           {"appendix", "Appendix", true, true}},
          2);
  f.chrome = true;
  f.motion = true;
  f.detachable = true;
  f.host_mode = "accept";
  f.x = 32; f.y = 82; f.width = 736; f.height = 44; f.font_size = 16;
  f.idle(3);
  f.hold_tab_at("tab_strip_tab_2", 400, 302);
  for (int i = 0; i < 8; i++) f.frame(400, 302, true, false, false, true);

  const auto card = f.rect("tab_strip_detach_card");
  CHECK(card.x >= 0 && card.y > 302); // under the tab it's describing
  CHECK(card.x + card.width <= 800.5f && card.y + card.height <= 600.5f);
  bool preview = false;
  for (const auto &e : f.h.coll.get_entities())
    if (e && e->hasTag(DragTag::Overlay) && e->has<HasDragPreview>())
      preview = true;
  CHECK(preview);

  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  graphics::begin_frame();
  graphics::clear_background(Color{13, 18, 26, 255});
  RenderImm<TestInputAction>{}.for_each_with_derived(f.h.root(), f.h.context(),
                                                     fonts, 0.f);
  graphics::end_frame();
  auto capture = capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(capture.has_value());
  if (!capture) return;
  const auto pixel = [&](int px, int py, int c) {
    return capture->pixels[(static_cast<size_t>(py) * capture->width + px) * 4 + c];
  };
  // The card's accent edge, and light strokes where the held tab floats.
  CHECK(pixel(static_cast<int>(card.x + card.width * 0.5f),
              static_cast<int>(card.y), 2) > 150);
  int light = 0;
  for (int py = 260; py < 330; py++)
    for (int px = 300; px < 500; px++)
      if (pixel(px, py, 0) > 140) light++;
  CHECK(light > 40);

  auto png = capture_render_texture_png(graphics::get_render_texture());
  CHECK(png.has_value());
  if (!png) return;
  const std::filesystem::path out = "/tmp/wordproc-wp-p07c-tab-detach.png";
  std::ofstream file(out, std::ios::binary);
  file.write(reinterpret_cast<const char *>(png->bytes.data()),
             static_cast<std::streamsize>(png->bytes.size()));
  file.close();
  CHECK(std::filesystem::file_size(out) > 100);
  // Letting go from exactly here is what the card promised.
  f.frame(400, 302, false, false, true);
  f.idle();
  CHECK(f.host_calls.size() == 1 && f.host_calls[0].id == "ch4");
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!graphics::init(config)) return 1;
  const int result = ui_test::run_registered_tests("tab strip");
  graphics::shutdown();
  return result;
}
