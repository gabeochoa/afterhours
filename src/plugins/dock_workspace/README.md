# Dock workspace

An opt-in dockable workspace (`afterhours::dock`), promoted from the Trellis
screens in wm_afterhours. Include `dock_workspace.h`, keep a
`dock::Workspace<Ctx>` in your screen, describe your panels and a starting
layout, and call `render(ctx, parent, area, dt)` each frame. Nothing is
registered for you and no other part of the library knows this exists.

You get one layout tree — splits, tab groups and leaves — plus a floating
layer, drag-to-dock with a preview that says what will happen, tabs that
reorder in their strip or drag out to split and float, divider resizing, a
camera that frames any panel and remembers where it has been, semantic-zoom
tiles for panels too small to draw, and `serialize_doc()` for saving the
layout. Panel state stays in your app keyed by panel id, so moving a panel
never loses what was in it.

Chrome comes from `ctx.theme`. `Style` lets you name a font, an accent or a
preview colour, and the toolbar takes the point where something else starts
owning the screen so it can slide clear of it. Escape and ctrl-wheel go
through `afterhours::input`; set `ws.escape_pressed` before rendering if your
app maps Escape through its own actions.

Script commands live in `dock_e2e.h`, separately, so the workspace does not
drag the e2e framework in with it: `dock::register_dock_commands(sm, ws)`
gives you `dock_frame`, `dock_float`, `dock_close`, `dock_overview` and the
matching `dock_expect_*` checks.

`dock_workspace_test` drives the tree on its own and then real pointer
sequences through `render()`.

This is not `imm::dock_panel`, and the two don't compete. A dock panel is one
resizable, collapsible panel on one edge of its container, with the caller
keeping its size; nesting calls is how an editor gets an outline and a
Problems strip. The workspace owns a whole layout tree that panels move
around inside, plus floating windows and a camera. Use the panel when the
layout is yours and the workspace when the layout is the user's.
