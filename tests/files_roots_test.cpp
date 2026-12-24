#include <afterhours/src/plugins/files.h>

#include <barrier>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
using namespace afterhours;

static int run = 0, passed = 0;
static void check(bool c, const char *e, int line) {
  run++;
  if (c)
    passed++;
  else
    fprintf(stderr, "  FAIL: %s (line %d)\n", e, line);
}
#define CHECK(e) check((e), #e, __LINE__)

static fs::path fresh_dir(const char *prefix) {
  std::random_device rd;
  fs::path dir = fs::temp_directory_path() /
                 (std::string(prefix) + std::to_string(rd()) + "-" +
                  std::to_string(rd()));
  fs::create_directories(dir);
  return dir;
}

// One sentinel per writable root, written through the root the caller asked
// for. Resources are input, so their sentinel goes down before init.
static void write_sentinels(const files::Roots &roots, const std::string &tag) {
  CHECK(files::write_string_atomic(roots.save / "slot.txt", tag + "-save"));
  CHECK(files::write_string_atomic(roots.config / "slot.txt", tag + "-config"));
  CHECK(files::write_string_atomic(roots.cache / "slot.txt", tag + "-cache"));
}

static void check_sentinels(const files::Roots &roots, const std::string &tag) {
  CHECK(files::read_string(roots.save / "slot.txt") == tag + "-save");
  CHECK(files::read_string(roots.config / "slot.txt") == tag + "-config");
  CHECK(files::read_string(roots.cache / "slot.txt") == tag + "-cache");
}

static bool same(const files::Roots &a, const files::Roots &b) {
  return a.resource == b.resource && a.save == b.save &&
         a.config == b.config && a.cache == b.cache;
}

