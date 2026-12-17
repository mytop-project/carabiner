<!--
SPDX-FileCopyrightText: 2026 Mytop contributors
SPDX-License-Identifier: GPL-2.0-or-later
-->

Landed here 2026-12-17 from review branch `review/kwin-dependency-audit` of `lavender-workspace`, unchanged. Carabiner was named `mytop-compositor` when this was written.


# Carabiner protocol additions: design notes

Companion to `kwin-dependency-audit.md`. These are proposals for
`mytop-project/mytop-compositor`; nothing here is implemented and the compositor
repo was not modified. Each item names the audit gap (G1 to G11), the consumer
that decides the shape, and a suggested trust boundary. Privileged interfaces
follow the existing pattern: bound only on the private shell connection
(`--private-desktop-session`), refused while the session is locked or a layer
owns keyboard focus, never exposed to compartment views
(`compartment_view_global`, `main.c:5083`).

## Accepted decisions, with three corrections (2026-12-03)

Accepted by the Carabiner owner: G1 goes with the KDE `kde_output_device_v2` and
`kde_output_management_v2` protocols so unmodified Fedora KScreen works; a separate
persistence file for Mytop sessions; compositor policy stays in Carabiner; a
session `carabiner-output` implements it in `mytop-compositor`.

Reading the 6.8.4 sources to write the spec showed that three details of the earlier
proposal were wrong. Both are corrected below and need the owner's confirmation.

1. **Versions: not "v3".** `libkscreen` 6.8.4 binds a *registry* global
   `kde_output_device_registry_v2` (`backends/kwayland/waylandoutputdevice.cpp:25-57`)
   and requests management version 22 (`waylandconfig.cpp:30`). KWin's registry
   posts `unsupported_version` if bound below version 21
   (`kwin/src/wayland/outputdevice_v2.cpp:50-54`). Enabling and disabling an
   output is gated by the `disable` capability bit (`0x20000`, device version 25;
   `libkscreen/backends/kwayland/waylandoutputdevice.cpp:317`). The earlier
   v3 text came from an old protocol copy (plasma-wayland-protocols 0.3.12) that
   has no registry. **Advertise registry, device and mode at 26 and management at
   22**, as KWin does (`outputdevice_v2.cpp:22`, `outputmanagement_v2.cpp:27`).
   Take the XML from the plasma-wayland-protocols revision that matches Plasma 6.8.4,
   not from 0.3.12. A copy at the right versions (26 and 22) is in the KDE 6.11
   flatpak runtime under `share/plasma-wayland-protocols/`; the owner should pin
   the exact tag. Nothing is lost by advertising 26: events with no meaning for
   Carabiner carry neutral defaults (table below).
2. **There is no `kded_kscreen` to disable.** The `kscreen` 6.8.3 and 6.8.4 trees
   contain only `common`, `console`, `hdrcalibrator`, `kcm`, `kscreenctl`, `osd`,
   `plasmoid` (no `kded`). The saved layouts that `kded_kscreen` used to restore
   are now kept by KWin itself in `kwinoutputconfig.json`
   (`kwin/src/outputconfigurationstore.cpp:1158,1777`). The compositor therefore
   owns restore and persistence, which Carabiner already does for `output-layout`.
   Nothing needs disabling. (To double-check on Bazzite: `busctl --user call
   org.kde.kded6 /kded org.kde.kded6 loadedModules` should not list `kscreen`.)
3. **Public socket, not private-only (accepted with conditions, see the next section).**
   KScreen's KCM runs inside `systemsettings`, and `kscreen-doctor`, `kscreenctl`
   and `kscreen_osd_service` are ordinary processes. None of them is the shell and
   none gets the private shell connection, so a private-only global would leave
   KScreen blind. The owner accepted exposing them through an allow-list.

## Accepted decision: who may see and change outputs

Accepted by the Carabiner owner (2026-12-03), condition on correction 3:
the write side is stricter than the read side, and guests never see either.

| Global | Tier | Who | Never |
| --- | --- | --- | --- |
| `kde_output_management_v2` (rearrange, disable, rescale displays) | **Write** | Only clients the compositor itself launched as trusted settings clients (below), or the shell connection if the owner wants the plasmoid to apply changes | Any other client on the public socket; compartment, guest, container or VM surfaces; any client while the session is locked or sleeping |
| `kde_output_device_registry_v2` and `kde_output_device_v2` (listing) | **Read** | The same clients, the shell connection (`panel_client`, needed by the KScreen plasmoid and OSD), and optionally the exe allow-list below | Guest, container and VM connections; clients created through a Wayland security context; locked session |

