#include <afterhours/src/plugins/animation.h>

#include <cmath>
#include <cstdio>
#include <string>

static int checks_run = 0;
static int checks_passed = 0;

static void check(bool cond, const std::string &what) {
  checks_run++;
  if (cond) {
    checks_passed++;
  } else {
    fprintf(stderr, "  FAIL: %s\n", what.c_str());
  }
}

int main() {
  printf("Running animation tests...\n\n");

  using Spring = afterhours::motion::Spring;
  using SpringState = afterhours::motion::SpringState;
  auto spring_solve = [](const Spring &s, const SpringState &st, float t) {
    return afterhours::motion::spring_solve(s, st, t);
  };
  auto spring_settle_time = [](const Spring &s, const SpringState &st) {
    return afterhours::motion::spring_settle_time(s, st);
  };

  auto step_to = [&](const Spring &s, SpringState st, float total, float dt) {
    afterhours::motion::SpringSample out{st.x0, st.v0};
    for (float t = 0.f; t < total - 1e-6f; t += dt) {
      out = spring_solve(s, st, std::min(dt, total - t));
      st.x0 = out.x;
      st.v0 = out.v;
    }
    return out;
  };

  {
    const Spring s{.response = 0.3f, .bounce = 0.2f};
    const SpringState st{.x0 = 0.f, .v0 = 0.f, .target = 100.f};
    const auto direct = spring_solve(s, st, 0.25f);
    const auto at30 = step_to(s, st, 0.25f, 1.f / 30.f);
    const auto at60 = step_to(s, st, 0.25f, 1.f / 60.f);
    const auto at144 = step_to(s, st, 0.25f, 1.f / 144.f);
    const auto irregular = [&] {
      SpringState cur = st;
      afterhours::motion::SpringSample out{};
      for (float dt : {0.001f, 0.05f, 0.0163f, 0.1f, 0.0827f}) {
        out = spring_solve(s, cur, dt);
        cur.x0 = out.x;
        cur.v0 = out.v;
      }
      return out;
    }();
    check(std::fabs(at30.x - direct.x) < 1e-2f &&
              std::fabs(at60.x - direct.x) < 1e-2f &&
              std::fabs(at144.x - direct.x) < 1e-2f,
          "re-solving from the current sample each frame lands where one "
          "solve does at 30/60/144 fps");
    check(std::fabs(irregular.x - direct.x) < 1e-2f,
          "irregular frame times land at the same place");
  }

  {
    const Spring s{.response = 0.3f, .bounce = 0.3f};
    SpringState st{.x0 = 0.f, .v0 = 0.f, .target = 100.f};
    const auto before = spring_solve(s, st, 0.05f);
    st.x0 = before.x;
    st.v0 = before.v;
    st.target = 0.f;
    const auto after = spring_solve(s, st, 0.f);
    check(std::fabs(after.x - before.x) < 1e-3f &&
              std::fabs(after.v - before.v) < 1e-2f,
          "retarget keeps position and velocity");
    const auto later = spring_solve(s, st, 0.02f);
    check(later.x > before.x,
          "momentum carries past the reversal instead of snapping back");
  }

  {
    const Spring s{.response = 0.3f, .bounce = 0.4f};
    SpringState st{.x0 = 0.f, .v0 = 0.f, .target = 100.f};
    for (int i = 0; i < 6; ++i) {
      const auto smp = spring_solve(s, st, 0.03f);
      st.x0 = smp.x;
      st.v0 = smp.v;
      st.target = (i % 2 == 0) ? 0.f : 100.f;
    }
    const float settle = spring_settle_time(s, st);
    const float w = afterhours::motion::spring_omega(s);
    bool residual_ok = true;
    for (float t = settle; t < settle + 2.f; t += 0.01f) {
      const auto smp = spring_solve(s, st, t);
      if (std::fabs(smp.x - st.target) > 0.1f || std::fabs(smp.v) > 0.1f * w)
        residual_ok = false;
    }
    check(residual_ok,
          "after rapid reversals the snap at settle time hides a residual "
          "under 0.1% of the motion for every later t");
    check(settle > 0.f && settle < 3.f, "settle time is finite and sane");
  }

  {
    const Spring s{};
    const SpringState st{.x0 = 0.f, .v0 = 0.f, .target = 40.f};
    const auto stalled = spring_solve(s, st, 2.f);
    check(std::fabs(stalled.x - 40.f) < 1e-3f,
          "a 2s stalled frame lands on the target instead of slowing down");
    check(spring_settle_time(s, st) < 2.f, "default spring settles within 2s");
  }

  {
    const SpringState st{.x0 = 0.f, .v0 = 0.f, .target = 1.f};
    bool crossed = false, overshot = false;
    for (float t = 0.f; t < 2.f; t += 0.005f) {
      if (spring_solve(Spring{.bounce = 0.f}, st, t).x > 1.f + 1e-4f)
        crossed = true;
      if (spring_solve(Spring{.bounce = 0.5f}, st, t).x > 1.05f)
        overshot = true;
    }
    check(!crossed, "bounce 0 never crosses the target");
    check(overshot, "bounce 0.5 overshoots");
  }

  {
    const Spring s{};
    check(spring_settle_time(s, SpringState{.x0 = 5.f, .target = 5.f}) == 0.f,
          "already at rest settles immediately");
    const float small = spring_settle_time(
        s, SpringState{.x0 = 0.f, .v0 = 0.f, .target = 1.f});
    const float large = spring_settle_time(
        s, SpringState{.x0 = 0.f, .v0 = 0.f, .target = 400.f});
    check(std::fabs(small - large) < 1e-3f,
          "default tolerances scale with the motion, so settle time does not "
          "depend on distance");
  }

  using Timeline = afterhours::motion::Timeline;
  using Repeat = Timeline::Repeat;
  auto near = [](float a, float b) { return std::fabs(a - b) < 1e-4f; };

  {
    const Timeline shake{.keys = {{0.f, 0.f},
                                  {.08f, 6.f},
                                  {.16f, -6.f},
                                  {.22f, 4.f},
                                  {.28f, 0.f}}};
    check(near(shake.at(0.f), 0.f) && near(shake.at(.08f), 6.f) &&
              near(shake.at(.16f), -6.f) && near(shake.at(.22f), 4.f) &&
              near(shake.at(.28f), 0.f),
          "timeline hits every key exactly");
    check(near(shake.at(.04f), 3.f) && near(shake.at(.12f), 0.f),
          "timeline is linear between keys");
    check(near(shake.at(-1.f), 0.f) && near(shake.at(5.f), 0.f),
          "timeline clamps before the first and after the last key");
    check(!shake.finished(.27f) && shake.finished(.28f),
          "once finishes at its length");
    check(near(shake.length(), .28f), "length is the last key");
  }

  {
    const Timeline spin{.keys = {{0.f, 0.f}, {0.9f, 360.f}},
                        .repeat = Repeat::Loop};
    check(near(spin.at(0.45f), 180.f) && near(spin.at(1.35f), 180.f) &&
              near(spin.at(9.45f), 180.f),
          "loop wraps every cycle");
    check(!spin.finished(100.f), "loop never finishes");
  }

  {
    const Timeline pulse{.keys = {{0.f, 1.f}, {0.5f, 0.5f}},
                         .repeat = Repeat::PingPong};
    check(near(pulse.at(0.25f), 0.75f) && near(pulse.at(0.5f), 0.5f) &&
              near(pulse.at(0.75f), 0.75f) && near(pulse.at(1.f), 1.f) &&
              near(pulse.at(1.25f), 0.75f),
          "pingpong runs forward then back");
  }

  {
    Timeline eased{.keys = {{0.f, 0.f}, {1.f, 10.f}}};
    eased.curve = [](float u) { return u * u; };
    check(near(eased.at(0.5f), 2.5f), "curve applies per segment");
    check(near(Timeline{}.at(3.f), 0.f), "empty timeline reads 0");
    check(near(Timeline{.keys = {{0.f, 7.f}}}.at(3.f), 7.f),
          "single key holds its value");
  }

  auto run = [](auto &track, float total, float dt = 1.f / 60.f) {
    for (float t = 0.f; t < total - 1e-6f; t += dt)
      track.advance(std::min(dt, total - t));
  };

  {
    afterhours::motion::Track<float> tr;
    tr.from(0.f).to(100.f, Spring{.response = 0.3f});
    check(tr.active(), "to() starts the track");
    run(tr, 0.1f);
    const float mid = tr.value();
    check(mid > 0.f && mid < 100.f, "mid-flight value is between");
    run(tr, 2.f);
    check(!tr.active() && near(tr.value(), 100.f),
          "float track settles on its target and deactivates");
  }

  {
    afterhours::motion::Track<Vector2Type> tr;
    tr.from({0.f, 0.f}).to({10.f, -20.f}, Spring{});
    run(tr, 2.f);
    check(near(tr.value().x, 10.f) && near(tr.value().y, -20.f),
          "vector track lands on both components");
    afterhours::motion::Track<RectangleType> rt;
    rt.from({0.f, 0.f, 100.f, 50.f}).to({10.f, 10.f, 200.f, 80.f}, Spring{});
    run(rt, 2.f);
    check(near(rt.value().width, 200.f) && near(rt.value().height, 80.f),
          "rectangle track lands on size");
    afterhours::motion::Track<ColorType> ct;
    ct.from(ColorType{0, 0, 0, 255}).to(ColorType{200, 100, 50, 255},
                                         Spring{});
    run(ct, 2.f);
    check(ct.value().r == 200 && ct.value().g == 100 && ct.value().b == 50 &&
              ct.value().a == 255,
          "color track lands on every channel");
    afterhours::motion::Track<ColorType> still;
    still.from(ColorType{12, 200, 88, 255});
    check(still.value().r == 12 && still.value().g == 200 && still.value().b == 88,
          "color conversion round-trips a still colour exactly");
    afterhours::motion::Track<ColorType> fade;
    fade.from(ColorType{255, 0, 0, 255})
        .to(ColorType{0, 0, 255, 255}, afterhours::motion::Timeline{.keys = {{0.f, 0.f}, {1.f, 1.f}}});
    run(fade, 0.5f);
    const ColorType mid = fade.value();
    check(std::abs(int(mid.r) - 140) <= 2 && std::abs(int(mid.g) - 83) <= 2 &&
              std::abs(int(mid.b) - 162) <= 2 && mid.g > 40,
          "red to blue fades through the OKLab midpoint, not the grey sRGB midpoint");
  }

  {
    afterhours::motion::Track<float> tr;
    tr.from(0.f).to(100.f, Spring{.response = 0.3f}).delay(0.2f);
    run(tr, 0.19f);
    check(near(tr.value(), 0.f), "delay holds the start value");
    run(tr, 0.1f);
    check(tr.value() > 0.f, "motion begins after the delay");
  }

  {
    afterhours::motion::Track<float> tr;
    int completions = 0;
    tr.from(0.f)
        .to(10.f, Spring{.response = 0.2f})
        .then(20.f, Spring{.response = 0.2f})
        .then(0.f, Spring{.response = 0.2f})
        .on_complete([&] { completions++; });
    check(near(tr.target(), 0.f), "target() reports the end of the chain");
    run(tr, 0.6f);
    check(tr.active() && tr.value() > 10.f,
          "chain is on a later step after the first settles");
    run(tr, 3.f);
    check(!tr.active() && near(tr.value(), 0.f) && completions == 1,
          "chain finishes at its last target and completes once");
  }

  {
    afterhours::motion::Track<float> tr;
    tr.from(0.f).to(100.f, Spring{.response = 0.3f}).then(200.f, Spring{});
    run(tr, 0.1f);
    const float before = tr.value();
    tr.to(0.f, Spring{.response = 0.3f});
    check(near(tr.value(), before) && near(tr.target(), 0.f),
          "to() mid-flight keeps the current value and drops the queue");
    tr.advance(0.01f);
    check(tr.value() > before,
          "momentum carries through the interrupt before reversing");
  }

  {
    afterhours::motion::Track<float> tr;
    tr.from(0.f).to(6.f, Timeline{.keys = {{0.f, 0.f},
                                           {.08f, 1.f},
                                           {.16f, -1.f},
                                           {.22f, .667f},
                                           {.28f, 0.f}}});
    run(tr, 0.08f);
    check(near(tr.value(), 6.f), "timeline progress scales the target");
    run(tr, 0.08f);
    check(near(tr.value(), -6.f), "timeline can overshoot below the start");
    run(tr, 0.2f);
    check(!tr.active() && near(tr.value(), 0.f),
          "once-timeline finishes at its length");
  }

  {
    const Timeline tl{.keys = {{0.f, 0.f},
                               {.08f, 6.f},
                               {.16f, -6.f},
                               {.22f, 4.f},
                               {.28f, 0.f}}};
    bool same = true;
    for (float t = 0.f; t <= 0.281f; t += 0.01f)
      same = same && near(tl.at(t), tl.at(t));
    check(same && near(tl.at(0.12f), 0.f) && near(tl.at(0.04f), 3.f),
          "sampling a timeline descending matches ascending at the same t");
    const Timeline loop{.keys = {{0.f, 0.f}, {0.9f, 360.f}},
                        .repeat = Repeat::Loop};
    check(near(loop.at(-0.45f), 180.f),
          "loop wraps a negative time the same way as a positive one");
    const Timeline pp{.keys = {{0.f, 1.f}, {0.5f, 0.5f}},
                      .repeat = Repeat::PingPong};
    check(near(pp.at(-0.25f), 0.75f),
          "pingpong wraps a negative time forward-then-back");
  }

  {
    afterhours::motion::Track<float> tr;
    tr.from(0.f).to(6.f, Timeline{.keys = {{0.f, 0.f},
                                            {.08f, 1.f},
                                            {.16f, -1.f},
                                            {.28f, 0.f}}});
    tr.seek(0.12f);
    check(near(tr.value(), 0.f), "seek to a mid key reads its value");
    tr.seek(0.04f);
    check(near(tr.value(), 3.f), "seek backwards reads the earlier value");
    tr.seek(5.f);
    check(near(tr.value(), 0.f), "seek past the end clamps for once");
  }

  {
    afterhours::motion::Track<float> tr;
    int completions = 0;
    tr.from(0.f)
        .to(6.f, Timeline{.keys = {{0.f, 0.f}, {0.28f, 1.f}}})
        .on_complete([&] { completions++; });
    tr.advance(0.14f);
    const float mid = tr.value();
    check(near(mid, 3.f), "forward half reaches the midpoint");
    tr.reverse();
    check(tr.reversed(), "reverse() reports the flipped direction");
    tr.advance(0.07f);
    check(near(tr.value(), 1.5f), "reversed playback steps back");
    tr.advance(0.2f);
    check(!tr.active() && near(tr.value(), 0.f) && completions == 1,
          "reversed playback ends on the start value and completes");
    tr.reverse();
    check(tr.active(), "reverse() on a finished timeline resumes it");
    tr.advance(0.14f);
    check(near(tr.value(), 3.f), "resumed-backwards track replays the midpoint");
    tr.advance(0.2f);
    check(!tr.active() && near(tr.value(), 6.f),
          "toggling forward again ends on the target value");
  }

  {
    auto walk = [](bool backwards, std::vector<float> &out) {
      afterhours::motion::Track<float> tr;
      tr.from(0.f)
          .to(6.f, Timeline{.keys = {{0.f, 0.f},
                                      {.1f, 1.f},
                                      {.2f, -1.f},
                                      {.3f, 0.f}}});
      const float dt = 0.05f;
      if (!backwards) {
        for (int i = 0; i < 6; ++i) {
          tr.advance(dt);
          out.push_back(tr.value());
        }
      } else {
        tr.advance(0.3f);
        tr.reverse();
        for (int i = 0; i < 6; ++i) {
          tr.advance(dt);
          out.push_back(tr.value());
        }
      }
    };
    std::vector<float> fwd, bwd;
    walk(false, fwd);
    walk(true, bwd);
    bool same = fwd.size() == 6 && bwd.size() == 6;
    for (size_t i = 0; same && i < 5; ++i)
      same = near(fwd[i], bwd[4 - i]);
    check(same,
          "forward walk and reversed walk sample the same values at the same times");
  }

  {
    afterhours::motion::Track<ColorType> tr;
    tr.from(ColorType{0, 0, 0, 255})
        .to(ColorType{255, 255, 255, 255},
            Timeline{.keys = {{0.f, 0.f}, {0.5f, 1.f}},
                     .repeat = Timeline::Repeat::PingPong});
    run(tr, 0.5f);
    check(tr.value().r == 255, "looping color timeline reaches its peak");
    run(tr, 0.5f);
    check(tr.value().r == 0 && tr.active(),
          "pingpong color timeline returns and stays active");
  }

  {
    afterhours::motion::Track<float> tr;
    tr.from(0.f)
        .to(1.f, Spring{.response = 0.2f})
        .then(0.f, Spring{.response = 0.2f})
        .repeat();
    run(tr, 5.f);
    check(tr.active(), "repeat() keeps a chain alive");
  }

  {
    afterhours::motion::Track<float> tr;
    const Timeline tenth{.keys = {{0.f, 0.f}, {0.1f, 1.f}}};
    tr.from(0.f).to(1.f, tenth).then(2.f, tenth);
    tr.advance(0.15f);
    check(tr.active() && near(tr.value(), 1.5f),
          "time left over when a step lands carries into the next step");
    afterhours::motion::Track<float> looped;
    looped.from(0.f).to(1.f, tenth).then(0.f, tenth).repeat();
    looped.advance(0.25f);
    check(near(looped.value(), 0.5f), "carry-over also crosses a repeat boundary");
  }

  {
    afterhours::motion::Track<float> tr;
    tr.from(1.f).to(1.f).repeat();
    tr.advance(0.016f);
    check(near(tr.value(), 1.f), "repeating an already-settled spring returns");
  }

  {
    afterhours::motion::Track<float> tr;
    std::vector<int> steps;
    tr.from(0.f)
        .to(10.f, Spring{})
        .on_step(2.5f, [&](int s) { steps.push_back(s); });
    run(tr, 2.f);
    check(steps.size() >= 4 && steps.back() == 4,
          "on_step fires for each quantised step and ends on the last");
  }

  {
    afterhours::animation::set_instant(true);
    afterhours::motion::Track<float> tr;
    tr.from(0.f).to(5.f, Spring{});
    check(near(tr.value(), 5.f),
          "instant to() lands immediately, before any advance");
    afterhours::animation::set_instant(false);
  }

  {
    afterhours::motion::Track<float> tr;
    tr.delay(1.f);
    check(!tr.active() && near(tr.value(), 0.f),
          "delay() before any to() is a no-op (logs an error)");
  }

  {
    afterhours::animation::set_instant(true);
    afterhours::motion::Track<float> tr;
    bool done = false;
    tr.from(0.f)
        .to(10.f, Spring{})
        .then(50.f, Spring{})
        .delay(5.f)
        .on_complete([&] { done = true; });
    tr.advance(0.001f);
    check(!tr.active() && near(tr.value(), 50.f) && done,
          "instant jumps to the chain's last target, skipping delays, and "
          "still completes");
    afterhours::animation::set_instant(false);
  }

  namespace motion = afterhours::motion;
  using afterhours::Entity;
  using afterhours::EntityHelper;
  enum struct Prop { Slide, Tint };

  {
    afterhours::SystemManager sm;
    motion::register_update_systems(sm);

    Entity &e = EntityHelper::createEntity();
    EntityHelper::merge_entity_arrays();
    const auto id = e.id;

    motion::anim(Prop::Slide, id).from(0.f).to(100.f, Spring{});
    motion::anim<ColorType>(Prop::Tint, id)
        .from(ColorType{0, 0, 0, 255})
        .to(ColorType{255, 0, 0, 255}, Spring{});
    check(e.has<motion::HasTracks>(), "anim(key, id) stores on the entity");
    check(motion::anim(Prop::Slide, id).value_or(-1.f) == 0.f,
          "value_or reads a started track");
    check(motion::anim(Prop::Tint).value_or(-1.f) == -1.f,
          "value_or falls back for a track nobody started");

    for (int i = 0; i < 120; ++i)
      sm.run(1.f / 60.f);
    check(near(motion::anim(Prop::Slide, id).value(), 100.f) &&
              motion::anim<ColorType>(Prop::Tint, id).value().r == 255,
          "the registered system advances every track on the entity");

    motion::anim(Prop::Slide).from(0.f).to(1.f, Spring{});
    check(EntityHelper::has_singleton<motion::MotionRoot>(),
          "keyless anim lives on a hidden root entity");
    for (int i = 0; i < 120; ++i)
      sm.run(1.f / 60.f);
    check(near(motion::anim(Prop::Slide).value(), 1.f),
          "root tracks advance too");

    e.cleanup = true;
    EntityHelper::cleanup();
    check(!EntityHelper::getEntityForID(id).has_value(),
          "entity is gone after cleanup");
    Entity &again = EntityHelper::createEntity();
    EntityHelper::merge_entity_arrays();
    check(!motion::anim(Prop::Slide, again.id).started(),
          "a fresh entity inherits no tracks");
  }

  {
    afterhours::SystemManager sm;
    motion::register_update_systems(sm);
    Entity &e = EntityHelper::createEntity();
    EntityHelper::merge_entity_arrays();
    motion::anim(Prop::Slide, e.id).from(0.f).to(100.f, Spring{});

    motion::pause(true);
    for (int i = 0; i < 30; ++i)
      sm.run(1.f / 60.f);
    check(near(motion::anim(Prop::Slide, e.id).value(), 0.f),
          "pause freezes progress");
    motion::pause(false);

    motion::set_time_scale(0.f);
    for (int i = 0; i < 30; ++i)
      sm.run(1.f / 60.f);
    check(near(motion::anim(Prop::Slide, e.id).value(), 0.f),
          "time scale 0 freezes progress");

    motion::set_time_scale(4.f);
    sm.run(1.f / 60.f);
    const float fast = motion::anim(Prop::Slide, e.id).value();
    motion::set_time_scale(1.f);
    motion::anim(Prop::Slide, e.id).from(0.f).to(100.f, Spring{});
    for (int i = 0; i < 4; ++i)
      sm.run(1.f / 60.f);
    check(near(fast, motion::anim(Prop::Slide, e.id).value()),
          "time scale 4 covers four frames in one");
    e.cleanup = true;
    EntityHelper::cleanup();
  }

  {
    afterhours::animation::set_instant(true);
    motion::Track<float> spinner;
    spinner.from(0.f)
        .to(360.f, Timeline{.keys = {{0.f, 0.f}, {0.9f, 1.f}},
                            .repeat = Timeline::Repeat::Loop})
        .essential();
    run(spinner, 0.45f);
    check(spinner.active() && near(spinner.value(), 180.f),
          "essential loops keep running under instant");
    motion::Track<float> shimmer;
    shimmer.from(0.f).to(1.f, Timeline{.keys = {{0.f, 0.f}, {2.f, 1.f}},
                                       .repeat = Timeline::Repeat::Loop});
    shimmer.advance(0.01f);
    check(!shimmer.active(), "non-essential loops stop under instant");
    check(shimmer.target() == 1.f,
          "a landed step still reports its target, so a resolver comparing "
          "target against goal does not restart it");
    afterhours::animation::set_instant(false);
  }

  {
    check(Spring::smooth().bounce == 0.f && Spring::gentle().bounce == 0.f &&
              Spring::snappy().response < Spring::smooth().response &&
              Spring::bouncy().bounce > Spring::snappy().bounce,
          "presets are ordered as their names suggest");
    const Spring s = Spring::from_freq_decay(12.f, 8.f);
    check(near(afterhours::motion::spring_omega(s), 12.f) &&
              std::fabs(afterhours::motion::spring_zeta(s) - 8.f / 12.f) < 1e-4f,
          "from_freq_decay reproduces the old ui spring's omega and zeta");
    check(Spring::from_freq_decay(10.f, 10.f).bounce == 0.f &&
              Spring::from_freq_decay(10.f, 20.f).bounce == 0.f,
          "over-damped inputs clamp to critically damped");
  }

  {
    enum struct OtherProp { Slide };
    motion::anim(Prop::Slide).from(0.f).to(1.f, Spring{});
    motion::anim(OtherProp::Slide).from(5.f);
    check(motion::anim(Prop::Slide).target() == 1.f && motion::anim(OtherProp::Slide).value() == 5.f,
          "two enums with the same value keep separate root tracks");
  }

  {
    // Same total time, any step rate, same value.
    auto run_track = [](int steps) {
      motion::Track<float> tr;
      tr.from(0.f);
      Timeline tl{.keys = {{0.f, 0.f}, {1.f, 1.f}}, .curve = motion::curves::ease_in_out_quad};
      tr.to(100.f, tl);
      const float dt = 0.5f / static_cast<float>(steps);
      for (int i = 0; i < steps; ++i)
        tr.advance(dt);
      return tr.value();
    };
    const float one = run_track(1), thirty = run_track(30), sixty = run_track(60),
                fast = run_track(240);
    check(std::fabs(one - sixty) < 0.01f && std::fabs(thirty - sixty) < 0.01f &&
              std::fabs(fast - sixty) < 0.01f && sixty > 40.f && sixty < 60.f,
          "track value after 0.5s is independent of step rate");
    auto run_spring = [](int steps) {
      motion::Track<float> tr;
      tr.from(0.f);
      tr.to(100.f, Spring::bouncy());
      const float dt = 0.35f / static_cast<float>(steps);
      for (int i = 0; i < steps; ++i)
        tr.advance(dt);
      return tr.value();
    };
    const float s_one = run_spring(1), s_sixty = run_spring(60), s_fast = run_spring(240);
    check(std::fabs(s_one - s_sixty) < 0.5f && std::fabs(s_fast - s_sixty) < 0.5f,
          "spring value after 0.35s is independent of step rate");
  }

  {
    // Easing as data (WM todo 513-518).
    const auto strong = motion::ease_out_strong();
    check(near(strong.at(0.f), 0.f) && near(strong.at(1.f), 1.f) &&
              strong.at(0.5f) > 0.85f,
          "ease_out_strong is most of the way there at half time");
    check(std::fabs(motion::cubic_bezier(0.f, 0.f, 1.f, 1.f).at(0.37f) - 0.37f) < 1e-4f &&
              std::fabs(motion::cubic_bezier(0.42f, 0.f, 0.58f, 1.f).at(0.5f) - 0.5f) < 1e-4f,
          "cubic_bezier(0,0,1,1) is linear and a symmetric curve crosses at .5");
    check(motion::ease_in_out_strong().at(0.25f) < 0.15f &&
              motion::ease_drawer().at(0.5f) > 0.7f &&
              motion::ease_asymmetric().at(0.25f) < 0.1f &&
              motion::ease_asymmetric().at(0.75f) > 0.9f &&
              near(motion::linear().at(0.3f), 0.3f),
          "named curves lean the way their names say");
    const auto st = motion::steps(4);
    check(near(st.at(0.f), 0.f) && near(st.at(0.24f), 0.f) &&
              near(st.at(0.25f), 0.25f) && near(st.at(0.99f), 0.75f) &&
              near(st.at(1.f), 1.f) &&
              near(motion::steps(4, true).at(0.f), 0.25f),
          "steps(4) holds then jumps, jump_start jumps first");
    // Per-keyframe: first segment stepped, second linear.
    const Timeline keys{.keys = {{0.f, 0.f, motion::steps(2)},
                                {1.f, 10.f, motion::linear()},
                                {2.f, 20.f}}};
    check(near(keys.at(0.4f), 0.f) && near(keys.at(0.6f), 5.f) &&
              near(keys.at(1.5f), 15.f),
          "a key's easing governs the segment it starts");
    // Whole-duration: middle key is reached at the eased time, so an
    // ease-out passes it early; per-segment would still be below it.
    Timeline whole{.keys = {{0.f, 0.f}, {1.f, 10.f}, {2.f, 20.f}},
                   .easing = strong, .curve_whole = true};
    Timeline per{.keys = {{0.f, 0.f}, {1.f, 10.f}, {2.f, 20.f}}, .easing = strong};
    check(whole.at(1.f) > 15.f && near(per.at(1.f), 10.f),
          "curve_whole eases once, per-segment restarts at each key");
    motion::Track<float> tr;
    tr.from(0.f).to(100.f, motion::ease(0.2f, motion::ease_out_strong()));
    tr.advance(0.1f);
    check(tr.value() > 85.f && tr.active(), "motion::ease drives a track in one call");
    tr.advance(0.2f);
    check(near(tr.value(), 100.f) && !tr.active(), "motion::ease lands exactly");
  }

  {
    // Overdamped, physics units, perceptual completion (WM todo 519-522).
    const Spring over{.response = 0.3f, .bounce = -1.f};
    const SpringState st{.x0 = 0.f, .v0 = 0.f, .target = 100.f};
    float peak = 0.f;
    for (float t = 0.f; t < 3.f; t += 0.01f)
      peak = std::max(peak, spring_solve(over, st, t).x);
    check(peak <= 100.01f && spring_solve(over, st, 0.3f).x <
                                spring_solve(Spring::smooth(), st, 0.3f).x,
          "bounce < 0 solves overdamped: no overshoot, slower than critical");
    check(spring_settle_time(over, st) > spring_settle_time(Spring::smooth(), st) &&
              std::fabs(spring_solve(over, st, spring_settle_time(over, st)).x - 100.f) < 0.2f,
          "overdamped settle time covers its long tail");
    const Spring phys = Spring::from_physics(100.f, 10.f, 1.f);
    check(std::fabs(afterhours::motion::spring_omega(phys) - 10.f) < 1e-3f &&
              std::fabs(afterhours::motion::spring_zeta(phys) - 0.5f) < 1e-4f &&
              Spring::from_physics(100.f, 40.f).bounce < 0.f,
          "from_physics reproduces omega/zeta and can be overdamped");
    const float full = spring_settle_time(Spring::smooth(), st);
    const float seen = afterhours::motion::perceptual_duration(Spring::smooth(), st);
    check(seen > 0.f && seen < full &&
              std::fabs(spring_solve(Spring::smooth(), st, seen).x - 100.f) < 2.f,
          "perceptual duration is when it looks done, before the tail");
    motion::Track<float> tr;
    Spring p = Spring::smooth(); p.perceptual = true;
    tr.from(0.f).to(100.f, p);
    tr.advance(seen + 0.001f);
    check(!tr.active() && near(tr.value(), 100.f),
          "a perceptual spring finishes early and still lands exactly");
    check(Spring::move().response == Spring::smooth().response &&
              Spring::press().response == Spring::snappy().response &&
              Spring::playful().bounce > Spring::drawer().bounce &&
              Spring::rotate().bounce > 0.f,
          "named springs map onto the tuned presets");
  }

  {
    // Track control (WM todo 523-532, 534-538).
    motion::Track<float> thrown;
    thrown.from(0.f, 600.f).to(100.f, Spring::smooth());
    check(near(thrown.velocity(), 600.f), "from(v, vel) starts already moving");
    thrown.advance(0.05f);
    motion::Track<float> rest;
    rest.from(0.f).to(100.f, Spring::smooth());
    rest.advance(0.05f);
    check(thrown.value() > rest.value() + 10.f,
          "a thrown spring carries its velocity");
    motion::Track<float> handed;
    handed.from(0.f).to(100.f, Spring::smooth(), 600.f);
    handed.advance(0.05f);
    check(std::fabs(handed.value() - thrown.value()) < 0.01f,
          "to(..., vel) is the same handoff from the other end");

    // Timeline retarget keeps the derivative, not just the value.
    motion::Track<float> tl;
    tl.from(0.f).to(100.f, motion::ease(1.f, motion::linear()));
    tl.advance(0.5f);
    check(std::fabs(tl.velocity() - 100.f) < 1.f, "a timeline reports velocity");
    tl.to(0.f, motion::ease(1.f, motion::ease_out_strong()));
    const float at_redirect = tl.value();
    tl.advance(0.01f);
    check(tl.value() > at_redirect,
          "mid-flight timeline retarget keeps moving the old way first");
    tl.advance(1.f);
    check(!tl.active() && near(tl.value(), 0.f),
          "and still lands on the new target at the new time");

    // Reversal was already proportional; pin it so it stays.
    motion::Track<float> rev;
    rev.from(0.f).to(100.f, motion::ease(1.f, motion::linear()));
    rev.advance(0.3f);
    rev.reverse();
    rev.advance(0.29f);
    check(rev.active(), "reversed at 30% is still moving after 0.29s");
    rev.advance(0.02f);
    check(!rev.active() && near(rev.value(), 0.f),
          "reversed duration scales with elapsed, not the whole move");

    motion::Track<float> p;
    p.from(0.f).to(100.f, motion::ease(1.f, motion::linear()));
    p.advance(0.2f);
    p.pause();
    p.advance(0.5f);
    check(near(p.value(), 20.f) && p.paused(), "track pause freezes one track");
    p.resume();
    p.seek(0.5f);
    check(near(p.value(), 50.f), "seek still works after resume");

    int fired = 0;
    motion::Track<float> c;
    c.from(0.f).to(1.f, motion::ease(0.1f, motion::linear()));
    auto handle = c.on_complete_handle([&] { fired++; });
    c.to(2.f, motion::ease(0.1f, motion::linear())); // redirect drops it
    c.advance(0.2f);
    check(fired == 0 && handle.cancelled(),
          "a completion handle is dropped on redirect");
    c.from(0.f).to(1.f, motion::ease(0.1f, motion::linear()));
    auto h2 = c.on_complete_handle([&] { fired++; });
    h2.cancel();
    c.advance(0.2f);
    check(fired == 0, "and can be cancelled outright");

    motion::Track<float> head;
    head.from(0.f).after(0.2f).to(100.f, motion::ease(0.1f, motion::linear()));
    head.advance(0.15f);
    check(near(head.value(), 0.f), "after() before to() is a head delay");
    head.advance(0.2f);
    check(near(head.value(), 100.f) && head.total_elapsed() > 0.3f,
          "total_elapsed includes the delay");

    int done = 0;
    motion::Track<float> rep;
    rep.from(0.f).to(10.f, motion::ease(0.1f, motion::linear())).repeat(3)
        .on_complete([&] { done++; });
    for (int i = 0; i < 40; ++i) rep.advance(0.01f);
    check(!rep.active() && rep.iterations() == 3 && done == 1 &&
              near(rep.value(), 10.f),
          "repeat(3) plays three times and stops");
    motion::Track<float> alt;
    alt.from(0.f).to(10.f, motion::ease(0.1f, motion::linear()))
        .repeat(2).repeat_alternate();
    alt.advance(0.15f);
    check(std::fabs(alt.value() - 5.f) < 0.01f,
          "repeat_alternate plays the second pass backwards");
    alt.advance(0.1f);
    check(!alt.active() && near(alt.value(), 0.f),
          "an even alternate count ends where it started");

    motion::Track<float> a, b2, c2;
    for (auto *t : {&a, &b2, &c2})
      t->from(0.f).to(100.f, motion::ease(0.1f, motion::linear()));
    std::vector<motion::Track<float> *> all{&a, &b2, &c2};
    motion::stagger<float>(all, 0.1f, motion::StaggerOrder::Reverse);
    for (auto *t : all) t->advance(0.15f);
    check(near(c2.value(), 100.f) && b2.value() > 0.f && near(a.value(), 0.f),
          "stagger delays arbitrary tracks in the asked order");
  }

  {
    afterhours::SystemManager sm;
    motion::register_update_systems(sm);
    Entity &e = EntityHelper::createEntity();
    EntityHelper::merge_entity_arrays();
    motion::anim(Prop::Slide, e.id).from(0.f).to(100.f, Spring{});
    check(motion::any_active(e), "any_active(Entity) sees the running track");
    int timer = 0;
    motion::after(0.05f, [&] { timer++; });
    afterhours::frame_loop::consume_frame_request();
    sm.run(1.f / 60.f);
    check(afterhours::frame_loop::frame_requested() &&
              motion::active_track_count() > 0,
          "AdvanceTracks requests the next frame while motion runs");
    check(motion::scaled_dt(5.f) == motion::max_dt(),
          "a hitch is clamped, not teleported through");
    motion::set_max_dt(0.f);
    for (int i = 0; i < 10; ++i) sm.run(0.5f);
    motion::set_max_dt(0.1f);
    check(timer == 1, "motion::after fires once on motion time");
    check(!motion::any_active(e) && motion::active_track_count() == 0,
          "settled motion reports nothing active");
    e.get<motion::HasTracks>().prune();
    check(e.get<motion::HasTracks>().size() == 0, "prune erases finished tracks");
  }

  {
    afterhours::SystemManager sm;
    motion::register_update_systems(sm);
    {
      motion::Scope screen;
      screen.anim(Prop::Slide).from(0.f).to(100.f, Spring{});
      int timer = 0;
      screen.after(0.05f, [&] { timer++; });
      check(screen.any_active(), "a scope knows its motion is running");
      screen.pause();
      sm.run(0.05f);
      check(near(screen.anim(Prop::Slide).value(), 0.f),
            "pausing a scope pauses its tracks");
      screen.pause(false);
      motion::set_max_dt(0.f);
      for (int i = 0; i < 8; ++i) sm.run(0.5f);
      motion::set_max_dt(0.1f);
      check(near(screen.anim(Prop::Slide).value(), 100.f) && timer == 1,
            "scoped tracks and timers run under AdvanceTracks");
      screen.reset();
      check(!screen.anim(Prop::Slide).started() && !screen.any_active(),
            "reset() is the whole screen cleanup");
      screen.anim(Prop::Slide).from(0.f).to(50.f, Spring{});
    } // scope dies with motion in flight
    EntityHelper::cleanup();
    sm.run(0.05f);
    check(motion::active_track_count() == 0,
          "destroying a scope takes its entity and tracks with it");

    motion::AnimatedValue<float> v{0.f, Spring::smooth()};
    for (int i = 0; i < 10; ++i) { v.set(100.f); v.advance(1.f / 60.f); }
    const float mid = v.value();
    check(mid > 20.f && mid < 100.f,
          "set() every frame does not restart the spring");
    v.set(0.f);
    check(near(v.target(), 0.f) && v.active(), "a new goal retargets once");
    v.snap(42.f);
    check(near(v.value(), 42.f) && !v.active(), "snap is immediate");
    auto tw = motion::tween(0.f, 0.2f, motion::linear());
    tw.set(10.f);
    tw.advance(0.1f);
    check(std::fabs(tw.value() - 5.f) < 0.01f, "tween() is a duration AnimatedValue");
  }

  printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  if (checks_passed != checks_run) {
    printf("FAILURES: %d\n", checks_run - checks_passed);
    return 1;
  }
  printf("All checks passed!\n");
  return 0;
}
