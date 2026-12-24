#pragma once


#include "../e2e_testing/command_handlers.h"
#include "dock_workspace.h"

namespace afterhours {
namespace dock {

// The workspace must outlive the SystemManager.
template <typename Ctx>
inline void register_dock_commands(SystemManager &sm, Workspace<Ctx> &ws) {
  auto known = [&ws](testing::PendingE2ECommand &cmd, const std::string &id) {
    if (ws.defs.contains(id))
      return true;
    cmd.fail("dock: no panel '" + id + "'");
    return false;
  };
  testing::register_command(sm, "dock_overview",
                            [&ws](testing::PendingE2ECommand &cmd) {
                              ws.frame_all();
                              cmd.consume();
                            });
  testing::register_command(sm, "dock_reset_camera",
                            [&ws](testing::PendingE2ECommand &cmd) {
                              ws.reset_camera_history();
                              cmd.consume();
                            });
  testing::register_command<std::string>(
      sm, "dock_frame",
      [&ws, known](testing::PendingE2ECommand &cmd, std::string id) {
        if (!known(cmd, id))
          return;
        if (!ws.rects.contains(id)) {
          cmd.retry_with("dock_frame: '" + id + "' has no rect yet");
          return;
        }
        ws.frame_panel(id);
        ws.focused = id;
        cmd.consume();
      });
  testing::register_command<std::string>(
      sm, "dock_float",
      [&ws, known](testing::PendingE2ECommand &cmd, std::string id) {
        if (!known(cmd, id))
          return;
        auto it = ws.rects.find(id);
        ws.float_panel(id, it != ws.rects.end()
                               ? it->second
                               : RectangleType{80, 80, 360, 260});
        cmd.consume();
      });
  testing::register_command<std::string>(
      sm, "dock_close",
      [&ws, known](testing::PendingE2ECommand &cmd, std::string id) {
        if (known(cmd, id)) {
          ws.close_panel(id);
          cmd.consume();
        }
      });
  testing::register_command<std::string>(
      sm, "dock_expect_panel",
      [&ws](testing::PendingE2ECommand &cmd, std::string id) {
        const bool there =
            (ws.doc.root && ws.doc.root->contains(id)) || ws.is_floating(id);
        cmd.expect(there, "dock_expect_panel: '" + id +
                              "' is not in the layout (" +
                              serialize_doc(ws.doc) + ")");
      });
  testing::register_command<std::string>(
      sm, "dock_expect_focused",
      [&ws](testing::PendingE2ECommand &cmd, std::string id) {
        cmd.expect(ws.focused == id, "dock_expect_focused: focused is '" +
                                         ws.focused + "', expected '" + id +
                                         "'");
      });
  testing::register_command<std::string>(
      sm, "dock_expect_layout",
      [&ws](testing::PendingE2ECommand &cmd, std::string want) {
        const std::string got = serialize_doc(ws.doc);
        cmd.expect(got == want,
                   "dock_expect_layout: layout is " + got + ", expected " + want);
      });
}

} // namespace dock
} // namespace afterhours