The tier is a property of the *client object*, decided when the client is created,
not of the process name it later reports.

### What the existing code already identifies as trusted

Read in `mytop-compositor` `integration/mytop-workstation` @ `3c963d5`
(`main.c`; no pid or exe check exists for public-socket clients today):

* **Private socketpair clients, identified by object:** `server->panel_client`
  (shell, created in `start_child` at `main.c:1646-1669` and `attach_panel_client`),
  `server->lock_client`, `server->portal_client`, window-capture share clients
  (`window_capture_is_client`), compartment views
  (`compartment_views[i].client`, `attach_compartment_view`, `main.c:5185-5195`) and
  the XWayland client. Each is created from a compositor-made socketpair or an
  inherited fd validated by `attach_private_client` (AF_UNIX stream, CLOEXEC;
  `main.c:5148-5170`), so provenance is the file descriptor, not a claim by the client.
* **Per-client global gating:** `filter_global` (`main.c:5096-5159`) is installed with
  `wl_display_set_global_filter` (`:5916`). It already returns private globals only to
  the matching client (`shell_lock_global`, `workspace_server_global`, `taskbar`,
  lock manager) and, for compartment views, allows only the list in
  `compartment_view_global` (`:5083-5094`). **Its last line is `return true`, so any
  new global is public unless it is listed.** Add the output globals explicitly before
  that line.
* **Process tracking:** spawned children carry a `child_kind` and process group
  (`main.c:1635-1700`, `reap_children` at `:2030`); locker, portal and capture
  children are killed with their connection. `SCM_CREDENTIALS` is read only on the
  compartment control channel (`main.c:5284-5301`).
* **Not present:** `SO_PEERCRED`/`wl_client_get_credentials` on the public socket,
  `/proc/<pid>/exe` checks, and `wp_security_context_v1`.

### Mechanism recommended

1. **Primary: compositor-launched settings client (provenance by socketpair).**
   Add a shell request `mytop_session_services.open_settings(module)` (shell
   connection only) with a fixed list of modules (`kcm_kscreen`). The compositor
   spawns a fixed absolute path from `--settings-launcher PATH` (same pattern as
   `--capture-client` and `--portal-capture-launcher`), creates a socketpair, passes
   one end as `WAYLAND_SOCKET`, and records the resulting `wl_client` as
   `settings_client` with tier **Write**. The launcher execs `systemsettings kcm_kscreen`.
   `filter_global` then shows the output globals only if `client == settings_client`.
   At most one at a time; revoked (client destroyed) on lock, sleep, logout, or when
   the child exits. This identifies the client by how it was created, so renaming a
   binary, `LD_PRELOAD` or copying files does not help an attacker on the socket.
2. **Read tier for the shell and OSD.** `panel_client` gets registry and device
   (read) so the KScreen plasmoid and `kscreen_osd_service` work if the supervisor
   starts the OSD service through the same launcher mechanism (`osd_client`, Read
   tier). No Write for either unless the owner wants the plasmoid to apply layouts.
3. **Optional second factor for CLI tools: exe allow-list (Read only).**
   If `kscreen-doctor -o` from a terminal is wanted, add `--output-read-exe PATH`
   (repeatable). On connect (use a `wl_display` client-created listener), read
   `wl_client_get_credentials`, require same uid, resolve `/proc/<pid>/exe` and compare
   with the list. Weak against any same-uid attacker (it can launch the real
   binary with a preload), so it must never grant Write and is off by default.
   Write-capable `kscreen-doctor` is only available through the launcher.
4. **Guests.** Compartment views stay on `compartment_view_global`'s list (the output
   globals are not in it). When any client connects through a security context
   (a sandbox socket), if support is added later, deny both tiers regardless of exe.
5. **Locked session.** Return false for every output global when `server->locked`
   (same as the portal rule at `main.c:5108`) and destroy `settings_client` on lock.
   `apply()` also returns `failed` while locked or sleeping (spec §1.3).

### Alternative if no reliable client identity exists

