// The UI collection's singletons are registered with the default collection too.
// When one is removed, both have to forget it. The default one used to keep the
// pointer, so the next lookup read a freed entity.
#include "ui_test_harness.h"

using namespace afterhours;
using namespace afterhours::ui;

struct Banner : BaseComponent {};

TEST(both_collections_forget_a_removed_ui_singleton) {
  EntityCollection &ui = UICollectionHolder::get().collection;
  Entity &owner = ui.createEntity();
  owner.addComponent<Banner>();
  UICollectionHolder::register_singleton<Banner>(owner);
  CHECK(EntityHelper::has_singleton<Banner>());

  owner.cleanup = true;
  ui.cleanup();
  CHECK(!ui.has_singleton<Banner>());
  CHECK(!EntityHelper::has_singleton<Banner>());
  CHECK(UICollectionHolder::get_singleton_cmp<Banner>() == nullptr);
}

TEST(clearing_the_ui_collection_forgets_its_singletons_everywhere) {
  EntityCollection &ui = UICollectionHolder::get().collection;
  Entity &owner = ui.createPermanentEntity();
  owner.addComponent<Banner>();
  UICollectionHolder::register_singleton<Banner>(owner);

  ui.delete_all_entities_NO_REALLY_I_MEAN_ALL();
  CHECK(!EntityHelper::has_singleton<Banner>());
}

int main() { return ui_test::run_registered_tests("ui singleton cleanup"); }
