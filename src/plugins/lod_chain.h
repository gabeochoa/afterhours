#pragma once

// LOD chains: the levels a game author defines, and the batcher that draws
// every copy at its own level.
//
//   LodChain tree{
//       {LodLevel::model(full), LodLevel::model(low),
//        LodLevel::cards(cards), LodLevel::nothing()},
//       {{25.f, 0.15f, LodSwap::Dither},
//        {lod_cards_distance(cards), 0.2f, LodSwap::Dither},
//        {220.f, 0.05f, LodSwap::CrossFade}}};
//
//   LodChainBatcher lods;              // once, beside the shaders
//   for (auto &copy : trees)           // each copy keeps a LodState
//     lods.add(tree, copy.lod, camera.position, copy.pos, dt, copy.matrix);
//   lods.flush(instancing_shader, card_shader, camera);
//
// Levels run near to far and thresholds[i] is the boundary out of level i,
// with its own margin and swap rule (lod.h). A level is a model, house_of_cards
// cards, or nothing, so "real model near, low model in the middle, cards far,
// gone past the fog" is one value rather than a switch statement every game
// rewrites. Copies of one model batch into one instanced draw through
// InstanceBatcher, copies of one bake into one card draw, and copies in the
// middle of a swap draw both of their representations the way the threshold
// asked for.
//
// The batcher borrows everything: models, bakes and chains have to outlive
// the flush, and it owns no shader. raylib only, like models and cards.
//
// Picking the cards boundary. hoc_compare on the example models (12 angles,
// 256px, 45 degree fovy) puts the useful line where the interior bad pixels
// reach about one per frame, because past there what differs is a one-pixel
// edge shift:
//
//   tree-large (r 1.16)   3 radii 149 bad_inner, 10 radii 8, 16 radii 1
//   arch_gate  (r 3.08)   3 radii 773,          10 radii 34, 16 radii 8,
//                         25 radii 1
//
// A bushy model is safe in cards at 16 bounding radii; a thin one seen
// edge-on, like the arch, wants 25. lod_cards_distance takes the bake's own
// radius, so the boundary follows the model's size instead of being a number
// someone typed per asset. Compare your own bake before trusting either.

#ifdef AFTER_HOURS_USE_RAYLIB

#include <cmath>
#include <cstdint>
#include <map>
#include <utility>
#include <vector>

#include "house_of_cards.h"
#include "lod.h"

namespace afterhours {

// One representation. `key` on a model splits its copies into instance
// groups, as InstanceBatcher::add's does.
struct LodLevel {
  enum struct Kind { Nothing, Model, Cards };

  Kind kind = Kind::Nothing;
  const ModelType *model_ptr = nullptr;
  house_of_cards::Cards *cards_ptr = nullptr;
  std::uint32_t key = 0;

  static LodLevel nothing() { return {}; }
  static LodLevel model(const ModelType &model, std::uint32_t key = 0) {
    return {Kind::Model, &model, nullptr, key};
  }
  static LodLevel cards(house_of_cards::Cards &cards) {
    return {Kind::Cards, nullptr, &cards, 0};
  }
};

struct LodChain {
  std::vector<LodLevel> levels;
  std::vector<LodThreshold> thresholds; // one fewer than levels

  // Thresholds have to climb, and a margin of 1 or more would put the way
  // back at distance zero, so a copy that went out could never return.
  [[nodiscard]] bool valid() const {
    if (levels.empty() || thresholds.size() + 1 != levels.size()) return false;
    float previous = 0.f;
    for (const LodThreshold &t : thresholds) {
      if (!(t.distance > previous) || t.margin < 0.f || t.margin >= 1.f)
        return false;
      previous = t.distance;
    }
    return true;
  }
};

// Where cards take over from a model of this bake's size. 16 radii is the
// measured line for a bushy model; pass 25 for thin architecture (see the
// hoc_compare numbers at the top of this header).
inline float lod_cards_distance(const house_of_cards::Cards &cards,
                                float radii = 16.f) {
  return cards.meta.radius * radii;
}

// Collects copies at their levels, then draws each representation once.
// add() while walking the entities, flush() inside BeginMode3D.
//
// Draw order is opaque models, opaque cards, dithered swaps (still opaque,
// still writing depth), and cross-fades last with depth writes off. A
// cross-fading copy therefore shows its back faces through its front for the
// quarter second it lasts; lod.h says why that is the trade, and Dither is
// the swap that does not make it.
struct LodChainBatcher {
  struct Stats {
    size_t models = 0;       // model copies drawn, swaps counted twice
    size_t cards = 0;        // card copies drawn, swaps counted twice
    size_t nothing = 0;      // settled copies at a Nothing level
    size_t transitioning = 0;
  };

