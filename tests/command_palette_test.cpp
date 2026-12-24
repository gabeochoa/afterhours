// command_palette_test.cpp
// WP-P06b: the palette overlay a document app can use without a Console.
// Ranking still comes from Picker, so these cases are about what the
// overlay adds -- grouping that doesn't repeat a header, a keyboard that
// walks what's on screen, the preview pane, and focus coming back.

#include "ui_test_harness.h"

#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/command_picker/command_picker.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;
using Action = ui_test::TestInputAction;

namespace {

struct Fixture {
  ImmTestHarness h;
  command_picker::Palette palette;
  command_picker::PaletteConfig config;
  bool open = false;
  bool ran = false;
  EntityID trigger = -1;

  // A trigger button first, so the palette's holder sits below a real
  // widget instead of at the origin, then the palette the way an app
  // calls it: every frame, open or not.
  bool frame() {
    h.begin_frame();
    h.context().render_cmds.clear();  // BeginUIContextManager, in an app
    auto button_result = button(
        h.context(), mk(h.root(), 0),
        ComponentConfig{}
            .with_size(ComponentSize{pixels(180.f), pixels(40.f)})
            .with_label("Document")
            .with_debug_name("trigger"));
    trigger = button_result.ent().id;
    ran = command_picker::palette_overlay(h.context(), mk(h.root(), 1),
                                           palette, open, config);
    h.layout_only(false, {800, 600}, h.context().theme.ui_scale);
    if (Entity *list = find("command_palette_list");
        list && list->has<HasScrollView>()) {
      auto &scroll = list->get<HasScrollView>();
      scroll.viewport_size = {list->get<UIComponent>().rect().width,
                              list->get<UIComponent>().rect().height};
    }
    // HandleClicks does this in an app; without it a press would still be
    // down on every later frame.
    for (const auto &e : h.coll.get_entities())
      if (e && e->has<HasClickListener>())
        e->get<HasClickListener>().down = false;
    h.context().mouse.just_pressed = false;
    return ran;
  }

  bool press(Action action) {
    h.context().last_action = action;
    return frame();
  }

  void open_palette() {
    frame();  // closed, so the holder has a rect and the trigger exists
    h.context().set_focus(trigger);
    open = true;
    frame();
    frame();
  }

  // Reachable this frame, not merely still in the collection: a recycled
  // virtual row keeps its old debug name long after it stops being built.
  void walk(Entity &e, std::vector<Entity *> &out) {
    out.push_back(&e);
    if (!e.has<UIComponent>())
      return;
    for (EntityID id : e.get<UIComponent>().children) {
      auto child = UICollectionHolder::getEntityForID(id);
      if (child.valid())
        walk(child.asE(), out);
    }
  }
  std::vector<Entity *> tree() {
    std::vector<Entity *> out;
    walk(h.root(), out);
    return out;
  }
  Entity *find(const std::string &name) {
    for (Entity *e : tree())
      if (e->has<UIComponentDebug>() &&
          e->get<UIComponentDebug>().name() == name)
        return e;
    return nullptr;
  }
  std::vector<Entity *> named_prefix(const std::string &prefix) {
    std::vector<Entity *> out;
    for (Entity *e : tree())
      if (e->has<UIComponentDebug>() &&
          e->get<UIComponentDebug>().name().rfind(prefix, 0) == 0)
        out.push_back(e);
    return out;
  }
  std::string label(const std::string &name) {
    Entity *e = find(name);
    return e && e->has<HasLabel>() ? e->get<HasLabel>().label : std::string{};
  }
  bool click(const std::string &name) {
    Entity *e = find(name);
    if (!e || !e->has<HasClickListener>())
      return false;
    e->get<HasClickListener>().down = true;
    return frame();
  }
  RectangleType rect(const std::string &name) {
    Entity *e = find(name);
    return e ? e->get<UIComponent>().rect() : RectangleType{};
  }
};

using Item = command_picker::PaletteItem;

// Empty-query rank is category then label, so this draws Edit, File, View
// with a disabled Export between two headers and Save.
std::vector<Item> commands(std::vector<std::string> &calls) {
  auto record = [&calls](const char *id) {
    return [&calls, id] { calls.emplace_back(id); };
  };
  return {
      {.id = "save", .label = "Save", .category = "File",
       .shortcut = "Ctrl+S", .description = "Write the document",
       .preview = "Writes the document back to the file it came from, "
                  "keeping the undo history and the cursor where they are. "
                  "Nothing is asked unless the file changed underneath you.",
       .on_activate = record("save")},
      {.id = "save-as", .label = "Save As...", .category = "File",
       .shortcut = "F12", .description = "Write under a new name",
       .preview = "Asks for a name and a place, then keeps editing the "
                  "new file.",
       .on_activate = record("save-as")},
      {.id = "export-pdf", .label = "Export PDF", .category = "File",
       .description = "Needs a saved document",
       .on_activate = record("export-pdf"), .enabled = false},
      {.id = "find", .label = "Find", .category = "Edit",
       .shortcut = "Ctrl+F", .description = "Search this document",
       .preview = "Highlights every match and counts them as you type.",
       .on_activate = record("find")},
      {.id = "replace", .label = "Replace", .category = "Edit",
       .shortcut = "Ctrl+H", .description = "Swap one phrase for another",
       .on_activate = record("replace")},
      {.id = "zoom-in", .label = "Zoom In", .category = "View",
       .shortcut = "Ctrl+=", .description = "Make the text larger",
       .on_activate = record("zoom-in")},
      {.id = "word-wrap", .label = "Word Wrap", .category = "View",
       .description = "Wrap long lines to the window",
       .on_activate = record("word-wrap")},
  };
}

}  // namespace