If the owner does not want the launcher mechanism or the compositor cannot identify
the settings client, keep the output globals on the **private shell connection only**
and make the shell the only client: ship the KScreen KCM inside the shell process
(plasmashell hosting `kcm_kscreen` in a window; a patch in `plasma-workspace`, and
not how systemsettings loads KCMs today), or run `kscreen-doctor` and `systemsettings`
from the shell with the shell's socket passed through. Cost: a plasmashell patch,
and `kscreen-doctor` is unavailable to terminals. Display arrangement then continues
to work through `output-layout` plus `lavender-display-layout` meanwhile.

### Same tiers for the other new interfaces

`mytop_global_shortcuts_v1` (G2), `mytop_form_factor_v1` (G3) and
`mytop_virtual_keyboard_v1` (G8) follow the same rule: shell connection or a
compositor-launched trusted helper, never the public socket, withheld from guests
and while locked (the input-method and text-input globals needed by ordinary
applications are the exception; those are standard client protocols and stay public).

## 1. Output management (G1): implementer spec

### 1.1 Connection and globals

| Global | Version | Visible to | Source |
| --- | --- | --- | --- |
| `kde_output_device_registry_v2` | 26 | Read tier (see "Accepted decision: who may see and change outputs") | `libkscreen/backends/kwayland/waylandoutputdevice.cpp:25` |
| `kde_output_management_v2` | 22 | Write tier only | `waylandconfig.cpp:30`, `waylandoutputmanagement.cpp:12` |
| `kde_output_order_v1` | 1 | unchanged | existing `output_order.c` |

`kde_output_device_v2` objects are not globals: the registry creates one per output
with `new_id` through the `output` event. Mode objects are created by the device.

### 1.2 Listing outputs (what KScreen and `kscreen-doctor` read)

Both use `WaylandConfig` (`waylandconfig.cpp`). It does two `wl_display_roundtrip`s
in its constructor (`:44-47`): the first lists devices, the second collects
properties, so the whole initial state must arrive in one flush after bind.
Send, per output, in KWin's order (`kwin/src/wayland/outputdevice_v2.cpp:459-504`):

1. `geometry(x, y, physical_w_mm, physical_h_mm, subpixel, make, model, transform)`
2. `scale(wl_fixed)`; the client rounds to 1/120 (`waylandoutputdevice.cpp:520-526`)
3. `eisa_id(string)`, `name(string)` (connector, e.g. `DP-1`; used as the output name),
   `serial_number(string)`
4. For each mode: `mode(new_id kde_output_device_mode_v2)`, then on that mode
   `size(w, h)`, `refresh(mHz)`, `preferred()` if it is the preferred mode, and
   `flags(...)` (mode version 19; `0` is fine)
5. `current_mode(mode)`
6. `uuid(string)`. **Must be non-empty and persistent.** KWin sends `done` only if
   it is non-empty (`outputdevice_v2.cpp:503`); use a hash of make, model, serial
   and connector.
7. `edid(base64 string)` (empty allowed), `enabled(0|1)`
8. `capabilities(bits)`. Required: `disable` (`0x20000`) or KScreen never sends
   `enable` (`waylandoutputdevice.cpp:317`). Everything else 0 for the milestone.
   `custom_modes` stays off so `set_custom_modes` is never sent.
9. Neutral defaults for the remaining events, in KWin's order: `overscan 0`,
   `vrr_policy 0`, `rgb_range 0`, `high_dynamic_range 0`, `sdr_brightness`
   (203), `wide_color_gamut 0`, `auto_rotate_policy 0`, `icc_profile_path ""`,
   `brightness_metadata 0,0,0`, `brightness_overrides -1,-1,-1`, `sdr_gamut_wideness 0`,
   `color_profile_source 0`, `brightness 10000`, `color_power_tradeoff 0`, `dimming 10000`,
   `replication_source ""`, `ddc_ci_allowed 1`, `max_bits_per_color 0`,
   `max_bits_per_color_range 0,0`, `automatic_max_bits_per_color_limit 0`,
   `edr_policy 0`, `sharpness 0`, **`priority(n)`**, `auto_brightness 0`,
   `hdr_icc_profile_path ""`, `hdr_color_profile_source 0`, `abm_level 0`.
   Exact argument lists come from the XML. The default values above are suggestions
   to confirm against the XML; only the order and presence are read from KWin.
