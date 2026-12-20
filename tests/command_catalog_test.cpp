#define AFTER_HOURS_USE_NONE 1
#define FMT_HEADER_ONLY
#include <afterhours/src/plugins/ui/command_menu.h>

#include <cassert>
#include <string>

using namespace afterhours;
using Chord = input::KeyChord;

enum class Cmd {
  Save,
  SaveAs,
  Print,
  Quit,
  Undo,
  Redo,
  FindPrevious,
  WordWrap,
  ThemeDark,
};

static bool contains(const std::vector<std::string> &lines, std::string_view needle) {
  for (const auto &line : lines)
    if (line.find(needle) != std::string::npos) return true;
  return false;
}

int main() {
  bool printer_ready = false;
  bool wrap = true;
  bool dark = false;
  const uint8_t ctrl = Chord::MOD_CTRL;
  const uint8_t ctrl_shift = static_cast<uint8_t>(Chord::MOD_CTRL | Chord::MOD_SHIFT);

  using Spec = command_catalog::CommandSpec<Cmd>;
  command_catalog::CommandCatalog<Cmd> catalog{{
      Spec{.id = Cmd::Save, .key = "save", .label = "Save", .category = "File",
           .description = "Write the document", .bindings = {Chord{keys::S, ctrl}}},
      Spec{.id = Cmd::SaveAs, .key = "save_as", .label = "Save As...",
           .category = "File", .description = "Write under a new name",
           .bindings = {Chord{keys::F12}}, .search_terms = {"rename", "copy"}},
      Spec{.id = Cmd::Print, .key = "print", .label = "Print...", .category = "File",
           .bindings = {Chord{keys::P, ctrl}},
           .enabled = [&] { return printer_ready; }},
      Spec{.id = Cmd::Quit, .key = "quit", .label = "Exit", .category = "File",
           .in_palette = false},
      Spec{.id = Cmd::Undo, .key = "undo", .label = "Undo", .category = "Edit",
           .bindings = {Chord{keys::Z, ctrl}, static_cast<input::GamepadButton>(7)}},
      Spec{.id = Cmd::Redo, .key = "redo", .label = "Redo", .category = "Edit",
           .bindings = {Chord{keys::Z, ctrl_shift}}},
      Spec{.id = Cmd::FindPrevious, .key = "find_previous", .label = "Find Previous",
           .category = "Edit",
           .bindings = {Chord{keys::G, ctrl_shift}, Chord{keys::F3, Chord::MOD_SHIFT}}},
      Spec{.id = Cmd::WordWrap, .key = "word_wrap", .label = "Word wrap",
           .category = "View", .checked = [&] { return wrap; }},
      Spec{.id = Cmd::ThemeDark, .key = "theme_dark", .label = "Dark",
           .category = "View", .checked = [&] { return dark; }, .radio = true},
  }};

  // Ctrl+Z beside Ctrl+Shift+Z isn't a conflict; suppression sorts them.
  assert(catalog.problems().empty());
  assert(catalog.find(Cmd::SaveAs)->key == "save_as");
  assert(catalog.find("save_as")->id == Cmd::SaveAs);
  assert(!catalog.find("nope"));

  auto file = command_catalog::menu_items(catalog, "File");
  assert(file.size() == 4);
  assert(file[0].label == "Save" && file[0].shortcut == "Ctrl+S");
  assert(file[1].label == "Save As..." && file[1].shortcut == "F12");
  assert(file[2].disabled);
  assert(file[3].shortcut.empty());
  assert(command_catalog::chosen_id<Cmd>(file, 1) == Cmd::SaveAs);
  file.insert(file.begin() + 2, ui::imm::MenuItem::sep());
  assert(!command_catalog::chosen_id<Cmd>(file, 2));
  assert(!command_catalog::chosen_id<Cmd>(file, -1));
  assert(!command_catalog::chosen_id<Cmd>(file, 99));
  assert(command_catalog::chosen_id<Cmd>(file, 3) == Cmd::Print);

  command_picker::Picker picker{catalog.picker_entries()};
  picker.refresh();
  // Print is disabled and Exit isn't a palette row, so neither lists.
  assert(picker.count() == 7);
  picker.query = "rename";
  picker.refresh();
  assert(picker.count() == 1);
  assert(picker.entry(0).command == "save_as");
  assert(picker.entry(0).shortcut == "F12");
  assert(picker.entry(0).description == "Write under a new name");
  assert(picker.entry(0).id == static_cast<int>(Cmd::SaveAs));
  picker.query = "print";
  picker.refresh();
  assert(picker.count() == 0);

  assert(catalog.search("rename") == std::vector<Cmd>{Cmd::SaveAs});
  assert(catalog.search("save") == (std::vector<Cmd>{Cmd::Save, Cmd::SaveAs}));
  assert(catalog.search("wrap") == std::vector<Cmd>{Cmd::WordWrap});
  assert(catalog.search("view") == (std::vector<Cmd>{Cmd::WordWrap, Cmd::ThemeDark}));
  assert(catalog.search("  ").size() == 9);
  assert(catalog.search("zzzz").empty());
  // Disabled commands still show up in settings, where you'd rebind them.
  assert(catalog.search("print") == std::vector<Cmd>{Cmd::Print});

  const auto mapping = catalog.input_mapping();
  assert(mapping.size() == 6);
  assert(mapping.at(static_cast<int>(Cmd::FindPrevious)).size() == 2);
  assert(!mapping.contains(static_cast<int>(Cmd::Quit)));
  assert(catalog.shortcut_text(Cmd::Undo, input::Device::Gamepad) == "Face down");

  // Predicates are read when a surface is built, not when the table is.
  printer_ready = true;
  wrap = false;
  dark = true;
  assert(!command_catalog::menu_items(catalog, "File")[2].disabled);
  picker.set_entries(catalog.picker_entries());
  picker.query = "print";
  picker.refresh();
  assert(picker.count() == 1);
  const auto view = command_catalog::menu_items(catalog, "View");
  assert(view[0].mark == ui::imm::MenuMark::Check && !view[0].checked);
  assert(view[1].mark == ui::imm::MenuMark::Radio && view[1].checked);

  // Rebinding moves the text everywhere, because no surface holds its own.
  assert(catalog.set_bindings(Cmd::SaveAs, {Chord{keys::S, ctrl_shift}}));
  assert(!catalog.set_bindings(static_cast<Cmd>(999), {Chord{keys::S, ctrl}}));
  assert(command_catalog::menu_items(catalog, "File")[1].shortcut == "Ctrl+Shift+S");
  picker.set_entries(catalog.picker_entries());
  picker.query = "rename";
  picker.refresh();
  assert(picker.count() == 1 && picker.entry(0).shortcut == "Ctrl+Shift+S");
  assert(catalog.shortcut_text(catalog.search("rename").front()) == "Ctrl+Shift+S");
  const auto rebound = catalog.input_mapping().at(static_cast<int>(Cmd::SaveAs));
  assert(rebound.size() == 1 && std::get<Chord>(rebound[0]).key == keys::S);
  assert(catalog.problems().empty());

  assert(catalog.binding_owner(Chord{keys::P, ctrl}) == Cmd::Print);
  assert(!catalog.binding_owner(Chord{keys::P, ctrl}, Cmd::Print));
  assert(!catalog.binding_owner(Chord{keys::Q, ctrl}));

  command_catalog::CommandCatalog<Cmd> broken{{
      Spec{.id = Cmd::Save, .key = "save", .label = "Save",
           .bindings = {Chord{keys::S, ctrl}, Chord{keys::S, ctrl}}},
      Spec{.id = Cmd::Save, .key = "save", .label = "Save again"},
      Spec{.id = Cmd::Print, .key = "print", .label = "Print",
           .bindings = {Chord{keys::S, ctrl}}},
      Spec{.id = Cmd::Undo, .key = "", .label = "", .bindings = {Chord{0}}},
      Spec{.id = Cmd::Redo, .key = "redo", .label = "Redo", .bindings = {Chord{keys::R}}},
      Spec{.id = Cmd::Quit, .key = "quit", .label = "Quit",
           .bindings = {Chord{keys::R, static_cast<uint8_t>(0)}}},
  }};
  const auto problems = broken.problems();
  assert(contains(problems, "duplicate id"));
  assert(contains(problems, "duplicate key 'save'"));
  assert(contains(problems, "'save' binds Ctrl+S twice"));
  assert(contains(problems, "Ctrl+S is bound to both 'save' and 'print'"));
  assert(contains(problems, "has no key"));
  assert(contains(problems, "has no label"));
  assert(contains(problems, "binding with no key"));
  // A bare R and an explicit no-modifiers R collect on the same presses.
  assert(contains(problems, "R is bound to both 'redo' and 'quit'"));

  // Entries written before the catalog existed still mean what they meant.
  command_picker::Picker old{{{"save", "Save document", "File", "Ctrl+S"}}};
  old.refresh();
  assert(old.count() == 1 && !old.entry(0).id && old.entry(0).search_terms.empty());
  return 0;
}