TEST(closed_palette_builds_no_panel_and_keeps_focus) {
  Fixture f;
  std::vector<std::string> calls;
  f.palette.set_items(commands(calls));
  f.frame();
  f.h.context().set_focus(f.trigger);
  f.frame();
  CHECK(f.find("command_palette") == nullptr);
  CHECK(f.find("command_palette_backdrop") == nullptr);
  CHECK(f.h.context().focus_id == f.trigger);
  CHECK(calls.empty());
}

TEST(opening_centres_the_panel_groups_rows_and_previews_the_selection) {
  Fixture f;
  std::vector<std::string> calls;
  f.palette.set_items(commands(calls));
  f.open_palette();

  Entity *panel = f.find("command_palette");
  CHECK(panel != nullptr);
  if (!panel) return;
  const auto r = panel->get<UIComponent>().rect();
  CHECK_APPROX(r.x, (800.f - r.width) * 0.5f);
  CHECK(r.y > 0.f && r.y + r.height <= 600.f);
  CHECK(r.width > 500.f && r.height > 300.f);
  CHECK(f.find("command_palette_backdrop") != nullptr);
  CHECK_APPROX(f.rect("command_palette_backdrop").width, 800.f);
  CHECK(f.h.context().focus_in_subtree(panel->id));

  CHECK(f.label("command_palette_header_0") == "Edit");
  CHECK(f.label("command_palette_header_1") == "File");
  CHECK(f.find("command_palette_row_3") != nullptr);  // Find
  CHECK(f.find("command_palette_row_0") != nullptr);  // Save
  CHECK(f.palette.selected_item() == std::optional<size_t>(3));
  CHECK(f.label("command_palette_preview_title") == "Find");
  CHECK(f.label("command_palette_preview_text").find("Highlights") == 0);
  // The pane sits beside the list rather than over it.
  const auto list = f.rect("command_palette_list");
  const auto pane = f.rect("command_palette_preview");
  CHECK(pane.x >= list.x + list.width - 0.5f);
  CHECK(pane.x + pane.width <= r.x + r.width + 0.5f);
  CHECK(panel->has<HasAccessibility>());
  if (panel->has<HasAccessibility>())
    CHECK(panel->get<HasAccessibility>().value == "Find");
}

TEST(keyboard_crosses_headers_skips_disabled_and_wraps) {
  Fixture f;
  std::vector<std::string> calls;
  f.palette.set_items(commands(calls));
  f.open_palette();

  f.press(Action::WidgetDown);
  CHECK(f.palette.selected_item() == std::optional<size_t>(4));  // Replace
  f.press(Action::WidgetDown);
  // Past the File header and the disabled Export, onto Save.
  CHECK(f.palette.selected_item() == std::optional<size_t>(0));
  CHECK(f.label("command_palette_preview_title") == "Save");
  f.press(Action::WidgetUp);
  CHECK(f.palette.selected_item() == std::optional<size_t>(4));
  f.press(Action::WidgetUp);
  CHECK(f.palette.selected_item() == std::optional<size_t>(3));
  f.press(Action::WidgetUp);
  CHECK(f.palette.selected_item() == std::optional<size_t>(5));  // Zoom, wrapped
  CHECK(calls.empty());
  CHECK(f.open);
}