10. `done()`

The client adds an output to its map at `done` (`waylandconfig.cpp:123-131`) and
emits `configChanged`. `kscreen-doctor -o` and the KCM then render from that map.
Mode ids are generated by the client from the mode data it receives (not
read in detail), so send stable size and refresh (mHz) values.
Send a *full* repeat of the changed properties then `done()` on every later change
(position, enabled, current mode, scale, transform, priority). KWin does this in
`OutputDeviceV2Interface::update*` (`outputdevice_v2.cpp:758-`, `done` at `:414`).
On unplug send `removed()` on the device; the client calls `release`
(`kde_output_device_v2.release` since 21) and the server destroys the resource.
Mode objects send `removed` and are released (`release` since 26).

### 1.3 Applying a configuration

KScreen builds a new configuration for every apply and **always sends the full set
of outputs**, but only for changed fields (`waylandconfig.cpp:197-228`,
`waylandoutputdevice.cpp:310-370`):

| KScreen action | Requests, per `kde_output_device_v2` | Notes |
| --- | --- | --- |
| Enable / disable | `enable(output, 0|1)` | Only if capability `disable` is set and state differs |
| Move | `position(output, x, y)` | Logical pixels, after scaling |
| Scale | `scale(output, wl_fixed)` | 1/120-rounded values; compare with `qFuzzyCompare` |
| Rotate | `transform(output, wl_output.transform)` | Mapped from `KScreen::Output::Rotation` |
| Resolution / refresh | `mode(output, mode)` | Mode objects the client received from this device |
| Primary / order | `set_priority(output, n)` for **every** output | Sent whenever management version >= 3, even when nothing else changed (`:365-368`). `priority` is unique among enabled outputs; lower is earlier; primary is the lowest. The client runs `Config::adjustPriorities()` first (`waylandconfig.cpp:205`) |
| Anything else | `overscan`, `set_vrr_policy`, `set_rgb_range`, HDR, ICC and so on | Sent only if the matching capability bit is set; with bits at 0 they never arrive. `set_replication_source` is sent only when KScreen's replica option is used (`waylandoutputdevice.cpp:422-427`); reject it |

Sequence (all in `kde-output-management-v2.xml`):

1. `kde_output_management_v2.create_configuration(new_id)`
2. The requests above, any number, any order
3. `kde_output_configuration_v2.apply()` once; a second apply is protocol error
   `already_applied` (`kwin/.../outputmanagement_v2.cpp:663-668`)
4. Server answers **either** `applied()` **or** `failure_reason(string)` followed by
   `failed()`. `failure_reason` is sent first when the object version is >= 12
   (`outputmanagement_v2.cpp:655-661`, client `waylandoutputmanagement.cpp:52-65`).
   Send exactly one terminal event.
5. Device updates follow: each changed device sends its changed events then `done()`.
   Send them **before** `applied()` if you can, so the client's re-read after
   `applied` sees final state. KScreen blocks its own change signals between
   `apply()` and the terminal event, then emits one `configChanged`
   (`waylandconfig.cpp:232-249`).
6. Client `destroy()`s the configuration.

Failure rules to copy from KWin (`outputmanagement_v2.cpp:663-740`): an output removed
since the configuration was created makes it `invalid` ("no longer available"); reject
a configuration that disables every output; reject positions that are negative for an
enabled output (disabled outputs may carry large negative positions because KScreen
parks them there; accept down to about -1,000,000); reject coordinates above 1,000,000.
Add Carabiner rules: refuse while locked or sleeping; refuse a mode not in the output's
mode list; refuse scale outside 1 to 4 (matching the `output-layout` file); refuse mirroring.
Always test every output with `wlr_output_test_state` before committing any of them,
and roll back on any commit error so `applied` is never sent for a half-applied layout.
After a successful apply KScreen may show "Keep these settings? (15 s)" and revert by
sending a second configuration with the old values (`kscreen/kcm/kcm.cpp:177-186`,
`shouldTestNewSettings`), so apply must be cheap and repeatable.

### 1.4 `kscreen-doctor`

