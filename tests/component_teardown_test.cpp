// A component that owns a GPU or OS resource can ask cleanup() to run its
// destructor at removal time. Components that do not ask keep the pooled
// shell and destructor timing they always had.
#include <cstdio>
#include <functional>
#include <string>

#include <afterhours/src/core/level_scope.h>

using namespace afterhours;

static int checks_run = 0;
static int checks_passed = 0;
static void check(bool cond, const std::string &what) {
  ++checks_run;
  if (cond)
    ++checks_passed;
  else
    fprintf(stderr, "  FAIL: %s\n", what.c_str());
}

struct Texture : BaseComponent {
  static constexpr bool destroy_on_cleanup = true;
  int *live = nullptr;
  std::function<void()> on_destroy;
  Texture() = default;
  explicit Texture(int *count) : live(count) { ++*live; }
  ~Texture() override {
    if (live)
      --*live;
    if (on_destroy)
      on_destroy();
  }
};
struct DerivedTexture : Texture {
  using Texture::Texture;
};
struct OptedOutTexture : Texture {
  static constexpr bool destroy_on_cleanup = false;
  using Texture::Texture;
};
struct Plain : BaseComponent {
  int *live = nullptr;
  Plain() = default;
  explicit Plain(int *count) : live(count) { ++*live; }
  ~Plain() override {
    if (live)
      --*live;
  }
};