  // Distance is measured to `pos`, the copy's own position. Copies that are
  // scaled up want their chain built for that scale: the thresholds are the
  // author's numbers, not the batcher's guess.
  void add(const LodChain &chain, LodState &state, Vector3Type camera_pos,
           Vector3Type pos, float dt, const MatrixType &transform,
           bool reduced_motion = false,
           Color tint = {255, 255, 255, 255}) {
    float dx = pos.x - camera_pos.x, dy = pos.y - camera_pos.y,
          dz = pos.z - camera_pos.z;
    add(chain, state, std::sqrt(dx * dx + dy * dy + dz * dz), dt, transform,
        reduced_motion, tint);
  }

  // The distance form, for a loop that already measured it (fog, culling).
  void add(const LodChain &chain, LodState &state, float distance, float dt,
           const MatrixType &transform, bool reduced_motion = false,
           Color tint = {255, 255, 255, 255}) {
    if (!chain.valid()) {
      // Once per batcher rather than once per copy per frame.
      if (!warned_invalid) {
        log_error("LodChainBatcher: a chain is not valid ({} levels, {} "
                  "thresholds; thresholds must climb and margins stay under "
                  "1), drawing nothing for its copies",
                  chain.levels.size(), chain.thresholds.size());
        warned_invalid = true;
      }
      return;
    }
    LodBlend blend = state.update(distance, chain.thresholds, dt, reduced_motion);
    if (!blend.transitioning()) {
      queue(chain.levels[static_cast<size_t>(blend.level)], transform, tint,
            Pass::Opaque, 1.f);
      return;
    }
    stats_.transitioning++;
    // The tint's alpha is a byte, so the cards half gets the same quantised t
    // the model half does. Left exact, a t within a byte of a pattern value
    // would give one cell to both halves or to neither.
    float t = std::round(blend.t * 255.f) / 255.f;
    const LodLevel &in = chain.levels[static_cast<size_t>(blend.level)];
    const LodLevel &out = chain.levels[static_cast<size_t>(blend.from)];
    if (blend.swap == LodSwap::Dither) {
      queue(in, transform, tint, Pass::DitherIn, t);
      queue(out, transform, tint, Pass::DitherOut, t);
    } else {
      queue(in, transform, tint, Pass::Fade, t);
      queue(out, transform, tint, Pass::Fade, 1.f - t);
    }
  }

  // `instancing_shader` must read instanceTransform and instanceTint, as
  // load_instancing_shader's does, and dithered swaps need its lodDither
  // uniform. `card_shader` comes from house_of_cards::load_shader. Set any
  // lighting uniforms before calling, as you would for the batcher.
  void flush(ShaderType instancing_shader, ShaderType card_shader,
             const Camera3D &camera) {
    // Batched geometry the game drew first (a ground plane, say) may still be
    // sitting in raylib's render batch. Left there, it flushes at EndMode3D
    // and paints over a cross-fade that wrote no depth.
    raylib::rlDrawRenderBatchActive();
    (void)set_lod_dither(instancing_shader, LodDither::Off);
    opaque_models.flush(instancing_shader);
    draw_cards(opaque_cards, card_shader, camera, LodDither::Off);

    bool dithered_models =
        dither_in_models.copies() > 0 || dither_out_models.copies() > 0;
    if (dithered_models &&
        !set_lod_dither(instancing_shader, LodDither::In)) {
      log_error("LodChainBatcher: the instancing shader has no lodDither "
                "uniform, so dithered model swaps cannot be split; drawing "
                "both halves whole. Use load_instancing_shader, or include "
                "the dither snippet in your own");
    }
    dither_in_models.flush(instancing_shader);
    (void)set_lod_dither(instancing_shader, LodDither::Out);
    dither_out_models.flush(instancing_shader);
    (void)set_lod_dither(instancing_shader, LodDither::Off);
    draw_cards(dither_in_cards, card_shader, camera, LodDither::In);
    draw_cards(dither_out_cards, card_shader, camera, LodDither::Out);

    if (fade_models.copies() > 0 || !fade_cards.empty()) {
      raylib::rlDisableDepthMask();
      fade_models.flush(instancing_shader);
      draw_cards(fade_cards, card_shader, camera, LodDither::Off);
      raylib::rlEnableDepthMask();
    }
    stats_ = {};
  }

