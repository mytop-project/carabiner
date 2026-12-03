# Display backend and session boundaries

The compositor selects a backend during startup. With no explicit backend flag, it asks wlroots to select one for the launch environment. When the build exposes `--direct-logind on`, that option selects the direct logind constructor. Failure to construct that backend sends startup to cleanup. There is no retry through wlroots auto-selection on that path. [Argument parsing](../../main.c#L5635) · [Backend selection](../../main.c#L5802) · [Direct constructor](../../direct_logind.c#L67)

On builds with Xwayland, `--xwayland auto` allows startup to continue if Xwayland creation fails. With `--xwayland on`, that failure ends startup. This choice governs X11 application support within the selected compositor session. [Xwayland initialization](../../main.c#L5900)

## Wiring launcher policy

The pinned preview launcher resolves nested versus direct intent before invoking Carabiner. A nonempty inherited display address, or a backend selection outside the direct DRM choices, selects the nested profile. The launcher requests `--direct-logind on` when lock-before-sleep is enabled and its prerequisites hold. The direct-logind option is therefore a separate observation from a greeter login or a direct GPU session. Record the actual launch arguments and backend evidence. [Launcher profile selection](https://github.com/mytop-project/oniidroid/blob/db309e89ef77d31e05af832597e017629300b576/desktop-linux/mytop-session#L110-L158) · [Launcher backend policy](https://github.com/mytop-project/oniidroid/blob/db309e89ef77d31e05af832597e017629300b576/desktop-linux/mytop-session#L245-L301) · [Wiring compositor startup](https://github.com/mytop-project/carabiner/blob/b1431b1eb7e3608ed4054ee1a0c70283fb6b6c8f/main.c#L5916-L5923)

For a non-nested preview, the default Xwayland policy requests optional Xwayland when the executable and compositor support are available. The nested preview skips that automatic request. Explicitly requiring Xwayland causes startup to fail if the executable, option support, or initialization is unavailable. [Launcher Xwayland policy](https://github.com/mytop-project/oniidroid/blob/db309e89ef77d31e05af832597e017629300b576/desktop-linux/mytop-session#L275-L301) · [Wiring compositor initialization](https://github.com/mytop-project/carabiner/blob/b1431b1eb7e3608ed4054ee1a0c70283fb6b6c8f/main.c#L6032-L6045)

Returning to stock KDE is a separate session selection at the greeter. After signing out, choose the corresponding stock entry. If a preview attempt returns to the greeter, record that result before trying stock. [Session entries](../guides/lavender-lilac.md#choose-a-session) · [Troubleshooting](../guides/preview-session-troubleshooting.md)

## Evidence for a candidate

| Recorded result | What it establishes |
| --- | --- |
| RPM workflow and package checks | The result applies to the packaged revisions and checks in that job. The RPM specification checks the packaged compositor's help output. [RPM specification](../../packaging/mytop-desktop.spec#L180) |
| Graphical sign-in | The selected entry reaches an interactive shell with the recorded compositor executable. Capture the selected entry and running executable from the same session. |
| Direct GPU session | Capture the actual compositor invocation and startup evidence that the direct backend acquired the intended DRM device and drove a display. Record the GPU and candidate alongside the result. |
| Stock return | Record successful preview sign-out and a separate stock sign-in from the greeter for the same installed candidate. [Acceptance worksheet](../guides/fedora45-preview-acceptance.md) |
