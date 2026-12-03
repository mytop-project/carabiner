Name:           mytop-compositor
Version:        0.1
Release:        %{build_release}.unstable%{?dist}
Summary:        Mytop native Wayland compositor
License:        GPL-3.0-only AND MIT-CMU
URL:            https://github.com/mytop-project/mytop-compositor
Source0:        compositor.tar.gz
Source1:        desktop-session.tar.gz
Source2:        wlr-layer-shell-unstable-v1.xml
BuildRequires:  gcc
BuildRequires:  make
BuildRequires:  meson
BuildRequires:  pkgconfig(libdrm)
BuildRequires:  pkgconfig(libsystemd)
BuildRequires:  pkgconfig(pixman-1)
BuildRequires:  pkgconfig(wayland-client)
BuildRequires:  pkgconfig(wayland-protocols) >= 1.39
BuildRequires:  pkgconfig(wayland-scanner)
BuildRequires:  pkgconfig(wayland-server)
BuildRequires:  pkgconfig(wlroots-0.19)
BuildRequires:  pkgconfig(xcb-icccm)
BuildRequires:  pkgconfig(xcb-ewmh)
BuildRequires:  pkgconfig(xkbcommon)
Suggests:       xorg-x11-server-Xwayland

%description
Mytop's standalone Wayland compositor for native Linux desktops.

%package -n mytop-session-common
Summary:        Common files for native Mytop desktop sessions
Requires:       %{name}%{?_isa} = %{version}-%{release}
Requires:       /usr/bin/dbus-run-session
Requires:       /usr/bin/dbus-update-activation-environment
Requires:       foot
Requires:       qt6-qtwayland
Requires:       swaylock
Requires:       xdg-utils
Recommends:     mytop-container-tools

%description -n mytop-session-common
Shared session launcher and compositor-granted Windowcast launcher.

%package -n mytop-desktop-session
Summary:        Native Mytop LXQt desktop session
Requires:       mytop-session-common = %{version}-%{release}
Requires:       lxqt-panel
Requires:       lxqt-qtplugin
Requires:       lxqt-runner
Requires:       lxqt-session
Requires:       pcmanfm-qt
Recommends:     xdg-desktop-portal-lxqt
Recommends:     xdg-desktop-portal-gtk

%description -n mytop-desktop-session
Display manager entry and session files for running the LXQt desktop
on the native Mytop compositor.

%if 0%{?with_plasma_preview}
%package -n mytop-plasma-session
Summary:        Lavender desktop preview based on KDE Plasma
Requires:       mytop-session-common = %{version}-%{release}
Requires:       kdialog
Requires:       plasma-desktop
Requires:       plasma-pa
Requires:       plasma-workspace
Requires:       /usr/bin/busctl
Requires:       /usr/bin/kreadconfig6
Requires:       /usr/bin/wpctl
Requires:       /usr/libexec/kf6/polkit-kde-authentication-agent-1
Requires:       xdg-desktop-portal-gtk
Recommends:     fuzzel
Recommends:     plasma-nm
Requires:       xorg-x11-server-Xwayland

%description -n mytop-plasma-session
Lavender is a desktop environment preview based on KDE Plasma and part of
Onii Rainbow by Onii Mediaworks. This package includes the Lavender login
entry, branding, launchers, and portal settings for the Carabiner
compositor. KDE Plasma retains its upstream credits and licensing.
%endif

%package -n mytop-container-tools
Summary:        Native desktop controls for Mytop containers and virtual machines
Requires:       mytop-container-agent
Requires:       jq
Requires:       kdialog
Recommends:     /usr/bin/notify-send

%description -n mytop-container-tools
Desktop launcher for discovering, enrolling, inspecting, starting,
and stopping workloads in the Mytop user service. Supports rootless
Podman containers and libvirt QEMU session virtual machines.

%if 0%{?with_obs_capture_draft}
%package -n mytop-obs-capture-draft
Summary:        Local opt-in launch files for the Mytop ScreenCast draft
Requires:       %{name}%{?_isa} = %{version}-%{release}
Requires:       mytop-screencast-backend%{?_isa}
Requires:       /usr/bin/dbus-run-session
Requires:       /usr/bin/dbus-update-activation-environment
Requires:       /usr/bin/gdbus
Requires:       /usr/bin/pipewire
Requires:       /usr/bin/slurp
Requires:       /usr/bin/swaylock
Requires:       /usr/bin/timeout
Requires:       /usr/bin/wireplumber
Requires:       /usr/libexec/xdg-desktop-portal
Requires:       /usr/libexec/xdg-permission-store
Requires:       xdg-desktop-portal-gtk

%description -n mytop-obs-capture-draft
Opt-in monitor capture launchers and portal profiles for nested OBS and
direct Mytop Env previews. The compositor supervises the dedicated
Mytop ScreenCast backend.
%endif

%prep
%setup -q -n compositor
tar -xf %{SOURCE1}
mkdir -p wlroots/protocol
cp %{SOURCE2} wlroots/protocol/

%build
%meson -Dwlroots_source_dir="$PWD/wlroots"
%meson_build

%check
%meson_test

%install
%meson_install
%make_install -C desktop/desktop-linux PREFIX=%{_prefix}
%if 0%{?with_plasma_preview}
# Plasma Login Manager passes Exec to a shell wrapper that splits it on spaces.
# The Fedora bindir has no spaces, so it needs no Desktop Entry quoting.
sed -i 's|^Exec="\([^"]*\)" |Exec=\1 |' \
    %{buildroot}%{_datadir}/wayland-sessions/mytop-native-plasma.desktop
