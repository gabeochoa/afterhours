#include <algorithm>
#include <cassert>
#include <iostream>
#include <string>
#include <vector>

#define AFTER_HOURS_ENTITY_HELPER
#define AFTER_HOURS_ENTITY_QUERY
#define AFTER_HOURS_SYSTEM
#include "../../../../ah.h"

// include_derived_children scans all entities; exact-type is the default.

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

struct PageSetup : BaseComponent {
  int margin_mm = 25;
};

struct CountPlainBlocks : System<Block> {
  int seen = 0;
  void for_each_with(Entity &, Block &, float) override { ++seen; }
};

// Derived systems get for_each_with_derived instead of for_each_with.
struct ExportBlocks : System<Block> {
  ExportBlocks() { include_derived_children = true; }

  std::vector<std::string> lines;
  int plain_callback_calls = 0;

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

  assert(counted.seen == 1);
  assert(exported.lines.size() == 4);
  assert(exported.plain_callback_calls == 0);

  const auto has = [&](const std::string &want) {
    return std::ranges::find(exported.lines, want) != exported.lines.end();
  };
  assert(has("# Deriving components"));
  assert(has("A plain paragraph."));
  assert(has("> Exact is the default."));
  assert(has("## The cost"));

  std::cout << "exact saw " << counted.seen << ", derived saw "
            << exported.lines.size() << std::endl;
  return 0;
}