`kscreen-doctor` uses the same `WaylandConfig` as the KCM (`libkscreen/src/doctor`).
`kscreen-doctor -o` and `--json` need the listing in 1.2 only. `output.<name>.enable`,
`.disable`, `.mode.<id|WxH@R>`, `.position.X,Y`, `.scale.N`, `.rotation.<dir>`,
`.priority.N` and `primary-output` map to the table in 1.3. `output.activeOutput.*`
(`doctor.cpp:176`) and `active-output` in `kscreenctl` (`util.cpp:40`) call
`org.kde.KWin /KWin activeOutputName` and **fail without KWin**; see 1.6.

### 1.5 Persistence and session wiring

Compositor side (policy stays in Carabiner):

* Keep reading `${XDG_CONFIG_HOME:-~/.config}/mytop/output-layout` and
  `primary-output` as hand-edited input (unchanged).
* Add a second file, `${XDG_CONFIG_HOME:-~/.config}/mytop/output-layout.kscreen`
  (same line syntax: `CONNECTOR X Y [scale=] [rotation=] [mode=] [priority=] | disabled`),
  loaded **after** `output-layout` so its entries win per connector (README already
  says the last valid entry wins). Only `apply()` writes it: temp file in the same
  directory, `fflush`, `fsync`, `rename`, then a directory `fsync`. `output_config.c`
  has an in-memory `save_settings` (`:171`) but no writer today. Preserve the
  connector key, not the uuid, because that is what the file format and
  `lavender-display-layout` use; write the uuid as a trailing `# uuid=...` comment
  for diagnostics only.
* The KScreen file carries **only** what KScreen can change: position, enabled,
  mode, scale, transform, priority. Never copy the `output-layout` entries into it.
* Reset: deleting the `.kscreen` file returns to the hand-edited layout.

Session wiring (what the Mytop session sets; no KScreen-specific variable is needed):

* No `KSCREEN_BACKEND`, no `KSCREEN_BACKEND_ARGS`, no kded setting. The stock
  backend is selected by default and talks to whatever `WAYLAND_DISPLAY` the client
  has (`libkscreen/src/backendmanager.cpp:57-62`).
* The KCM reaches the output globals only when started through the compositor's
  settings launcher (see "Accepted decision: who may see and change outputs");
  the launcher passes the socket as `WAYLAND_SOCKET`, so no `WAYLAND_DISPLAY` change
  is needed. A systemsettings started any other way sees no output globals and the
  Display module is empty.
* `plasma-kscreen-osd.service` (`kscreen/osd/plasma-kscreen-osd.service`) is `PartOf`
  `graphical-session.target`. Start it from the Mytop session or leave it off; it only
  draws the display-change OSD.
* No `kscreen` kded module exists (correction 2), so nothing is disabled.

### 1.6 What still calls `org.kde.KWin` while arranging outputs

All paths are D-Bus sends or calls that fail soft, except two command-line cases.

| Where | Call | Effect without KWin |
| --- | --- | --- |
| `kscreen/kcm/kcm.cpp:195-198` (flag set at `:380`) | signal `/KWin org.kde.KWin reloadConfig` | Fire-and-forget; nothing happens |
| `kscreen/kcm/kcm.cpp:221-227` | `OutputLocator1.show` ("Identify") | Fire-and-forget; no number overlay. Identify needs a Carabiner overlay (low priority) |
| `kscreen/kscreenctl/command/identify.cpp:16-23` | same, but waits for a reply | Prints an error |
| `libkscreen/src/doctor/doctor.cpp:176`, `kscreen/kscreenctl/util.cpp:40` | `activeOutputName` for `activeOutput` / `active-output` | **Command fails** ("DBus error from KWin"). A Carabiner-owned `org.kde.KWin`-free substitute is G12 below |
| `libkscreen/backends/kwayland/waylandconfig.cpp:59-75` | `TabletModeManager` properties | Treated as no tablet mode; rotate and auto-rotate options in the KCM stay hidden (G3) |
| `kscreen/hdrcalibrator/hdrcalibrator.cpp:42-47,145-147` | `reloadConfig`, `NightLight` | Not used for the milestone |
| `plasma-workspace/shell/shellcorona.cpp:1762,2566,2945`, `krunner/view.cpp:162`, `klipper/klipperpopup.cpp:138` | `activeOutputName` to pick the screen | Fall back to the first or current screen |

