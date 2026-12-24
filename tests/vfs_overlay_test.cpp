// The APAK footer and the VFS overlay in front of loose files.
//
// Everything here runs in temporary directories the test builds itself.
// Discovery roots are injected throughout, so the embedded, bundle, and
// sidecar layouts are real files on disk without any of them being the
// running binary. This test builds on the none backend; the raylib
// callbacks have their own test because they need the real raylib.

#include <afterhours/src/plugins/vfs.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using afterhours::AssetPack;
using afterhours::files;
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

static std::vector<std::uint8_t> bytes_of(const std::string &text) {
  return {text.begin(), text.end()};
}

static void write_file(const fs::path &path, const std::string &text) {
  std::error_code ec;
  fs::create_directories(path.parent_path(), ec);
  std::ofstream out(path, std::ios::binary);
  out << text;
}

static std::vector<std::uint8_t> read_file(const fs::path &path) {
  std::ifstream in(path, std::ios::binary);
  return {(std::istreambuf_iterator<char>(in)),
          std::istreambuf_iterator<char>()};
}

static std::string joined(const std::vector<std::string> &items) {
  std::string out;
  for (const std::string &item : items)
    out += (out.empty() ? "" : ",") + item;
  return out;
}

// A pack built byte by byte, for the packs the writer rightly refuses.
static std::vector<std::uint8_t>
craft(const std::vector<std::pair<std::string, std::string>> &entries,
      std::uint32_t version = 1, std::int64_t offset_shift = 0) {
  std::vector<std::uint8_t> out{'A', 'P', 'A', 'K'};
  auto u32 = [&](std::uint32_t v) {
    for (int i = 0; i < 4; i++)
      out.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
  };
  auto u64 = [&](std::uint64_t v) {
    for (int i = 0; i < 8; i++)
      out.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
  };
  u32(version);
  u32(static_cast<std::uint32_t>(entries.size()));
  std::uint64_t cursor = 12;
  for (const auto &[name, _] : entries)
    cursor += 4 + name.size() + 16;
  for (const auto &[name, data] : entries) {
    u32(static_cast<std::uint32_t>(name.size()));
    out.insert(out.end(), name.begin(), name.end());
    u64(static_cast<std::uint64_t>(static_cast<std::int64_t>(cursor) +
                                   offset_shift));
    u64(data.size());
    cursor += data.size();
  }
  for (const auto &[_, data] : entries)
    out.insert(out.end(), data.begin(), data.end());
  return out;
}

static void write_bytes(const fs::path &path,
                        const std::vector<std::uint8_t> &bytes) {
  std::error_code ec;
  fs::create_directories(path.parent_path(), ec);
  std::ofstream out(path, std::ios::binary);
  out.write(reinterpret_cast<const char *>(bytes.data()),
            static_cast<std::streamsize>(bytes.size()));
}

static bool make_pack(const fs::path &path, const std::string &key,
                      const std::string &text) {
  std::error_code ec;
  fs::create_directories(path.parent_path(), ec);
  return AssetPack::write(path.string(), {{key, bytes_of(text)}});
}