TEST(enter_runs_the_callback_without_a_console_and_restores_focus) {
  Fixture f;
  std::vector<std::string> calls;
  f.palette.set_items(commands(calls));
  f.open_palette();
  f.press(Action::WidgetDown);
  f.press(Action::WidgetDown);

  CHECK(f.press(Action::WidgetPress));
  CHECK(calls == std::vector<std::string>{"save"});
  CHECK(!f.open);
  CHECK(f.h.context().focus_id == f.trigger);
  CHECK(f.find("command_palette") == nullptr);
  // A second Enter belongs to the document now.
  f.press(Action::WidgetPress);
  CHECK(calls.size() == 1);
}

TEST(escape_outside_press_and_focus_loss_all_close_without_running) {
  Fixture f;
  std::vector<std::string> calls;
  f.palette.set_items(commands(calls));

  f.open_palette();
  f.press(Action::MenuBack);
  CHECK(!f.open);
  CHECK(f.h.context().focus_id == f.trigger);
  CHECK(!f.h.context().pressed(Action::MenuBack));

  f.open_palette();
  f.h.context().mouse.pos = {790.f, 590.f};
  f.h.context().mouse.just_pressed = true;
  f.frame();
  CHECK(!f.open);
  CHECK(f.h.context().focus_id == f.trigger);

  f.open_palette();
  f.h.context().set_focus(f.h.root().id);
  f.frame();
  CHECK(!f.open);

  // And the app closing it itself gets focus back too.
  f.open_palette();
  f.open = false;
  f.frame();
  CHECK(f.h.context().focus_id == f.trigger);
  CHECK(calls.empty());
}

TEST(a_query_keeps_one_header_per_category_and_the_best_match_first) {
  Fixture f;
  std::vector<std::string> calls;
  auto record = [&](const char *id) {
    return [&calls, id] { calls.emplace_back(id); };
  };
  f.palette.set_items({
      {.id = "folder", .label = "Folder", .category = "File",
       .on_activate = record("folder")},
      {.id = "format", .label = "Format", .category = "Edit",
       .on_activate = record("format")},
      {.id = "find-doc", .label = "Find in document", .category = "Edit",
       .on_activate = record("find-doc")},
      {.id = "send", .label = "Send", .category = "File",
       .on_activate = record("send")},
  });
  f.open_palette();
  // Flat rank interleaves Edit, File, Edit for "fo".
  f.palette.query() = "fo";
  f.frame();
  f.frame();
  CHECK(f.label("command_palette_header_0") == "Edit");
  CHECK(f.label("command_palette_header_1") == "File");
  CHECK(f.named_prefix("command_palette_header_").size() == 2);
  CHECK(f.palette.selected_item() == std::optional<size_t>(1));  // Format
  // Arrows follow the grouped screen: Format, Find in document, Folder.
  f.press(Action::WidgetDown);
  CHECK(f.palette.selected_item() == std::optional<size_t>(2));
  f.press(Action::WidgetDown);
  CHECK(f.palette.selected_item() == std::optional<size_t>(0));
  CHECK(f.find("command_palette_row_3") == nullptr);  // Send didn't match

  // The id is searchable even when the label isn't the word you typed.
  f.palette.query() = "find-doc";
  f.frame();
  CHECK(f.palette.selected_item() == std::optional<size_t>(2));
}

TEST(empty_and_all_disabled_states_have_nothing_for_enter_to_run) {
  Fixture f;
  std::vector<std::string> calls;
  f.palette.set_items(commands(calls));
  f.open_palette();
  f.palette.query() = "zzzz";
  f.frame();
  f.frame();
  CHECK(f.label("command_palette_empty") == "No matching commands");
  CHECK(f.find("command_palette_preview_empty") != nullptr);
  CHECK(!f.palette.selected_item().has_value());
  f.press(Action::WidgetDown);
  CHECK(!f.press(Action::WidgetPress));
  CHECK(f.open);
  CHECK(calls.empty());
  f.press(Action::MenuBack);
  CHECK(!f.open);
  CHECK(f.h.context().focus_id == f.trigger);

  Fixture g;
  g.palette.set_items({
      {.id = "a", .label = "Archive", .category = "File",
       .on_activate = [] {}, .enabled = false},
      {.id = "b", .label = "Backup", .category = "File"},  // no callback
  });
  g.open_palette();
  CHECK(g.find("command_palette_row_0") != nullptr);
  CHECK(g.find("command_palette_row_1") != nullptr);
  CHECK(g.label("command_palette_preview_empty") == "Nothing here can run");
  g.press(Action::WidgetDown);
  CHECK(!g.press(Action::WidgetPress));
  CHECK(g.open);
}