Nothing in `plasma-workspace`'s screen handling (`shell/screenpool.cpp`, `outputorderwatcher`)
needs KWin D-Bus: it uses `QScreen` and `kde_output_order_v1`. Nothing in
`plasma-desktop` reaches KWin D-Bus for outputs; its only output reference is the tablet
KCM's `Output.qml`, which uses the input-device interface (G11).

**G12 (new): active output.** Provide `org.kde.KWin.activeOutputName` replacement as a
Wayland event on the shell connection (`mytop_shell_state_v1.active_output(name)` when
focus or the pointer changes output) and a patch to the six call sites. Low priority.

### 1.7 Acceptance checks for the implementer (runtime, not yet done)

1. `kscreen-doctor -o` lists all four connectors with the right modes, scale, position.
2. `kscreen-doctor output.DP-2.disable`, then `.enable`, round-trips and the file is rewritten atomically.
3. KCM drag, apply, "keep settings" and revert all end with exactly one terminal event per configuration.
4. Priority change moves the panel and `kde_output_order_v1` order together.
5. Replug a monitor: `removed` then a new registry `output`; saved settings return.
6. Locked session: every apply returns `failed` with a reason.

## 2. Global shortcuts host (G2): spec

**What exists.** `kglobalacceld` 6.8.4 builds only the library `KGlobalAccelD`
(`kglobalacceld/src/CMakeLists.txt:11`). KWin owns one
(`kwin/src/globalshortcuts.cpp:97-103`): `init()` registers `org.kde.kglobalaccel` at
`/kglobalaccel` (`kglobalacceld/src/kglobalacceld.cpp:183-189`), and KWin feeds it
`keyEvent(int keyQt | modifiers, ShortcutKeyState)` for press, repeat and release
(`globalshortcuts.cpp:184-198`), `pointerPressed(buttons)` and `axisTriggered(axis)`
for modifier-only shortcuts (`:220-236`), and `resetModifierOnlyState()`. `keyEvent`
returns whether the key was consumed.

**Host process.** A small Qt program, `mytop-kglobalaccel`, links `K::KGlobalAccelD`
(the install exports `KGlobalAccelDConfig.cmake`), constructs one `KGlobalAccelD`,
calls `init()` and runs the event loop. About 150 lines; it belongs in the
overlay as a new subpackage and needs CI.

**Key feed.** Carabiner and the helper share a private interface
`mytop_global_shortcuts_v1` (only on the shell connection; the helper is launched by
the session supervisor so it inherits the shell's socket):

* helper to compositor: `grab_set(array of keyQt sequences)` (the registered keys;
  the helper learns them from `KGlobalAccelD`'s registry, so add a getter or an
  `yourShortcutsChanged` hook), `release_all`.
* compositor to helper: `key(serial, keysym, evdev_code, state, mods)` only for keys
  in the grab set, the helper answers `consumed(serial, bool)`. If the helper
  does not answer within 50 ms the key is delivered to the client normally.
* also `pointer_button`, `axis` and `reset_modifiers` for modifier-only shortcuts.

**Conversion.** KWin converts xkb to Qt keys with `QXkbCommon::keysymToQtKey`
(`kwin/src/xkb.cpp:963-968`) and filters modifiers (`modifiersRelevantForGlobalShortcuts`,
`:898`). The helper should reuse that logic. It is a Qt app, so it can use the same
(private) `QXkbCommon` calls and needs the keymap: send the xkb keymap fd to the helper
at bind, as a wl_keyboard does.

**Precedence and safety.** Carabiner's built-in accelerators (Super+Tab, Alt+F4,
Super+Escape, Super+Shift+E and the capture keys) run first. Keys are dropped while
locked. A dead helper means the grab set is empty and every key goes to clients.

**Consumers affected.** `plasma-desktop/kcms/keys` (the `kwin` component special case,
`basemodel.cpp:190`), KRunner and the clipboard hotkey, every app using
`KGlobalAccel`, `kscreenlocker/globalaccel.cpp:37`, `xdg-desktop-portal-kde`
(`inputcapture.cpp:110`), `plasma-systemmonitor` (`ToolsModel.cpp:38`). The KDE
`kwin` component's actions (Overview, zoom, "Block Global Shortcuts") will simply not
exist; Carabiner may register a `kwin`-named component for the few it implements.

