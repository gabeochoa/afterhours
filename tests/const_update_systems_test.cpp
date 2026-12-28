#define FMT_HEADER_ONLY
#define AFTER_HOURS_USE_NONE
#include <fmt/format.h>

#include <afterhours/ah.h>

#include <cstdio>
#include <memory>
#include <string>
#include <vector>

using namespace afterhours;

static int tests_run = 0;
static int tests_passed = 0;
static void check(bool cond, const char *expr, int line) {
  tests_run++;
  if (cond)
    tests_passed++;
  else
    fprintf(stderr, "  FAIL: %s  (line %d)\n", expr, line);
}
#define CHECK(expr) check((expr), #expr, __LINE__)

struct Pos : BaseComponent {
  float x = 0;
  Pos() = default;
  explicit Pos(float x_) : x(x_) {}
};
struct Health : BaseComponent {
  int hp = 0;
  explicit Health(int h) : hp(h) {}
};

struct Calls {
  int mut_once = 0, mut_begin = 0, mut_each = 0, mut_end = 0, mut_after = 0;
  int mut_derived = 0, mut_should = 0, mut_activate = 0, mut_deactivate = 0;
  int con_once = 0, con_begin = 0, con_each = 0, con_end = 0, con_after = 0;
  int con_derived = 0, con_should = 0, con_activate = 0, con_deactivate = 0;
  int mutable_total() const {
    return mut_once + mut_begin + mut_each + mut_end + mut_after +
           mut_derived + mut_should + mut_activate + mut_deactivate;
  }
  std::vector<EntityID> ids;
  std::vector<float> xs;
};

struct ReadOnly : System<Pos> {
  Calls *c;
  explicit ReadOnly(Calls &calls) : c(&calls) {}
  void once(float) const override { ++c->con_once; }
  void on_iteration_begin(float) const override { ++c->con_begin; }
  void for_each_with(const Entity &e, const Pos &p, float) const override {
    ++c->con_each;
    c->ids.push_back(e.id);
    c->xs.push_back(p.x);
  }
  void on_iteration_end(float) const override { ++c->con_end; }
  void after(float) const override { ++c->con_after; }
};

struct Both : System<Pos> {
  Calls *c;
  bool *open;
  Both(Calls &calls, bool &o) : c(&calls), open(&o) {}
  std::string_view name() const override { return "both"; }
  bool should_run(float) override {
    ++c->mut_should;
    return true;
  }
  bool should_run(float) const override {
    ++c->con_should;
    return *open;
  }
  void on_activate(float) override { ++c->mut_activate; }
  void on_activate(float) const override { ++c->con_activate; }
  void on_deactivate(float) override { ++c->mut_deactivate; }
  void on_deactivate(float) const override { ++c->con_deactivate; }
  void once(float) override { ++c->mut_once; }
  void once(float) const override { ++c->con_once; }
  void on_iteration_begin(float) override { ++c->mut_begin; }
  void on_iteration_begin(float) const override { ++c->con_begin; }
  void for_each_with(Entity &, Pos &p, float) override {
    ++c->mut_each;
    p.x += 100.f;
  }
  void for_each_with(const Entity &e, const Pos &p, float) const override {
    ++c->con_each;
    c->ids.push_back(e.id);
    c->xs.push_back(p.x);
  }
  void on_iteration_end(float) override { ++c->mut_end; }
  void on_iteration_end(float) const override { ++c->con_end; }
  void after(float) override { ++c->mut_after; }
  void after(float) const override { ++c->con_after; }
};

struct BothOpen : Both {
  using Both::Both;
  bool should_run(float) override { return true; }
};

static std::vector<EntityID> populate(EntityCollection &world) {
  std::vector<EntityID> with_pos;
  Entity &a = world.createEntity();
  a.addComponent<Pos>(1.f);
  with_pos.push_back(a.id);
  world.createEntity().addComponent<Health>(5);
  Entity &b = world.createEntity();
  b.addComponent<Pos>(2.f);
  b.addComponent<Health>(6);
  with_pos.push_back(b.id);
  world.merge_entity_arrays();
  return with_pos;
}