TEST(clicking_runs_a_row_and_a_disabled_row_does_nothing) {
  Fixture f;
  std::vector<std::string> calls;
  f.palette.set_items(commands(calls));
  f.open_palette();
  CHECK(!f.click("command_palette_row_2"));  // disabled Export
  CHECK(f.open);
  CHECK(calls.empty());
  CHECK(f.click("command_palette_row_1"));  // Save As
  CHECK(calls == std::vector<std::string>{"save-as"});
  CHECK(!f.open);
  CHECK(f.h.context().focus_id == f.trigger);
}

TEST(identical_entries_keep_their_own_callbacks) {
  Fixture f;
  std::vector<std::string> calls;
  f.palette.set_items({
      {.id = "open", .label = "Open", .category = "File",
       .description = "first",
       .on_activate = [&] { calls.emplace_back("first"); }},
      {.id = "open", .label = "Open", .category = "File",
       .description = "second",
       .on_activate = [&] { calls.emplace_back("second"); }},
  });
  f.open_palette();
  f.press(Action::WidgetDown);
  CHECK(f.palette.selected_item() == std::optional<size_t>(1));
  CHECK(f.press(Action::WidgetPress));
  CHECK(calls == std::vector<std::string>{"second"});
}

TEST(a_long_list_reveals_the_wrapped_selection) {
  Fixture f;
  std::vector<Item> items;
  int calls = 0;
  for (int i = 0; i < 80; ++i) {
    const std::string n = (i < 10 ? "0" : "") + std::to_string(i);
    items.push_back({.id = "c" + n, .label = "Command " + n,
                     .category = "All", .description = "Does a thing",
                     .on_activate = [&] { ++calls; }});
  }
  f.palette.set_items(std::move(items));
  f.open_palette();
  f.press(Action::WidgetUp);  // wraps to the last command
  f.frame();
  CHECK(f.palette.selected_item() == std::optional<size_t>(79));
  Entity *list = f.find("command_palette_list");
  Entity *last = f.find("command_palette_row_79");
  CHECK(list != nullptr && last != nullptr);
  if (list && last) {
    const float offset = list->get<HasScrollView>().scroll_offset.y;
    CHECK(offset > 0.f);
    const auto lr = list->get<UIComponent>().rect();
    const auto rr = last->get<UIComponent>().rect();
    CHECK(rr.y - offset >= lr.y - 1.f);
    CHECK(rr.y + rr.height - offset <= lr.y + lr.height + 1.f);
  }
  CHECK(f.press(Action::WidgetPress));
  CHECK(calls == 1);
}

TEST(custom_preview_narrow_panels_and_clamped_sizes) {
  Fixture f;
  std::vector<std::string> calls;
  std::string previewed;
  f.palette.set_items(commands(calls));
  f.config.render_preview = [&](Entity &pane, const Item &item) {
    previewed = item.id;
    div(f.h.context(), mk(pane, 0),
        ComponentConfig{}
            .with_size(ComponentSize{pixels(120.f), pixels(40.f)})
            .with_label("custom")
            .with_debug_name("custom_preview"));
  };
  f.open_palette();
  CHECK(previewed == "find");
  CHECK(f.find("custom_preview") != nullptr);
  CHECK(f.find("command_palette_preview_title") == nullptr);

  Fixture narrow;
  narrow.palette.set_items(commands(calls));
  narrow.config.panel.with_size({pixels(360.f), pixels(400.f)});
  narrow.open_palette();
  CHECK(narrow.find("command_palette_preview") == nullptr);
  CHECK_APPROX(narrow.rect("command_palette").width, 360.f);
  CHECK(narrow.find("command_palette_list") != nullptr);

  Fixture huge;
  huge.palette.set_items(commands(calls));
  huge.config.panel.with_size({pixels(4000.f), pixels(4000.f)});
  huge.open_palette();
  const auto r = huge.rect("command_palette");
  CHECK(r.width <= 800.f && r.height <= 600.f);
  CHECK(r.x >= -0.5f && r.y >= -0.5f);

  Fixture adaptive;
  adaptive.h.context().scaling_mode = ScalingMode::Adaptive;
  adaptive.h.context().theme.ui_scale = 1.5f;
  adaptive.palette.set_items(commands(calls));
  adaptive.open_palette();
  const auto a = adaptive.rect("command_palette");
  CHECK_APPROX(a.x, (800.f - a.width) * 0.5f);
  CHECK(a.width <= 800.f && a.y + a.height <= 600.f);
}