int main() {
  std::error_code ec;
  std::random_device rd;
  const fs::path tmp = fs::temp_directory_path(ec) /
                       ("afh_vfs_overlay_" + std::to_string(rd()) +
                        std::to_string(rd()));
  fs::create_directories(tmp);
  const fs::path old_cwd = fs::current_path();
  fs::current_path(tmp);

  // ---- APAK bytes -------------------------------------------------------
  // The same golden pack lives in tools/test_pack_assets.py. Two writers in
  // two languages only agree while both tests hold them to these bytes.
  const std::vector<std::uint8_t> golden = {
      0x41, 0x50, 0x41, 0x4b, 0x01, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00,
      0x05, 0x00, 0x00, 0x00, 0x61, 0x2e, 0x74, 0x78, 0x74, 0x42, 0x00, 0x00,
      0x00, 0x00, 0x00, 0x00, 0x00, 0x05, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
      0x00, 0x09, 0x00, 0x00, 0x00, 0x64, 0x69, 0x72, 0x2f, 0x62, 0x2e, 0x62,
      0x69, 0x6e, 0x47, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x03, 0x00,
      0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x68, 0x65, 0x6c, 0x6c, 0x6f, 0x00,
      0xff, 0x0a};
  {
    const fs::path path = tmp / "golden.pak";
    check(AssetPack::write(path.string(),
                           {{"a.txt", bytes_of("hello")},
                            {"dir/b.bin", {0x00, 0xff, 0x0a}}}),
          "write the golden pack");
    check(read_file(path) == golden,
          "plain packs are byte-for-byte the original APAK v1, no footer");
    write_bytes(tmp / "golden_raw.pak", golden);
    AssetPack pack;
    check(pack.open((tmp / "golden_raw.pak").string()) && !pack.has_footer() &&
              pack.pack_offset() == 0 && pack.pack_length() == golden.size(),
          "the golden bytes open as a plain pack");
    check(pack.read_text("a.txt") == "hello", "golden text reads back");
    check(pack.read("dir//./b.bin") ==
              std::vector<std::uint8_t>({0x00, 0xff, 0x0a}),
          "lookups normalize, and binary bytes survive");
  }

  // ---- Keys -------------------------------------------------------------
  {
    auto norm = [](const std::string &s) { return AssetPack::normalize_key(s); };
    check(norm("resources\\levels\\a.json") == "resources/levels/a.json",
          "backslashes become slashes");
    check(norm("./a/././b") == "a/b", "dots and empty segments drop out");
    check(norm("a/b/../c") == "a/c", "an internal .. resolves");
    check(!norm("../a") && !norm("a/../../b"), "traversal above root refused");
    check(!norm("/a") && !norm("\\\\server\\a") && !norm("C:/a") &&
              !norm("c:a"),
          "absolute, UNC, and drive paths refused");
    check(!norm("") && !norm(".") && !norm(std::string("a\0b", 3)),
          "empty, root, and NUL keys refused");
    check(AssetPack::normalize_key(".", true) == "",
          "the root names itself when allowed");
    check(!AssetPack::write((tmp / "bad.pak").string(),
                            {{"../escape", bytes_of("x")}}),
          "the writer refuses a traversal key");
    check(!AssetPack::write((tmp / "bad.pak").string(),
                            {{"a/b", bytes_of("x")}, {"a/./b", bytes_of("y")}}),
          "duplicates count after normalization");
  }

  // ---- Packs the reader refuses -----------------------------------------
  {
    AssetPack pack;
    check(pack.try_open((tmp / "missing.pak").string()) ==
              AssetPack::OpenStatus::Missing,
          "a missing pack is Missing");
    write_file(tmp / "notes.txt", "just some notes, honestly");
    check(pack.try_open((tmp / "notes.txt").string()) ==
              AssetPack::OpenStatus::NotAPack,
          "a file without the magic is NotAPack, so discovery moves on");
    write_bytes(tmp / "v2.pak", craft({{"a", "x"}}, 2));
    check(pack.try_open((tmp / "v2.pak").string()) ==
              AssetPack::OpenStatus::Unsupported,
          "a newer version says Unsupported, not corrupt");
    write_bytes(tmp / "traversal.pak", craft({{"../a", "x"}}));
    check(!pack.open((tmp / "traversal.pak").string()),
          "a hand-made traversal entry refuses the whole pack");
    write_bytes(tmp / "into_header.pak", craft({{"a", "xyz"}}, 1, -8));
    check(!pack.open((tmp / "into_header.pak").string()),
          "data pointing into the index is refused");
    write_bytes(tmp / "past_end.pak", craft({{"a", "xyz"}}, 1, 40));
    check(!pack.open((tmp / "past_end.pak").string()),
          "data past the pack is refused");
    std::vector<std::uint8_t> huge = craft({{"a", "x"}});
    huge[12] = huge[13] = huge[14] = huge[15] = 0xFF; // name_len
    write_bytes(tmp / "huge_name.pak", huge);
    check(!pack.open((tmp / "huge_name.pak").string()),
          "an enormous name length is bounded before it allocates");
    std::vector<std::uint8_t> truncated = craft({{"a.txt", "hello"}});
    truncated.resize(18);
    write_bytes(tmp / "truncated.pak", truncated);
    check(!pack.open((tmp / "truncated.pak").string()),
          "a truncated index is refused");
  }

  // ---- Embedded packs -----------------------------------------------------
  {
    const fs::path exe = tmp / "game_copy";
    std::string prefix = "FAKE-EXECUTABLE";
    prefix.append(5000, '\x7f');
    prefix += "APAKFTR1"; // the footer magic as ordinary bytes, far from EOF
    prefix.append(300, 'z');
    write_file(exe, prefix);
    AssetPack probe;
    check(probe.try_open(exe.string()) == AssetPack::OpenStatus::NotAPack,
          "incidental footer magic inside a binary isn't an overlay");
    check(AssetPack::append_to(
              exe.string(), {{"resources/a.txt", bytes_of("embedded")},
                             {"resources/empty", {}}}),
          "append a pack to a copy of a file");
    AssetPack pack;
    check(pack.open(exe.string()) && pack.has_footer() &&
              pack.pack_offset() == prefix.size(),
          "the footer locates the appended pack");
    check(pack.pack_length() + prefix.size() + AssetPack::FOOTER_SIZE ==
              fs::file_size(exe),
          "the footer length covers the pack and nothing else");
    check(pack.read_text("resources/a.txt") == "embedded",
          "embedded entries read at their real offset");
    check(pack.read("resources/empty") == std::vector<std::uint8_t>{},
          "an empty embedded file is present, not missing");
    const std::vector<std::uint8_t> whole = read_file(exe);
    check(std::string(whole.begin(), whole.begin() + prefix.size()) == prefix,
          "appending didn't touch the executable bytes");
    check(!AssetPack::append_to(exe.string(), {{"b", bytes_of("x")}}),
          "a copy that already carries a pack won't take a second");

    // A signer appends its own bytes after the overlay.
    {
      std::ofstream out(exe, std::ios::binary | std::ios::app);
      out << std::string(4096, 's');
    }
    AssetPack signed_pack;
    check(signed_pack.open(exe.string()) &&
              signed_pack.read_text("resources/a.txt") == "embedded",
          "the tail scan finds a footer that isn't at EOF");

    // A footer at EOF with broken bounds is damage, not coincidence.
    std::vector<std::uint8_t> broken = read_file(tmp / "golden.pak");
    const std::string magic = "APAKFTR1";
    broken.insert(broken.end(), magic.begin(), magic.end());
    broken.resize(broken.size() + 16, 0xFF);
    write_bytes(tmp / "broken_footer.bin", broken);
    check(pack.try_open((tmp / "broken_footer.bin").string()) ==
              AssetPack::OpenStatus::Invalid,
          "a damaged footer at EOF is Invalid");
    check(!AssetPack::append_to((tmp / "golden.pak").string(),
                                {{"b", bytes_of("x")}}),
          "a plain pack won't take an overlay either");
    check(!AssetPack::append_to((tmp / "no_such_binary").string(),
                                {{"b", bytes_of("x")}}),
          "appending needs an existing copy to append to");
  }

  // ---- Discovery ----------------------------------------------------------
  auto mount_exe = [&](const fs::path &exe,
                       const fs::path &loose = {}) {
    vfs::Options options;
    options.executable_path = exe;
    if (!loose.empty())
      options.loose_roots = {loose};
    return vfs::mount(options);
  };
  {
    // Embedded beats the sidecar beside it.
    const fs::path dir = tmp / "embedded_case";
    write_file(dir / "game", std::string(2000, 'e'));
    check(AssetPack::append_to((dir / "game").string(),
                               {{"who", bytes_of("embedded")}}),
          "build the embedded case");
    check(make_pack(dir / "assets.pak", "who", "sidecar"), "its sidecar too");
    const auto result = mount_exe(dir / "game", dir);
    check(result.mounted() && result.source == vfs::MountSource::Embedded &&
              vfs::read_text("who") == "embedded",
          "an embedded overlay beats a sidecar");
    check(vfs::mounted_path() == dir / "game" && vfs::entry_count() == 1,
          "the mounted pack names itself");

    // An explicit pack beats both, and a named pack that isn't there
    // doesn't quietly become the sidecar.
    check(make_pack(dir / "chosen.pak", "who", "explicit"), "a chosen pack");
    vfs::Options options;
    options.explicit_pack = dir / "chosen.pak";
    options.executable_path = dir / "game";
    options.loose_roots = {dir};
    check(vfs::mount(options).source == vfs::MountSource::Explicit &&
              vfs::read_text("who") == "explicit",
          "an explicit pack beats the embedded one");
    options.explicit_pack = dir / "gone.pak";
    const auto gone = vfs::mount(options);
    check(gone.status == vfs::MountStatus::NoPack &&
              gone.source == vfs::MountSource::Explicit && !vfs::is_mounted(),
          "a missing explicit pack falls through to nothing");
    write_file(dir / "junk.pak", "not a pack at all, just words");
    options.explicit_pack = dir / "junk.pak";
    check(vfs::mount(options).status == vfs::MountStatus::Invalid,
          "an explicit file that isn't a pack is Invalid");
  }
  {
    // A macOS bundle, recognised by Contents/MacOS.
    const fs::path app = tmp / "bundle_case" / "Game.app" / "Contents";
    write_file(app / "MacOS" / "game", std::string(1000, 'g'));
    check(make_pack(app / "Resources" / "assets.pak", "who", "bundle"),
          "build the bundle pack");
    check(make_pack(app / "MacOS" / "assets.pak", "who", "sidecar"),
          "and a sidecar that should lose");
    const auto result = mount_exe(app / "MacOS" / "game", tmp / "bundle_case");
    check(result.source == vfs::MountSource::Bundle &&
              vfs::read_text("who") == "bundle",
          "Contents/Resources/assets.pak beats the sidecar");

    // A directory that merely happens to be called MacOS isn't a bundle.
    const fs::path fake = tmp / "fake_bundle" / "MacOS";
    write_file(fake / "game", std::string(100, 'g'));
    check(make_pack(tmp / "fake_bundle" / "Resources" / "assets.pak", "who",
                    "resources"),
          "a Resources dir outside Contents");
    check(make_pack(fake / "assets.pak", "who", "sidecar"), "its sidecar");
    check(mount_exe(fake / "game", tmp / "fake_bundle").source ==
                  vfs::MountSource::Sidecar &&
              vfs::read_text("who") == "sidecar",
          "MacOS outside Contents falls to the sidecar");

    // A shipped pack that can't be read stops discovery. Serving the
    // sidecar's different assets would be worse than saying so.
    write_file(app / "Resources" / "assets.pak", "corrupted in transit");
    const auto corrupt = mount_exe(app / "MacOS" / "game", tmp / "bundle_case");
    check(corrupt.status == vfs::MountStatus::Invalid &&
              corrupt.source == vfs::MountSource::Bundle && !vfs::is_mounted(),
          "a corrupt bundle pack doesn't become the sidecar");
  }
  {
    const fs::path dir = tmp / "dev_case";
    write_file(dir / "game", std::string(100, 'g'));
    write_file(dir / "resources" / "a.txt", "loose");
    const auto result = mount_exe(dir / "game", dir);
    check(result.status == vfs::MountStatus::NoPack && !result.mounted(),
          "a checkout with no pack says NoPack, which isn't an error");
    check(vfs::read_text("resources/a.txt") == "loose",
          "and its reads still work loose with the roots it was given");
    check(make_pack(dir / "assets.pak", "resources/a.txt", "packed"),
          "now give it a sidecar");
    vfs::Options options;
    options.executable_path = dir / "game";
    options.loose_roots = {dir};
    options.discover = false;
    check(vfs::mount(options).status == vfs::MountStatus::NoPack &&
              vfs::read_text("resources/a.txt") == "loose",
          "discover=false never picks up a stray sidecar");
    options.discover = true;
    options.pack_name = "other.pak";
    check(vfs::mount(options).status == vfs::MountStatus::NoPack,
          "the sidecar name is the caller's to choose");
  }

  // ---- Overlay reads ------------------------------------------------------
  const fs::path root = tmp / "overlay";
  const fs::path second = tmp / "overlay_second";
  write_file(root / "resources" / "a.txt", "loose a");
  write_file(root / "resources" / "only_loose.txt", "loose only");
  write_file(root / "resources" / "levels" / "x.json", "loose x");
  write_file(root / "resources" / "levels" / "loose_dir" / "y.json", "y");
  write_file(root / "resources" / "notes.md", "notes");
  fs::create_directories(root / "resources" / "empty_dir");
  write_file(second / "resources" / "a.txt", "second a");
  write_file(second / "resources" / "second.txt", "second only");
  write_file(tmp / "outside.txt", "outside every root");
  {
    const fs::path pack_path = root / "assets.pak";
    check(AssetPack::write(pack_path.string(),
                           {{"resources/a.txt", bytes_of("packed a")},
                            {"resources/levels/b.json", bytes_of("packed b")},
                            {"resources/levels/pack_dir/z.json", bytes_of("z")},
                            {"resources/pack_empty", {}},
                            {"resources/blob.bin", {0, 1, 0, 2}}}),
          "build the overlay pack");
    vfs::Options options;
    options.explicit_pack = pack_path;
    options.loose_roots = {root, second};
    check(vfs::mount(options).mounted(), "mount the overlay");

    check(vfs::read_text("resources/a.txt") == "packed a",
          "the pack answers before the loose file of the same name");
    check(vfs::read_text("resources/only_loose.txt") == "loose only",
          "a file the pack doesn't carry falls back loose");
    check(vfs::read_text("resources/second.txt") == "second only",
          "and later loose roots answer too");
    check(vfs::read_bytes("resources/blob.bin") ==
              std::vector<std::uint8_t>({0, 1, 0, 2}),
          "binary pack bytes come back whole");
    check(vfs::read_text("resources/pack_empty") == "",
          "an empty pack file reads as empty");
    check(!vfs::read_text("resources/nope.txt"), "a miss is nullopt");
    check(vfs::read_text("resources\\a.txt") == "packed a" &&
              vfs::read_text("./resources/levels/../a.txt") == "packed a",
          "read paths normalize the same way keys do");

    check(vfs::exists("resources/a.txt") && vfs::exists("resources/levels") &&
              vfs::exists("resources/levels/pack_dir") &&
              vfs::exists("resources/empty_dir"),
          "exists covers files and directories on both sides");
    check(!vfs::exists("resources/nope") && !vfs::exists(""),
          "exists says no to a miss and to nothing at all");
    check(vfs::dir_exists(".") && vfs::dir_exists("resources/levels/") &&
              !vfs::dir_exists("resources/a.txt"),
          "dir_exists knows the root, trailing slashes, and files");

    check(joined(vfs::list_files("resources")) ==
              "resources/a.txt,resources/blob.bin,resources/notes.md,"
              "resources/only_loose.txt,resources/pack_empty,"
              "resources/second.txt",
          "list_files merges both sides, sorted, one entry per name: " +
              joined(vfs::list_files("resources")));
    check(joined(vfs::list_files("resources", ".txt")) ==
              "resources/a.txt,resources/only_loose.txt,resources/second.txt",
          "the suffix filter applies across the merge");
    check(joined(vfs::list_files("resources/levels")) ==
              "resources/levels/b.json,resources/levels/x.json",
          "immediate children only");
    check(joined(vfs::list_subdirs("resources/levels")) ==
              "resources/levels/loose_dir,resources/levels/pack_dir",
          "subdirectories merge too");
    check(joined(vfs::list_subdirs("resources")) ==
              "resources/empty_dir,resources/levels",
          "an empty loose directory still lists, though APAK can't hold one");
    check(vfs::list_files("resources/nope").empty() &&
              vfs::list_subdirs("../").empty(),
          "a missing or escaping directory lists nothing");

    // Absolute paths under a loose root are the same keys. This is the
    // bundle case in miniature: files:: hands back a canonical path and
    // the pack entry still answers it.
    check(vfs::read_text(root / "resources" / "a.txt") == "packed a",
          "an absolute path under a root hits the pack");
    check(vfs::read_text(second / "resources" / "second.txt") == "second only",
          "under any of the roots");
    check(!vfs::read_text(tmp / "outside.txt") &&
              !vfs::exists(tmp / "outside.txt"),
          "an absolute path outside every root is refused");
    check(!vfs::read_text("../outside.txt") &&
              !vfs::read_text("resources/../../outside.txt"),
          "traversal is refused even though the file is right there");

    // A symlink out of the root isn't part of the overlay; one that stays
    // inside is an ordinary loose file.
    std::error_code link_ec;
    fs::create_symlink(tmp / "outside.txt", root / "resources" / "escape.txt",
                       link_ec);
    fs::create_symlink(root / "resources" / "only_loose.txt",
                       root / "resources" / "alias.txt", link_ec);
    if (!link_ec) {
      check(!vfs::read_text("resources/escape.txt") &&
                !vfs::exists("resources/escape.txt"),
            "a loose symlink that escapes its root isn't followed");
      check(joined(vfs::list_files("resources", ".txt")).find("escape") ==
                std::string::npos,
            "and it doesn't list either");
      check(vfs::read_text("resources/alias.txt") == "loose only",
            "a symlink that stays inside still reads");
    }

    check(!vfs::install_raylib_callbacks(),
          "the none backend says raylib callbacks aren't available");
  }

  // ---- files:: callbacks --------------------------------------------------
  {
    vfs::unmount(); // the overlay owns the callbacks while it's mounted
    files::set_load_file_data_callback(
        [](const fs::path &p) -> std::optional<std::vector<std::uint8_t>> {
          if (p.string().ends_with("virtual.bin"))
            return std::vector<std::uint8_t>{9, 9};
          return std::nullopt;
        });
    files::set_load_file_text_callback(
        [](const fs::path &p) -> std::optional<std::string> {
          if (p.string().ends_with("virtual.txt"))
            return std::string("from the earlier callback");
          return std::nullopt;
        });
    vfs::Options options;
    options.explicit_pack = root / "assets.pak";
    options.loose_roots = {root};
    check(vfs::mount(options).mounted(), "mount over an existing callback");
    check(files::read_string("resources/a.txt") == "packed a",
          "files:: reads serve the pack");
    check(files::file_exists("resources/levels/b.json"),
          "files::file_exists sees a pack-only file");
    check(files::read_string("virtual.txt") == "from the earlier callback" &&
              files::read_bytes("virtual.bin") ==
                  std::vector<std::uint8_t>({9, 9}),
          "a miss chains to the callback that was there before");
    vfs::unmount();
    check(files::read_string("virtual.txt") == "from the earlier callback",
          "unmount puts the earlier callback back");
    check(!files::read_string("resources/levels/b.json"),
          "and the pack is gone from files:: too");
    check(vfs::read_text("resources/a.txt") == "loose a",
          "loose roots survive an unmount");
    files::set_load_file_data_callback(nullptr);
    files::set_load_file_text_callback(nullptr);

    vfs::Options quiet;
    quiet.explicit_pack = root / "assets.pak";
    quiet.loose_roots = {root};
    quiet.install_files_callbacks = false;
    quiet.install_raylib_callbacks = false;
    check(vfs::mount(quiet).mounted() &&
              !files::read_string("resources/levels/b.json") &&
              vfs::read_text("resources/a.txt") == "packed a",
          "a caller can take the overlay without the callbacks");
    vfs::unmount();
  }

  // ---- A pack damaged after mounting --------------------------------------
  {
    const fs::path dir = tmp / "broken_case";
    write_file(dir / "resources" / "a.txt", "stale loose copy");
    check(AssetPack::write((dir / "assets.pak").string(),
                           {{"resources/pad", std::vector<std::uint8_t>(4000, 1)},
                            {"resources/a.txt", bytes_of("packed a")}}),
          "build a pack to damage");
    vfs::Options options;
    options.explicit_pack = dir / "assets.pak";
    options.loose_roots = {dir};
    check(vfs::mount(options).mounted(), "mount it whole");
    fs::resize_file(dir / "assets.pak", 2000);
    check(!vfs::read_text("resources/a.txt"),
          "an entry the pack can no longer read isn't replaced by the "
          "stale loose copy");
    vfs::unmount();
  }

  check(!files::get_executable_path().empty() &&
            files::get_executable_path().parent_path() ==
                files::get_executable_dir(),
        "files:: knows the running executable, not just its directory");

  fs::current_path(old_cwd);
  fs::remove_all(tmp, ec);
  std::printf("vfs_overlay_test: %d/%d checks passed\n", checks - failures,
              checks);
  return failures ? 1 : 0;
}