int main() {
  unsetenv("E2E_TMPDIR");
  unsetenv("AFTERHOURS_NO_E2E_TEMPROOTS");
  const std::string unique = std::to_string(
      std::chrono::steady_clock::now().time_since_epoch().count());
  const std::string game = "afterhours-file-roots-" + unique;
  const std::string root_folder = "afh-no-such-resources-" + unique;
  std::vector<fs::path> cleanup;

  // Where the platform would have put this game. The fields hold the resolved
  // defaults, and the scope is what keeps the probe from creating them.
  files::Roots defaults;
  {
    files::TestRoots probe;
    files::ProvidesResourcePaths provider(game, root_folder);
    defaults = {provider.resource_folder_path, provider.save_folder_path,
                provider.config_folder_path, provider.cache_folder_path};
    CHECK(provider.get_save_path() == probe.save);
    CHECK(provider.get_cache_path() == probe.cache);
    CHECK(provider.get_roots().resource == defaults.resource);
  }
  CHECK(!fs::exists(defaults.save));
  CHECK(!fs::exists(defaults.config));
  CHECK(!fs::exists(defaults.cache));
  CHECK(!fs::exists(defaults.resource));

  {
    // One explicit root doesn't drag the other three with it.
    const fs::path base = fresh_dir("afh-roots-partial-");
    cleanup.push_back(base);
    files::ProvidesResourcePaths provider(
        game, files::Roots{.save = base / "saves"}, root_folder);
    CHECK(provider.get_save_path() == base / "saves");
    CHECK(fs::is_directory(base / "saves")); // the constructor created it
    CHECK(provider.get_config_path() == defaults.config);
    CHECK(provider.get_cache_path() == defaults.cache);
    CHECK(provider.get_roots().resource == defaults.resource);
    CHECK(!fs::exists(defaults.save));
  }

  {
    // E2E_TMPDIR takes the cache with it now.
    const fs::path job = fresh_dir("afh-roots-e2e-");
    cleanup.push_back(job);
    setenv("E2E_TMPDIR", job.c_str(), 1);
    files::ProvidesResourcePaths provider(game, root_folder);
    unsetenv("E2E_TMPDIR");
    CHECK(provider.get_save_path() == job / "save");
    CHECK(provider.get_config_path() == job / "config");
    CHECK(provider.get_cache_path() == job / "cache");
    CHECK(!fs::exists(defaults.cache));
  }

  {
    // The plugin, in its own collection, with all four roots named.
    const fs::path base = fresh_dir("afh-roots-plugin-");
    cleanup.push_back(base);
    const files::Roots want{base / "assets", base / "saves", base / "prefs",
                            base / "derived"};
    CHECK(files::write_string_atomic(want.resource / "art" / "hero.txt",
                                     "plugin-art"));
    EntityCollection coll;
    SystemManager sm;
    PluginContext ctx(sm, coll);
    ctx.use(FilesPlugin{
        .game_name = game, .root_folder = root_folder, .roots = want});
    auto &provider =
        coll.get_singleton_cmp_enforce<files::ProvidesResourcePaths>();
    CHECK(same(provider.get_roots(), want));
    CHECK(fs::is_directory(want.save));
    CHECK(files::read_string(provider.get_resource_path("art", "hero.txt")) ==
          "plugin-art");
    write_sentinels(provider.get_roots(), "plugin");
    check_sentinels(want, "plugin");
    CHECK(!fs::exists(defaults.save) && !fs::exists(defaults.config) &&
          !fs::exists(defaults.cache) && !fs::exists(defaults.resource));
  }

  // init, with a leftover temp in each writable root it sweeps. A temp the
  // sweep can see proves the sweep ran where the caller pointed it.
  const fs::path base = fresh_dir("afh-roots-init-");
  cleanup.push_back(base);
  const files::Roots want{base / "assets", base / "saves", base / "prefs",
                          base / "derived"};
  CHECK(files::write_string_atomic(want.resource / "art" / "hero.txt", "art"));
  for (const fs::path &dir : {want.save, want.config}) {
    fs::create_directories(dir);
    CHECK(files::write_string_atomic(dir / "slot.txt.0.1.afh-tmp", "stale"));
  }
  files::init(game, want, root_folder);
  CHECK(same(files::get_roots(), want));
  CHECK(files::get_save_path() == want.save);
  CHECK(files::get_config_path() == want.config);
  CHECK(files::get_cache_path() == want.cache);
  CHECK(files::read_string(files::get_resource_path("art", "hero.txt")) ==
        "art");
  CHECK(!fs::exists(want.save / "slot.txt.0.1.afh-tmp"));
  CHECK(!fs::exists(want.config / "slot.txt.0.1.afh-tmp"));
  write_sentinels(files::get_roots(), "real");
  check_sentinels(want, "real");
  CHECK(!fs::exists(defaults.save) && !fs::exists(defaults.config) &&
        !fs::exists(defaults.cache) && !fs::exists(defaults.resource));

  {
    // A scope after init. Cache comes along this time, and art stays put.
    files::TestRoots outer;
    CHECK(fs::is_directory(outer.cache));
    CHECK(files::get_cache_path() == outer.cache);
    CHECK(files::get_save_path() == outer.save);
    CHECK(files::get_config_path() == outer.config);
    CHECK(files::get_roots().resource == want.resource);
    CHECK(files::read_string(files::get_resource_path("art", "hero.txt")) ==
          "art");
    write_sentinels(files::get_roots(), "outer");

    {
      files::TestRoots inner;
      CHECK(inner.root != outer.root);
      CHECK(files::get_cache_path() == inner.cache);
      CHECK(!fs::exists(inner.save / "slot.txt"));
      write_sentinels(files::get_roots(), "inner");
    }
    CHECK(files::get_save_path() == outer.save);
    check_sentinels(files::get_roots(), "outer");

    {
      // Borrowed roots replacing one field: the rest still come from outer.
      const fs::path borrowed = fresh_dir("afh-roots-borrowed-");
      cleanup.push_back(borrowed);
      {
        files::TestRoots partial(
            files::Roots{.resource = borrowed / "assets",
                         .cache = borrowed / "cache"});
        CHECK(files::get_save_path() == outer.save);
        CHECK(files::get_config_path() == outer.config);
        CHECK(files::get_cache_path() == borrowed / "cache");
        CHECK(files::get_roots().resource == borrowed / "assets");
        CHECK(files::write_string_atomic(files::get_cache_path() / "slot.txt",
                                         "borrowed-cache"));
      }
      // The caller named it, so the caller still has it.
      CHECK(files::read_string(borrowed / "cache" / "slot.txt") ==
            "borrowed-cache");
      CHECK(files::get_cache_path() == outer.cache);
    }
  }
  CHECK(same(files::get_roots(), want));
  check_sentinels(want, "real");

  {
    // Concurrent scopes. Barriers hold both scopes open across both rounds of
    // writes, so this can't pass by the threads taking turns.
    struct Result {
      files::Roots roots;
      fs::path root;
      std::string save, config, cache;
      fs::path resource;
    };
    std::vector<Result> results(2);
    std::barrier gate(2);
    auto worker = [&](int index) {
      files::TestRoots scope;
      results[index].root = scope.root;
      results[index].roots = files::get_roots();
      results[index].resource = files::get_resource_path("art", "hero.txt");
      gate.arrive_and_wait(); // both scopes are live
      const std::string tag = "thread" + std::to_string(index);
      (void)files::write_string_atomic(files::get_save_path() / "slot.txt",
                                       tag + "-save");
      (void)files::write_string_atomic(files::get_config_path() / "slot.txt",
                                       tag + "-config");
      (void)files::write_string_atomic(files::get_cache_path() / "slot.txt",
                                       tag + "-cache");
      gate.arrive_and_wait(); // both have written the same filenames
      results[index].save =
          files::read_string(files::get_save_path() / "slot.txt").value_or("");
      results[index].config =
          files::read_string(files::get_config_path() / "slot.txt").value_or("");
      results[index].cache =
          files::read_string(files::get_cache_path() / "slot.txt").value_or("");
      gate.arrive_and_wait();
    };
    std::thread a(worker, 0), b(worker, 1);
    a.join();
    b.join();

    CHECK(results[0].root != results[1].root);
    CHECK(results[0].roots.save != results[1].roots.save);
    CHECK(results[0].roots.cache != results[1].roots.cache);
    for (int i = 0; i < 2; i++) {
      const std::string tag = "thread" + std::to_string(i);
      CHECK(results[i].save == tag + "-save");
      CHECK(results[i].config == tag + "-config");
      CHECK(results[i].cache == tag + "-cache");
      CHECK(results[i].resource == want.resource / "art" / "hero.txt");
      CHECK(!fs::exists(results[i].root));
    }
    CHECK(same(files::get_roots(), want));
    check_sentinels(want, "real");
  }

  {
    // E2e roots cover the process, because a worker spawned after startup
    // has no scope of its own and mustn't reach the player's folders. A
    // thread that makes its own scope still wins.
    const fs::path job = fresh_dir("afh-roots-installed-");
    cleanup.push_back(job);
    setenv("E2E_TMPDIR", job.c_str(), 1);
    char *argv[] = {const_cast<char *>("game"), const_cast<char *>("--e2e"),
                    nullptr};
    CHECK(files::maybe_install_e2e_test_roots(2, argv));
    unsetenv("E2E_TMPDIR");
    const fs::path installed_root = files::active_test_roots->root;
    CHECK(installed_root.parent_path() == job);
    CHECK(files::get_cache_path() == installed_root / "cache");

    files::Roots seen_by_worker, seen_by_scoped;
    std::thread worker([&] { seen_by_worker = files::get_roots(); });
    worker.join();
    CHECK(seen_by_worker.save == installed_root / "save");
    CHECK(seen_by_worker.config == installed_root / "config");
    CHECK(seen_by_worker.cache == installed_root / "cache");
    CHECK(seen_by_worker.resource == want.resource);

    std::thread scoped([&] {
      files::TestRoots own;
      seen_by_scoped = files::get_roots();
    });
    scoped.join();
    CHECK(seen_by_scoped.save != installed_root / "save");
    CHECK(seen_by_scoped.cache != installed_root / "cache");
    CHECK(seen_by_scoped.resource == want.resource);
    check_sentinels(want, "real");
  }

  std::error_code ec;
  for (const fs::path &dir : cleanup)
    fs::remove_all(dir, ec);
  CHECK(!fs::exists(defaults.save) && !fs::exists(defaults.config) &&
        !fs::exists(defaults.cache) && !fs::exists(defaults.resource));

  printf("%d/%d checks passed\n", passed, run);
  if (passed != run) {
    printf("SOME TESTS FAILED!\n");
    return 1;
  }
  printf("ALL TESTS PASSED.\n");
  return 0;
}