TEST(staying_open_on_activate_and_rebuilding_from_a_callback) {
  Fixture f;
  std::vector<std::string> calls;
  f.config.close_on_activate = false;
  f.palette.set_items(commands(calls));
  f.open_palette();
  CHECK(f.press(Action::WidgetPress));
  CHECK(f.open);
  CHECK(calls == std::vector<std::string>{"find"});

  Fixture g;
  g.palette.set_items({
      {.id = "swap", .label = "Swap commands", .category = "File",
       .on_activate = [&] {
         g.palette.set_items({{ .id = "new", .label = "New command",
                                .category = "File",
                                .on_activate = [&] { calls.emplace_back("new"); }}});
       }},
  });
  g.open_palette();
  CHECK(g.press(Action::WidgetPress));
  g.open_palette();
  CHECK(g.palette.selected_item() == std::optional<size_t>(0));
  CHECK(g.label("command_palette_preview_title") == "New command");
}

TEST(render_grouped_palette_to_png) {
  ImmTestHarness h;
  std::vector<std::string> calls;
  command_picker::Palette palette(commands(calls));
  bool open = false;
  EntityID trigger = -1;

  auto frame = [&] {
    h.begin_frame();
    h.context().render_cmds.clear();
    auto screen = div(
        h.context(), mk(h.root(), 0),
        ComponentConfig{}
            .with_size(ComponentSize{pixels(800.f), pixels(600.f)})
            .with_custom_background(Color{238, 240, 244, 255})
            .with_flex_direction(FlexDirection::Column)
            .with_padding(Padding::all(pixels(28.f)))
            .with_gap(pixels(10.f))
            .with_debug_name("document"));
    auto bar = button(h.context(), mk(screen.ent(), 0),
                      ComponentConfig{}
                          .with_size(ComponentSize{pixels(180.f), pixels(36.f)})
                          .with_label("Quarterly notes")
                          .with_debug_name("doc_trigger"));
    trigger = bar.ent().id;
    const char *lines[] = {
        "The draft went out on Tuesday, and most of what came back was",
        "about the opening. Two readers wanted the numbers earlier;",
        "one wanted them gone entirely. The compromise is a short",
        "summary above the argument, with the detail kept in an",
        "appendix nobody has to read unless they disagree.",
        "",
        "Still open: who owns the migration, whether the old export",
        "path can go in the same release, and a date anyone believes.",
    };
    for (int i = 0; i < 8; ++i)
      div(h.context(), mk(screen.ent(), 10 + i),
          ComponentConfig{}
              .with_size(ComponentSize{pixels(660.f), pixels(24.f)})
              .with_label(lines[i])
              .with_font_size(pixels(17.f))
              .with_alignment(TextAlignment::Left)
              .with_custom_text_color(Color{52, 60, 74, 255})
              .with_transparent_bg());
    command_picker::palette_overlay(h.context(), mk(h.root(), 1), palette, open);
    h.layout_only();
  };

  frame();
  h.context().set_focus(trigger);
  open = true;
  frame();
  frame();
  h.context().last_action = Action::WidgetDown;
  frame();
  h.context().last_action = Action::WidgetDown;
  frame();  // Find -> Replace -> Save, so the pane has something to say
  frame();
  CHECK(palette.selected_item() == std::optional<size_t>(0));

  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  graphics::begin_frame();
  graphics::clear_background(Color{238, 240, 244, 255});
  RenderImm<Action>{}.for_each_with_derived(h.root(), h.context(), fonts, 0.f);
  graphics::end_frame();

  auto png = capture_render_texture_png(graphics::get_render_texture());
  CHECK(png.has_value());
  if (!png) return;
  const std::filesystem::path out = "/tmp/wordproc-wp-p06b-palette-overlay.png";
  std::ofstream file(out, std::ios::binary);
  file.write(reinterpret_cast<const char *>(png->bytes.data()),
             static_cast<std::streamsize>(png->bytes.size()));
  file.close();
  CHECK(std::filesystem::file_size(out) > 1000);

  // The palette paints no primitives of its own, but an app may well run
  // the batched renderer, so the same frame has to survive that path too.
  frame();
  graphics::begin_frame();
  graphics::clear_background(Color{238, 240, 244, 255});
  RenderBatched<Action>{}.for_each_with_derived(h.root(), h.context(), fonts, 0.f);
  graphics::end_frame();
  auto batched = capture_render_texture_png(graphics::get_render_texture());
  CHECK(batched.has_value());
  if (batched) {
    CHECK(batched->bytes.size() > 1000);
    std::ofstream other("/tmp/wordproc-wp-p06b-batched.png", std::ios::binary);
    other.write(reinterpret_cast<const char *>(batched->bytes.data()),
                static_cast<std::streamsize>(batched->bytes.size()));
  }
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!graphics::init(config))
    return 1;
  const int result = ui_test::run_registered_tests("command palette");
  graphics::shutdown();
  return result;
}
