
#include <afterhours/src/plugins/vfs.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>

namespace fs = std::filesystem;
using afterhours::AssetPack;
namespace vfs = afterhours::vfs;

static int checks = 0;
static int failures = 0;

static void check(bool cond, const std::string &what) {
  checks++;
  if (!cond) {
    failures++;
    std::printf("  FAIL: %s\n", what.c_str());
  }
}

static void write_file(const fs::path &path, const std::string &text) {
  std::error_code ec;
  fs::create_directories(path.parent_path(), ec);
  std::ofstream out(path, std::ios::binary);
  out << text;
}

static int previous_calls = 0;
// Refusals make restoration observable after unmount.
static void *old_buffer(size_t n) {
  void *buf = std::malloc(n);
  std::memcpy(buf, "old", n);
  return buf;
}
static unsigned char *previous_data(const char *path, int *size) {
  previous_calls++;
  if (size)
    *size = 0;
  if (!std::strstr(path, "virtual.bin"))
    return nullptr;
  auto *buf = static_cast<unsigned char *>(old_buffer(3));
  if (size)
    *size = 3;
  return buf;
}
static char *previous_text(const char *path) {
  previous_calls++;
  if (!std::strstr(path, "virtual.txt"))
    return nullptr;
  return static_cast<char *>(old_buffer(4));
}

static std::string load_data(const char *path, int *size = nullptr) {
  int n = -1;
  unsigned char *data = raylib::LoadFileData(path, &n);
  if (size)
    *size = n;
  if (!data)
    return "<null>";
  std::string out(reinterpret_cast<const char *>(data),
                  static_cast<size_t>(n > 0 ? n : 0));
  raylib::UnloadFileData(data);
  return out;
}

static std::string load_text(const char *path) {
  char *text = raylib::LoadFileText(path);
  if (!text)
    return "<null>";
  std::string out(text);
  raylib::UnloadFileText(text);
  return out;
}

int main() {
  std::error_code ec;
  std::random_device rd;
  const fs::path tmp = fs::temp_directory_path(ec) /
                       ("afh_vfs_raylib_" + std::to_string(rd()) +
                        std::to_string(rd()));
  fs::create_directories(tmp);
  const fs::path old_cwd = fs::current_path();
  fs::current_path(tmp);

  const fs::path root = tmp / "game";
  write_file(root / "resources" / "shared.txt", "loose");
  write_file(root / "resources" / "loose_only.txt", "loose only");
  write_file(tmp / "elsewhere" / "save.txt", "a save outside the roots");
  fs::current_path(root);
  check(AssetPack::write((root / "assets.pak").string(),
                         {{"resources/shared.txt", {'p', 'a', 'c', 'k', 'e', 'd'}},
                          {"resources/pack_only.txt", {'i', 'n', ' ', 'p', 'a', 'c', 'k'}},
                          {"resources/empty.txt", {}},
                          {"resources/blob.bin", {0, 1, 0, 2}}}),
        "build the pack");

  vfs::Options options;
  options.explicit_pack = root / "assets.pak";
  options.loose_roots = {root};
  options.previous_raylib_data = previous_data;
  options.previous_raylib_text = previous_text;
  check(vfs::mount(options).mounted(), "mount it");

  int size = -1;
  check(load_data("resources/shared.txt", &size) == "packed" && size == 6,
        "raylib data loads come from the pack first, with the real size");
  check(load_text("resources/shared.txt") == "packed",
        "raylib text loads too");
  check(load_data("resources/loose_only.txt") == "loose only",
        "a loose file still loads through the callbacks");
  check(load_data("resources/blob.bin", &size) ==
                std::string("\0\1\0\2", 4) &&
            size == 4,
        "embedded NULs survive a data load");
  size = -1;
  check(load_data("resources/empty.txt", &size).empty() && size == 0,
        "an empty pack file is an allocation of zero bytes, not null");
  check(load_text("resources/empty.txt").empty(),
        "and empty text is an empty string");
  {
    char *text = raylib::LoadFileText("resources/pack_only.txt");
    check(text && std::string(text) == "in pack" && text[7] == '\0',
          "text buffers carry their terminator past the file bytes");
    raylib::UnloadFileText(text);
  }
  check(load_data("resources/nope.txt", &size) == "<null>" && size == 0,
        "a miss is null with a zeroed size");
  check(load_text("resources/nope.txt") == "<null>", "for text as well");

  const fs::path save = tmp / "elsewhere" / "save.txt";
  check(load_data("virtual.bin") == "old" && load_text("virtual.txt") == "old",
        "a miss chains to the loader the caller had before");
  check(load_text(save.string().c_str()) == "<null>",
        "and that loader's refusals stay final, as they were before");
  check(previous_calls > 0, "the earlier loader really ran");

  raylib::SetLoadFileDataCallback(nullptr);
  raylib::SetLoadFileTextCallback(nullptr);
  check(load_text("resources/shared.txt") == "loose",
        "cleared callbacks really do fall back to raylib's disk loader");
  check(vfs::install_raylib_callbacks() &&
            load_text("resources/shared.txt") == "packed",
        "install_raylib_callbacks puts the pack back in front");

  vfs::unmount();
  check(load_data("virtual.bin") == "old",
        "unmount restores the earlier loader");
  check(load_data("resources/loose_only.txt") == "<null>",
        "restored means restored: its refusals count again");

  vfs::Options plain;
  plain.explicit_pack = root / "assets.pak";
  plain.loose_roots = {root};
  check(vfs::mount(plain).mounted() &&
            load_text("resources/shared.txt") == "packed",
        "mount without an earlier loader");
  check(!vfs::read_text(save), "vfs:: itself refuses a save outside the roots");
  check(load_text(save.string().c_str()) == "a save outside the roots",
        "but raylib still loads it from disk, as it would without a pack");
  vfs::unmount();
  check(load_text("resources/shared.txt") == "loose",
        "unmount gives raylib its disk loader back");
  check(load_data("resources/pack_only.txt") == "<null>",
        "and the pack stops answering");

  fs::current_path(old_cwd);
  fs::remove_all(tmp, ec);
  std::printf("vfs_raylib_callbacks_test: %d/%d checks passed\n",
              checks - failures, checks);
  return failures ? 1 : 0;
}