  void clear() {
    opaque_models.clear();
    dither_in_models.clear();
    dither_out_models.clear();
    fade_models.clear();
    opaque_cards.clear();
    dither_in_cards.clear();
    dither_out_cards.clear();
    fade_cards.clear();
    stats_ = {};
  }

  // What the next flush will draw. Nothing is queued for a Nothing level, so
  // this is also how a test (or a debug overlay) sees where copies went.
  [[nodiscard]] const Stats &stats() const { return stats_; }

private:
  enum struct Pass { Opaque, DitherIn, DitherOut, Fade };
  // Cards group by bake and by the alpha they share. Copies that started a
  // swap in the same frame share a t, so this stays a handful of draws even
  // when a whole forest crosses at once.
  using CardGroups =
      std::map<std::pair<house_of_cards::Cards *, float>,
               std::vector<MatrixType>>;

  InstanceBatcher opaque_models, dither_in_models, dither_out_models,
      fade_models;
  CardGroups opaque_cards, dither_in_cards, dither_out_cards, fade_cards;
  Stats stats_;
  bool warned_invalid = false;

  void queue(const LodLevel &level, const MatrixType &transform, Color tint,
             Pass pass, float alpha) {
    // A dithered outgoing half at t=0 still owns every pixel, so it is the
    // one pass a zero does not cancel.
    if (level.kind == LodLevel::Kind::Nothing ||
        (alpha <= 0.f && pass != Pass::DitherOut)) {
      if (pass == Pass::Opaque) stats_.nothing++;
      return;
    }
    if (alpha > 1.f) alpha = 1.f;
    if (level.kind == LodLevel::Kind::Model) {
      stats_.models++;
      Color shaded = tint;
      // A dithered half reads the tint's alpha as t itself; folding a
      // translucent tint in would shrink both halves' share and leave holes.
      bool dither = pass == Pass::DitherIn || pass == Pass::DitherOut;
      shaded.a = static_cast<unsigned char>(std::round(
          (dither ? 255.f : static_cast<float>(tint.a)) * alpha));
      InstanceBatcher &batcher = pass == Pass::Opaque      ? opaque_models
                                 : pass == Pass::DitherIn  ? dither_in_models
                                 : pass == Pass::DitherOut ? dither_out_models
                                                           : fade_models;
      batcher.add(*level.model_ptr, transform, level.key, shaded);
      return;
    }
    stats_.cards++;
    CardGroups &groups = pass == Pass::Opaque      ? opaque_cards
                         : pass == Pass::DitherIn  ? dither_in_cards
                         : pass == Pass::DitherOut ? dither_out_cards
                                                   : fade_cards;
    groups[{level.cards_ptr, alpha}].push_back(transform);
  }

  static void draw_cards(CardGroups &groups, ShaderType shader,
                         const Camera3D &camera, LodDither dither) {
    for (auto &[key, transforms] : groups) {
      house_of_cards::DrawOptions options;
      options.alpha = key.second;
      options.dither = dither;
      house_of_cards::draw_instanced(*key.first, shader, transforms.data(),
                                     static_cast<int>(transforms.size()),
                                     camera, options);
    }
    groups.clear();
  }
};

} // namespace afterhours

#endif // AFTER_HOURS_USE_RAYLIB
