%global lavender_prefix %{_prefix}/lib/lavender

Name:           onii-carabiner
Version:        0.1
Release:        %{build_release}.unstable%{?dist}
Summary:        Carabiner, the Onii Rainbow Wayland compositor
License:        GPL-3.0-only AND MIT-CMU AND LGPL-2.1-or-later
URL:            https://github.com/mytop-project/carabiner
Source0:        compositor.tar.gz
# Session sources: the shared launcher and LXQt/sway entries are in this repository (session/);
# the container launcher is mytop-containers desktop/, the compositor-granted launcher is
# windowcast packaging/linux.
Source2:        wlr-layer-shell-unstable-v1.xml
# Lavender session files, from mytop-project/lavender-session (not from the OniiDroid desktop-linux sources).
Source3:        lavender-session.tar.gz
Source4:        container-desktop.tar.gz
Source5:        windowcast-launcher.tar.gz
BuildRequires:  gcc
BuildRequires:  make
BuildRequires:  meson
BuildRequires:  pkgconfig(libdrm)
BuildRequires:  pkgconfig(libsystemd)
BuildRequires:  pkgconfig(pixman-1)
BuildRequires:  pkgconfig(pangocairo)
BuildRequires:  pkgconfig(wayland-client)
BuildRequires:  pkgconfig(wayland-protocols) >= 1.39
BuildRequires:  pkgconfig(wayland-scanner)
BuildRequires:  pkgconfig(wayland-server)
BuildRequires:  pkgconfig(wlroots-0.19)
BuildRequires:  pkgconfig(xcb-icccm)
BuildRequires:  pkgconfig(xcb-ewmh)
BuildRequires:  pkgconfig(xkbcommon)
Suggests:       xorg-x11-server-Xwayland
Provides:       mytop-compositor = %{version}-%{release}
Provides:       mytop-compositor%{?_isa} = %{version}-%{release}
Obsoletes:      mytop-compositor < 0.2

%description
Onii Rainbow's standalone Wayland compositor for native Linux desktops.

%package -n rainbow-session-common
Summary:        Common files for native Onii Rainbow desktop sessions
Provides:       mytop-session-common = %{version}-%{release}
Provides:       mytop-session-common%{?_isa} = %{version}-%{release}
Obsoletes:      mytop-session-common < 0.2
Requires:       %{name}%{?_isa} = %{version}-%{release}
Requires:       /usr/bin/dbus-run-session
Requires:       /usr/bin/dbus-update-activation-environment
Requires:       foot
Requires:       qt6-qtwayland
Requires:       swaylock
Requires:       xdg-utils

%description -n rainbow-session-common
Shared session launcher and compositor-granted Windowcast launcher.

%package -n mytop-desktop-session
Summary:        Native Mytop LXQt desktop session
Requires:       rainbow-session-common = %{version}-%{release}
Requires:       lxqt-panel
Requires:       lxqt-qtplugin
Requires:       lxqt-runner
Requires:       lxqt-session
Requires:       pcmanfm-qt
Recommends:     rainbow-environment-tools
Recommends:     xdg-desktop-portal-lxqt
Recommends:     xdg-desktop-portal-gtk

%description -n mytop-desktop-session
Display manager entry and session files for running the LXQt desktop
on the native Mytop compositor.

