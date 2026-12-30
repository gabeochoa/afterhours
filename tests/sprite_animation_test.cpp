#define AFTER_HOURS_USE_NONE
#include <afterhours/src/plugins/texture_manager.h>

#include <cmath>
#include <cstdio>
#include <string>

using namespace afterhours;

static int checks_run = 0;
static int checks_passed = 0;
static void check(bool cond, const std::string &what) {
  checks_run++;
  if (cond) checks_passed++;
  else fprintf(stderr, "  FAIL: %s\n", what.c_str());
}

static int frames_in_one_second(float fps) {
  Entity &e = EntityHelper::createEntity();
  EntityHelper::merge_entity_arrays();
  texture_manager::HasAnimation::Params params;
  params.total_frames = 100000;
  params.frame_dur = 1.f / 24.f;
  auto &anim = e.addComponent<texture_manager::HasAnimation>(params);
  texture_manager::AnimationUpdateCurrentFrame sys;
  const int steps = static_cast<int>(fps);
  for (int i = 0; i < steps; ++i) sys.for_each_with(e, anim, 1.f / fps);
  const int frames = anim.cur_frame();
  e.cleanup = true;
  EntityHelper::cleanup();
  return frames;
}

int main() {
  printf("Running sprite animation tests...\n\n");
  for (float fps : {60.f, 120.f, 200.f}) {
    const int frames = frames_in_one_second(fps);
    char buf[128];
    snprintf(buf, sizeof(buf), "24fps sprite advances ~24 frames in 1s at %d fps (got %d)",
             static_cast<int>(fps), frames);
    check(std::abs(frames - 24) <= 1, buf);
  }
  {
    Entity &e = EntityHelper::createEntity();
    EntityHelper::merge_entity_arrays();
    texture_manager::HasAnimation::Params params;
    params.total_frames = 100000;
    params.frame_dur = 1.f / 24.f;
    auto &anim = e.addComponent<texture_manager::HasAnimation>(params);
    texture_manager::AnimationUpdateCurrentFrame sys;
    motion::pause(true);
    for (int i = 0; i < 60; ++i) sys.for_each_with(e, anim, 1.f / 60.f);
    motion::pause(false);
    check(anim.cur_frame() == 0, "paused clock freezes sprite animation");
    e.cleanup = true;
    EntityHelper::cleanup();
  }
  {
    // total_frames counts the frames shown: a 3-frame loop never shows a
    // fourth cell, and it comes back to the start cell every loop.
    Entity &e = EntityHelper::createEntity();
    EntityHelper::merge_entity_arrays();
    texture_manager::HasAnimation::Params params;
    params.total_frames = 3;
    params.frame_dur = 1.f;
    params.start_position = {2.f, 1.f};
    auto &anim = e.addComponent<texture_manager::HasAnimation>(params);
    texture_manager::AnimationUpdateCurrentFrame sys;
    sys.for_each_with(e, anim, 1.f);
    sys.for_each_with(e, anim, 1.f);
    check(anim.cur_frame() == 2 && anim.cur_frame_position.x == 4.f,
          "third frame of three");
    sys.for_each_with(e, anim, 1.f);
    check(anim.cur_frame() == 0 && anim.cur_frame_position.x == 2.f &&
              anim.cur_frame_position.y == 1.f,
          "loop wraps to the start frame, no extra cell");
    sys.for_each_with(e, anim, 1.f);
    check(anim.cur_frame() == 1, "second loop advances from the start");
    e.cleanup = true;
    EntityHelper::cleanup();
  }
  {
    Entity &e = EntityHelper::createEntity();
    EntityHelper::merge_entity_arrays();
    texture_manager::HasAnimation::Params params;
    params.total_frames = 2;
    params.frame_dur = 1.f;
    params.once = true;
    auto &anim = e.addComponent<texture_manager::HasAnimation>(params);
    texture_manager::AnimationUpdateCurrentFrame sys;
    sys.for_each_with(e, anim, 1.f);
    check(!e.cleanup && anim.cur_frame() == 1, "once shows its last frame");
    sys.for_each_with(e, anim, 1.f);
    check(e.cleanup && anim.cur_frame() == 1,
          "once ends after its last frame, no extra cell");
    EntityHelper::cleanup();
  }
  printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  if (checks_passed != checks_run) { printf("FAILURES: %d\n", checks_run - checks_passed); return 1; }
  printf("All checks passed!\n");
  return 0;
}
