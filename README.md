# Mytop compositor

Set `MYTOP_KEYBOARD_REPEAT_RATE` in the session environment to change the
repeat rate in keys per second (default 25, range 0–100). Zero disables repeat.
Set `MYTOP_KEYBOARD_REPEAT_DELAY_MS` to change the initial delay (default 600,
range 0–5000). Restart the session to apply the settings.

The keymap comes from KDE's `kxkbrc` (`[Layout]` `LayoutList`, `VariantList`, `Model`,
and `Options` with `ResetOldOptions=true`), and repeat and Num Lock from `kcminputrc`
`[Keyboard]`, as KWin reads them; System Settings' saves apply at once. Several
layouts switch with Meta+Alt+K, the XKB toggle options, or `org.kde.keyboard`
(see `keyboard_layouts.h`). Fields `kxkbrc` leaves empty fall back to
`XKB_DEFAULT_LAYOUT`, `XKB_DEFAULT_VARIANT`, and `XKB_DEFAULT_OPTIONS` in the
session environment, and the repeat variables above apply when `kcminputrc` has no value. If compilation fails, the compositor
tries a US layout so the keyboard remains usable. Desktop shortcuts follow the
physical key positions shown for a US keyboard.

Set `XCURSOR_THEME` to an installed cursor theme and `XCURSOR_SIZE` to the
desired cursor size (default 24) in the session environment.

