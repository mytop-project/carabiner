<!--
SPDX-FileCopyrightText: 2026 Mytop contributors
SPDX-License-Identifier: GPL-2.0-or-later
-->

Landed here 2026-12-17 from review branch `review/kwin-dependency-audit` of `lavender-workspace`, unchanged. Carabiner was named `mytop-compositor` when this was written.


# KWin dependency audit for the Lavender and Lilac session

Tracker: mytop-project/tracker#987 (see also #919, #982, #985, #986).
Branch: `review/kwin-dependency-audit`, branched from the packaging line
`review/fedora45-6.8.4-lavender` at `6f9b1a28a`. Docs only; nothing here is
built or applied by the packaging.

Carabiner (`mytop-project/mytop-compositor`, C, wlroots) replaces KWin. Neither
`kwin_wayland` nor a KWin effect or script may be required to start a Mytop
session. This audit lists every place the Plasma components the session uses
reach for KWin, what already replaces it, and what Carabiner still lacks.

## Method and evidence levels

* Sources: Plasma 6.8.4 subtrees in `mytop-plasma` `main` at `7cbd72b74b9`
  (component pins are in that repo's `MANIFEST.md`). The owner's Bazzite host
  runs 6.8.3; **no 6.8.3 tree was diffed**, so line numbers below are 6.8.4 and
  may shift by a few lines on 6.8.3.
* Carabiner: `mytop-compositor` checkout `integration/mytop-workstation` at
  `3c963d5`. Protocol inventory comes from `main.c`, `workspace_server.c`,
  `window_capture.c`, `output_order.c` and `README.md`.
* Existing shell overlay: `packaging/fedora45/plasma-workspace-6.8.1-mytop.patch`
  (written against 6.8.1; whether it still applies to 6.8.3/6.8.4 is the
  packaging session's question and was not re-checked here).
* Evidence level for every row: **R = read from source only.** Nothing in this
  document was compiled in CI or run on a session. "Fails soft" means the
  source shows the error path; it was not observed.
* Searched with `grep` for `org.kde.KWin*`, `kwinrc`, `kwin_*`, `org_kde_*`
  / `zkde_*` / `kde_*` protocol names, `KWayland::Client`, `KWindowSystem`.
  Files under `autotests/`, `tests/` and `po/` were skipped. A dependency that
  goes through a KDE Framework (KWindowSystem, KIdleTime, KGlobalAccel,
  KWindowEffects) is listed where the Plasma code depends on it, but the
  framework source is not in this repo and was not read.

## What Carabiner provides today

Wayland globals found in Carabiner source:

| Surface | Source | Notes |
| --- | --- | --- |
| `xdg_wm_base`, xdg-decoration, xdg-output, fractional-scale, viewporter, cursor-shape, relative-pointer, pointer-constraints, primary-selection, xdg-activation, xdg-foreign v2 | `main.c` includes | Standard clients |
| `zwlr_layer_shell_v1` | `main.c` | Plasma panels, desktop and KRunner use LayerShellQt |
| `zwlr_foreign_toplevel_manager_v1` | `main.c:266` | **Private-shell connection only**; list, activate, minimize, maximize, fullscreen, close |
| `ext_workspace_manager_v1` | `workspace_server.c:260` | Private-shell connection only; five workspaces |
| `ext_session_lock_manager_v1` | `main.c:5513` | Only for the compositor-launched locker |
| `mytop_shell_lock_v1` (v2) | `mytop-shell-lock-v1.xml` | Shell requests lock; `active` event |
| `kde_output_order_v1` | `output_order.c:100` | Primary display for Plasma |
| ext-idle-notify, idle-inhibit | `main.c:184-185` | wlroots `idle_notifier` |
| `ext_image_capture_source`, `ext_image_copy_capture`, `ext_foreign_toplevel_list` | `main.c:239`, `window_capture.c:288` | Private to the portal backend and the Windowcast grant |
| `mytop_portal_capture_indicator_v1` | `main.c:5469` | Capture outline |
| Output layout/primary/mode/scale/rotation | `output_config.c`, `README.md` | **File-driven** (`~/.config/mytop/output-layout`), applied at start; no Wayland control interface |

Not present in Carabiner (absent from the source, not just from the README):
`org_kde_plasma_shell`, `org_kde_plasma_window_management`,
`org_kde_plasma_virtual_desktop`, `kde_output_device_v2`,
`kde_output_management_v2`, `zwlr_output_management_v1`,
`org_kde_kwin_dpms` / `zwlr_output_power_management_v1`, `zkde_screencast_unstable_v1`,
`org_kde_kwin_fake_input`, `kde_lockscreen_overlay_v1`, `org_kde_kwin_blur` /
`contrast` / `slide` / `shadow`, `org_kde_kwin_server_decoration_palette`,
`ext_background_effect_v1`, `kde_external_brightness_v1`. Also absent: any
D-Bus object under `org.kde.KWin`, `org.kde.KGlobalAccel` or
`org.freedesktop.ScreenSaver`.

Note that `compartment_view_global()` (`main.c:5083`) allows only the basic
globals for compartment clients, so none of the above would be exposed to those
clients either way.

## First-milestone view (summary)

The first milestone is a Bazzite login that shows the shell, switches
touch/docked layouts, lists and activates host windows, and offers KScreen-style
arrangement for four monitors.

| Milestone item | KWin dependency | Status (source reading only) |
| --- | --- | --- |
| Shell appears | Panels/desktop use layer-shell (`shell/panelview.cpp:63`, `shell/desktopview.cpp:46`). Popups use `org_kde_plasma_surface`, which is skipped when the global is absent (`libplasma/src/plasmaquick/plasmashellwaylandintegration.cpp:99`) | **No blocker found.** Popup positioning and role hints are lost (see G6). |
| Host windows list + activate | `libtaskmanager/waylandtasksmodel.cpp` binds `org_kde_plasma_window_management` | **Replaced** by the overlay's `mytopwindowtasksmodel.cpp` (wlr foreign-toplevel + ext-workspace). Show-desktop, window thumbnails, window highlight and the Lilac helpers are **not** covered (G4, G9). |
| Touch/docked layout switch | `org.kde.KWin.TabletModeManager` (`libkscreen/backends/kwayland/waylandconfig.cpp:59-70`, `xdg-desktop-portal-kde/src/settings.cpp:137`); KWin input-device D-Bus for per-device config | **Gap G3.** Interface absent means "tablet mode unavailable, not engaged"; the switch never fires. Needs a Carabiner form-factor source. |
| Four-monitor arrangement | `libkscreen` binds `kde_output_device_v2` and `kde_output_management_v2` (`libkscreen/src/CMakeLists.txt`) | **Gap G1, highest priority.** KScreen KCM, `kscreen-doctor` and `kscreenctl` see no outputs. Layout works only through the Carabiner `output-layout` file and `lavender-display-layout`. |
| Global shortcuts | KGlobalAccelD is a library hosted **inside** KWin (`kwin/src/globalshortcuts.cpp:97`); upstream 6.8.4 `kglobalacceld` builds only that library (`kglobalacceld/src/CMakeLists.txt:11`) | **Gap G2.** No process owns `org.kde.kglobalaccel`; shortcut KCM and every app's `KGlobalAccel` registration fail. |
| Lock and idle | `KSldApp` (kscreenlocker) is also hosted inside KWin (`kwin/src/input.cpp:307,401`) | Lock itself is **replaced** (overlay `mytop_shell_lock_v1`, Carabiner locker). Idle lock timer, `org.freedesktop.ScreenSaver` and `loginctl lock-session` have no host (G5). |

## Dependency table

Severity: **B** blocks the first milestone; **H** visible loss in a normal
session; **M** settings or secondary tools; **L** harmless without KWin (fails
soft or is a no-op). "Replacement" is a Mytop surface that exists in source
today unless it says *proposed*.

### plasma-workspace (`ed2d952a3ced`)

| File:line | Needs from KWin | Replacement | Missing in Carabiner | Sev |
| --- | --- | --- | --- | --- |
| `libtaskmanager/waylandtasksmodel.cpp:44-60,379-400,522` | `org_kde_plasma_window_management` + `org_kde_plasma_window` (window list, state, virtual desktops, activities, geometry, close, move, minimize geometry, `get_stacking_order`) | Overlay `mytopwindowtasksmodel.cpp` on `zwlr_foreign_toplevel_manager_v1` | Window geometry, stacking order, virtual-desktop and activity membership, app-menu service, PID, icon, parent window. wlr foreign-toplevel has none of these | H |
| `libtaskmanager/virtualdesktopinfo.cpp:78-93` | `org.kde.KWin.VirtualDesktopManager` D-Bus (`navigationWrappingAround`) plus `org_kde_plasma_virtual_desktop` | Overlay switches this to `ext_workspace_manager_v1` (`MYTOP_PLASMA_EXT_WORKSPACE=1`) | D-Bus property is unanswered; the code only logs a warning (`:85`, `:103`) | L |
| `libtaskmanager/screencasting.cpp`, `screencasting.h` | `zkde_screencast_unstable_v1` for task thumbnails (window and output streams) | none | A private window-capture path for the shell: `ext_foreign_toplevel_image_capture_source` exists but is bound to the Windowcast grant only | M |
| `shell/shellcorona.cpp:1762,2566,2945` | `org.kde.KWin /KWin activeOutputName` to pick the screen for widget explorer, edit mode and similar | Falls back to the first desktop view when the call fails (`:1763-1775`) | Active-output query. Cursor-output would be the right answer for multi-monitor | M |
| `krunner/view.cpp:162`; `klipper/klipperpopup.cpp:138` | Same `activeOutputName` call | KRunner falls back to its current screen when the reply is invalid | Same | M |
| `shell/org.kde.plasmashell.desktop.cmake:55` | Declares restricted interface `org.kde.KWin.ScreenShot2` for plasmashell | none | Screenshot service (G7) | L |
| `components/keyboardlayout/virtualkeyboard.cpp:13` | `org.kde.KWin /VirtualKeyboard` D-Bus (enable, active, visible, show/hide) | none | On-screen keyboard host; **needed for touch layout**. Interface or `plasma-keyboard` replacement required (G8) | H |
| `components/dbus/dbusservicewatcher.h:40` | Watches `org.kde.KWin.Effect.WindowView1` | n/a | Optional; watcher reports absent | L |
| `kcms/colors/colors.cpp:445`, `kcms/colors/accentColorService/accentColorService.cpp:41`, `kcms/colors/plasma-apply-colorscheme.cpp:100,138`, `kcms/desktoptheme/kcm.cpp:193`, `libklookandfeel/klookandfeelmanager.cpp:400` | `org.kde.KWin.BlendChanges` (cross-fade on theme change) | none | Fire-and-forget; theme still applies, only the cross-fade is lost | L |
| `kcms/nightlight/kcm.cpp:52,59` | `org.kde.KWin.NightLight` preview | none | Night-light implementation (G10) | M |
| `libklookandfeel/klookandfeelmanager.cpp:77-183,425-558`; `klookandfeelmanifest.cpp:229-327` | Reads/writes `kwinrc` (decoration buttons, border size, TabBox layout, placement) and sends `/KWin reloadConfig` | Config files are harmless; nothing reads them | A Carabiner config reader if titlebar buttons or placement should follow themes | L |
| `interactiveconsole/interactiveconsole.cpp:53,566-579` | KWin scripting D-Bus (`/Scripting loadScript`, `run`) for the "KWin" console mode | none | Scripting engine; developer tool only | L |
| `ksmserver/server.cpp:510`, `ksmserver/logout.cpp:95,119,157,275,380`, `ksmserver/server.cpp:878,974` | `org.kde.KWin /Session` (session save/restore, `setState`) | The Mytop session does not start `ksmserver`; the overlay routes log out through `_mytop_session_logout` | If `ksmserver` is ever launched, every call fails | L |
| `startkde/plasma-shutdown/shutdown.cpp:103,173` | `org.kde.KWin /Session closeWaylandWindows` and `quit`; an invalid reply cancels the logout (`:113-118`) | Overlay quit path (`shell/main.cpp`) and Carabiner `Super+Shift+E` | Not reached in the Mytop session. Would cancel logout if `plasma-shutdown` were used | L |
| `startkde/plasma-session/startup.cpp:145`, `startkde/startplasma.cpp:708`, `ksmserver/plasma-ksmserver.service.in:4`, `ksplash/ksplashqml/plasma-ksplash.service.in:4`, `ConfigureChecks.cmake:1` | Starts `kwin_wayland_wrapper`, waits for `org.kde.KWinWrapper`, orders units `After=plasma-kwin_wayland.service` | Mytop starts Carabiner and `plasmashell` itself (README, "Session and integration boundaries") | **Do not** use `startplasma-wayland`, `plasma-workspace.target` or these units in the Mytop session | L (design rule) |

### plasma-desktop (`b1fb62b506d8`)

| File:line | Needs from KWin | Replacement | Missing in Carabiner | Sev |
| --- | --- | --- | --- | --- |
| `applets/showdesktop/showdesktop.cpp:14-35`, `org.kde.KWin.xml` | `org.kde.KWin /KWin showDesktop` and `showingDesktopChanged`; falls back to `KWindowSystem` | Overlay task model can minimise every window; applet not patched | Show-desktop state. The `KWindowSystem` fallback needs `org_kde_plasma_window_management` and does nothing here | H |
| `applets/taskmanager/qml/main.qml:113,117,125,276`; `ConfigBehavior.qml:57` | `org.kde.KWin.HighlightWindow` and `Effect.WindowView1` for hover-peek and present-windows | none | Both are effects. The applet hides the feature when the service watcher reports absent | L |
| `kaccess/kaccess.cpp:96-98` | `org.kde.KWin.Effect.SystemBell1` visual bell | none | Effect | L |
| `kcms/access/kcmaccess.cpp:318-414` | `/Effects loadEffect/unloadEffect/reconfigure` for zoom and screen-reader helpers | none | Effects plugin API | L |
| `applets/dwellclicker/main.qml:26-40` | `org.kde.KWin.DwellClicker` | none | Input accessibility feature | L |
| `kcms/libkwindevices/devicesmodel.cpp:25-27`, `inputdevice.cpp:17`, `kcms/mouse/backends/kwin_wl/kwin_wl_device.cpp:47,181`, `kcms/touchpad/kwinwaylandtouchpad.cpp:30,208`, `kcms/tablet/tabletsmodel.cpp:26-46` | `org.kde.KWin.InputDeviceManager` and `org.kde.KWin.InputDevice` D-Bus: the only Wayland backend for mouse, touchpad, tablet KCMs | none | **Per-device libinput configuration surface.** Without it the Mouse, Touchpad and Tablet KCMs show no devices | H |
| `kcms/gamecontroller/kcm.cpp:65-73` | `org.kde.KWin.Plugins` (load/unload) | none | Plugin API | L |
| `kcms/keys/basemodel.cpp:190`, `kcms/access/kcmaccess.cpp:122,150` | Shortcuts KCM treats the `kwin` component specially | n/a | G2 | M |
| `runners/kwin/kwin-runner.cpp:18-51` | `/KWin showDebugConsole` | Drop the runner from the Mytop package | none | L |
| `applets/pager`, `applets/window-list`, `containments/*` | Window/virtual-desktop models via libtaskmanager | Covered by the overlay | See libtaskmanager rows | H |
| `desktoppackage/contents/lockscreen/*` | Greeter UI loaded by kscreenlocker | Mytop locker is Swaylock today | Lavender-styled locker (not a KWin matter) | M |

### libplasma (`82364a4b7be4`)

| File:line | Needs from KWin | Replacement | Missing in Carabiner | Sev |
| --- | --- | --- | --- | --- |
| `src/plasmaquick/plasmashellwaylandintegration.cpp:18-117,181-203` | `org_kde_plasma_shell` / `org_kde_plasma_surface`: popup position, role (tooltip, notification, OSD, applet popup, critical notification), panel-takes-focus, skip-taskbar, skip-switcher, open-under-cursor | Skipped silently when the global is absent (`:99`) | Popups fall back to xdg-popup/toplevel placement; OSDs, tooltips and notifications may be placed by Carabiner's default toplevel rules and may appear in the task list. Needs either the protocol or layer-shell popup mapping (G6) | H |
| `src/plasmaquick/dialog.cpp:152,704-729,1300-1329`; `popupplasmawindow.cpp:179-192,309`; `appletpopup.cpp`; `plasmawindow.cpp` | Same protocol; `isRunningInKWin()` compares the platform name `wayland-org.kde.kwin.qpa` | Same | Same | H |
| `src/plasma/private/blureffectwatcher.cpp:16-54` | `ext_background_effect_manager_v1` (blur), plus the `KWindowEffects` plugin (`org_kde_kwin_blur`, `contrast`, `slide`, `shadow`) | none | Background effect. Panels render opaque; harmless | L |
| `src/plasmaquick/dialogshadows.cpp` | `org_kde_kwin_shadow` | none | Shadows missing (cosmetic) | L |

### kscreen and libkscreen (`deee394984a1`, `66e86e8b0f19`)

| File:line | Needs from KWin | Replacement | Missing in Carabiner | Sev |
| --- | --- | --- | --- | --- |
| `libkscreen/src/CMakeLists.txt` (kde-output-device-v2, kde-output-management-v2); `backends/kwayland/waylandconfig.cpp`, `waylandoutputdevice.cpp`, `waylandoutputmanagement.cpp` | Only real backend: enumerate outputs (modes, scale, transform, EDID, HDR, VRR, overscan, brightness, ICC), apply configuration atomically | Carabiner `output-layout` file and `lavender-display-layout` (offline) | **`kde_output_device_v2` + `kde_output_management_v2`, or a Carabiner-native equivalent with a libkscreen backend** | **B** |
| `libkscreen/backends/kwayland/waylandconfig.cpp:59-70`, `org.kde.KWin.TabletModeManager.xml`; `libkscreen/src/config.cpp` | `TabletModeManager` for `tabletModeAvailable`, `tabletMode`; also auto-rotate | none | Form-factor source (G3) | **B** |
| `libkscreen/src/libdpms/CMakeLists.txt`; `waylanddpmshelper.cpp:20` | `org_kde_kwin_dpms` | none | DPMS or `zwlr_output_power_management_v1`; screens never blank on idle | H |
| `libkscreen/src/doctor/doctor.cpp:176`; `kscreen/kscreenctl/util.cpp:40` | `org.kde.KWin /KWin` calls (active output, supported features) | none | n/a | L |
| `kscreen/kcm/kcm.cpp:197,223-225`; `kscreenctl/command/identify.cpp:16-23` | `/KWin reloadConfig`; `Effect.OutputLocator1.show` to flash display numbers | Mytop can draw these itself | Output locator overlay | M |
| `kscreen/hdrcalibrator/hdrcalibrator.cpp:42-47,145-147`; `CMakeLists.txt` | `kwinrc`, NightLight D-Bus, `color-management-v1` | none | Out of scope for the workstation preview | L |

### kscreenlocker (`ad7f99804d97`)

| File:line | Needs from KWin | Replacement | Missing in Carabiner | Sev |
| --- | --- | --- | --- | --- |
| `ksldapp.cpp:136,375-390`; `kwin/src/input.cpp:307,401` (reference) | `KSldApp` runs **inside** KWin and is fed `userActivity()` and key events by KWin; greeter is started over an inherited Wayland fd | Carabiner `--locker` / `--lock-fd`, `mytop_shell_lock_v1`, `ext_session_lock_v1`, direct logind sleep veil | `org.freedesktop.ScreenSaver`, `org.kde.screensaver`, idle auto-lock timer, lock on `LockedHint` / `loginctl lock-session` (G5) | H |
| `globalaccel.cpp:37`; `greeter/CMakeLists.txt:82` | Greeter uses LayerShellQt and a few `/component/kwin` shortcuts | Do not run the stock greeter in Mytop | Lavender locker | M |

### kglobalacceld (`348988b45341`)

| File:line | Needs from KWin | Replacement | Missing in Carabiner | Sev |
| --- | --- | --- | --- | --- |
| `src/CMakeLists.txt:11`; `src/component.cpp:168`; `kwin/src/globalshortcuts.cpp:97,184` (reference) | Library only. KWin constructs `KGlobalAccelD`, registers `org.kde.kglobalaccel` and calls `processKey` for each key. No standalone daemon | none | **A host process for `org.kde.kglobalaccel` and a key-event feed from Carabiner** (G2). Today Carabiner has hard-coded accelerators in `main.c` (Super+Tab, Alt+F4, Super+Escape and others) | **B** |

### powerdevil (`da5ca8269922`)

| File:line | Needs from KWin | Replacement | Missing in Carabiner | Sev |
| --- | --- | --- | --- | --- |
| `daemon/powerdevilcore.cpp:28,129` | `KIdleTime` for idle actions. The Wayland backend sits in the KDE Framework (not read here) and, per Plasma's current design, uses `ext_idle_notifier_v1` | Carabiner's wlroots idle notifier (`main.c:184`) | Verify the framework plugin matches (unread) | M |
| `daemon/actions/bundled/dpms.cpp:265`, `dimdisplay.cpp` | Reads `kwinrc Effect-Kscreen` for fade time; blanks via libkscreen DPMS | none | DPMS (see libkscreen) | H |
| `daemon/controllers/externalbrightnesscontrol.cpp:12-34` | `kde_external_brightness_v1`, lets the compositor drive brightness of external panels | Falls back to DDC / sysfs when the global is absent | Not needed for the first milestone | L |
| `applets/brightness/plugin/nightlightinhibitor.cpp:21-23`, `NightLightItem.qml:37-39` | `org.kde.KWin.NightLight` | none | Night-light implementation | M |

### xdg-desktop-portal-kde (`a2e00a24e6ae`)

| File:line | Needs from KWin | Replacement | Missing in Carabiner | Sev |
| --- | --- | --- | --- | --- |
| `src/CMakeLists.txt` (`zkde-screencast-unstable-v1.xml`); `screencasting.cpp`; `waylandintegration.cpp:76-100,204-266` | `zkde_screencast_unstable_v1` for output, window, region, virtual streams | Carabiner's `ext_image_capture_source` + `ext_image_copy_capture` for a trusted wlr portal backend, with indicator | `xdg-desktop-portal-kde` cannot be the ScreenCast backend here. Portal config must route `ScreenCast` to the strict wlr backend. Window and region capture still missing. | **B** for screen sharing only |
| `src/remotedesktop.cpp:79-89`; `inputcapture.cpp:38-50,110,550`; `waylandintegration.cpp:187-191,293-339` | `org.kde.KWin.EIS.RemoteDesktop`, `EIS.InputCapture`, `org_kde_kwin_fake_input` | none | Input-injection API (Windowcast owns remote-control policy) | M |
| `src/screenshot.cpp:142`; `screenshotdialog.cpp:213-215`; `data/*.desktop.in:56` | `org.kde.KWin.ScreenShot2`, `org.kde.kwin.ColorPicker` | none | Screenshot service (G7) | M |
| `src/settings.cpp:66,137`; `CMakeLists.txt:301-302` | `/VirtualKeyboard`, `TabletModeManager` for the `org.freedesktop.portal.Settings` keys | none | G3, G8 | M |
| `src/background.cpp:32-49,236` | `KWayland::Client::PlasmaWindowManagement` for the Background portal (running-app tracking) | none | Port to foreign-toplevel | M |

### kpipewire (`0a64a67f5e39`)

No KWin dependency found. The only hits are stream names containing "plasma-screencast".

### plasma-integration (`5b50acb3bbf2`)

| File:line | Needs from KWin | Replacement | Missing in Carabiner | Sev |
| --- | --- | --- | --- | --- |
| `qt6/src/platformtheme/kwaylandintegration.cpp:13-50`; `qt6/src/platformtheme/CMakeLists.txt` | `org_kde_kwin_server_decoration_palette` (title-bar colours for SSD) | none | Not needed: Carabiner uses xdg-decoration. Binding is optional | L |
| `qt5/src/platformtheme/qtquickrenderersettings.cpp:36` | Platform name `wayland-org.kde.kwin.qpa` (Qt5 only) | none | none | L |
| `qt6/src/platformtheme/x11integration.cpp` | X11 only | n/a | n/a | L |

### systemsettings (`24ff26755cfb`)

No D-Bus or protocol dependence on KWin in the app itself (only
`KWindowSystem::activateWindow`, `app/main.cpp:178-179`). The KWin-related
KCMs it lists (`kcm_kwin_*`, `kwin_effects`, `kwin_scripts`, `kwindecoration`,
`kwinrules`, `kwintabbox`, `kwinscreenedges`, `kcm_virtualkeyboard`) come
from the `kwin` package, not from this repo. **The package manifest for Lavender
must exclude those KCMs** or the module list shows modules that cannot work.

### plasma-mobile (`7cd501e658b6`)

| File:line | Needs from KWin | Replacement | Missing in Carabiner | Sev |
| --- | --- | --- | --- | --- |
| `kwin/mobiletaskswitcher/plugin/mobiletaskswitchereffect.h:8-21`, `*.cpp`, `package/contents/ui/TaskSwitcher.qml:20` | The stock Lilac task switcher is a **KWin effect**: `KWin::QuickSceneEffect`, `TaskModel`, `EffectTouchBorder` edge gestures, `org.kde.kwin.private.effects` | Mobile overlay (`review/fedora45-6.8.3-overlay`, `plasma-mobile-6.8.1-mytop.patch`) adds `containments/taskpanel/qml/MytopTaskSwitcherWindow.qml`: a layer-shell overlay over `TaskManager.TasksModel` (activate, close), enabled by `MYTOP_PLASMA_WLR_TASKS=1` and `TaskPanel::triggerTaskSwitcher` | The **swipe-up/edge gesture** that opens it (effect used `EffectTouchBorder`): Carabiner has no touch-edge event for the shell (G9). Button/shortcut trigger works by construction | H (gesture), L (switcher) |
| `kwin/scripts/convergentwindows` | KWin script that maximises/forces mobile window rules | none | Window policy by form factor, in Carabiner (G3, G9) | H |
| `envmanager/config.h:79-80`; `envmanager/settings.cpp:23-28,79-83,198-235` | Writes `plasma-mobile/kwinrc`, then sends `/KWin reloadConfig`, `/Effects loadEffect/unloadEffect` (blur, mobiletaskswitcher, screenedge), `/Scripting unloadScript/start`, `/KWin reconfigure`. All sent with `QDBusConnection::send`, so no reply is awaited | Config files remain valid; no one reacts | Replace with a Carabiner profile switch (G3) | H |
| `components/windowplugin/windowutil.cpp:47-67,127-138`; `components/mobileshellstate/windowlistener.cpp:10-52`; `containments/homescreens/halcyon/windowlistener.cpp`, `folio/windowlistener.cpp` | `KWayland::Client::PlasmaWindowManagement` (active window, close, minimise, showing-desktop) | The workspace overlay does not cover these; the Mobile overlay has not been audited here | Same as libtaskmanager row. Needs a `WindowListener` backend on foreign-toplevel | H |
| `components/raiselockscreenplugin/CMakeLists.txt` | `kde_lockscreen_overlay_v1` | none | Raise above the lock (needed for calls, alarms). Carabiner must define a policy | M |
| `components/shellsettingsplugin/kwinsettings.cpp:12-68`; `quicksettings/nightcolor/nightcolorutil.cpp:11-24`; `quicksettings/screenshot/screenshotutil.cpp:72`; `dbus/org.kde.KWin.ScreenShot2.xml` | `kwinrc`, `NightLight`, `ScreenShot2` | none | G7, G10 | M |


### spectacle, krdp, kdeplasma-addons, kde-cli-tools (second pass)

| Component | File:line | Needs from KWin | Replacement | Missing in Carabiner | Sev |
| --- | --- | --- | --- | --- | --- |
| spectacle | `src/ScreenShotEffect.cpp:17-23`; `src/Platforms/ImagePlatformKWin.h:40-191` | `org.kde.KWin.ScreenShot2` (screen, window, area, workspace) and `org.kde.kwin.Effects` | none | Screenshot service (G7); Spectacle has no other Wayland image platform in this tree | M |
| spectacle | `src/Platforms/screencasting.cpp:20-77`; `VideoPlatformWayland.cpp:119-251,394-406`; `src/CMakeLists.txt:83` | `zkde_screencast_unstable_v1` for recording; `/KWin` interactive window query | Portal ScreenCast route | Same as xdg-desktop-portal-kde | M |
| krdp | `src/PlasmaScreencastV1Session.cpp:37-87`; `src/CMakeLists.txt:10-14` | `zkde_screencast`, virtual monitors, `org.kde.KWin.EIS.RemoteDesktop connectToEIS` | none | Remote desktop is Windowcast's lane; krdp is retained for reference only (MANIFEST role "UI source only") | L |
| kdeplasma-addons | `applets/colorpicker/grabwidget.cpp:65-70`; `kwin/` subtree (effects cube, window switchers) | `org.kde.kwin.ColorPicker pick`; KWin effects/switchers | Drop `kdeplasma-addons/kwin/*` from Lavender | Colour-picker service (G7) | L |
| kde-cli-tools | `kdeinhibit/main.cpp:77-79` | `org.kde.KWin.NightLight Inhibit` | none | Night light (G10) | L |
| breeze | `kdecoration/config/breezedetectwidget.cpp:32-34`, `breezeconfigwidget.cpp:121`, `kstyle/breezestyle.cpp:299` | `/KWin` window query and `reloadConfig` signal; style listens for it | none | Config reload signal only; harmless | L |

Applications that ask for privileged globals use `X-KDE-Wayland-Interfaces=` in
their `.desktop` files (see the warning in `spectacle/src/Platforms/screencasting.cpp:77`).
That allow-list is enforced by KWin. Carabiner has its own private-connection
model, so the field is advisory in Lavender.

### Remaining components (third pass)

No KWin dependency found in: `plasma-nm`, `plasma-pa`, `bluedevil`, `discover`,
`plasma-keyboard`, `kmenuedit`, `kactivitymanagerd`, `plasma-activities`,
`plasma-vault`, `plasma-thunderbolt`, `plasma-firewall`, `plasma-disks`,
`kwrited`, `polkit-kde-agent-1`, `ksystemstats`, `milou`. Evidence: R (same grep
as above; Qt/KF-level window handling not read).

| Component | File:line | Needs from KWin | Replacement | Missing in Carabiner | Sev |
| --- | --- | --- | --- | --- | --- |
| kinfocenter | `kcms/kwinsupportinfo/main.cpp:22` | `/KWin supportInformation` | Drop the module | none | L |
| plasma-systemmonitor | `src/ToolsModel.cpp:33-38,101-103` | Shows a "kill window" tool only if `org.kde.KWin` is registered; reads the `kwin` shortcut; calls `/KWin` | Tool is hidden when KWin is absent | none | L |
| plasma-welcome | `src/qml/pages/powerfulwhenneeded/Overview.qml:45-46` | Looks up `kwin` Overview and Grid View shortcuts | Drop or reword the page | none | L |
| plasma-browser-integration | `host/org.kde.plasma.browser_integration.host.desktop.in:59` | `X-KDE-Wayland-Interfaces=org_kde_plasma_window_management` | none | Host asks for window management; foreign-toplevel port needed for window-aware features | L |
| kde-gtk-config | `kded/gtkconfig.cpp:39`, `kded/configvalueprovider.cpp:38`, `kded/kwin_bridge/decorationpainter.cpp:22` | Reads `kwinrc` for decoration buttons and paints KWin decorations for GTK | Config file keeps working; decoration bridge needs `kdecoration` | none | L |
| plasma-setup | `src/auth/authhelper.cpp:495` | Writes `kwinrc` during initial setup | none | none | L |
| plasma-login-manager | `src/frontend/startkde/plasma-login-kwin_wayland.service.in:7-9`; `greeter/plasma-login.service.in:4`; `wallpaper/plasma-wallpaper.service.in:4`; `startkde/startplasma.cpp:523` | The login greeter session starts `kwin_wayland --no-lockscreen --no-global-shortcuts` under `BusName=org.kde.KWin` | none | **Do not use plasma-login-manager for Mytop.** Bazzite login (SDDM) selects the Mytop session entry; a Carabiner-hosted greeter is a separate decision | L (design rule) |
| kwayland-integration | `src/windowsystem/windoweffects.cpp:43-79`, `plugin.h:14` | KWindowSystem Wayland plugin: `org_kde_kwin_blur`, `contrast`, `slide`, `shadow`, `org_kde_plasma_window_management` | none | This is the hidden consumer behind every `KWindowSystem::*` call; all are no-ops without the globals. Retained as reference; the Frameworks owner decides | M |

## 6.8.3 versus 6.8.4

Method: for each component, the 6.8.3 version-bump commit and the 6.8.4 import
parent in `mytop-plasma` history were diffed, counting changed lines that match
`org.kde.KWin`, `org.kde.kwin`, `kwinrc`, `org_kde_plasma*`, `zkde*`,
`kde_output*`, `kde_external*`, `KWayland::Client`, `activeOutputName`,
`kwin_wayland`, `PlasmaWindow`. Same count on `plasma-workspace` using its
`v6.8.3..v6.8.4` tags. Evidence: R (history only).

| Component | KWin-pattern lines changed 6.8.3 to 6.8.4 | Files with KWin refs, 6.8.3 / 6.8.4 |
| --- | --- | --- |
| plasma-workspace, plasma-desktop, libplasma, kscreen, libkscreen, kscreenlocker, kglobalacceld, powerdevil, xdg-desktop-portal-kde, kpipewire, plasma-integration, systemsettings, plasma-mobile, spectacle, krdp, kdeplasma-addons, plasma-keyboard | **0** for every one | libkscreen 4/4, kscreen 4/4, plasma-desktop 15/15 (others not counted) |

So every dependency in this audit exists identically on 6.8.3; only line numbers
can differ (plasma-desktop, powerdevil and plasma-mobile have large unrelated
diffs). No re-audit is needed for the owner's 6.8.3 host on KWin grounds.
The tip used for 6.8.4 is the import parent, not verified to be the tag itself.

## Existing overlays versus this audit

* Workspace overlay `plasma-workspace-6.8.1-mytop.patch` covers: task model
  (wlr foreign-toplevel), virtual desktops (ext-workspace), shell lock request,
  logout, session config naming. It does **not** touch `showdesktop`, `krunner`,
  `shellcorona` active-output, the input-device KCMs, `virtualkeyboard.cpp` or
  libplasma popup roles.
* Mobile overlay `plasma-mobile-6.8.1-mytop.patch` (branch
  `review/fedora45-6.8.3-overlay`, head `23b802cb`) covers the task switcher UI
  and power-menu/logout. It does **not** touch `windowplugin/windowutil.cpp`,
  `mobileshellstate/windowlistener.cpp`, the homescreen `windowlistener.cpp`
  files, `envmanager`, `raiselockscreenplugin` or `kwinsettings.cpp`.

## Gaps in Carabiner, ranked

| ID | Missing piece | Blocks | Design note |
| --- | --- | --- | --- |
| G1 | Output management control path (apply layout, scale, transform, mode, enable, primary, priority; enumerate outputs with modes and EDID identity) | KScreen on four monitors | `carabiner-protocol-notes.md` §1 |
| G2 | Global-shortcut host (`org.kde.kglobalaccel`) fed by Carabiner key events | Shortcuts, KRunner key, app shortcuts, shortcut KCM | §2 |
| G3 | Form-factor and tablet-mode signal (`TabletModeManager` equivalent) and a profile switch replacing envmanager's `/Effects` and `/Scripting` calls | Touch/docked layout | §3 |
| G4 | Window metadata beyond wlr foreign-toplevel (geometry, stacking, workspace membership, show-desktop) | Task manager polish, pager | §4 |
| G5 | `org.freedesktop.ScreenSaver`, idle auto-lock, `LockedHint` handling | Lock on idle, media players inhibiting idle | §5 |
| G6 | `org_kde_plasma_surface` equivalent for popup roles, or a mapping onto layer-shell popups | OSD, tooltips, notifications placement | §6 |
| G7 | Screenshot and colour-picker service | Spectacle, portal Screenshot, Lilac quick setting | §7 |
| G8 | On-screen keyboard host (`org.kde.KWin.VirtualKeyboard`) | Touch layout text input | §8 |
| G9 | Touch edge-gesture feed for the Lilac task switcher (the switcher UI itself is in the Mobile overlay) | Lilac gestures | §9 |
| G10 | Night light, DPMS, blur, shadows | Comfort items | §10 |
| G11 | Input-device configuration (libinput) interface | Mouse, Touchpad, Tablet KCMs | §11 |

## Ranking by the first milestone

Milestone: a Bazzite login that shows the shell, switches touch/docked layouts,
lists and activates host windows, and offers KScreen arrangement for a
four-monitor workstation. "Bazzite login" means an SDDM session entry that starts
Carabiner and `plasmashell` (not `plasma-login-manager`).

| Rank | Gap | Milestone item | Why it blocks | Smallest unblocking step |
| --- | --- | --- | --- | --- |
| 1 | G1 output control | Four-monitor KScreen | Stock KScreen shows no outputs and cannot apply | Option A, accepted, spec in `carabiner-protocol-notes.md` §1 (registry/device 26, management 22; output globals reach systemsettings only through a compositor-launched settings client, write tier stricter than read) |
| 2 | G3 form factor / profile | Touch/docked layout switch | `TabletModeManager` absent, so tablet mode never engages. envmanager's effect and script calls are dropped | `mytop_form_factor_v1` (§3) plus consumers: libkscreen and portal settings patch, envmanager call replaced by one `set_profile` |
| 3 | G8 on-screen keyboard | Touch layout usable | `virtualkeyboard.cpp:13` has no host; text entry on a touch-only device fails | Pick `plasma-keyboard` and `text-input-v3` / `input-method-v2` in Carabiner |
| 4 | G2 global-shortcut host | Shell feels complete | No `org.kde.kglobalaccel`; app shortcut registration and KRunner key fail | Helper plus `mytop_global_shortcuts_v1` (§2). Carabiner's built-in keys cover the milestone meanwhile |
| 5 | G4 window metadata and show-desktop | Host windows list and activate | List and activate already work via the overlay; show-desktop, pager geometry and mobile `WindowListener` do not | Port `showdesktop` and mobile listeners to the overlay task model; extend foreign-toplevel (§4) later |
| 6 | G9 edge gesture | Lilac only | Switcher UI exists; swipe trigger missing | `mytop_edge_gesture_v1` (§9) |
| 7 | G5 ScreenSaver, idle lock | Not a blocker | Lock itself works; idle auto-lock and media inhibits are missing | Helper owning `org.freedesktop.ScreenSaver` (§5) |
| 8 | G6 popup roles | Not a blocker | Popups still show; placement and OSD roles degrade | Protocol or layer-shell mapping (§6) |
| 9 | G11, G7, G10 | Not a blocker | Input KCMs, screenshots, DPMS and night light | After the milestone |

Items that need no Carabiner or shell work: do not start `startplasma-*`,
`plasma-login-manager` or KWin units; hide the `kwin` KCMs; cut `Requires: kwin`
from the Lavender subpackages. `kded_kscreen` does not exist in `kscreen` 6.8.3 or 6.8.4 (layouts are restored by
KWin), so there is nothing to disable; Carabiner's persistence is the single writer
(notes §1, correction 2).

## Patch proposals (shell side)

Nothing was implemented in this lane, and no overlay patch was written; per the 2026-12-03 coordinator table the lane is docs-only until the Carabiner and Lavender-assembly owners accept the design notes. The two
candidates that are safe to write without a compiler are only worth doing after
the protocol decisions in the design notes. Proposed overlay patches, in the
`packaging/fedora45/*.patch` style, in order of value:

1. `0010-libkscreen-mytop-backend.patch`. Add a `backends/mytop` backend to
   libkscreen that talks the protocol chosen for G1. KScreen KCM, `kscreen-doctor`
   and `kscreen` OSD then work unchanged. Large (≈ 1.5k lines); needs CI.
2. `0011-kglobalacceld-standalone-host.patch`. Add a small `kglobalacceld`
   executable that instantiates `KGlobalAccelD`, owns the bus name, and
   forwards key events received from G2's protocol. About 200 lines.
3. `0012-formfactor-source.patch`. Make `libkscreen` and the portal settings read
   tablet mode from G3 instead of `org.kde.KWin.TabletModeManager`.
4. `0013-mobile-windowlistener-foreign-toplevel.patch`. Port `WindowListener`
   and `WindowUtil` in plasma-mobile onto the overlay's foreign-toplevel model.
5. `0014-showdesktop-task-model.patch`. Implement show-desktop through the
   overlay task model; leave the KWin D-Bus path as a fallback.
6. `0015-input-device-kcms-backend.patch`. Add a libinput backend to
   the Mouse and Touchpad KCMs (G11).

Every patch must keep the KDE SPDX headers and licences on the files it touches;
new files must carry their own `SPDX-License-Identifier`.

## Runtime guards recommended for the session now (no code needed)

* Do not start `startplasma-wayland`, `plasma-workspace.target`,
  `plasma-kwin_wayland.service`, `plasma-ksmserver.service` or `plasma-ksplash.service`.
* Do not install the `kwin`, `kwin-wayland` or `kwin-x11` packages as hard
  requirements of the Mytop Plasma subpackages. The overlay specs currently
  "preserve Fedora's KWin package dependencies" (`packaging/fedora45/README.md`);
  list which subpackages `Requires: kwin` and cut them for Lavender.
* Hide `kcm_kwin*` modules and the KRunner `kwin` runner from the Lavender menu.
* Keep `MYTOP_PLASMA_ADAPTERS` on so `MYTOP_PLASMA_WLR_TASKS` and
  `MYTOP_PLASMA_EXT_WORKSPACE` select the Mytop models.

## Next audit targets

1. KDE Frameworks plugins need the framework sources (KWindowSystem, KIdleTime,
   KGlobalAccel); not in the repo and not on this machine. Needs the owner's go-ahead to fetch.
2. Hidden framework dependencies, same as item 1, plus `kwayland-integration` (subtree, read only by protocol list).
3. `plasma-workspace` pieces not yet read line by line: `applets/notifications`,
   `applets/systemtray`, `libnotificationmanager`, `kcms/lookandfeel`, `krunner`
   shortcuts, `appmenu`, `ksplash`.
4. Done in the second pass: spectacle, krdp, colour picker, kdeinhibit, breeze. Remaining: `plasma-nm`, `plasma-pa`, `bluedevil`, `discover`, `kinfocenter` (`kcms/kwinsupportinfo`), `plasma-setup`, `plasma-login-manager`.
5. `plasma-keyboard` as the G8 candidate.
6. Done: 6.8.3 to 6.8.4 shows no KWin-related change (see the section above).
7. Runtime: with a build, watch `busctl --user monitor` for `org.kde.KWin` calls
   during a Mytop login to confirm the list. Not possible here (no builds, no session run).

## Not verified

* Nothing was built, run or tested at runtime.
* 6.8.3 line numbers were not checked (only that no KWin-related line changed).
* The existing overlay's behaviour against 6.8.4 was not checked.
* Framework-side behaviour (KWindowSystem, KIdleTime, KGlobalAccel plugins) was
  inferred from Plasma call sites, not read.
