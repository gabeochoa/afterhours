// Packing images into an atlas didn't move the submitted draw count on the
// screens WM measured, and a count couldn't say why. These tests pin the
// attribution on a scene whose boundaries are known by construction, check
// that state the renderer coalesced away isn't charged for, and then measure
// a real card grid through RenderBatched -- the shape where every card shares
// one atlas and almost nothing neighbouring shares its state.

#define AFTERHOURS_ENABLE_PROFILING 1
#include "ui_test_harness.h"

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

static double counter_value(const profiling::Snapshot &snap,
                            const char *name) {
  for (const auto &counter : snap.counters)
    if (counter.name == name)
      return counter.value;
  return -1;
}

static FontManager fonts_with_default() {
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  return fonts;
}

static void print_stats(const char *what, const BatchedRenderer::Stats &s) {
  const auto &b = s.boundaries;
  std::printf(
      "  %s: %zu draws, %zu binds, %zu same-state, longest run %zu, "
      "%zu distinct textures, %zu same texture as previous\n"
      "    reasons: first %zu, texture %zu, scissor %zu, shader %zu, blend "
      "%zu, layer %zu, primitive %zu, transform %zu, opaque %zu\n",
      what, s.draws, s.binds, b.same_state, b.longest_same_state_run,
      b.distinct_textures, b.same_texture_as_previous, b.first, b.texture,
      b.scissor, b.shader, b.blend, b.layer, b.primitive, b.transform,
      b.opaque);
}

