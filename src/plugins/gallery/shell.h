#pragma once

#include <algorithm>
#include <format>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "../ui/session_reset.h"
#include "../ui/text_input/text_input.h"
#include "registry.h"

namespace afterhours {
namespace gallery {

// Owns the screen that's up. Only that system ever runs, so a screen needs
// no "am I current" check of its own.
template <typename InputAction> struct Host {
  Gallery &screens;
  ui::UISessionReset reset;
  std::vector<std::string> order;
  std::unique_ptr<SystemBase> current_system;
  int index = -1;

  explicit Host(Gallery &gallery, ui::UISessionReset session_reset = {})
      : screens(gallery), reset(std::move(session_reset)),
        order(gallery.names()) {}

  [[nodiscard]] std::string_view current() const {
    return index < 0 ? std::string_view{}
                     : std::string_view(order[static_cast<std::size_t>(index)]);
  }
  [[nodiscard]] const Screen *current_screen() const {
    return screens.find(current());
  }

  bool show(int next) {
    if (next < 0 || next >= static_cast<int>(order.size()))
      return false;
    auto created = screens.create(order[static_cast<std::size_t>(next)]);
    if (!created)
      return false;
    ui::reset_ui_session<InputAction>(reset);
    current_system = std::move(created);
    index = next;
    return true;
  }
  bool show(std::string_view name) {
    const auto it = std::find(order.begin(), order.end(), name);
    return it != order.end() &&
           show(static_cast<int>(it - order.begin()));
  }
  bool step(int amount) {
    if (order.empty())
      return false;
    const int count = static_cast<int>(order.size());
    return show(((index + amount) % count + count) % count);
  }
  bool next() { return step(1); }
  bool previous() { return step(-1); }
};

// Register this where the screen belongs in the system order; swapping the
// screen never touches the SystemManager.
template <typename InputAction> struct ScreenSystem : System<> {
  Host<InputAction> *host = nullptr;
  explicit ScreenSystem(Host<InputAction> *owner = nullptr) : host(owner) {}

  SystemBase *screen() const {
    return host ? host->current_system.get() : nullptr;
  }
  void once(float dt) override {
    if (screen())
      screen()->once(dt);
  }
  void for_each(Entity &entity, float dt) override {
    if (screen())
      screen()->for_each(entity, dt);
  }
  void for_each(const Entity &entity, float dt) const override {
    if (screen())
      screen()->for_each(entity, dt);
  }
  void for_each_derived(Entity &entity, float dt) override {
    if (screen())
      screen()->for_each_derived(entity, dt);
  }
  void for_each_derived(const Entity &entity, float dt) const override {
    if (screen())
      screen()->for_each_derived(entity, dt);
  }
  void after(float dt) override {
    if (screen())
      screen()->after(dt);
  }
};

inline window_manager::Resolution resolution() {
  const auto *current =
      EntityHelper::get_singleton_cmp<window_manager::ProvidesCurrentResolution>();
  return current ? current->current_resolution
                 : window_manager::Resolution{1280, 720};
}

// Search and browse over the whole gallery. Grave opens it, arrows browse,
// Enter opens, Esc closes; comma and period step screens while it's shut.
template <typename InputAction>
struct Navigator : System<ui::UIContext<InputAction>> {
  Host<InputAction> *host = nullptr;
  ScreenTree tree;
  bool visible = false;
  bool show_launcher = false;
  bool handle_keys = true;

  explicit Navigator(Host<InputAction> *owner = nullptr) : host(owner) {
    refresh();
  }
  void refresh() {
    if (host)
      tree = tree_for(host->screens, host->order);
  }
  void open() {
    visible = focus_filter = reveal_cursor = true;
    tree.reveal(host ? host->index : -1);
  }
  void activate(ui::UIContext<InputAction> &context, int row) {
    if (!host || row < 0 || row >= static_cast<int>(tree.rows.size()))
      return;
    if (tree.rows[row].header()) {
      tree.toggle(row);
      reveal_cursor = true;
      return;
    }
    const int index = tree.entries[tree.rows[row].entry].screen_index;
    visible = false;
    Host<InputAction> *owner = host;
    // Deferred: swapping mid-iteration frees what the cycler points at.
    context.defer([owner, index] { owner->show(index); });
  }