## 3. Form factor and profile (G3): spec

**What the consumers read** (all from `org.kde.KWin` at `/org/kde/KWin`, interface
`org.kde.KWin.TabletModeManager`, XML at `libkscreen/backends/kwayland/org.kde.KWin.TabletModeManager.xml`):
read-only properties `tabletModeAvailable` and `tabletMode`, and signals
`tabletModeAvailableChanged(bool)`, `tabletModeChanged(bool)`. Consumers in this tree:

* `libkscreen/backends/kwayland/waylandconfig.cpp:57-80`, which exposes
  `Config::tabletModeAvailable/Engaged` to KScreen (rotation options, auto-rotate)
* `xdg-desktop-portal-kde/src/settings.cpp:125-170`: serves the portal setting
  `org.kde.TabletMode` (`available`, `enabled`) and sets `BREEZE_IS_TABLET_MODE` in its own
  environment, which Breeze reads
* `plasma-desktop/kcms/workspaceoptions` (writes `kwinrc [Input] TabletMode` =
  `auto|on|off`, `workspaceoptions_kwinsettings.kcfg:8`)

**What KWin does** (the behaviour to match; `kwin/src/tabletmodemanager.cpp`):
mode becomes available if libinput reports a tablet-mode switch, or a touch device
exists and no pointer device or no blocking touchpad/pointer is present
(`:23-37,68-106,152-165`; devices tagged `kwin-ignore-tablet-mode` in udev are
ignored). `engaged` follows the switch (`:37-65`), and the `kwinrc` `TabletMode` setting
overrides: `on` forces both, `off` forces both false, `auto` follows the
hardware (`:131-150,172-183`).

**Not verified.** Whether Kirigami's `Settings.tabletMode` (used by Plasma QML) reads
this D-Bus interface or something else lives in KDE Frameworks, which is not in this
repo. A shell consumer of the signal inside `plasma-workspace` was not found in the
audited sources.

**Spec.** Provide the D-Bus interface itself from a Mytop helper, so every consumer
above works unmodified, and drive it from Carabiner:

1. Carabiner computes `available` and `engaged` with the rules above using libinput
   switch events and its own device list (`new_input`, `main.c:5923`) and publishes
   them to the helper through `mytop_form_factor_v1` (`available`, `engaged`, `docked`,
   `profile`, shell connection). Also add a `set_override(auto|on|off)` request so the
   workspace KCM's `kwinrc TabletMode` value can be honoured: the helper watches
   `kwinrc` (or a `mytop` equivalent) and forwards the value.
2. The helper (could be the same process as `mytop-kglobalaccel`; call it
   `mytop-session-services`) registers `org.kde.KWin` **only** if no one owns it and
   exposes `/org/kde/KWin` with that interface.
   **Alternative to owning the name `org.kde.KWin`**: patch the three consumers to read
   `mytop_form_factor_v1` directly. Owning `org.kde.KWin` risks apps that probe the name
   and assume a full KWin; recommendation: do **not** register `org.kde.KWin`; use a
   Mytop-named service and patch libkscreen (`waylandconfig.cpp:59`), the portal
   (`settings.cpp:137`) and Lilac's envmanager. This makes the patch list in
   `kwin-dependency-audit.md` items 3 and 4 required for G3.
3. Profile switch: replace `envmanager`'s effect and script calls
   (`plasma-mobile/envmanager/settings.cpp:198-235`, effects `blur`, `mobiletaskswitcher`,
   `screenedge`, script `convergentwindows`, `config.h:79-80`) with one `set_profile`
   (`touch`, `docked`, `desktop`). Carabiner applies window policy per profile:
   maximize new toplevels on `touch`, floating on `docked`/`desktop`; edge gestures
   on only on `touch` (G9).
4. Triggers: lid and tablet-mode switch, keyboard dock attach/detach, external display
   attach. Debounce 500 ms.

**Questions for the owner.** Does Lavender's touch/docked switch follow the
hardware (as Plasma does) or only a user toggle? Is a Mytop-named D-Bus service
acceptable instead of impersonating `org.kde.KWin`?

## 4. Window metadata (G4)