install -m 755 tools/plasma-display-layout.py %{buildroot}%{_bindir}/lavender-display-layout
test -x %{buildroot}%{_bindir}/lavender-display-layout
preview_entry=%{buildroot}%{_datadir}/wayland-sessions/mytop-native-plasma.desktop
grep -Fx 'Exec=%{_bindir}/mytop-session --native-plasma' "$preview_entry"
grep -Fx 'Name=Lavender (Preview)' "$preview_entry"
grep -Fx 'Icon=mytop-preview' "$preview_entry"
grep -Fx 'TryExec=plasmashell' "$preview_entry"
grep -Fx 'DesktopNames=Mytop-Plasma;Mytop;KDE;' "$preview_entry"
test -x %{buildroot}%{_bindir}/mytop-session
test -x %{buildroot}%{_bindir}/mytop-compositor
test -x %{buildroot}%{_datadir}/mytop-session/mytop-plasma-shell
test -x %{buildroot}%{_datadir}/mytop-session/mytop-plasma-launcher
test -x %{buildroot}%{_datadir}/mytop-session/mytop-plasma-lock
test -s %{buildroot}%{_datadir}/mytop-session/lavender-wallpaper.svg
test -s %{buildroot}%{_datadir}/xdg-desktop-portal/mytop-plasma-portals.conf
test -s %{buildroot}%{_datadir}/icons/hicolor/scalable/apps/mytop-preview.svg
%endif
%if 0%{?with_obs_capture_draft}
install -D -m 755 packaging/portal-capture-draft/start-wlr-portal %{buildroot}%{_datadir}/mytop-obs-capture-draft/start-wlr-portal
install -D -m 644 packaging/portal-capture-draft/wlr-portal.conf %{buildroot}%{_datadir}/mytop-obs-capture-draft/wlr-portal.conf
install -m 755 packaging/portal-capture-draft/start-obs-preview %{buildroot}%{_datadir}/mytop-obs-capture-draft/start-obs-preview
install -m 644 packaging/portal-capture-draft/{pipewire-preview.conf,portals.conf,mytop.portal} \
    %{buildroot}%{_datadir}/mytop-obs-capture-draft/
install -D -m 644 packaging/portal-capture-draft/mytop.portal \
    %{buildroot}%{_datadir}/xdg-desktop-portal/portals/mytop.portal
install -m 644 packaging/portal-capture-draft/mytop-plasma-screencast-portals.conf \
    %{buildroot}%{_datadir}/xdg-desktop-portal/
%endif
%if ! 0%{?with_plasma_preview}
rm -f %{buildroot}%{_datadir}/wayland-sessions/mytop-native-plasma.desktop \
   %{buildroot}%{_datadir}/xdg-desktop-portal/mytop-plasma-portals.conf \
   %{buildroot}%{_datadir}/mytop-session/mytop-plasma-shell \
   %{buildroot}%{_datadir}/mytop-session/mytop-plasma-launcher \
   %{buildroot}%{_datadir}/mytop-session/mytop-plasma-lock \
   %{buildroot}%{_datadir}/mytop-session/lavender-wallpaper.svg \
   %{buildroot}%{_datadir}/icons/hicolor/scalable/apps/mytop-preview.svg
%endif
rm %{buildroot}%{_datadir}/wayland-sessions/mytop.desktop \
   %{buildroot}%{_datadir}/wayland-sessions/mytop-lxqt.desktop \
   %{buildroot}%{_datadir}/wayland-sessions/mytop-native.desktop
rm %{buildroot}%{_datadir}/xdg-desktop-portal/mytop-portals.conf \
   %{buildroot}%{_datadir}/mytop-session/{sway.conf,waybar.json,native-waybar.json,style.css}

%if 0%{?with_plasma_preview}
%check
/bin/sh -n "%{buildroot}%{_datadir}/mytop-session/mytop-plasma-shell"
preview_help=$("%{buildroot}%{_bindir}/mytop-compositor" --help)
if ! grep -Fq -- '[--xwayland auto]' <<< "$preview_help"; then
    printf '%s\n' 'The Fedora Plasma preview requires a compositor built with XWayland support.' >&2
    exit 1
fi
%endif

%files
%license LICENSE protocols/MIT-CMU.txt
%doc README.md
%{_bindir}/mytop-compositor

%files -n mytop-session-common
%license desktop/LICENSE
%{_bindir}/mytop-session
%dir %{_datadir}/mytop-session
%{_datadir}/mytop-session/mytop-windowcast

%files -n mytop-desktop-session
%license desktop/LICENSE
%{_datadir}/mytop-session/lxqt-managed-panel/
%{_datadir}/wayland-sessions/mytop-native-lxqt.desktop
%{_datadir}/xdg-desktop-portal/mytop-lxqt-portals.conf

%if 0%{?with_plasma_preview}
%files -n mytop-plasma-session
%license desktop/LICENSE
%{_bindir}/lavender-display-layout
%{_datadir}/mytop-session/mytop-plasma-shell
%{_datadir}/mytop-session/mytop-plasma-launcher
%{_datadir}/mytop-session/mytop-plasma-lock
%{_datadir}/mytop-session/lavender-wallpaper.svg
%{_datadir}/wayland-sessions/mytop-native-plasma.desktop
%{_datadir}/icons/hicolor/scalable/apps/mytop-preview.svg
%{_datadir}/xdg-desktop-portal/mytop-plasma-portals.conf
%endif

%files -n mytop-container-tools
%license desktop/LICENSE
%{_bindir}/mytop-containers
%{_datadir}/applications/mytop-containers.desktop

%if 0%{?with_obs_capture_draft}
%files -n mytop-obs-capture-draft
%license LICENSE
%{_datadir}/mytop-obs-capture-draft/
%{_datadir}/xdg-desktop-portal/portals/mytop.portal
%{_datadir}/xdg-desktop-portal/mytop-plasma-screencast-portals.conf
%endif