%if 0%{?with_lavender_session}
%package -n lavender-session
Summary:        Lavender desktop preview based on KDE Plasma
Requires:       rainbow-session-common = %{version}-%{release}
# Lavender's own workspace pieces. Stock Plasma, KDE Frameworks, Qt and the KDE
# applications are consumed as installed, and nothing here replaces them.
%if 0%{?with_lavender_desktop}
Requires:       lavender-workspace = %{lavender_desktop_plasma}
Requires:       plasma-desktop = %{lavender_desktop_plasma}
Requires:       plasma-workspace = %{lavender_desktop_plasma}
Requires:       (qt6-qtbase >= %{lavender_desktop_qt} with qt6-qtbase < %{lavender_desktop_qt_next})
Requires:       (qt6-qtwayland >= %{lavender_desktop_qt} with qt6-qtwayland < %{lavender_desktop_qt_next})
%else
# Keep the historical management test bundle compatible with its own fixture.
Requires:       lavender-workspace >= 6.8.3
Requires:       plasma-desktop
%endif
Requires:       kdialog
Requires:       plasma-pa
Requires:       /usr/bin/busctl
Requires:       /usr/bin/kreadconfig6
Requires:       /usr/bin/wpctl
Requires:       /usr/libexec/kf6/polkit-kde-authentication-agent-1
Requires:       xdg-desktop-portal-gtk
Recommends:     fuzzel
Recommends:     plasma-nm
Requires:       xorg-x11-server-Xwayland

%description -n lavender-session
Lavender is a desktop environment preview based on KDE Plasma and part of
Onii Rainbow by Onii Mediaworks. This package includes the Lavender login
entry, branding, launchers, and portal settings for the Carabiner
compositor. It starts only Lavender's own files from
%{lavender_prefix}, on a private D-Bus session with private configuration
roots, and leaves a stock Plasma session of the same user untouched.
KDE Plasma retains its upstream credits and licensing.

%if 0%{?with_lavender_desktop}
%package -n onii-lavender-desktop
Summary:        Onii Rainbow Lavender desktop with environment tools
BuildArch:      noarch
Requires:       lavender-session = %{version}-%{release}
Requires:       rainbow-environment-tools = %{version}-%{release}
Requires:       rainbow-virtd >= 0.2
Requires:       rainbow-virtd-vm >= 0.2

%description -n onii-lavender-desktop
Install this package to select the compatible Lavender session, workspace
and Carabiner compositor in a single transaction, together with the existing
Environment Manager and Rainbow user-session daemon with local libvirt support.
Stock KDE Plasma remains separate. Installing the packages does not create
workloads or enable privileged services. An unreleased Settings-integrated
manager is not included.
%endif
%endif

%package -n lavender-session-observer
Summary:        Local Lavender session lifecycle diagnostics
BuildArch:      noarch
Requires:       python3
Requires:       /usr/bin/journalctl
Requires:       /usr/bin/rpm
Recommends:     kdialog

%description -n lavender-session-observer
Optional user timer and readout for the Lavender lifecycle journal markers.
Stores a bounded private local snapshot; the timer is not enabled at install.

%package -n rainbow-environment-tools
Summary:        Onii Rainbow desktop environment controls
Provides:       mytop-container-tools = %{version}-%{release}
Provides:       mytop-container-tools%{?_isa} = %{version}-%{release}
Obsoletes:      mytop-container-tools < 0.2
Requires:       mytop-container-agent
Requires:       jq
Requires:       kdialog
Recommends:     /usr/bin/notify-send

%description -n rainbow-environment-tools
Desktop launcher for discovering, enrolling, inspecting, starting,
and stopping workloads in the Rainbow user service. Supports rootless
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
tar -xf %{SOURCE4}
tar -xf %{SOURCE5}
%if 0%{?with_lavender_session}
tar -xf %{SOURCE3}
%endif
mkdir -p wlroots/protocol
cp %{SOURCE2} wlroots/protocol/

%build
%meson -Dwlroots_source_dir="$PWD/wlroots"
%meson_build

