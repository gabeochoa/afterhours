// The profiler's tree (toss): every sample names the whole chain that
// enclosed it, so a renderer can fold branches instead of guessing whose
// cost a hot row is.
#define AFTERHOURS_ENABLE_PROFILING 1
#include <afterhours/src/plugins/profiling.h>
#include <afterhours/src/plugins/e2e_testing/perf_commands.h>

#include <cstdio>
#include <memory>
#include <stdexcept>

using namespace afterhours;
namespace p = afterhours::profiling;
static int run = 0, passed = 0;
static void check(bool ok, const char *what) {
  run++;
  if (ok) passed++; else std::fprintf(stderr, "  FAIL: %s\n", what);
}
static const p::SystemSample *row(const p::Snapshot &s, const char *name,
                                  const char *grandparent = nullptr) {
  for (const auto &sample : s.systems) {
    if (sample.name != name) continue;
    if (grandparent && (sample.enclosing.empty() ||
                        sample.enclosing.front().name != grandparent))
      continue;
    return &sample;
  }
  return nullptr;
}
static const p::ProfileNode *node(const std::vector<p::ProfileNode> &nodes,
                                  const char *name) {
  for (const auto &n : nodes)
    if (n.sample.name == name) return &n;
  return nullptr;
}

int main() {
  p::Options options;
  options.sample_process = false;
  p::Collector collector(options);
  check(collector.start(), "collector starts");

  {
    p::ScopedZone frame("frame");
    {
      p::ScopedZone update("update");
      { p::ScopedZone physics("physics"); }
      { p::ScopedZone ai("ai"); }
    }
    { p::ScopedZone render("render", SystemPhase::Render); }
  }
  // The same leaf under the same parent name in two branches. A parent
  // name alone merges these, which is the case the chain exists for.
  {
    p::ScopedZone a("alpha");
    p::ScopedZone x("shared");
    p::ScopedZone leaf("leaf");
  }
  {
    p::ScopedZone b("beta");
    p::ScopedZone x("shared");
    p::ScopedZone leaf("leaf");
  }
  // An exception unwinding through a zone still records it, parent and all.
  try {
    p::ScopedZone outer("outer");
    p::ScopedZone inner("throwing");
    throw std::runtime_error("boom");
  } catch (const std::runtime_error &) {
  }
  // Unbalanced on purpose: the child outlives the scope that enclosed it.
  {
    auto parent = std::make_unique<p::ScopedZone>("short_lived");
    auto child = std::make_unique<p::ScopedZone>("survivor");
    parent.reset();
    child.reset();
  }
  { p::ScopedZone after("after_unbalanced"); }
  collector.end_frame(16);
  const auto snapshot = collector.snapshot(true);

  const auto *physics = row(snapshot, "physics");
  check(physics && physics->parent == "update" && physics->depth == 2,
        "a nested zone names its parent and depth");
  check(physics && physics->enclosing.size() == 2 &&
            physics->enclosing[0].name == "frame" &&
            physics->enclosing[1].name == "update",
        "and the whole chain, outermost first");
  const auto *frame = row(snapshot, "frame");
  check(frame && frame->parent.empty() && frame->depth == 0 &&
            frame->enclosing.empty(),
        "a root encloses nothing above it");
  const auto *render = row(snapshot, "render");
  check(render && render->phase == SystemPhase::Render &&
            render->parent == "frame",
        "a sibling in another phase keeps its parent");
  check(row(snapshot, "leaf", "alpha") && row(snapshot, "leaf", "beta") &&
            row(snapshot, "leaf", "alpha") != row(snapshot, "leaf", "beta"),
        "the same leaf in two branches stays two rows");
  const auto *throwing = row(snapshot, "throwing");
  check(throwing && throwing->parent == "outer" && throwing->calls == 1,
        "a zone an exception unwound through still records");
  const auto *survivor = row(snapshot, "survivor");
  check(survivor && survivor->parent == "short_lived",
        "a child that outlived its parent keeps the name it copied");
  const auto *after = row(snapshot, "after_unbalanced");
  check(after && after->depth == 0 && after->parent.empty(),
        "and the next root doesn't adopt a dead scope");

  const auto tree = p::build_tree(snapshot);
  const auto *frame_node = node(tree, "frame");
  check(frame_node && frame_node->children.size() == 2,
        "the tree puts update and render under the frame");
  const auto *update_node =
      frame_node ? node(frame_node->children, "update") : nullptr;
  check(update_node && update_node->children.size() == 2 &&
            node(update_node->children, "physics") &&
            node(update_node->children, "ai"),
        "and the siblings under update");
  const auto *alpha = node(tree, "alpha");
  const auto *beta = node(tree, "beta");
  check(alpha && beta && alpha->children.size() == 1 &&
            beta->children.size() == 1 &&
            alpha->children[0].children.size() == 1 &&
            beta->children[0].children.size() == 1,
        "each shared branch keeps its own leaf");

  // A parent that didn't survive shouldn't take its child with it.
  p::Snapshot orphaned;
  p::SystemSample orphan;
  orphan.name = "orphan";
  orphan.enclosing = {{"gone", SystemPhase::Update}};
  orphan.parent = "gone";
  orphan.depth = 1;
  orphan.total_ms = 3;
  orphaned.systems.push_back(orphan);
  const auto orphan_tree = p::build_tree(orphaned);
  check(orphan_tree.size() == 1 && orphan_tree[0].sample.name == "orphan",
        "a row whose parent is missing becomes a root, not a casualty");

  const auto selected = p::select_frames(snapshot, 0, 0);
  const auto *selected_physics = row(selected, "physics");
  check(selected_physics && selected_physics->enclosing.size() == 2,
        "selecting frames keeps the chain");
  const std::string json = testing::perf_commands::snapshot_json(snapshot);
  check(json.find("\"parent\":\"update\"") != std::string::npos &&
            json.find("\"enclosing\":[\"frame\",\"update\"]") != std::string::npos,
        "the JSON dump carries parentage too");
  const std::string collapsed = p::snapshot_to_collapsed(snapshot);
  std::printf("rows=%zu roots=%zu\n%s", snapshot.systems.size(), tree.size(),
              collapsed.c_str());
  check(collapsed.find("frame;Update;frame;update;physics") != std::string::npos,
        "collapsed stacks name the whole chain");

  // Stopped means stopped: no chain is built for nobody.
  collector.stop();
  { p::ScopedZone quiet("quiet"); }
  collector.end_frame(16);
  check(!row(collector.snapshot(), "quiet"), "a stopped collector records nothing");

  std::printf("%d/%d checks passed\n", passed, run);
  return passed == run ? 0 : 1;
}
