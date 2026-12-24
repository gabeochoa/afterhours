# Dock workspace

Opt-in dockable workspace (`afterhours::dock`), promoted from the Trellis
screens in wm_afterhours. Include `dock_workspace.h`, keep a
`dock::Workspace<Ctx>` in your screen, describe panels and a starting layout,
and call `render(ctx, parent, area, dt)` each frame. Nothing registers itself.

One split/tab/leaf tree plus a floating layer: drag-to-dock previews, tabs
that reorder or drag out to split and float, dividers, a camera with history,
semantic-zoom tiles, and `serialize_doc()`. Panel state stays in your app,
keyed by panel id.

Chrome comes from `ctx.theme`; `Style` can name a font, accent, or preview
colour. Escape and ctrl-wheel go through `afterhours::input`; set
`ws.escape_pressed` before rendering if your app maps Escape itself.

`dock_e2e.h` is separate so the workspace does not drag in e2e:
`dock::register_dock_commands(sm, ws)` adds `dock_frame`, `dock_float`,
`dock_close`, `dock_overview`, and `dock_expect_*`.
