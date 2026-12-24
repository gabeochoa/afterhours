#pragma once

// Batch card baking: every model under a folder, in one process and one GL
// context. hoc_bake used to take a model per run, so a few hundred models
// paid window start-up a few hundred times and the loop around it lived in
// whichever game needed the cards.
//
// Serial, deliberately. raylib's LoadModel uploads meshes and textures to
// the current GL context rather than only decoding them, and bake() renders
// through that same context, so there's no decode half to hand to other
// threads without writing a second loader. One context removes the start-up
// cost, which was the part actually hurting.
//
// Needs a GL context before you call bake_folder(), hidden window or
// headless; it neither opens one nor closes one.

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <format>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <afterhours/src/plugins/house_of_cards.h>

namespace afterhours::house_of_cards::batch {

struct Options {
  std::filesystem::path input;
  std::filesystem::path output;
  // {stem} is the model file's name without its extension, {category} the
  // folder holding it relative to the input ("kaykit", "props__small", or
  // the input folder's own name for a model at the top). A slash in the
  // pattern makes subdirectories.
  std::string pattern = "{category}__{stem}";
  int grid = 16;
  int tile = 64;
};

struct Entry {
  std::filesystem::path model;
  std::filesystem::path prefix; // where the bake went, or would have
  bool ok = false;
  std::string error;
};

struct Result {
  std::vector<Entry> entries; // deterministic order, failures included
  std::string error;          // the run itself was wrong, so nothing baked

  [[nodiscard]] int baked() const {
    return static_cast<int>(
        std::count_if(entries.begin(), entries.end(),
                      [](const Entry &e) { return e.ok; }));
  }
  [[nodiscard]] int failed() const {
    return static_cast<int>(entries.size()) - baked();
  }
};

// What raylib's LoadModel reads. Anything else in the folder — textures,
// .bin sidecars, licences — isn't a model and isn't a failure either.
inline bool is_model(const std::filesystem::path &path) {
  std::string ext = path.extension().string();
  std::transform(ext.begin(), ext.end(), ext.begin(),
                 [](unsigned char c) { return std::tolower(c); });
  return ext == ".glb" || ext == ".gltf" || ext == ".obj" || ext == ".m3d" ||
         ext == ".iqm" || ext == ".vox";
}

// Sorted by path, so two runs over the same folder bake in the same order
// and a diff of their output means something.
inline std::vector<std::filesystem::path>
find_models(const std::filesystem::path &input) {
  std::vector<std::filesystem::path> out;
  std::error_code ec;
  for (const auto &entry : std::filesystem::recursive_directory_iterator(
           input, std::filesystem::directory_options::skip_permission_denied,
           ec))
    if (entry.is_regular_file(ec) && is_model(entry.path()))
      out.push_back(entry.path());
  std::sort(out.begin(), out.end());
  return out;
}

// Nothing, with `error` naming the placeholder, for a pattern this can't
// expand. Checked before any baking starts rather than at model 200.
inline std::optional<std::string> expand_pattern(std::string_view pattern,
                                                 std::string_view stem,
                                                 std::string_view category,
                                                 std::string &error) {
  std::string out;
  for (size_t i = 0; i < pattern.size();) {
    if (pattern[i] != '{') {
      out += pattern[i++];
      continue;
    }
    const size_t close = pattern.find('}', i);
    if (close == std::string_view::npos) {
      error = std::format("pattern '{}' has an unclosed '{{'", pattern);
      return std::nullopt;
    }
    const std::string_view name = pattern.substr(i + 1, close - i - 1);
    if (name == "stem") out += stem;
    else if (name == "category") out += category;
    else {
      error = std::format("pattern '{}' uses {{{}}}; the placeholders are "
                          "{{stem}} and {{category}}",
                          pattern, name);
      return std::nullopt;
    }
    i = close + 1;
  }
  if (out.empty()) {
    error = "the pattern expands to an empty name";
    return std::nullopt;
  }
  return out;
}

inline std::string category_of(const std::filesystem::path &input,
                               const std::filesystem::path &model) {
  const std::filesystem::path parent =
      std::filesystem::relative(model.parent_path(), input);
  if (parent.empty() || parent == ".") {
    // A model at the top still gets a category, so one pattern covers a
    // folder that mixes loose models with category folders.
    const std::string name = input.lexically_normal().filename().string();
    return name.empty() ? "models" : name;
  }
  std::string out;
  for (const auto &part : parent) {
    if (!out.empty()) out += "__";
    out += part.string();
  }
  return out;
}

// Bakes what it can and keeps going: one broken export in a folder of 340
// shouldn't cost you the other 339, and the entry says which one it was.
// `progress` runs after each model, for a tool that wants to print as it goes
// instead of at the end.
inline Result bake_folder(const Options &options,
                          const std::function<void(const Entry &)> &progress = {}) {
  Result result;
  if (!std::filesystem::is_directory(options.input)) {
    result.error = std::format("'{}' isn't a folder", options.input.string());
    return result;
  }
  if (options.grid < 2 || options.tile <= 0) {
    result.error = "grid needs to be at least 2 and tile at least 1";
    return result;
  }
  {
    std::string error;
    if (!expand_pattern(options.pattern, "stem", "category", error)) {
      result.error = error;
      return result;
    }
  }
  const auto models = find_models(options.input);
  if (models.empty()) {
    result.error = std::format("no models under '{}'", options.input.string());
    return result;
  }
  std::error_code ec;
  std::filesystem::create_directories(options.output, ec);
  if (ec) {
    result.error = std::format("can't create '{}': {}",
                               options.output.string(), ec.message());
    return result;
  }

  for (const auto &model : models) {
    Entry entry;
    entry.model = model;
    std::string error;
    const auto name = expand_pattern(options.pattern, model.stem().string(),
                                     category_of(options.input, model), error);
    entry.prefix = options.output / *name;
    const auto clash = std::find_if(
        result.entries.begin(), result.entries.end(),
        [&](const Entry &e) { return e.prefix == entry.prefix; });
    if (clash != result.entries.end()) {
      // Two models, one name. Overwriting would leave a bake that belongs to
      // whichever model happened to sort last.
      entry.error = std::format("same output name as '{}'; put {{category}} "
                                "in the pattern",
                                clash->model.string());
    } else {
      raylib::Model loaded = raylib::LoadModel(model.string().c_str());
      if (loaded.meshCount == 0) {
        entry.error = "raylib loaded no meshes";
      } else {
        std::filesystem::create_directories(entry.prefix.parent_path(), ec);
        Baked baked = bake(loaded, options.grid, options.tile);
        entry.ok = save(baked, entry.prefix.string());
        if (!entry.ok)
          entry.error =
              std::format("couldn't write '{}.*'", entry.prefix.string());
        unload(baked);
      }
      raylib::UnloadModel(loaded);
    }
    result.entries.push_back(entry);
    if (progress) progress(result.entries.back());
  }
  return result;
}

} // namespace afterhours::house_of_cards::batch
