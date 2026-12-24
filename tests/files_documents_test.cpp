#include <afterhours/src/plugins/files.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

namespace fs = std::filesystem;

static int checks_run = 0;
static int checks_passed = 0;

static void check(bool cond, const std::string &what) {
  checks_run++;
  if (cond)
    checks_passed++;
  else
    fprintf(stderr, "  FAIL: %s\n", what.c_str());
}

int main() {
  using afterhours::files;

  const fs::path docs = files::get_documents_path();
  printf("  documents: %s\n", docs.string().c_str());
  check(!docs.empty(), "a documents path is set");
#if !defined(__EMSCRIPTEN__)
  const char *home = getenv("HOME");
  check(home && *home, "HOME is set");
  check(home && docs.string().rfind(home, 0) == 0,
        "the documents path is under the home directory");
  check(docs.filename() == "Documents" || docs.filename() == "documents",
        "it ends in the Documents folder");
#endif

  std::error_code ec;
  const fs::path base = fs::temp_directory_path(ec) / "afh-documents-probe";
  const fs::path desktop = files::get_desktop_path();
  printf("  desktop: %s\n", desktop.string().c_str());
#if defined(__EMSCRIPTEN__)
  check(desktop.empty(), "Emscripten has no desktop folder");
#else
  check(!desktop.empty(), "a desktop path is set");
  check(desktop != docs, "the desktop is not the documents folder");
#if defined(__APPLE__)
  check(desktop.filename() == "Desktop",
        "it ends in the Desktop folder");
#endif
#endif

  {
    files::TestRoots roots;
    files::init("afterhours-files-paths-test");
    const fs::path save = files::get_save_path();
    check(save == roots.save, "the scoped save folder is the root");
    const auto slot = files::get_save_path(fs::path("slots") / "one.json");
    check(slot && slot->filename() == "one.json" &&
              slot->parent_path().filename() == "slots",
          "a relative save path lands under the save folder");
    check(slot && files::path_within_root(
                      fs::weakly_canonical(fs::absolute(save, ec), ec), *slot),
          "and stays inside it");
    check(files::get_save_path(fs::path()).has_value(),
          "an empty relative path is the save folder");
    check(files::get_save_path(fs::path(".")).has_value(),
          "dot is the save folder");
    check(!files::get_save_path(fs::path("..") / "escape.json"),
          "dot-dot past the root is refused");
    check(!files::get_save_path(fs::path("a") / ".." / ".." / "escape.json"),
          "climbing back out through a child is refused");
    check(!files::get_save_path(fs::absolute(save, ec) / "abs.json"),
          "an absolute path is refused even when it points inside");
    const auto inside = files::get_save_path(fs::path("a") / ".." / "b.json");
    check(inside && inside->filename() == "b.json",
          "dot-dot that stays inside still resolves");
#if !defined(_WIN32)
    fs::create_directory_symlink(roots.temp, save / "link-out", ec);
    check(!ec, "the escaping symlink was planted");
    check(!files::get_save_path(fs::path("link-out") / "x.json"),
          "a symlink out of the save folder is refused");
#endif
  }

  fs::remove_all(base, ec);
  fs::create_directories(base / "has space", ec);
  const fs::path file = base / "has space" / "note.txt";
  { std::ofstream out(file); out << "x"; }
  check(fs::exists(file, ec), "the temp file exists");

  const auto cmd = files::reveal_command(file);
  check(cmd.has_value(), "reveal_command accepts an existing file");
  if (cmd) {
    printf("  reveal_cmd: %s", (*cmd)[0].c_str());
    for (size_t i = 1; i < cmd->size(); ++i)
      printf(" %s", (*cmd)[i].c_str());
    printf("\n");
  }
#if defined(__APPLE__)
  check(cmd && cmd->size() == 3 && (*cmd)[0] == "open" && (*cmd)[1] == "-R" &&
            (*cmd)[2] == file.string(),
        "macOS reveals via open -R, even with spaces in the path");
#elif defined(_WIN32)
  check(cmd && !cmd->empty() && cmd->back().find(file.string()) !=
                                   std::string::npos,
        "Windows reveals via explorer /select");
#elif !defined(__EMSCRIPTEN__)
  check(cmd && cmd->size() == 2 && (*cmd)[0] == "xdg-open" &&
            (*cmd)[1] == (base / "has space").string(),
        "Linux opens the file's folder via xdg-open");
#endif

  const auto dircmd = files::reveal_command(file.parent_path());
  check(dircmd.has_value(), "reveal_command accepts an existing directory");
  check(!files::reveal_command(base / "missing.txt").has_value(),
        "reveal_command rejects a missing path");
  check(!files::reveal(base / "missing.txt"),
        "reveal rejects a missing path (and pops nothing)");

  fs::remove_all(base, ec);
  printf("%d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}