%install
%meson_install
%make_install -C session PREFIX=%{_prefix}
install -D -m 755 observer/lavender-session-observer %{buildroot}%{_bindir}/lavender-session-observer
install -D -m 755 observer/lavender-save-diagnostics %{buildroot}%{_bindir}/lavender-save-diagnostics
install -D -m 644 observer/lavender-save-diagnostics.desktop %{buildroot}%{_datadir}/applications/lavender-save-diagnostics.desktop
install -D -m 644 observer/lavender-session-observer.service %{buildroot}%{_prefix}/lib/systemd/user/lavender-session-observer.service
install -D -m 644 observer/lavender-session-observer.timer %{buildroot}%{_prefix}/lib/systemd/user/lavender-session-observer.timer
%make_install -C container-desktop/desktop PREFIX=%{_prefix}
# The historical A4 fixture predates the manager icon.
: > environment-icon.files
if test -f container-desktop/desktop/rainbow-environment-manager.svg; then
    icon=%{_datadir}/icons/hicolor/scalable/apps/rainbow-environment-manager.svg
    test -s "%{buildroot}$icon"
    printf '%s\n' "$icon" > environment-icon.files
fi
# Preserve the desktop-entry ID for existing launchers, but update its visible label.
sed -i 's/^Name=.*/Name=Rainbow Environment Manager/' \
    %{buildroot}%{_datadir}/applications/mytop-containers.desktop
%make_install -C windowcast/packaging/linux PREFIX=%{_prefix}
%if 0%{?with_lavender_session}
%make_install -C lavender-session PREFIX=%{_prefix} LAVENDER_PREFIX=%{lavender_prefix}
# Plasma Login Manager passes Exec to a shell wrapper that splits it on spaces.
# The Fedora bindir has no spaces, so it needs no Desktop Entry quoting.
sed -i 's|^Exec="\([^"]*\)" |Exec=\1 |' \
    %{buildroot}%{_datadir}/wayland-sessions/mytop-native-lavender.desktop
install -m 755 tools/lavender-display-layout.py %{buildroot}%{_bindir}/lavender-display-layout
test -x %{buildroot}%{_bindir}/lavender-display-layout
preview_entry=%{buildroot}%{_datadir}/wayland-sessions/mytop-native-lavender.desktop
grep -Fx 'Exec=%{_bindir}/mytop-session --native-lavender' "$preview_entry"
grep -Fx 'Name=Lavender (Preview)' "$preview_entry"
grep -Fx 'Icon=mytop-preview' "$preview_entry"
grep -Fx 'TryExec=%{lavender_prefix}/bin/plasmashell' "$preview_entry"
grep -Fx 'DesktopNames=Mytop-Lavender;Mytop;KDE;' "$preview_entry"
test -x %{buildroot}%{_bindir}/mytop-session
test -x %{buildroot}%{_bindir}/mytop-compositor
test -x %{buildroot}%{_datadir}/mytop-session/mytop-lavender-shell
test -x %{buildroot}%{_datadir}/mytop-session/mytop-lavender-launcher
test -x %{buildroot}%{_datadir}/mytop-session/mytop-lavender-lock
test -r %{buildroot}%{_datadir}/mytop-session/mytop-lavender-env
grep -Fx 'lavender_prefix=%{lavender_prefix}' %{buildroot}%{_datadir}/mytop-session/mytop-lavender-env
test -s %{buildroot}%{_datadir}/mytop-session/lavender-wallpaper.svg
test -s %{buildroot}%{lavender_prefix}/share/xdg-desktop-portal/mytop-lavender-portals.conf
test -x %{buildroot}%{_datadir}/mytop-session/mytop-lavender-autostart
test -s %{buildroot}%{lavender_prefix}/share/dbus-1/services/org.kde.KSplash.service
test -s %{buildroot}%{lavender_prefix}/etc/xdg/plasma-welcomerc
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
install -m 644 packaging/portal-capture-draft/mytop-lavender-screencast-portals.conf \
    %{buildroot}%{_datadir}/xdg-desktop-portal/
%endif
rm %{buildroot}%{_datadir}/wayland-sessions/mytop.desktop \
   %{buildroot}%{_datadir}/wayland-sessions/mytop-lxqt.desktop \
   %{buildroot}%{_datadir}/wayland-sessions/mytop-native.desktop