TEST(a_known_scene_names_every_boundary) {
  Arena arena(Arena::DEFAULT_CAPACITY);
  RenderCommandBuffer buffer(arena);
  BatchedRenderer renderer;
  FontManager fonts = fonts_with_default();
  const Color c{255, 255, 255, 255};
  const RectangleType rect{0, 0, 10, 10};
  const TextureType atlas{64, 64, 42};
  const TextureType other{64, 64, 43};
  graphics::ShaderType shader{};
  shader.id = 7;
  RenderPrimitive::CustomDrawFn custom = [](RectangleType) {};

  buffer.add_rectangle(rect, c, 0, 1);                  // 0 first
  buffer.add_rectangle(rect, c, 0, 2);                  // 1 same state
  buffer.add_rectangle(rect, c, 1, 3);                  // 2 layer
  buffer.add_image(rect, rect, atlas, c, 1, 4);         // 3 texture+primitive
  buffer.add_image(rect, rect, atlas, c, 1, 5);         // 4 same state
  buffer.add_scissor_start(0, 0, 100, 100, 1);
  buffer.add_image(rect, rect, atlas, c, 1, 6);         // 5 scissor only
  buffer.add_image(rect, rect, other, c, 1, 7);         // 6 texture only
  buffer.add_scissor_end(1);
  buffer.add_shader_start(&shader, 1);
  buffer.add_rectangle(rect, c, 1, 8); // 7 texture+scissor+shader+primitive
  buffer.add_shader_end(1);
  buffer.add_blend_start(blend::Mode::Additive, 1);
  buffer.add_rectangle(rect, c, 1, 9);                  // 8 shader+blend
  buffer.add_blend_end(1);
  buffer.add_rectangle(rect, c, 1, 10, 30.f, 5.f, 5.f); // 9 blend+transform
  buffer.add_custom(rect, &custom, 1, 11); // 10 primitive+transform+opaque
  buffer.add_rectangle(rect, c, 1, 12);    // 11 primitive+opaque
  buffer.add_text(rect, "one", "", 10.f, c, TextAlignment::Left, 1, 13);
  buffer.add_text(rect, "two", "", 10.f, c, TextAlignment::Left, 1, 14);
  buffer.add_scissor_start(0, 0, 50, 50, 1);
  buffer.add_text(rect, "three", "", 10.f, c, TextAlignment::Left, 1, 15);
  buffer.add_scissor_end(1);

  auto &collector = profiling::default_collector();
  collector.reset();
  CHECK(collector.start());
  renderer.render(buffer, fonts);
  const auto &s = renderer.stats();
  const auto &records = renderer.draw_boundaries();
  print_stats("known scene", s);

  CHECK(s.draws == 15);
  CHECK(records.size() == s.draws);
  for (size_t i = 0; i < records.size(); ++i)
    CHECK(records[i].draw == i);
  CHECK(records[0].reasons == DrawBoundaryReason::First);
  CHECK(records[1].same_state());
  CHECK(records[2].reasons == DrawBoundaryReason::Layer);
  CHECK(has_reason(records[3].reasons, DrawBoundaryReason::Texture));
  CHECK(has_reason(records[3].reasons, DrawBoundaryReason::Primitive));
  CHECK(records[4].same_state());
  // The atlas did its job and the clip separated them anyway, which is the
  // whole finding in one record.
  CHECK(records[5].reasons == DrawBoundaryReason::Scissor);
  CHECK(records[5].texture == records[4].texture);
  CHECK(records[6].reasons == DrawBoundaryReason::Texture);
  CHECK(has_reason(records[7].reasons, DrawBoundaryReason::Texture));
  CHECK(has_reason(records[7].reasons, DrawBoundaryReason::Scissor));
  CHECK(has_reason(records[7].reasons, DrawBoundaryReason::Shader));
  CHECK(has_reason(records[7].reasons, DrawBoundaryReason::Primitive));
  CHECK(has_reason(records[8].reasons, DrawBoundaryReason::Shader));
  CHECK(has_reason(records[8].reasons, DrawBoundaryReason::Blend));
  CHECK(has_reason(records[9].reasons, DrawBoundaryReason::Blend));
  CHECK(has_reason(records[9].reasons, DrawBoundaryReason::Transform));
  CHECK(has_reason(records[10].reasons, DrawBoundaryReason::Opaque));
  CHECK(has_reason(records[11].reasons, DrawBoundaryReason::Opaque));
  CHECK(has_reason(records[12].reasons, DrawBoundaryReason::Texture));
  CHECK(records[13].same_state());
  CHECK(records[14].reasons == DrawBoundaryReason::Scissor);
  CHECK(records[14].entity_id == 15);
  CHECK(records[14].layer == 1);

  const auto &b = s.boundaries;
  CHECK(b.same_state == 3);
  CHECK(b.boundaries(s.draws) == 12);
  CHECK(b.first == 1);
  CHECK(b.texture == 4);
  CHECK(b.scissor == 3);
  CHECK(b.shader == 2);
  CHECK(b.blend == 2);
  CHECK(b.layer == 1);
  CHECK(b.transform == 2);
  CHECK(b.opaque == 2);
  CHECK(b.same_texture_as_previous == 4);
  CHECK(b.distinct_textures == 3);
  CHECK(b.longest_same_state_run == 2);

  const auto snap = collector.snapshot();
  CHECK(counter_value(snap, "render.boundary.same_state") == 3);
  CHECK(counter_value(snap, "render.boundary.scissor") == 3);
  CHECK(counter_value(snap, "render.boundary.texture") == 4);
  CHECK(counter_value(snap, "render.boundary.same_texture") == 4);
  CHECK(counter_value(snap, "render.boundary.distinct_textures") == 3);
  collector.stop();
  collector.reset();

  CHECK(BatchedRenderer::last_stats().draws == s.draws);
  CHECK(BatchedRenderer::last_draw_boundaries().size() == records.size());
}