  void for_each_with(Entity &entity, ui::UIContext<InputAction> &context,
                     float) override {
    using namespace ui;
    using namespace ui::imm;
    if (!host)
      return;
    if (handle_keys && input::is_key_pressed(keys::GRAVE)) {
      if (visible)
        visible = false;
      else
        open();
    }
    const int layer = 2000;
    const auto size = resolution();
    const float width = static_cast<float>(size.width);
    const float height = static_cast<float>(size.height);
    if (!visible) {
      if (handle_keys &&
          (input::is_key_pressed(keys::PAGE_DOWN) ||
           input::is_key_pressed(keys::PERIOD)))
        context.defer([owner = host] { owner->next(); });
      if (handle_keys &&
          (input::is_key_pressed(keys::PAGE_UP) ||
           input::is_key_pressed(keys::COMMA)))
        context.defer([owner = host] { owner->previous(); });
      if (show_launcher &&
          button(context, mk(entity, 100),
                 ComponentConfig{}
                     .with_label("Browse screens (`)")
                     .with_size({pixels(200), pixels(32)})
                     .with_font_size(16)
                     .with_absolute_position(width - 212, 8)
                     .with_custom_background(context.theme.surface)
                     .with_custom_text_color(context.theme.font)
                     .with_auto_text_color(false)
                     .with_render_layer(layer)
                     .with_debug_name("gallery_open")))
        open();
      return;
    }

    const float panel_width = std::clamp(width * 0.36f, 280.f, 430.f);
    const float row_height = 32.f * height / 720.f;
    div(context, mk(entity),
        ComponentConfig{}
            .with_size({screen_pct(1), screen_pct(1)})
            .with_absolute_position(0, 0)
            .with_custom_background(context.theme.background)
            .with_corner_radius(0)
            .with_render_layer(layer)
            .with_debug_name("gallery_backdrop"));
    auto panel = vstack(
        context, mk(entity),
        ComponentConfig{}
            .with_size({pixels(panel_width), pixels(height)})
            .with_absolute_position(0, 0)
            .with_custom_background(context.theme.surface)
            .with_corner_radius(0)
            .with_padding(Padding::all(pixels(12)))
            .with_render_layer(layer)
            .with_no_wrap()
            .with_debug_name("gallery_panel"));
    auto label = [&](int id, const std::string &text, float h) {
      div(context, mk(panel.ent(), id),
          ComponentConfig{}
              .with_label(text)
              .with_size({percent(1), pixels(h)})
              .with_font_size(17)
              .with_custom_text_color(context.theme.font)
              .with_auto_text_color(false)
              .with_render_layer(layer));
    };
    label(0, "Screens / search and browse", 32);
    if (button(context, mk(entity),
               ComponentConfig{}
                   .with_label("Close")
                   .with_size({pixels(64), pixels(28)})
                   .with_absolute_position(panel_width - 76, 12)
                   .with_font_size(16)
                   .with_custom_background(context.theme.background)
                   .with_custom_text_color(context.theme.font)
                   .with_auto_text_color(false)
                   .with_render_layer(layer)
                   .with_debug_name("gallery_close"))) {
      visible = false;
      return;
    }
    const std::string old_query = tree.query;
    auto filter = imm::text_input(
        context, mk(panel.ent()), tree.query,
        ComponentConfig{}
            .with_size({percent(1), pixels(36)})
            .with_placeholder("Search screens")
            .with_text_inset(10, 0)
            .with_custom_background(context.theme.background)
            .with_auto_text_color(false)
            .with_custom_text_color(context.theme.font)
            .with_font_size(16)
            .with_render_layer(layer)
            .with_debug_name("gallery_filter"));
    if (focus_filter) {
      context.set_focus(filter.ent().id);
      focus_filter = false;
    }
    if (tree.query != old_query) {
      tree.cursor = 0;
      tree.rebuild();
      reveal_cursor = true;
    }
    label(2, "Arrows browse / Enter opens / Esc closes", 30);
    if (handle_keys && input::is_key_pressed(keys::ESCAPE)) {
      visible = false;
      return;
    }
    bool moved = false;
    if (handle_keys && input::is_key_pressed(keys::DOWN)) {
      tree.move(1);
      moved = true;
    }
    if (handle_keys && input::is_key_pressed(keys::UP)) {
      tree.move(-1);
      moved = true;
    }
    if (handle_keys && !context.has_focus(filter.ent().id)) {
      if (input::is_key_pressed(keys::LEFT)) {
        tree.left();
        moved = true;
      }
      if (input::is_key_pressed(keys::RIGHT)) {
        tree.right();
        moved = true;
      }
    }
    if (moved) {
      context.set_focus(panel.ent().id);
      reveal_cursor = true;
    }
    if (handle_keys && input::is_key_pressed(keys::ENTER))
      activate(context, tree.cursor);
    if (tree.rows.empty()) {
      label(3, "No matching screens", 40);
      return;
    }
    const auto &selected = tree.rows[tree.cursor];
    const std::string detail =
        selected.header() ? selected.label
                          : tree.entries[selected.entry].description;
    div(context, mk(entity),
        ComponentConfig{}
            .with_label(std::format(
                "{}\n\n{}\n\nEnter opens / current screen marked *",
                selected.label, detail))
            .with_size({pixels(std::max(0.f, width - panel_width - 48)),
                        pixels(250)})
            .with_absolute_position(panel_width + 24, 80)
            .with_font_size(24)
            .with_custom_text_color(context.theme.font)
            .with_auto_text_color(false)
            .with_render_layer(layer)
            .with_debug_name("gallery_details"));
    auto list = virtual_list(
        context, mk(panel.ent()), tree.rows.size(), row_height,
        [&](std::size_t i, Entity &row_entity) {
          const auto row = tree.rows[i];
          const bool current =
              !row.header() &&
              tree.entries[row.entry].screen_index == host->index;
          const bool cursor = static_cast<int>(i) == tree.cursor;
          const std::string text =
              row.header()
                  ? std::format("{} {}",
                                tree.query.empty() &&
                                        !tree.expanded.contains(row.label)
                                    ? "+"
                                    : "-",
                                row.label)
                  : std::format("{} {}", current ? "*" : " ", row.label);
          auto config =
              ComponentConfig{}
                  .with_label(text)
                  .with_size({percent(1), pixels(row_height)})
                  .with_alignment(TextAlignment::Left)
                  .with_text_inset(8, 0)
                  .with_font_size(16)
                  .with_render_layer(layer)
                  .with_auto_text_color(false)
                  .with_custom_text_color(context.theme.font)
                  .with_custom_background(cursor ? context.theme.primary
                                          : current
                                              ? context.theme.background
                                              : context.theme.surface)
                  .with_debug_name(row.header() ? "gallery_category"
                                                : "gallery_screen")
                  .with_skip_tabbing(true);
          if (button(context, mk(row_entity, 0), config))
            context.defer(
                [this, &context, i] { activate(context, static_cast<int>(i)); });
        },
        ComponentConfig{}
            .with_size({percent(1), pixels(height - 130)})
            .with_render_layer(layer)
            .with_debug_name("gallery_list"));
    if (!reveal_cursor || !list.ent().template has<HasScrollView>())
      return;
    auto &scroll = list.ent().template get<HasScrollView>();
    const float y = static_cast<float>(tree.cursor) * row_height;
    const float view = height - 130;
    if (y < scroll.scroll_target.y)
      scroll.scroll_target.y = y;
    if (y + row_height > scroll.scroll_target.y + view)
      scroll.scroll_target.y = y + row_height - view;
    scroll.scroll_offset.y = scroll.scroll_target.y;
    reveal_cursor = false;
  }

private:
  bool focus_filter = false;
  bool reveal_cursor = false;
};

// Which screen is up, how to move, and where it sits in the gallery.
template <typename InputAction>
struct HUD : System<ui::UIContext<InputAction>> {
  Host<InputAction> *host = nullptr;
  bool visible = true;
  explicit HUD(Host<InputAction> *owner = nullptr) : host(owner) {}

