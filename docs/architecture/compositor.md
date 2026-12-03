# Mytop compositor architecture

The compositor is a C Wayland server built against wlroots 0.19. Meson generates Wayland protocol code and headers and links them into the installed `mytop-compositor` executable. [Build definition](../../meson.build)

| Area | Responsibility and source |
| --- | --- |
| Startup | `main` handles command-line parsing, creates a Wayland display and chooses automatic backend selection or the optional direct logind backend before starting the display loop. [Entry point](../../main.c#L5758) |
| Windows and shell surfaces | The compositor registers XDG shell for application surfaces and layer shell for shell surfaces. [Protocol setup](../../main.c#L5839) |
| Display layout | The output configuration provides connector settings and a preferred connector. The output order server publishes the compositor's connector order through KDE's output order protocol. [Initialization](../../main.c#L5857), [configuration](../../output_config.c), [output-order implementation](../../output_order.c), [upstream protocol](../../protocols/kde-output-order-v1.xml) |
| Workspaces | When configured with a panel or a private desktop session, the compositor initializes a workspace server backed by its window-management callbacks. The workspace server implements the `ext-workspace-v1` interface. [Initialization](../../main.c#L5875), [workspace server](../../workspace_server.c) |

See the [command reference](../man/mytop-compositor.1) for flags and the [preview guide](../guides/lavender-lilac.md) for the session selector.