int main() {
  {
    EntityCollection world;
    EntityHelper::ScopedCollection bind(world);
    const auto expect = populate(world);
    Calls update, fixed, pre, post;
    SystemManager sm;
    sm.register_update_system(std::make_unique<ReadOnly>(update));
    sm.register_fixed_update_system(std::make_unique<ReadOnly>(fixed));
    sm.register_system(Stage::PreUpdate, std::make_unique<ReadOnly>(pre));
    sm.register_system(Stage::PostUpdate, std::make_unique<ReadOnly>(post));
    sm.fixed_tick(world.get_entities_for_mod(), 0.016f);
    sm.tick(world.get_entities_for_mod(), 0.016f);
    for (const Calls *c : {&update, &fixed, &pre, &post}) {
      CHECK(c->con_once == 1 && c->con_begin == 1 && c->con_each == 2 &&
            c->con_end == 1 && c->con_after == 1);
      CHECK(c->ids == expect);
      CHECK((c->xs == std::vector<float>{1.f, 2.f}));
    }
    sm.tick(world.get_entities_for_mod(), 0.016f);
    CHECK(update.con_each == 4 && update.con_once == 2);
  }

  {
    EntityCollection world;
    EntityHelper::ScopedCollection bind(world);
    const auto expect = populate(world);
    Calls c;
    bool open = true;
    auto sys = std::make_unique<Both>(c, open);
    Both *raw = sys.get();
    SystemManager sm;
    sm.register_const_update_system(std::move(sys), "audit");
    CHECK(raw->runs_const());
    CHECK(sm.systems_in_group("audit").size() == 1);
    sm.tick(world.get_entities_for_mod(), 0.016f);
    CHECK(c.mutable_total() == 0);
    CHECK(c.con_activate == 1 && c.con_once == 1 && c.con_begin == 1 &&
          c.con_each == 2 && c.con_end == 1 && c.con_after == 1);
    CHECK(c.ids == expect);
    CHECK(raw->is_active());
    CHECK(world.get_entities()[0]->get<Pos>().x == 1.f);

    open = false;
    sm.tick(world.get_entities_for_mod(), 0.016f);
    CHECK(c.con_deactivate == 1 && c.con_each == 2 && c.mutable_total() == 0);
    CHECK(!raw->is_active());
    sm.tick(world.get_entities_for_mod(), 0.016f);
    CHECK(c.con_deactivate == 1);
    open = true;
    sm.tick(world.get_entities_for_mod(), 0.016f);
    CHECK(c.con_activate == 2 && c.con_each == 4 && c.mutable_total() == 0);

    const int should = c.con_should;
    sm.set_group_enabled("audit", false);
    sm.tick(world.get_entities_for_mod(), 0.016f);
    CHECK(c.con_each == 4 && c.con_should == should);
    sm.set_group_enabled("audit", true);
    sm.tick(world.get_entities_for_mod(), 0.016f);
    CHECK(c.con_each == 6 && c.mutable_total() == 0);
  }

  {
    EntityCollection world;
    EntityHelper::ScopedCollection bind(world);
    const auto expect = populate(world);
    Calls fixed, pre, post;
    bool open = true;
    SystemManager sm;
    sm.register_const_fixed_update_system(std::make_unique<Both>(fixed, open));
    sm.register_const_system(Stage::PreUpdate,
                             std::make_unique<Both>(pre, open), "early");
    sm.register_const_system(Stage::PostUpdate,
                             std::make_unique<Both>(post, open));
    sm.register_const_system(Stage::FixedUpdate,
                             std::make_unique<ReadOnly>(fixed));
    sm.fixed_tick(world.get_entities_for_mod(), 0.016f);
    CHECK(fixed.mutable_total() == 0 && fixed.con_each == 4);
    sm.tick(world.get_entities_for_mod(), 0.016f);
    CHECK(pre.mutable_total() == 0 && pre.con_each == 2);
    CHECK(post.mutable_total() == 0 && post.con_each == 2);
    CHECK(sm.systems_in_group("early").size() == 1);
  }

  {
    EntityCollection world;
    EntityHelper::ScopedCollection bind(world);
    const auto expect = populate(world);
    Calls c;
    bool open = true;
    SystemManager sm;
    sm.register_update_system(std::make_unique<BothOpen>(c, open));
    sm.tick(world.get_entities_for_mod(), 0.016f);
    CHECK(c.mut_once == 1 && c.mut_each == 2 && c.mut_after == 1);
    CHECK(c.con_once == 0 && c.con_each == 0 && c.con_after == 0);
    CHECK(world.get_entities()[0]->get<Pos>().x == 101.f);
  }

  {
    EntityCollection world;
    EntityHelper::ScopedCollection bind(world);
    const auto expect = populate(world);
    struct Mixed : System<Pos> {
      Calls *c;
      explicit Mixed(Calls &calls) : c(&calls) {}
      void once(float) override { ++c->mut_once; }
      void for_each_with(const Entity &, const Pos &, float) const override {
        ++c->con_each;
      }
      void after(float) override { ++c->mut_after; }
    };
    Calls c;
    SystemManager sm;
    sm.register_update_system(std::make_unique<Mixed>(c));
    sm.tick(world.get_entities_for_mod(), 0.016f);
    CHECK(c.mut_once == 1 && c.con_each == 2 && c.mut_after == 1);
  }

  {
    EntityCollection world;
    EntityHelper::ScopedCollection bind(world);
    const auto expect = populate(world);
    Calls read_only, both;
    bool open = true;
    SystemManager sm;
    sm.register_render_system(std::make_unique<ReadOnly>(read_only));
    sm.register_render_system(std::make_unique<BothOpen>(both, open));
    sm.render(world.get_entities_for_mod(), 0.016f);
#ifdef AFTERHOURS_SINGLE_RENDER_PASS
    CHECK(read_only.con_each == 0);
#else
    CHECK(read_only.con_once == 1 && read_only.con_each == 2 &&
          read_only.con_after == 1);
    CHECK(both.mut_each == 2 && both.con_each == 2);
    CHECK(both.mut_once == 1 && both.con_once == 1);
#endif
  }

  {
    EntityCollection world;
    EntityHelper::ScopedCollection bind(world);
    const auto expect = populate(world);
    Calls drawn, later;
    SystemManager renderer;
    renderer.register_render_system(std::make_unique<ReadOnly>(drawn));
    SystemManager sm;
    sm.register_update_system([&](float) {
      renderer.render(world.get_entities_for_mod(), 0.016f);
    });
    sm.register_update_system(std::make_unique<ReadOnly>(later));
    sm.tick(world.get_entities_for_mod(), 0.016f);
#ifndef AFTERHOURS_SINGLE_RENDER_PASS
    CHECK(drawn.con_each == 2 && drawn.con_once == 1);
#endif
    CHECK(later.con_each == 2);
  }

  {
    EntityCollection world;
    EntityHelper::ScopedCollection bind(world);
    const auto expect = populate(world);
    struct DerivedReadOnly : System<Pos> {
      Calls *c;
      explicit DerivedReadOnly(Calls &calls) : c(&calls) {
        include_derived_children = true;
      }
      void for_each_with_derived(const Entity &, const Pos &,
                                 float) const override {
        ++c->con_derived;
      }
    };
    Calls ordinary, pinned;
    SystemManager sm;
    sm.register_update_system(std::make_unique<DerivedReadOnly>(ordinary));
    sm.register_const_update_system(std::make_unique<DerivedReadOnly>(pinned));
    sm.tick(world.get_entities_for_mod(), 0.016f);
    CHECK(ordinary.con_derived == 2);
    CHECK(pinned.con_derived == 2);
  }

  {
    EntityCollection world;
    EntityHelper::ScopedCollection bind(world);
    const auto expect = populate(world);
    struct Everything : System<> {
      Calls *c;
      explicit Everything(Calls &calls) : c(&calls) {}
      void for_each_with(const Entity &, float) const override { ++c->con_each; }
    };
    struct OnceOnly : System<> {
      Calls *c;
      explicit OnceOnly(Calls &calls) : c(&calls) {}
      bool should_iterate() const override { return false; }
      void once(float) const override { ++c->con_once; }
      void for_each_with(const Entity &, float) const override { ++c->con_each; }
    };
    Calls all, once;
    SystemManager sm;
    sm.register_update_system(std::make_unique<Everything>(all));
    sm.register_const_update_system(std::make_unique<OnceOnly>(once));
    sm.tick(world.get_entities_for_mod(), 0.016f);
    CHECK(all.con_each == 3);
    CHECK(once.con_once == 1 && once.con_each == 0);
  }

  {
    EntityCollection world;
    EntityHelper::ScopedCollection bind(world);
    const auto expect = populate(world);
    struct Direct : SystemBase {
      Calls *c;
      explicit Direct(Calls &calls) : c(&calls) {}
      void for_each(Entity &, float) override { ++c->mut_each; }
      void for_each(const Entity &, float) const override { ++c->con_each; }
      void for_each_derived(Entity &, float) override { ++c->mut_derived; }
      void for_each_derived(const Entity &, float) const override {
        ++c->con_derived;
      }
      void once(float) const override { ++c->con_once; }
    };
    Calls c;
    SystemManager sm;
    sm.register_const_update_system(std::make_unique<Direct>(c));
    sm.tick(world.get_entities_for_mod(), 0.016f);
    CHECK(c.con_once == 1 && c.con_each == 3 && c.mutable_total() == 0);
  }

  {
    EntityCollection world;
    EntityHelper::ScopedCollection bind(world);
    const auto expect = populate(world);
    std::vector<std::string> seen;
    SystemManager::set_profile_hook(
        {[&](std::string_view n, SystemPhase p) {
           seen.push_back(std::string(n) + ":" +
                          std::to_string(static_cast<int>(p)));
         },
         [&](std::string_view, SystemPhase, int entities) {
           seen.push_back("entities=" + std::to_string(entities));
         }});
    Calls c;
    bool open = true;
    SystemManager sm;
    sm.register_const_update_system(std::make_unique<Both>(c, open));
    sm.tick(world.get_entities_for_mod(), 0.016f);
    SystemManager::set_profile_hook({});
    CHECK(seen.size() == 2);
    CHECK(seen[0] == "both:0");
    CHECK(seen[1] == "entities=2");
  }

  {
    EntityCollection world;
    EntityHelper::ScopedCollection bind(world);
    const auto expect = populate(world);
    Calls update, drawn;
    SystemManager sm;
    sm.register_update_system(std::make_unique<ReadOnly>(update));
    sm.register_render_system(std::make_unique<ReadOnly>(drawn));
    world.get_entities()[1]->cleanup = true;
    sm.run(0.016f);
    CHECK(update.con_each == 2);
    CHECK(world.get_entities().size() == 2);
#ifndef AFTERHOURS_SINGLE_RENDER_PASS
    CHECK(drawn.con_each == 2 && drawn.con_once == 1);
#endif
  }

  printf("%d/%d checks passed\n", tests_passed, tests_run);
  return tests_passed == tests_run ? 0 : 1;
}
