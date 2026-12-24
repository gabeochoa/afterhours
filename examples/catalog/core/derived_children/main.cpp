#include <cassert>
#include <iostream>
#include <string>
#include <vector>

#define AFTER_HOURS_ENTITY_HELPER
#define AFTER_HOURS_ENTITY_QUERY
#define AFTER_HOURS_SYSTEM
#include "../../../../ah.h"

// A component can subclass another component. By default a system matches
// the exact type it named, so System<Block> does not see a Heading: the
// Heading is stored under Heading's id, and the membership index that makes
// the common case fast is keyed by id.
//
// Setting include_derived_children on the system changes the question to
// "has Block or anything derived from it", and the callback becomes
// for_each_with_derived. There is no AFTER_HOURS_INCLUDE_DERIVED_CHILDREN
// define, whatever an old README said; it is one bool on the system, set in
// its constructor the way the UI renderers set it.
//
// What it costs, so it stays opt-in: run_system_over cannot use the
// membership candidates or the singleton shortcut for a derived system, so
// it scans every entity, and has_child_of dynamic_casts the occupied slots
// of the ones that don't hold the exact type. Fine for an export pass, worth
// thinking about in a per-frame system over a large world.

namespace afterhours {

struct Block : BaseComponent {
  std::string text;
  explicit Block(std::string t) : text(std::move(t)) {}
  virtual std::string exported() const { return text; }
};

struct Heading : Block {
  int level = 1;
  Heading(std::string t, int level_) : Block(std::move(t)), level(level_) {}
  std::string exported() const override {
    return std::string(static_cast<size_t>(level), '#') + " " + text;
  }
};

struct Quote : Block {
  explicit Quote(std::string t) : Block(std::move(t)) {}
  std::string exported() const override { return "> " + text; }
};

// Not a Block at all. Neither system below should ever see it.
struct PageSetup : BaseComponent {
  int margin_mm = 25;
};

// The default question: exactly Block.
struct CountPlainBlocks : System<Block> {
  int seen = 0;
  void for_each_with(Entity &, Block &, float) override { ++seen; }
};

// The derived question. Note which callback this overrides: once
// include_derived_children is on, the manager calls for_each_with_derived
// INSTEAD of for_each_with, so a system that only overrides for_each_with
// and flips the bool visits everything and does nothing.
struct ExportBlocks : System<Block> {
  ExportBlocks() { include_derived_children = true; }

  std::vector<std::string> lines;
  int plain_callback_calls = 0;

  // The component arrives as the base, so the subclass's own fields are not
  // reachable here -- but it is the real object, so a virtual still lands in
  // Heading or Quote. A system that needs Heading::level should be a
  // System<Heading>, not a dynamic_cast in this one.
  void for_each_with_derived(Entity &, Block &block, float) override {
    lines.push_back(block.exported());
  }
  void for_each_with(Entity &, Block &, float) override {
    ++plain_callback_calls;
  }
};

} // namespace afterhours

int main(int, char **) {
  using namespace afterhours;

  EntityHelper::createEntity().addComponent<Heading>("Deriving components",
                                                     1);
  EntityHelper::createEntity().addComponent<Block>("A plain paragraph.");
  EntityHelper::createEntity().addComponent<Quote>("Exact is the default.");
  EntityHelper::createEntity().addComponent<Heading>("The cost", 2);
  EntityHelper::createEntity().addComponent<PageSetup>();
  EntityHelper::merge_entity_arrays();

  SystemManager systems;
  auto plain = std::make_unique<CountPlainBlocks>();
  auto exporter = std::make_unique<ExportBlocks>();
  CountPlainBlocks &counted = *plain;
  ExportBlocks &exported = *exporter;
  systems.register_update_system(std::move(plain));
  systems.register_update_system(std::move(exporter));
  systems.run(1.f);

  for (const std::string &line : exported.lines)
    std::cout << line << std::endl;

  // One entity holds a Block. Four hold a Block or a subclass of it, and the
  // page setup is neither.
  assert(counted.seen == 1);
  assert(exported.lines.size() == 4);
  assert(exported.plain_callback_calls == 0);

  // Virtual dispatch through the base reference, which is the whole reason
  // to ask the derived question. Order is creation order here, but the
  // example only claims the lines, not the order a scan visits them in.
  const auto has = [&](const std::string &want) {
    for (const std::string &line : exported.lines)
      if (line == want) return true;
    return false;
  };
  assert(has("# Deriving components"));
  assert(has("A plain paragraph."));
  assert(has("> Exact is the default."));
  assert(has("## The cost"));

  std::cout << "exact saw " << counted.seen << ", derived saw "
            << exported.lines.size() << std::endl;
  return 0;
}