TEST(state_the_renderer_coalesced_away_is_not_a_boundary) {
  Arena arena(Arena::DEFAULT_CAPACITY);
  RenderCommandBuffer buffer(arena);
  BatchedRenderer renderer;
  FontManager fonts = fonts_with_default();
  const Color c{255, 255, 255, 255};
  graphics::ShaderType shader{};
  shader.id = 7;
  // Every one of these pairs is already coalesced by the renderer, and the
  // unmatched ends submit nothing. An analysis of the command buffer would
  // charge a boundary for each; the frame didn't pay one.
  buffer.add_scissor_end(0);
  buffer.add_blend_end(0);
  buffer.add_shader_end(0);
  buffer.add_scissor_start(0, 0, 100, 100, 0);
  buffer.add_shader_start(&shader, 0);
  buffer.add_blend_start(blend::Mode::Additive, 0);
  buffer.add_rectangle({0, 0, 10, 10}, c, 0, 1);
  buffer.add_scissor_start(0, 0, 100, 100, 0); // duplicate
  buffer.add_shader_start(&shader, 0);          // redundant
  buffer.add_blend_start(blend::Mode::Additive, 0);
  buffer.add_rectangle({10, 0, 10, 10}, c, 0, 2);
  buffer.add_blend_end(0);
  buffer.add_blend_start(blend::Mode::Additive, 0); // adjacent pair
  buffer.add_shader_end(0);
  buffer.add_shader_start(&shader, 0);
  buffer.add_scissor_end(0);
  buffer.add_scissor_start(0, 0, 100, 100, 0);
  buffer.add_rectangle({20, 0, 10, 10}, c, 0, 3);
  buffer.add_scissor_end(0);
  buffer.add_shader_end(0);
  buffer.add_blend_end(0);
  renderer.render(buffer, fonts);
  print_stats("coalesced state", renderer.stats());
  CHECK(renderer.stats().draws == 3);
  CHECK(renderer.stats().boundaries.same_state == 2);
  CHECK(renderer.stats().boundaries.scissor == 0);
  CHECK(renderer.stats().boundaries.shader == 0);
  CHECK(renderer.stats().boundaries.blend == 0);
  CHECK(renderer.stats().boundaries.longest_same_state_run == 3);
  CHECK(blend::current() == blend::Mode::Alpha);
}

TEST(an_atlas_only_helps_where_the_rest_of_the_state_stays_put) {
  FontManager fonts = fonts_with_default();
  const Color c{255, 255, 255, 255};
  const RectangleType rect{0, 0, 10, 10};
  const TextureType atlas{64, 64, 42};

  Arena arena(Arena::DEFAULT_CAPACITY);
  RenderCommandBuffer consecutive(arena);
  for (int i = 0; i < 20; ++i)
    consecutive.add_image(rect, rect, atlas, c, 0, i);
  BatchedRenderer first;
  first.render(consecutive, fonts);
  print_stats("20 atlas images together", first.stats());
  CHECK(first.stats().draws == 20);
  CHECK(first.stats().boundaries.same_state == 19);
  CHECK(first.stats().boundaries.distinct_textures == 1);
  CHECK(first.stats().boundaries.longest_same_state_run == 20);

  // The same twenty images in the order a screen paints cards: a fill, the
  // image, then a label scissored to its own box. One texture throughout,
  // and almost nothing a coalescer could merge without reordering.
  RenderCommandBuffer cards(arena);
  for (int i = 0; i < 20; ++i) {
    cards.add_rounded_rectangle({0, 0, 40, 40}, c, 0.2f, 6,
                                std::bitset<4>().set(), 0, i);
    cards.add_image(rect, rect, atlas, c, 0, i);
    cards.add_scissor_start(i * 40, 0, 40, 40, 0, i);
    cards.add_text(rect, "card", "", 10.f, c, TextAlignment::Left, 0, i);
    cards.add_scissor_end(0, i);
  }
  BatchedRenderer second;
  second.render(cards, fonts);
  print_stats("20 cards sharing an atlas", second.stats());
  CHECK(second.stats().draws == 60);
  CHECK(second.stats().boundaries.same_state == 0);
  CHECK(second.stats().boundaries.distinct_textures == 2);
  CHECK(second.stats().boundaries.scissor == 39);
  CHECK(second.stats().boundaries.texture == 59);
  CHECK(second.stats().boundaries.same_texture_as_previous == 0);
}