A standalone Wayland compositor component built with C, Meson, and wlroots
0.19. It has no Android, container engine, shell toolkit, or Compose dependency.
The compositor is built and installed independently. The Linux login entries
and the LXQt session integration live in
[Droidtop's desktop-linux directory](https://github.com/mytop-project/droidtop/tree/develop/desktop-linux).

It uses wlroots backend discovery for direct DRM/KMS and nested Wayland. It can
also start with wlroots' headless backend. It enables outputs, draws xdg-shell
windows and popups, forwards pointer and keyboard input, and provides the normal
Wayland seat clipboard within a session. Layer-shell surfaces support panel
and launcher placement, per-output exclusive zones, keyboard focus, and
popups attached with `get_popup`. It prints its new `WAYLAND_DISPLAY`
on standard output after the backend starts. A nested client can use that
socket independently of the parent display.

## Build and run

The build needs Meson, Ninja, a C compiler, pkg-config, and the Wayland server,
Wayland protocols 1.39 or newer, wlroots 0.19, and xkbcommon development packages. It generates
protocol server headers with `wayland-scanner`. When the wlroots package omits
the layer-shell protocol header, Meson can read the XML from the installed
`wlr-protocols` package or a matching wlroots checkout provided through
`-Dwlroots_source_dir`.

```sh
meson setup /tmp/mytop-compositor-build .
meson compile -C /tmp/mytop-compositor-build
WLR_BACKENDS=wayland /tmp/mytop-compositor-build/mytop-compositor
```

The nested example starts from an existing Wayland session. Direct DRM
operation needs a usable seat and graphics device. For a display-less run,
wlroots accepts `WLR_BACKENDS=headless WLR_HEADLESS_OUTPUTS=1`.

### X11 applications

When wlroots is built with XWayland, `mytop-compositor --xwayland on`
enables a lazy XWayland server for trusted local X11 applications. On
Fedora the optional runtime package is `xorg-x11-server-Xwayland`.
Mytop prints its new `DISPLAY` and passes it to its desktop shell and
application launchers. The compositor does not forward a parent
`DISPLAY` or pass its X11 display to the locker or capture client.

The desktop manages floating X11 windows and their associated popups,
and supports focus, close, minimize, maximize and fullscreen. A focused
X11 window can request an interactive move or resize during its primary
pointer press. X11 applications share the session's legacy X server. Use a separate
display and socket namespace for isolated workloads. The preview does
not provide X11 window capture.

On a direct session, `--touch-output NAME` ties touch devices without an
output association to a named display such as `eDP-1`. Their input waits
until that display is connected and enabled.

### Switching windows

Hold Alt and press Tab or Shift+Tab to walk recent windows on the current
workspace. Carabiner draws a title list on the focused display; release Alt
to select or press Escape to cancel. Minimized windows can be restored by
selecting them. The overlay does not request thumbnails or expose a new
desktop-control protocol. The existing Super+Tab shortcut is unchanged.

### Fedora 45 Lavender desktop package

The Onii Rainbow Unstable RPM feed is disabled by default and unsigned. Add the
[Onii Rainbow repo file](https://mytop-project.github.io/carabiner/onii-rainbow-unstable.repo)
and enable it explicitly for the desktop install:

```sh
sudo dnf config-manager addrepo --from-repofile=https://mytop-project.github.io/carabiner/onii-rainbow-unstable.repo
sudo dnf --enable-repo=onii-rainbow-unstable install onii-lavender-desktop
```

Existing `mytop-unstable` entries use the same package feed and may stay as-is.
Don't enable both identifiers at the same time.

The metapackage installs the matching Lavender session and Workspace,
Carabiner (`onii-carabiner`), and Rainbow's shared session files
(`rainbow-session-common`). It includes the native Rainbow Environment
Manager (`rainbow-environment-manager`) and `rainbow-virtd` with its libvirt
QEMU support (`rainbow-virtd-vm`). The same desktop ID opens the Qt window
in Lavender. Choose **Open legacy environment controls** for the dialog UI
from `rainbow-environment-tools`. Other sessions retain their system entry.
To upgrade an existing installation, run
`sudo dnf --enable-repo=onii-rainbow-unstable upgrade onii-lavender-desktop`.
Installation leaves the stock Plasma session, workloads, and executable
paths intact. Normal upgrades replace the old `mytop` RPM names.

The Fedora 45 package check uses the real, pinned Lavender Workspace RPMs
and verifies that the dependency transaction and session registration succeed.
Verify Lavender and the stock Plasma login entries separately on real hardware.

### Touchpad gestures

Carabiner serves `zwp_pointer_gestures_v1`, so applications get pinch zoom,
hold, and swipes with other finger counts (browser back and forward, map and
document zoom). A three-finger swipe is the compositor's: swipe left (more than
a short distance) for the next workspace, right for the previous one. It never
reaches a client and does nothing while the session is locked.

### Blanking displays (DPMS)

Carabiner serves KDE's `org_kde_kwin_dpms` so Power Devil, through libkscreen,
can blank and wake displays on idle, from the power menu and from the lid
action. Standby and suspend blank like off. Only real panels (DRM outputs)
report support; nested and headless displays do not. A blanked display keeps
its place in the layout and its windows stay where they are. Any keyboard,
pointer or touch input wakes every blanked display, and a locked session wakes
with a fresh lock-screen frame. Blanking is not offered to compartment clients.

### Keeping the screen awake during video

In a private desktop session Carabiner also answers `org.freedesktop.ScreenSaver`
(and `org.kde.screensaver`) on the session bus, as kscreenlocker does in KWin.
A player or browser that calls `Inhibit` holds the compositor's idle state, so
the idle lock and idle notifications wait, and the call is forwarded to Power
Devil's policy agent so it does not dim or suspend either. The inhibition ends
on `UnInhibit` or when the client leaves the bus; only the client that took one
may release it. `Lock` and `SetActive(true)` start the session locker,
`SimulateUserActivity` counts as input, `GetSessionIdleTime` reports time since
the last input, and `ActiveChanged` follows the lock. Nothing can unlock through
this interface. Inhibitions are not offered while the session is locked. Any
process of the same user on the bus may call it.

### Closing the lid

With the lid closed and another display in use, the built-in panel (`eDP-*`,
`LVDS-*` or `DSI-*`) is switched off and its windows move to the other display.
Opening the lid, or unplugging the last other display, brings the panel back at
its old position. With no other display, Carabiner does nothing on lid close;
suspend is Power Devil's decision through logind. Any displays you disabled
yourself stay as you left them.

### Display arrangement

To carry over a stock Plasma Wayland layout, run `kscreen-doctor --json`
in stock Plasma and save the output to a file. On Fedora, the Lavender
preview package supplies a command to preview both settings without writing
to either session:

```sh
lavender-display-layout output-layout < lavender-displays.json
lavender-display-layout primary-output < lavender-displays.json
```

From a source checkout, use `python3 tools/lavender-display-layout.py` in place
of `lavender-display-layout`. Save the two results under the corresponding names in Mytop's configuration
directory after checking the connector names. The converter preserves active
display positions, scale, rotation, current mode and display priority. It also
records connected disabled outputs. The converter rejects mirrored layouts.
For a fresh preview, `lavender-display-layout install-new < lavender-displays.json`
saves one Lavender layout file. Its priority sets the primary display. The
installer keeps any existing Lavender layout or primary override, and does
not write the stock Plasma configuration.


Put one `CONNECTOR X Y` entry per monitor in
`${XDG_CONFIG_HOME:-$HOME/.config}/mytop/output-layout`. Restart Mytop
to apply changes. The coordinates place the monitor's top-left corner
in logical pixels, after any output scaling. Negative coordinates and
`#` comments are allowed. For example, four 1920×1080 logical monitors
in a two-by-two arrangement might use:

```text
DP-1       0      0
DP-2    1920      0
DP-3       0   1080
HDMI-A-1 1920  1080
```

Use your connector names and logical monitor sizes. Align adjacent edges
for continuous pointer travel. Add optional settings after the coordinates,
for example `DP-2 1920 0 scale=1.5 rotation=90`. Use `DP-2 disabled` to leave
a specific connector off. Scale accepts values from
1 to 4 and overrides the session scale on that monitor. Rotation accepts
0, 90, 180 or 270 degrees counterclockwise. For 90 or 270 degrees, swap the
logical width and height when planning the positions. If the backend
rejects a configured scale or rotation, Mytop retries with the session
scale and the backend's existing orientation.

Set `mode=2560x1440@144000` to select an advertised 2560×1440 mode
at 144 Hz. Give the refresh rate in millihertz, for example `59940` for
59.94 Hz. Mytop prefers an exact match and accepts the nearest advertised
rate within 100 mHz at the same resolution. If no matching mode is
available or the backend rejects it, Mytop tries the preferred mode
with the same scale and rotation.
The compositor logs the applied `mode=` value, scale, transform and
logical bounds when a display becomes active or the backend changes its
geometry. If a requested mode fails, Mytop logs the advertised refresh
rates for the requested resolution.

The last valid entry for a connector wins. Invalid lines are ignored.
Monitors keep their settings across disconnects and reconnects. Unknown
connectors use wlroots automatic placement beside the configured displays.
Without the file, all displays use the automatic arrangement.

The arrangement controls where displays and their panels appear. Set the
primary connector separately to choose which display Plasma treats as
primary.

### Primary display

Put the connector name, such as `DP-2`, on the first line of
`${XDG_CONFIG_HOME:-$HOME/.config}/mytop/primary-output`. Restart the
Mytop session after editing the file. Spaces, tabs and a trailing `#` comment
are allowed around the connector. For a one-session override, set
`MYTOP_NATIVE_PRIMARY_OUTPUT` in the session environment.

The compositor publishes the desktop output order through
[KDE's output-order protocol](https://github.com/KDE/plasma-wayland-protocols/blob/cd65734cccdf2c60b2e446b0e6416400e697755d/src/protocols/kde-output-order-v1.xml).
Plasma uses the first output as its primary display. If the configured
connector is unavailable, the next enabled connector by saved `priority=NUM`
takes precedence until the configured display returns. Connectors without a
priority are ordered by name after those with a priority. The session log
records the complete order published to Plasma after output changes. The compositor publishes
display names and their order without changing saved Plasma panel settings.

### Plasma shell surface contract

Carabiner keeps window placement, focus and output policy in the compositor.
The supervised Lavender shell receives the KDE Plasma Shell metadata
protocol on its existing private connection; ordinary clients and guests
do not. Applet popup positions use logical desktop coordinates and are
bounded to a connected output. Normal app windows keep normal placement;
panel reservation and stacking still use layer-shell.

Built-in shell surfaces and extension UI should reuse Rainbow's plugin API
for UI data and actions. This protocol adapter is below that API: it adds
neither a new plugin format nor direct compositor access for plugins. The
host is responsible for policy checks on any extension action.

The wire definition is vendored from KDE plasma-wayland-protocols commit
`cd65734cccdf2c60b2e446b0e6416400e697755d`, retaining its license header.
This slice handles applet popup placement, not every KDE surface role.
Acceptance on Fedora 45: compare Kickoff, clock, and a tray flyout at
100% and 150%, including a second output; check dismissal and verify
the ordinary-client registry does not expose this protocol.

## Session and integration boundaries

The current compositor has basic window placement and click-to-focus. The
native desktop session should keep its provisional backend until the layer-shell
panel and launcher work end to end alongside a usable window and workspace
workflow and session lock. The layer-shell path has not been verified with
LXQt. The bundled Waybar configuration uses the compositor's private
taskbar connection.

Shells that provide their own panel can use `--private-desktop-session PATH`
to receive the same taskbar and workspace protocols on the shell's own
Wayland connection (`WAYLAND_SOCKET`). Mytop supervises the shell as the
desktop session and revokes its connection when it exits. The desktop shell
is the only panel client in this mode, so it cannot be combined with
`--shell-panel` or `--panel`. Application clients using the public display
socket have no access to these protocols.
Droidtop's embedded desktop additionally
needs the existing host bridge operations or negotiated replacements.

### KWin behaviour the Plasma shell expects

In a private desktop session the compositor provides, on the shell connection
only, replacements for state that Plasma components read from KWin. Each is
hidden from every other client by the global filter (guests, capture clients
and the public socket never see them).

* `mytop_global_shortcuts_v1`: the process serving `org.kde.kglobalaccel`
  registers (keysym, modifier mask) grabs. A matching press and its release go
  to that process and to no client. Built-in accelerators run first, grabs are
  inert while the session is locked and disappear with the host connection.
  Modifier-only, pointer and axis shortcuts are not supported.
* `mytop_form_factor_v1`: tablet mode (available, engaged) and a window
  profile (touch, docked, desktop). Tablet mode follows a tablet-mode switch
  that has reported a state, or touch hardware without a pointer, with a
  500 ms debounce and an override. In tablet mode with a second display in use the profile is docked instead of touch. While tablet mode is engaged, the built-in
  panel rotates with the device (accelerometer through iio-sensor-proxy, as in
  KWin); `~/.config/mytop/rotation-lock` containing `on` freezes the rotation.
  Outside tablet mode the panel keeps its configured rotation. The override (auto, on or off) is kept in
  `~/.config/mytop/tablet-mode` and restored at the next start. Under the touch profile new top-level
  windows open maximized. A switch is recognised from its first event, and
  docked is never detected, only requested.
* `mytop_virtual_keyboard_v1`: on-screen keyboard state. The shell reports
  whether a keyboard program is available and enabled; the compositor adds
  whether the focused client has an enabled `zwp_text_input_v3` (now served to
  applications) and derives active and visible: a keyboard that stops being
  active is hidden. It draws and starts nothing, and carries no input-method
  traffic, so `plasma-keyboard` (input-method v1) still cannot type through it.
* `zwlr_data_control_manager_v1` and `ext_data_control_manager_v1`: offered to
  the shell connection only (and not while locked), so the shell's clipboard
  history can watch selections. Other clients, including privileged-looking
  helpers on the public socket, cannot bind them.

The Qt helper that hosts `KGlobalAccelD`, the D-Bus facade for unmodified
consumers and the Plasma-side patches are separate work. Nothing here has been
exercised against a real Plasma component; the protocol tests run against
libwayland clients on the headless test display.

The native session can start Waybar with
`--panel /usr/bin/waybar --panel-config /path/to/native-waybar.json`
and an optional `--panel-style` path. The panel discovers monitor geometry
with xdg-output and uses layer shell for placement. On its private Wayland
connection, the panel can read the five workspace states and request activation.
The panel can also see and activate the current workspace's mapped
toplevels, including minimized windows it can restore. It can minimize
a window again. Window handles close when their workspace is left, the
session locks, or the panel disconnects. The compositor rejects both
workspace activation and window commands while locked or while a layer
owns keyboard focus. Ordinary applications and the locker cannot bind
these interfaces. The panel receives no capture or locker access and
uses no Sway IPC modules.
If Waybar exits, the compositor revokes the private connection and
keeps the keyboard shortcuts and applications available. Alt+Tab or
Super+Tab cycles through visible windows on the active workspace. Hold
Shift as well to cycle in reverse. Alt+F4 or Super+Shift+Q closes the
focused window. Window keys follow KWin's defaults: Super+Left, Super+Right,
Super+Up and Super+Down tile the window to that half of the display; a second
direction makes a quarter (Super+Left then Super+Up gives the top-left quarter),
the opposite side switches halves, and the side the window is already on moves it
to the next display that way. Super+PgUp maximizes or restores, Super+PgDown
minimizes, Super+Backspace leaves fullscreen, the tile or maximize, Super+F
toggles fullscreen. Dragging a window against the left or right edge tiles it to
that half, near a corner to the quarter, against the top edge maximizes
(`[Windows] ElectricBorderTiling`, `ElectricBorderMaximize`,
`ElectricBorderCornerRatio` in kwinrc). Dragging or resizing a tiled window
frees it. Meta+left drag moves a window, Meta+middle click raises or lowers it,
Meta+right drag resizes it (kwinrc `[MouseBindings]`), and the focus policy,
click raise and auto raise follow kwinrc `[Windows]`, as KDE's Window Behavior
page writes them. Screen edges and hot corners follow kwinrc `[ElectricBorders]`
(Show Desktop, Lock Screen, KRunner, Application Launcher), with KWin's delay,
one-pixel resistance and cooldown. Window rules from `~/.config/kwinrulesrc`, as
KDE's Window Rules page writes them, are applied when a window opens and again on
reconfigure: position, size, screen, maximize, fullscreen, minimize, keep
above/below, skip taskbar, closeable and virtual desktops (regular expressions are
POSIX extended).
Holding Shift while dragging a window drops it into a custom tile of the layout
KWin keeps in kwinrc `[Tiling]` (three columns until one is edited), shared with
KDE. Meta+T opens KWin's tile editor over every display: split, add floating
tiles, delete, drag the handles between tiles, set the padding, or load one of
KWin's three ready layouts; windows in tiles follow as the layout changes. Alt+F3, an app's own window-menu request (right click on a titlebar it draws) and
the `Operations menu` mouse command open KWin's window menu, drawn by the
compositor: Desktops (All Desktops, each desktop to add or remove the window,
Move to each desktop, Add to New Desktop), Move to Screen, Maximize, Minimize,
Keep Above Others, More Actions (Move, Resize, Keep Below Others, Fullscreen, Configure
Special Window Settings…) and Close. Night Light follows the `[NightColor]` group of `~/.config/kwinrc`
(`Active`, `Mode` 0 constant or 1 day and night, `DayTemperature`,
`NightTemperature`) and is applied as a gamma ramp on every output that has
one. Carabiner serves `org.kde.KWin.NightLight` (`inhibit`, `uninhibit`,
`preview`, `stopPreview` and the status properties) and
`org.kde.KWin.reconfigure`, which the Night Light settings page calls after
writing the file. Day and night mode follows the sunrise and sunset schedule
from the Night Time service (`org.kde.NightTime`, started with the session).
Until that service answers it uses fixed times (night 20:00 to 07:00,
half-hour transitions).
The Print key saves a picture of the display under the pointer to
`~/Pictures/Screenshots/Screenshot_DATE_TIME.png`. Carabiner starts
`/usr/libexec/mytop-screenshot` (or the program named by `--screenshot-tool`)
on a private connection; that connection alone sees the capture protocols
(`ext-image-copy-capture`), so no other client can take screenshots through
this path. The built-in Print key comes before the global shortcut service,
so it wins over Spectacle if both are installed.
The panel's Show Desktop button works through `org.kde.KWin` (`showDesktop`,
`showingDesktop`): every window on the workspace is minimized and the same
windows return when it is toggled off.
Dragging a tiled window away from its half restores its earlier size under the pointer.
Dropping a dragged window within 8 px of a display's left or right edge
tiles it to that half; dropping it at the top edge maximizes it, as in Plasma.
A translucent rectangle previews the target while the window is dragged.
Super+Shift+Right and Super+Shift+Left move the focused window, including fullscreen games, to the next or previous enabled display in layout order. Displays are
ordered left to right and top to bottom when aligned, with wraparound at either
end.

With a desktop session configured, **Super+Shift+E** opens its session menu
if one is configured. Otherwise, use the desktop session's **Log Out** action
to end the session cleanly.

Use `--shell-panel /absolute/path/to/panel` to give another panel the same
private Wayland connection. The compositor launches it without arguments.
The panel must open its Wayland connection using `WAYLAND_SOCKET`.
The compositor retries a managed panel crash once. If the session is locked,
it waits until unlock before relaunching the panel.

Windowcast owns capture transport and remote control. To allow a local
one-window grant, start the compositor with `--capture-client` pointing to
an absolute trusted launcher that opens the inherited `WAYLAND_SOCKET`.
Focus a window and press **Super+Shift+S** to start or stop sharing.
To share more than one window, repeat `--capture-client` with up to four
distinct trusted launchers. Configure each launcher with its own listener
address and state directory. In a multi-launcher session the shortcut
toggles the focused window's share. From a focused panel, it stops all
active shares. Press **Ctrl+Super+Shift+S** to stop all shares from anywhere
in the unlocked session. Session lock and logout also revoke every share.
A red border marks the window with an active capture grant and stays out of
the video. The production Droidtop Agent logs separately when its listener
is ready for trusted devices.
The dedicated connection can discover only the selected window and can
bind only its capture protocols, SHM and `mytop_window_control_manager_v1`.
It gets no output listing, desktop capture, seat or clipboard.

Control is a second grant. With the shared window focused, press
**Super+Shift+C** to let the viewer drive it, and again to take control back.
The border turns amber while control is granted. Remote pointer, wheel and
key input (`mytop-window-control-v1.xml`) goes to the shared window only, in
the captured frame's pixels, and never reaches the compositor's shortcuts,
the desktop or another window. A remote click or key raises and focuses the
shared window. Input is dropped while the session is locked, while a system
surface holds exclusive focus, and during a local move, resize or drag.
Taking control back, or ending the share, releases every key and button the
viewer held. A new share always starts without control.

The grant reads one unchanged-size primary surface up to 3840×2160, with
no sub-surfaces, popups, viewport crops or transforms. Sharing stops if you
minimize the window or switch away from its workspace. It also stops when
the window leaves all enabled displays, closes, the session locks, or the
capture client disconnects. To share again, return to the window, focus it,
and press **Super+Shift+S**.
Unsupported frames close the grant before another capture is sent.

#### Global shortcuts on the session bus

In a private desktop session the compositor also owns `org.kde.kglobalaccel`
on the user's session bus (object `/kglobalaccel`), so KDE applications and
the shell can register global shortcuts without a separate daemon. It serves
`doRegister`, `unRegister`, `setShortcut`/`setShortcutKeys`, `shortcut`,
`defaultShortcut`, `getComponent`, `allComponents` and the availability and
lookup calls. A registered key is taken after the compositor's own
accelerators declined it, announced as `globalShortcutPressed` and
`globalShortcutReleased` on `/component/<name>`, and is not delivered to any
window. Nothing fires while the session is locked; a release that follows a
press is still announced.

Limits: registrations are kept only while the compositor runs, key chords of
more than one key are ignored, contexts are not modelled, and
`yourShortcutsChanged` is never emitted. The bus cannot tell its clients
apart, so any process of the same user on the session bus can register a
shortcut; confining a plugin's bus access needs the D-Bus filter, which does
not exist yet. If the bus is missing or the name is already owned (a stock
KDE session running at the same time) the service is simply not offered.

#### A partial `org.kde.KWin` on the session bus

The compositor also claims `org.kde.KWin` in a private desktop session and
answers only what the shell asks at startup: `/KWin` `activeOutputName` (the
output with the pointer; an error when there is none) and `supportInformation`,
and `/org/kde/KWin` `org.kde.KWin.TabletModeManager` (`tabletModeAvailable`,
`tabletMode` and their change signals), fed by the form-factor state above.

Owning the name makes the compositor look like KWin to programs that only test
for the name. Everything else KWin offers there is absent and returns an error
reply: window effects, `ScreenShot2`, `VirtualKeyboard`, the input-device and
virtual-desktop interfaces, `showDesktop`, `Session`, `NightLight`. A program
that skips a feature when the name is missing will now try it and fail instead.
As with the shortcut service, the name is not claimed when it is already owned.

Since tracker #1017 piece H the facade also has KWin's `/Effects`
(`org.kde.kwin.Effects`, answered from the compositor's own effects),
`/Compositor` (`org.kde.kwin.Compositing`: compositing is always on) and
`/Session` (`org.kde.KWin.Session`: state and session names are kept; `quit`
and `closeWaylandWindows` are refused for every caller on the bus).

#### Screenshots for KDE tools (`org.kde.KWin.ScreenShot2`)

Spectacle and other KDE tools take screenshots through
`org.kde.KWin.ScreenShot2` (`/org/kde/KWin/ScreenShot2`, version 4): the
workspace, one screen, the active screen, an area, the active window or a
window by the id an earlier capture returned. The picture comes back as KWin's
raw premultiplied ARGB32 through the caller's pipe. Only a program whose
executable and folder belong to root, and that a root-owned desktop file in
`/usr/share/applications` or `/usr/local/share/applications` lists with
`X-KDE-DBUS-Restricted-Interfaces=org.kde.KWin.ScreenShot2` (Spectacle's
does), may call it, and never while the session is locked; everyone else gets
`org.kde.KWin.ScreenShot2.Error.NoAuthorized`. The compositor never handles
pixels: it plans the picture and runs `mytop-screenshot --raw` on a private
connection that alone sees the capture protocols. A window is drawn alone from
its own surfaces, so nothing on top of it shows.
`CaptureInteractive` answers `Cancelled` for now and `hide-caller-windows` is
not honoured yet.

### Portal output capture prerequisite

A session supervisor can pass an absolute `--portal-capture-launcher PATH`
and `--portal-capture-backend PATH` for a trusted ScreenCast backend. This
requires a configured session locker. The compositor creates a socket
pair and passes only the backend end as `WAYLAND_SOCKET`. Only that Wayland client can
bind the output capture source and its image-copy manager. It can list
outputs and allocate shared memory. It has no access to seats, clipboard,
the locker, or Windowcast's one-window grant.

Locking or disconnecting destroys the private connection and its capture
resources, then terminates the backend process group, including a chooser
that has not closed. After unlock, the compositor waits for the old
backend to exit before giving a new backend a new socket. Old portal
sessions cannot survive this handoff. An unexpected exit while unlocked
does not trigger a restart loop.

The inactive `packaging/portal-capture-draft/start-wlr-portal` launcher
expects the supervisor to pass the capture descriptor as `WAYLAND_SOCKET`
and the ordinary display name as `WAYLAND_DISPLAY`. The backend consumes
the private descriptor while Slurp opens its chooser on the ordinary
display. The launcher requires a backend with the draft
`--require-chooser` mode against xdg-desktop-portal-wlr 0.9.0. It pins a
configuration that times out or cancels without selecting an output.
The strict backend rejects unreadable configuration and one-line choices
that do not match a monitor. It ignores restore tokens, requires each new
session to pass the chooser, and serves ScreenCast without Screenshot.
The chooser also has a 60-second timeout, with a forced stop after two
more seconds. After explicit approval and before opening a capture session,
the strict backend requests a compositor indicator for the selected
monitor. Its bright outline remains while at least one approved capture
session for that monitor exists. The compositor refuses a capture if it
cannot place the outline, and revokes the private portal connection if an
active monitor disappears or can no longer display it. The outline is part
of the composited monitor and will also appear in an OBS recording.

Keep ScreenCast disabled until the outline on rotated and scaled outputs,
chooser cancellation, PipeWire access, and lock and unlock have been
verified with a request or stream in progress.

GitHub Actions must produce the RPMs for this preview. The RPM spec includes
the launcher in the optional `mytop-obs-capture-draft` package when the
workflow passes `with_obs_capture_draft=1`. The Fedora Unstable workflow
currently does not build that package or the matching strict portal backend.

With those artifacts installed, run the launcher from an existing Wayland
session with absolute paths to the compositor, strict portal backend, and
native OBS.

```sh
/usr/share/mytop-obs-capture-draft/start-obs-preview \
    /path/to/mytop-compositor /path/to/strict/xdg-desktop-portal-wlr /usr/bin/obs
```

The launcher opens one nested output and starts OBS against a temporary
session bus, permission store, PipeWire server, and application profile.
Its portal exports monitor selection only. To bring an app into the
same nested display, append `-- /absolute/path/to/app` and any app arguments
to the launch command. The app uses the temporary profile and private
session bus. Closing OBS ends the preview. The optional app can exit while
OBS keeps recording.
Set `MYTOP_OBS_PREVIEW_AUDIO=1` on
the launch command to let native OBS use the regular desktop's local
PipeWire PulseAudio socket. This gives OBS access to desktop audio and
microphones exposed by that server while screen capture continues
through the private portal. Audio is disconnected by default. Runtime
checks are still needed for sound sources, stream recovery after unlock,
and the capture outline on rotated and scaled outputs.

Any local client in this session can create a layer overlay and request
exclusive keyboard focus. The seat clipboard is also session-wide. Use this
configuration only for mutually trusted clients. A cross-compartment display
requires authenticated filtering of privileged globals. Fibrewall and the
container engine own enforcement and workload lifecycle outside this display
server.

## Session lock

A session supervisor can opt into `ext-session-lock-v1` by passing
`--lock-fd FD` with a connected Unix stream endpoint inherited by the
compositor. It passes the other endpoint to its trusted locker as
`WAYLAND_SOCKET`. Only that exact Wayland client can discover and claim
the lock global. The compositor leaves it disabled on normal standalone
starts.

The compositor hides regular windows and panels, cancels grabs, clears
the seat clipboard, and routes keyboard and pointer focus to the locker.
An output without a lock surface is blanked. The compositor acknowledges
the lock after each enabled output reports a locked presentation and
defers enabling new outputs until unlock. If the locker goes away without
unlocking, the desktop stays hidden. The supervisor must end that session
to recover from a lost locker connection.

The locker is responsible for authenticating the user. For a managed native
session, use `--locker PATH` instead of `--lock-fd FD`. Super+Escape hides
the desktop, starts that fixed foreground executable and passes it one end
of a new private connection. Only one locker can be active. If it exits
without unlocking, the compositor tries one replacement while the desktop
stays hidden. Super+Escape can retry again if needed, including when the locker is still running but has not presented a lock. A locker that needs to daemonize is unsuitable because the
compositor revokes the connection when its managed child exits.

The native session uses the distribution's foreground Swaylock, which
needs working local authentication such as its PAM service. The locker must
connect on the inherited `WAYLAND_SOCKET` and complete the Wayland unlock
request before exiting. Other configured programs use only the public
session socket. These paths have received static review only.

See [tracker #919](https://github.com/mytop-project/tracker/issues/919) and the
[wlroots API reference](https://wlroots.pages.freedesktop.org/wlroots/).


`--direct-logind on` is an explicit direct-login mode. It requires a
local active logind user session for the compositor process and opens
only its DRM seat using libseat's logind backend. Nested, headless and
alternate libseat backends use the regular launch path. With a locker
configured, this mode requests a logind sleep delay and keeps the desktop
hidden until a fresh unlock after wake. Logind can suspend when its delay
expires even when no locked frame was confirmed. If the system bus is
lost, Mytop discards the old delay and reconnects with backoff. An active
sleep veil stays in place until the authenticated logind service reports
that sleep preparation has ended. The session log reports when the delay
is armed. If logind reports no usable delay or denies the request, Mytop
logs that manual locking is required.

On equipment that powers an existing output down on suspend, verify that
the first frame after wake shows only the lock screen or a blank background.
Unlock and confirm that layout, scale and running applications are restored.
A newly attached display can wait until unlock. A wake-commit failure
leaves that output off and reports the display name in the session log.

### Tablet window chooser

When Carabiner reports tablet mode, swipe inward from the middle half of the
current touchscreen output's left edge to open the workspace window chooser.
The gesture must start in the first 12 logical pixels and move inward at least
72 logical pixels within 650 ms. The narrow start strip is reserved while in
tablet mode: touches that begin there do not reach apps, even if the swipe is
not recognized. Desktop posture and the keyboard shortcut are unchanged.

Tap a window to switch, swipe vertically to move through the list, or tap
outside the list to dismiss it. The chooser is compositor-drawn and doesn't
capture app contents. It needs at least two eligible windows on the current
workspace. The edge is currently fixed; this does not add a bindable gesture
or a new privileged interface.

### Launch the Environment Manager

The packaged Rainbow Environment Manager menu entry keeps its existing
`mytop-containers.desktop` ID. On Fedora builds with the native manager
installed, old pinned `/usr/bin/mytop-containers` launchers and the stock
KDE menu open the same native manager. **Open legacy environment controls**
continues to open the old dialog explicitly. Builds without the native
manager continue to use the legacy controls. User overrides that point at
another executable are not rewritten.

## Display settings (Lavender Settings)

Reading and changing the display arrangement (`kde_output_device_v2`,
`kde_output_management_v2`) is limited to the private shell connection and to
one Lavender Settings process that the compositor starts itself. Any other
settings window sees no displays.

The compositor serves `org.mytop.Carabiner` on the session bus, object
`/org/mytop/Carabiner`, with one method:

* `OpenSettings(s page)` starts `/usr/bin/lavender-settings` (or the path given
  with `--settings-app`) over a private Wayland connection that may configure the
  displays. `page` is empty or a plain module name such as `kcm_kscreen`; the
  program and its other arguments are fixed. While that window is open, later
  calls only raise it. The connection is dropped when the session locks.

The Lavender Settings launcher calls this method and falls back to a plain start
outside a Carabiner session.

## Battery protection when Power Devil is missing

Power Devil warns at a low battery level and hibernates or sleeps at a critical
one. If it is not running in a Lavender session, the compositor does the same
with Power Devil's own settings (`BatteryLowLevel`, `BatteryCriticalLevel` and
`BatteryCriticalAction` in `powerdevilrc`; defaults 10, 5 and hibernate when the
machine can, otherwise sleep). It checks the battery in `/sys/class/power_supply`
every 30 seconds (every 10 seconds when low), shows a low and a critical
notification, and carries out the action 30 seconds after the critical
notification unless the charger is plugged in. It does nothing while Power Devil
owns `org.kde.Solid.PowerManagement`, except as a backstop: if Power Devil is
running but the battery still falls two points below the critical level (its
action failed or was refused), the compositor sleeps or hibernates the machine.

## Default display scale

A display with no saved setting uses the same KWin scale policy as a new layout.
Laptop panels target 125 dpi, rounded to 5% steps, so a 286 × 179 mm panel at
2560 × 1600 starts at 180%. Unknown physical size gives 100%.
`--output-scale` overrides this default.
A scale set through KScreen is rounded to 120ths, the unit clients are told.