Consumer: overlay `mytopwindowtasksmodel.cpp`, pager, window list. wlr
foreign-toplevel gives title, app id, outputs and state. Add a Carabiner
extension `mytop_toplevel_extra_v1` (shell connection) with workspace membership,
geometry, stacking order, PID and a show-desktop state. Prefer extending
`ext_foreign_toplevel_list` ids so Windowcast and the shell share identity. Take
compartment labels from trusted launch provenance, never from client claims.

## 5. Lock, idle and ScreenSaver (G5)

Consumers: kscreenlocker's D-Bus API users (media players, `loginctl lock-session`).
A Mytop session helper owns `org.freedesktop.ScreenSaver` and `org.kde.screensaver`,
maps `Inhibit/UnInhibit` onto Carabiner's idle inhibit and `Lock` onto
`mytop_shell_lock_v1.lock`, and watches logind `Lock`/`Unlock` and `LockedHint`.
Auto-lock after idle uses ext-idle-notify from the helper. Authentication stays
in the locker (existing design).

## 6. Popup roles (G6)

Consumer: libplasma (`org_kde_plasma_surface`). Option 1: implement the protocol's
position, role, skip-taskbar and skip-switcher requests (small). Option 2: patch
libplasma to use layer-shell popups for tooltip/OSD/notification roles. Option 1
needs no shell patch and works with `popupplasmawindow.cpp` as is.

## 7–11 (short)

* **7 Screenshot / colour picker**: a trusted `mytop-screenshot` service reading
  `ext_image_copy_capture` with the same indicator rule as the portal; D-Bus
  façade for Spectacle and the portal.
* **8 On-screen keyboard (G8)**: two consumers need a host.
  (a) The shell and portal control and observe the keyboard over
  `org.kde.KWin /VirtualKeyboard` (`org.kde.kwin.VirtualKeyboard`: properties
  `available`, `enabled`, `active` (read/write), `visible`,
  `activeClientSupportsTextInput`, methods `forceActivate`, `willShowOnActive`;
  `plasma-workspace/components/keyboardlayout/virtualkeyboard.cpp:12-36`,
  `xdg-desktop-portal-kde/src/settings.cpp:66-122`; XML in
  `xdg-desktop-portal-kde/src/org.kde.KWin.VirtualKeyboard.xml`).
  (b) The keyboard program, `plasma-keyboard`, is a Qt Virtual Keyboard that speaks
  **`zwp_input_method_v1` and `zwp_text_input_v1`** only
  (`plasma-keyboard/src/CMakeLists.txt:11-12`, README), as an input panel role
  (`qwaylandinputpanelshellintegration.cpp`). KWin implements input-method v1 and text-input
  v1/v2/v3 (`kwin/src/wayland/inputmethod_v1.cpp`, `textinput_v2.cpp`, `textinput_v3.cpp`).
  wlroots offers helpers for `zwp_input_method_v2` and `zwp_text_input_v3` but, to my knowledge
  and not checked here, not input-method v1; Carabiner would implement v1 by hand
  (and text-input v1 for the keyboard side, v3 for apps). Decision for the owner:
  implement input-method v1 + text-input v1/v3 in Carabiner, or use a
  v2-based keyboard. Minimum for the touch milestone: text-input v3 for apps, input-method v1 and the
  input-panel surface for `plasma-keyboard`, a shell-connection `mytop_virtual_keyboard_v1`
  (`available`, `visible`, `active`, `show`, `hide`, `client_supports_text_input`) and a
  small patch of the two D-Bus consumers, or a Mytop-owned service exposing the same
  interface under a Mytop name. The KWin config key that selects the program is
  `kwinrc [Wayland] InputMethod`; Mytop launches `plasma-keyboard` itself.
* **9 Lilac edge gesture**: the switcher UI already exists in the Mobile overlay
  (layer-shell over `TasksModel`); only the trigger is missing. Carabiner sends touch
  edge-gesture events on the shell connection (`mytop_edge_gesture_v1`: begin,
  update, end with edge and progress), replacing `EffectTouchBorder`.
* **10 Night light / DPMS / blur**: `zwlr_output_power_management_v1` is the cheapest
  win (libkscreen DPMS needs `org_kde_kwin_dpms`, so a thin shim or libdpms patch);
  gamma control via `wlr_gamma_control_v1` for night light.
* **11 Input devices**: a D-Bus or Wayland interface listing libinput devices and
  their properties; start with touchpad and mouse for the KCMs.