TEST(a_real_card_grid_says_why_it_submits_what_it_does) {
  ImmTestHarness h;
  const TextureType atlas{256, 256, 42};
  for (int i = 0; i < 12; ++i) {
    const float x = 20.f + static_cast<float>(i % 4) * 190.f;
    const float y = 20.f + static_cast<float>(i / 4) * 180.f;
    auto card = div(h.context(), mk(h.root(), i),
                    ComponentConfig{}
                        .with_size({pixels(170), pixels(160)})
                        .with_absolute_position(x, y)
                        .with_custom_background(Color{40, 44, 54, 255})
                        .with_corner_radius(8)
                        .with_skip_grid_snap(true));
    (void)image(h.context(), mk(card.ent(), 0),
                ComponentConfig{}
                    .with_size({pixels(64), pixels(64)})
                    .with_absolute_position(12, 12)
                    .with_transparent_bg()
                    .with_skip_grid_snap(true)
                    .with_texture(atlas));
    (void)div(h.context(), mk(card.ent(), 1),
              ComponentConfig{}
                  .with_size({pixels(146), pixels(28)})
                  .with_absolute_position(12, 90)
                  .with_transparent_bg()
                  .with_skip_grid_snap(true)
                  .with_label("Cozy Cafe")
                  .with_font(UIComponent::DEFAULT_FONT, pixels(16)));
    (void)div(h.context(), mk(card.ent(), 2),
              ComponentConfig{}
                  .with_size({pixels(146), pixels(24)})
                  .with_absolute_position(12, 122)
                  .with_transparent_bg()
                  .with_skip_grid_snap(true)
                  .with_label("12 items")
                  .with_font(UIComponent::DEFAULT_FONT, pixels(14)));
  }
  h.render_batched();
  const auto &s = BatchedRenderer::last_stats();
  const auto &records = BatchedRenderer::last_draw_boundaries();
  print_stats("12 real cards, one atlas", s);
  CHECK(s.draws > 36);
  CHECK(records.size() == s.draws);
  CHECK(s.boundaries.first == 1);
  CHECK(s.boundaries.same_state + s.boundaries.boundaries(s.draws) ==
        s.draws);
  // Labels are scissored to their own boxes and a card paints fill, image and
  // text in that order, so clips and textures are most of what separates
  // these draws. The exact numbers are printed rather than pinned: a card
  // gaining a border shouldn't fail a test about attribution.
  CHECK(s.boundaries.scissor >= 24);
  CHECK(s.boundaries.texture >= 24);
  CHECK(s.boundaries.same_state * 2 < s.draws);
  CHECK(s.boundaries.distinct_textures >= 2);
}

TEST(an_empty_render_has_no_boundaries) {
  Arena arena(Arena::DEFAULT_CAPACITY);
  RenderCommandBuffer buffer(arena);
  BatchedRenderer renderer;
  FontManager fonts = fonts_with_default();
  buffer.add_scissor_start(0, 0, 10, 10, 0);
  buffer.add_scissor_end(0);
  renderer.render(buffer, fonts);
  CHECK(renderer.stats().draws == 0);
  CHECK(renderer.draw_boundaries().empty());
  CHECK(renderer.stats().boundaries.first == 0);
  CHECK(renderer.stats().boundaries.boundaries(0) == 0);
  CHECK(BatchedRenderer::last_draw_boundaries().empty());
}

TEST(a_matrix_and_its_clip_mask_are_boundaries) {
  Arena arena(Arena::DEFAULT_CAPACITY);
  RenderCommandBuffer buffer(arena);
  BatchedRenderer renderer;
  FontManager fonts = fonts_with_default();
  const Color c{255, 255, 255, 255};
  const RectangleType rect{0, 0, 10, 10};
  buffer.add_rectangle(rect, c, 0, 1);
  buffer.add_transform_start(Transform2D::scaling(2.f, 2.f), 0, 2);
  buffer.add_rectangle(rect, c, 0, 2);
  buffer.add_rectangle(rect, c, 0, 3);
  buffer.add_transform_end(0, 2);
  const ClipMask mask{{0, 0, 5, 10}, 2.f};
  buffer.add_transform_start(Transform2D{}, 0, 4, std::span<const ClipMask>(&mask, 1));
  buffer.add_rectangle(rect, c, 0, 4);
  buffer.add_transform_end(0, 4);
  buffer.add_rectangle(rect, c, 0, 5);
  renderer.render(buffer, fonts);
  const auto &records = renderer.draw_boundaries();
  CHECK(records.size() == 5);
  if (records.size() != 5)
    return;
  CHECK(records[1].reasons == DrawBoundaryReason::Transform);
  CHECK(records[2].same_state());
  CHECK(has_reason(records[3].reasons, DrawBoundaryReason::Transform));
  CHECK(has_reason(records[3].reasons, DrawBoundaryReason::Scissor));
  CHECK(records[4].reasons == DrawBoundaryReason::Scissor);
}

int main() { return ui_test::run_registered_tests("draw boundaries"); }