rm %{buildroot}%{_datadir}/xdg-desktop-portal/mytop-portals.conf \
   %{buildroot}%{_datadir}/mytop-session/{sway.conf,waybar.json,native-waybar.json,style.css}

%check
%meson_test
%if 0%{?with_lavender_session}
/bin/sh -n "%{buildroot}%{_datadir}/mytop-session/mytop-lavender-shell"
/bin/sh -n "%{buildroot}%{_datadir}/mytop-session/mytop-lavender-env"
/bin/sh -n "%{buildroot}%{_datadir}/mytop-session/mytop-lavender-autostart"
/bin/sh -n "%{buildroot}%{_bindir}/mytop-session"
preview_help=$("%{buildroot}%{_bindir}/mytop-compositor" --help)
if ! grep -Fq -- '[--xwayland auto]' <<< "$preview_help"; then
    printf '%s\n' 'The Lavender session requires a compositor built with XWayland support.' >&2
    exit 1
fi
%endif

%files
%license LICENSE protocols/MIT-CMU.txt protocols/LGPL-2.1-or-later.txt
%doc README.md
%{_bindir}/mytop-compositor

%files -n rainbow-session-common
%license LICENSE windowcast/LICENSE
%{_bindir}/mytop-session
%dir %{_datadir}/mytop-session
%{_datadir}/mytop-session/mytop-windowcast

%files -n mytop-desktop-session
%license LICENSE
%{_datadir}/mytop-session/lxqt-managed-panel/
%{_datadir}/wayland-sessions/mytop-native-lxqt.desktop
%{_datadir}/xdg-desktop-portal/mytop-lxqt-portals.conf

%if 0%{?with_lavender_session}
%files -n lavender-session
%license lavender-session/LICENSE
%{_bindir}/lavender-display-layout
%{_datadir}/mytop-session/mytop-lavender-env
%{_datadir}/mytop-session/mytop-lavender-shell
%{_datadir}/mytop-session/mytop-lavender-launcher
%{_datadir}/mytop-session/mytop-lavender-lock
%{_datadir}/mytop-session/mytop-lavender-autostart
%{_datadir}/mytop-session/lavender-wallpaper.svg
%{_datadir}/wayland-sessions/mytop-native-lavender.desktop
%{_datadir}/icons/hicolor/scalable/apps/mytop-preview.svg
%dir %{lavender_prefix}
%dir %{lavender_prefix}/share
%dir %{lavender_prefix}/share/xdg-desktop-portal
%{lavender_prefix}/share/xdg-desktop-portal/mytop-lavender-portals.conf
%dir %{lavender_prefix}/share/dbus-1
%dir %{lavender_prefix}/share/dbus-1/services
%{lavender_prefix}/share/dbus-1/services/org.kde.KSplash.service
%dir %{lavender_prefix}/etc
%dir %{lavender_prefix}/etc/xdg
%{lavender_prefix}/etc/xdg/plasma-welcomerc

%if 0%{?with_lavender_desktop}
%files -n onii-lavender-desktop
%endif
%endif

%files -n lavender-session-observer
%license LICENSE
%{_bindir}/lavender-session-observer
%{_bindir}/lavender-save-diagnostics
%{_datadir}/applications/lavender-save-diagnostics.desktop
%{_prefix}/lib/systemd/user/lavender-session-observer.service
%{_prefix}/lib/systemd/user/lavender-session-observer.timer

%files -n rainbow-environment-tools -f environment-icon.files
%license container-desktop/LICENSE
%{_bindir}/mytop-containers
%{_datadir}/applications/mytop-containers.desktop

%if 0%{?with_obs_capture_draft}
%files -n mytop-obs-capture-draft
%license LICENSE
%{_datadir}/mytop-obs-capture-draft/
%{_datadir}/xdg-desktop-portal/portals/mytop.portal
%{_datadir}/xdg-desktop-portal/mytop-lavender-screencast-portals.conf
%endif
