#pragma once

// Every shader load that didn't produce the shader that was asked for, kept
// for the length of the run.
//
// Raylib is why this exists. When a program fails to link, or a file goes
// missing, raylib hands back its default program instead of failing, and
// that program has a perfectly good id. A game that keeps rendering with it
// is making a reasonable release choice, but a test that can't see the swap
// passes while the water draws flat. So the load still returns whatever the
// backend returned, and this collector remembers that it wasn't the shader
// anyone asked for. Nothing here aborts, throws or changes what gets drawn.
//
// The collector lives on its own, away from graphics.h, so the e2e commands
// can read it without dragging in a backend. Shaders usually load during
// startup, well before a script runs, so nothing clears it on a script
// boundary either. `clear_shader_failures` is there for a test that wants a
// fresh window on purpose.
//
// Main thread only, like the shader loads themselves.

#include <string>
#include <utility>
#include <vector>

namespace afterhours::graphics {

struct ShaderLoadFailure {
  // What the caller called the shader. Unnamed file loads keep their path,
  // so the report can still point at something.
  std::string name;
  // Where each stage came from: a path, "<memory>", or empty when the
  // backend's own stage was requested.
  std::string vertex;
  std::string fragment;
  // What the backend did, in the terms the backend can actually prove.
  // Raylib prints the GLSL compiler's own error through its trace log and
  // gives the caller no way to ask for it back, so this says "fallback" or
  // "no shader" rather than inventing a line number.
  std::string reason;
  // Identical failures fold together. A hot reload that retries a broken
  // shader every frame shouldn't grow this without bound.
  int count = 1;
};

namespace detail {
inline std::vector<ShaderLoadFailure> &shader_failure_storage() {
  static std::vector<ShaderLoadFailure> failures;
  return failures;
}
inline std::vector<std::string> &shader_attempt_storage() {
  static std::vector<std::string> names;
  return names;
}
} // namespace detail

inline const std::vector<ShaderLoadFailure> &shader_failures() {
  return detail::shader_failure_storage();
}

// Failures only. The names a run has attempted stay, so a shader that
// loaded during startup still counts as attempted after a clear.
inline void clear_shader_failures() {
  detail::shader_failure_storage().clear();
}

// Which names this run has tried to load, successes included. Without it,
// `expect_no_shader_failures water` would pass just as happily when nothing
// ever loaded the water, and an assertion that can't tell those apart is
// worse than none.
inline void record_shader_load_attempt(const std::string &name) {
  auto &names = detail::shader_attempt_storage();
  for (const auto &existing : names)
    if (existing == name)
      return;
  names.push_back(name);
}

inline bool shader_load_attempted(const std::string &name) {
  for (const auto &existing : detail::shader_attempt_storage())
    if (existing == name)
      return true;
  return false;
}

// The graphics loaders call this themselves. It's public because a game with
// its own loader, say one that talks to raylib directly or compiles through
// a cache, needs the same door if `expect_no_shader_failures` is going to
// mean anything in its scripts.
inline void record_shader_failure(std::string name, std::string vertex,
                                  std::string fragment, std::string reason) {
  record_shader_load_attempt(name);
  auto &failures = detail::shader_failure_storage();
  for (auto &existing : failures) {
    if (existing.name == name && existing.vertex == vertex &&
        existing.fragment == fragment && existing.reason == reason) {
      existing.count++;
      return;
    }
  }
  failures.push_back(ShaderLoadFailure{std::move(name), std::move(vertex),
                                       std::move(fragment), std::move(reason),
                                       1});
}

inline std::string describe_shader_failure(const ShaderLoadFailure &failure) {
  std::string out = "'" + failure.name + "'";
  std::string stages;
  if (!failure.vertex.empty())
    stages += "vertex=" + failure.vertex;
  if (!failure.fragment.empty()) {
    if (!stages.empty())
      stages += " ";
    stages += "fragment=" + failure.fragment;
  }
  if (!stages.empty())
    out += " (" + stages + ")";
  out += ": " + failure.reason;
  if (failure.count > 1)
    out += " x" + std::to_string(failure.count);
  return out;
}

} // namespace afterhours::graphics