  void for_each_with(Entity &entity, ui::UIContext<InputAction> &context,
                     float) override {
    using namespace ui;
    using namespace ui::imm;
    const Screen *screen = host ? host->current_screen() : nullptr;
    if (!visible || !screen)
      return;
    const auto size = resolution();
    const float height = static_cast<float>(size.height);
    const std::string text =
        screen->description.empty()
            ? std::format("--screen={}    < , | . >    ` Browse screens",
                          screen->name)
            : std::format("--screen={}    < , | . >    ` Browse screens\n{}",
                          screen->name, screen->description);
    const float bar = screen->description.empty() ? 28.f : 48.f;
    div(context, mk(entity, 900),
        ComponentConfig{}
            .with_label(text)
            .with_size({screen_pct(0.72f), pixels(bar)})
            .with_absolute_position(10, height - bar - 10)
            .with_font_size(15)
            .with_custom_background(context.theme.surface)
            .with_custom_text_color(context.theme.font)
            .with_auto_text_color(false)
            .with_render_layer(1900)
            .with_text_inset(10, 4)
            .with_debug_name("gallery_hud"));
    div(context, mk(entity, 901),
        ComponentConfig{}
            .with_label(std::format("{}/{}", host->index + 1,
                                    host->order.size()))
            .with_size({pixels(72), pixels(28)})
            .with_absolute_position(static_cast<float>(size.width) - 82,
                                    height - bar - 10)
            .with_font_size(15)
            .with_custom_background(context.theme.surface)
            .with_custom_text_color(context.theme.font)
            .with_auto_text_color(false)
            .with_render_layer(1900)
            .with_text_inset(8, 4)
            .with_debug_name("gallery_hud_index"));
  }
};

} // namespace gallery
} // namespace afterhours
