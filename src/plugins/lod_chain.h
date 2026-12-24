#pragma once

// Levels near to far (model, low model, cards, nothing); thresholds[i] is
// the boundary out of level i. The batcher borrows models, bakes and chains.
// Cards line measured with hoc_compare: tree 1 bad interior px at 16 radii,
// thin arch needs 25; lod_cards_distance defaults to 16.

#ifdef AFTER_HOURS_USE_RAYLIB

#include <cmath>
#include <cstdint>
#include <map>
#include <utility>
#include <vector>

#include "house_of_cards.h"
#include "lod.h"

namespace afterhours {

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

inline float lod_cards_distance(const house_of_cards::Cards &cards,
                                float radii = 16.f) {
  return cards.meta.radius * radii;
}

struct LodChainBatcher {
  struct Stats {
    size_t models = 0;       // model copies drawn, swaps counted twice
    size_t cards = 0;        // card copies drawn, swaps counted twice
    size_t nothing = 0;      // settled copies at a Nothing level
    size_t transitioning = 0;
  };

  void add(const LodChain &chain, LodState &state, Vector3Type camera_pos,
           Vector3Type pos, float dt, const MatrixType &transform,
           bool reduced_motion = false,
           Color tint = {255, 255, 255, 255}) {
    add(chain, state, vector3_distance(pos, camera_pos), dt, transform,
        reduced_motion, tint);
  }

  void add(const LodChain &chain, LodState &state, float distance, float dt,
           const MatrixType &transform, bool reduced_motion = false,
           Color tint = {255, 255, 255, 255}) {
    if (!chain.valid()) {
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
    // Quantised to the tint byte, or a dither cell can go to both halves.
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

  void flush(ShaderType instancing_shader, ShaderType card_shader,
             const Camera3D &camera) {
    raylib::rlDrawRenderBatchActive();
    (void)set_lod_dither(instancing_shader, LodDither::Off);
    models_[0].flush(instancing_shader);
    draw_cards(cards_[0], card_shader, camera, LodDither::Off);

    bool dithered_models =
        models_[1].copies() > 0 || models_[2].copies() > 0;
    if (dithered_models &&
        !set_lod_dither(instancing_shader, LodDither::In)) {
      log_error("LodChainBatcher: the instancing shader has no lodDither "
                "uniform, so dithered model swaps cannot be split; drawing "
                "both halves whole. Use load_instancing_shader, or include "
                "the dither snippet in your own");
    }
    models_[1].flush(instancing_shader);
    (void)set_lod_dither(instancing_shader, LodDither::Out);
    models_[2].flush(instancing_shader);
    (void)set_lod_dither(instancing_shader, LodDither::Off);
    draw_cards(cards_[1], card_shader, camera, LodDither::In);
    draw_cards(cards_[2], card_shader, camera, LodDither::Out);

    if (models_[3].copies() > 0 || !cards_[3].empty()) {
      raylib::rlDisableDepthMask();
      models_[3].flush(instancing_shader);
      draw_cards(cards_[3], card_shader, camera, LodDither::Off);
      raylib::rlEnableDepthMask();
    }
    stats_ = {};
  }

  void clear() {
    for (auto &m : models_) m.clear();
    for (auto &c : cards_) c.clear();
    stats_ = {};
  }

  [[nodiscard]] const Stats &stats() const { return stats_; }

private:
  enum struct Pass { Opaque, DitherIn, DitherOut, Fade };
  using CardGroups =
      std::map<std::pair<house_of_cards::Cards *, float>,
               std::vector<MatrixType>>;

  InstanceBatcher models_[4]; // by Pass
  CardGroups cards_[4];
  Stats stats_;
  bool warned_invalid = false;

  void queue(const LodLevel &level, const MatrixType &transform, Color tint,
             Pass pass, float alpha) {
    if (level.kind == LodLevel::Kind::Nothing ||
        (alpha <= 0.f && pass != Pass::DitherOut)) {
      if (pass == Pass::Opaque) stats_.nothing++;
      return;
    }
    if (alpha > 1.f) alpha = 1.f;
    if (level.kind == LodLevel::Kind::Model) {
      stats_.models++;
      Color shaded = tint;
      bool dither = pass == Pass::DitherIn || pass == Pass::DitherOut;
      shaded.a = static_cast<unsigned char>(std::round(
          (dither ? 255.f : static_cast<float>(tint.a)) * alpha));
      models_[static_cast<size_t>(pass)].add(*level.model_ptr, transform, level.key, shaded);
      return;
    }
    stats_.cards++;
    cards_[static_cast<size_t>(pass)][{level.cards_ptr, alpha}].push_back(transform);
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