int main() {
  check(components::destroys_on_cleanup<Texture>::value,
        "the marker opts a component in");
  check(!components::destroys_on_cleanup<Plain>::value,
        "no marker means no change");
  check(components::destroys_on_cleanup<DerivedTexture>::value,
        "a subclass inherits the marker");
  check(!components::destroys_on_cleanup<OptedOutTexture>::value,
        "a subclass can reset it to false");

  {
    EntityCollection coll;
    coll.reserve_entities(1);
    int textures = 0;
    int plains = 0;
    Entity &dead = coll.createEntity();
    dead.addComponent<Texture>(&textures);
    Plain *plain = &dead.addComponent<Plain>(&plains);
    Entity &alive = coll.createEntity();
    alive.addComponent<Texture>(&textures);
    coll.merge_entity_arrays();
    check(!coll.membership_for(components::get_type_id<Texture>()).empty(),
          "membership cache holds the shells before cleanup");
    dead.cleanup = true;
    coll.cleanup();
    check(textures == 1,
          "cleanup releases the dead texture, not the survivor's");
    check(plains == 1, "a plain component is not destroyed by cleanup");
    check(coll.pool_size() == 1, "the shell still goes to the pool");
    check(!coll.entity_pool_.back()->has<Texture>(),
          "the pooled shell no longer carries the texture");
    check(&coll.entity_pool_.back()->get<Plain>() == plain,
          "the plain component is the same object on the same shell");
    coll.cleanup();
    check(textures == 1 && plains == 1, "a second cleanup destroys nothing");
    Entity &reused = coll.createEntity();
    check(plains == 0, "recycle still destroys the plain component");
    check(!reused.has<Texture>() && !reused.has<Plain>(),
          "the recycled entity starts empty");
  }

  {
    EntityCollection coll;
    coll.reserve_entities(2);
    int textures = 0;
    int plains = 0;
    Entity &dead = coll.createPermanentEntity();
    Texture &texture = dead.addComponent<Texture>(&textures);
    dead.addComponent<Plain>(&plains);
    coll.registerSingleton<Texture>(dead);
    Entity &alive = coll.createEntity();
    coll.merge_entity_arrays();
    const EntityID id = dead.id;
    const EntityHandle handle = coll.handle_for(dead);
    bool refs_gone = false;
    texture.on_destroy = [&] {
      refs_gone = !coll.has_singleton<Texture>() &&
                  !coll.resolve(handle).valid() &&
                  !coll.getEntityForID(id).valid() &&
                  !coll.permanent_ids.contains(id) &&
                  coll.get_entities().size() == 1 &&
                  coll.get_entities()[0].get() == &alive;
    };
    dead.cleanup = true;
    coll.cleanup();
    check(textures == 0,
          "cleanup overrides permanent when the entity is marked");
    check(refs_gone,
          "singleton, handle, id and list references go before the "
          "destructor");
    check(coll.permanent_ids.empty(),
          "cleanup does not leave a permanent id for the next entity");
    check(plains == 1, "the plain neighbour still pools");
  }

  {
    EntityCollection coll;
    coll.reserve_entities(2);
    int textures = 0;
    int plains = 0;
    Entity &temp = coll.createEntity();
    temp.addComponent<Texture>(&textures);
    temp.addComponent<Plain>(&plains);
    EntityType held = coll.temp_entities.back();
    const std::size_t pool_before = coll.pool_size();
    temp.cleanup = true;
    coll.cleanup();
    check(textures == 0,
          "a temp texture goes even while someone holds the shell");
    check(plains == 1 && held->has<Plain>(),
          "a temp plain component stays on the held shell");
    check(coll.pool_size() == pool_before,
          "merge still does not pool a temp shell");
    held.reset();
    check(plains == 0, "dropping the last temp reference destroys the rest");
  }

  {
    EntityCollection coll;
    int textures = 0;
    Entity &dead = coll.createEntity();
    Texture &texture = dead.addComponent<Texture>(&textures);
    coll.merge_entity_arrays();
    texture.on_destroy = [&] { coll.createEntity(); };
    dead.cleanup = true;
    coll.cleanup();
    check(textures == 0 && coll.get_temp().size() == 1,
          "a destructor can create a temp entity after compaction");
    coll.cleanup();
    check(coll.get_entities().size() == 1,
          "that entity merges normally on the next cleanup");
  }

  {
    EntityCollection owner;
    EntityCollection alias;
    owner.reserve_entities(1);
    alias.reserve_entities(1);
    int textures = 0;
    Entity &shared = owner.createEntity();
    shared.addComponent<Texture>(&textures);
    owner.merge_entity_arrays();
    alias.temp_entities.push_back(owner.get_entities()[0]);
    alias.merge_entity_arrays();
    shared.cleanup = true;
    alias.cleanup();
    check(textures == 1, "an alias collection cannot destroy the texture");
    check(owner.get_entities().size() == 1,
          "the owner still has the shared entity");
    owner.cleanup();
    check(textures == 0, "the owner's cleanup is the one that releases it");
  }

  {
    EntityCollection coll;
    int textures = 0;
    Entity &derived = coll.createEntity();
    derived.addComponent<DerivedTexture>(&textures);
    Entity &opted_out = coll.createEntity();
    opted_out.addComponent<OptedOutTexture>(&textures);
    coll.reserve_entities(2);
    coll.merge_entity_arrays();
    derived.cleanup = true;
    opted_out.cleanup = true;
    coll.cleanup();
    check(textures == 1,
          "runtime cleanup honours inherited true and explicit false");
  }

  {
    EntityCollection coll;
    int textures = 0;
    Entity &entity = coll.createEntity();
    entity.addComponent<Texture>(&textures);
    coll.merge_entity_arrays();
    entity.removeComponent<Texture>();
    check(textures == 0, "removeComponent still destroys immediately");
    entity.cleanup = true;
    coll.cleanup();
    check(textures == 0, "cleanup cannot destroy a removed component again");
  }

  {
    EntityCollection coll;
    coll.reserve_entities(2);
    int textures = 0;
    int plains = 0;
    LevelScope scope{"park", coll};
    scope.activate();
    Entity &level = coll.createEntity();
    level.addComponent<Texture>(&textures);
    level.addComponent<Plain>(&plains);
    coll.merge_entity_arrays();
    check(scope.unload().entities_destroyed == 1,
          "the level destroys its entity");
    check(textures == 0 && plains == 0,
          "level cleanup still destroys every component, once");
    coll.createEntity();
    check(textures == 0 && plains == 0,
          "recycling a level shell destroys nothing again");
  }

  printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}
