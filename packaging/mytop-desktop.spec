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
BuildRequires:  pkgconfig(cairo)
BuildRequires:  pkgconfig(wayland-client)
BuildRequires:  pkgconfig(wayland-protocols) >= 1.39
BuildRequires:  pkgconfig(wayland-scanner)
BuildRequires:  pkgconfig(wayland-server)
BuildRequires:  pkgconfig(wlroots-0.19)
BuildRequires:  pkgconfig(xcb-icccm)
BuildRequires:  pkgconfig(xcb-ewmh)
BuildRequires:  pkgconfig(xkbcommon)
BuildRequires:  pkgconfig(egl)
BuildRequires:  pkgconfig(glesv2)
# A private session bus for the CaptureInteractive test (tracker #1040, item 01).
BuildRequires:  dbus-daemon
# Launch feedback's icon helper draws the icon with Qt, outside the compositor.
BuildRequires:  gcc-c++
BuildRequires:  pkgconfig(Qt6Gui)
%if 0%{?with_lavender_session}
# Server-side window decorations (rainbow-decoration, tracker #1017 K21): KDE's decoration API and plug-in loading.
BuildRequires:  cmake
BuildRequires:  cmake(KDecoration3)
BuildRequires:  cmake(KF6CoreAddons)
BuildRequires:  cmake(KF6Config)
BuildRequires:  cmake(KF6ColorScheme)
%endif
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
# Ranges, not exact versions (tracker #1035): Plasma's bugfix releases within the
# supported Plasma version keep working; the next Plasma version needs a Lavender
# built for it. lavender-lockstep.env still records the exact builds qualified together.
Requires:       (lavender-workspace >= %{lavender_desktop_plasma} with lavender-workspace < %{lavender_desktop_plasma_next})
# Lavender's own shell package and applets (com.oniimediaworks.lavender.*), tracker #1013.
Requires:       (lavender-desktop >= %{lavender_desktop_plasma} with lavender-desktop < %{lavender_desktop_plasma_next})
Requires:       (plasma-desktop >= %{lavender_desktop_plasma} with plasma-desktop < %{lavender_desktop_plasma_next})
Requires:       (plasma-workspace >= %{lavender_desktop_plasma} with plasma-workspace < %{lavender_desktop_plasma_next})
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
# The window decoration plug-ins rainbow-decoration loads, as KWin does (tracker #1017 K21).
Recommends:     plasma-breeze
Recommends:     aurorae
Requires:       xorg-x11-server-Xwayland

%description -n lavender-session
Lavender is a desktop environment preview based on KDE Plasma and part of
Onii Rainbow by Onii Mediaworks. This package includes the Lavender login
entry, branding, launchers, and portal settings for the Carabiner
compositor. It starts only Lavender's own files from %{lavender_prefix},
which have their own names (tracker #1013), with private configuration roots
and shared identity and user data, and leaves KDE Plasma on the same install
untouched.
KDE Plasma retains its upstream credits and licensing.

%if 0%{?with_lavender_desktop}
%package -n onii-lavender-desktop
Summary:        Onii Rainbow Lavender desktop with environment tools
BuildArch:      noarch
Requires:       lavender-session = %{version}-%{release}
Requires:       rainbow-environment-tools = %{version}-%{release}
# Everyday desktop parts that stock Plasma installs through its group but that
# no Plasma package requires: Bluetooth (bluedevil), display settings and the
# monitor OSD (kscreen, which works through Carabiner's output management),
# the file manager (Dolphin) and the Network applet. Power Devil is already
# required by plasma-workspace; it is named here so it cannot be dropped.
Requires:       bluedevil
Requires:       dolphin
Requires:       kscreen
Requires:       plasma-nm
Requires:       powerdevil
# Built from mytop-containers, not this spec: any release up to the next breaking
# version (tracker #1035), not only the one built in the same run.
Requires:       (rainbow-environment-manager >= 0.2.0 with rainbow-environment-manager < 0.3)
Requires:       (rainbow-virtd >= 0.3 with rainbow-virtd < 0.4)
Requires:       (rainbow-virtd-vm >= 0.3 with rainbow-virtd-vm < 0.4)
Requires:       qemu-kvm
# The VM RPM only recommends the graphical console dependencies.
Requires:       gtk3
Requires:       gtk-vnc2
Requires:       python3-gobject
Requires:       (onii-atl >= %{lavender_atl_version_release} with onii-atl < 0.1)
Requires:       (onii-lavender-settings >= %{lavender_desktop_plasma} with onii-lavender-settings < %{lavender_desktop_plasma_next})
Requires:       (onii-lavender-power >= %{lavender_desktop_plasma} with onii-lavender-power < %{lavender_desktop_plasma_next})

%description -n onii-lavender-desktop
Install this package to select the compatible Lavender session, workspace
and Carabiner compositor in a single transaction, together with the native
Environment Manager and Rainbow user-session daemon with local libvirt support.
Stock KDE Plasma remains separate. Installing the packages does not create
workloads or enable privileged services. The legacy controls remain available
as a separate launcher action.
%endif
%endif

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

%if 0%{?with_lavender_session}
%global decoration_helper_option enabled
%else
%global decoration_helper_option disabled
%endif

%build
%meson -Dwlroots_source_dir="$PWD/wlroots" -Dlaunch_icon_helper=enabled -Ddecoration_helper=%{decoration_helper_option}
%meson_build

%install
%meson_install
%make_install -C session PREFIX=%{_prefix}
%make_install -C container-desktop/desktop PREFIX=%{_prefix}
install -d "%{buildroot}%{_libexecdir}"
mv "%{buildroot}%{_bindir}/mytop-containers" "%{buildroot}%{_libexecdir}/rainbow-environment-manager-legacy"
install -m 755 packaging/rainbow-environment-manager-launch "%{buildroot}%{_bindir}/mytop-containers"
# The historical A4 fixture predates the manager icon.
# Keep the file list nonempty on Fedora even when the icon is absent.
printf '%s\n' '%{_datadir}/applications/mytop-containers.desktop' > environment-desktop.files
if test -f container-desktop/desktop/rainbow-environment-manager.svg; then
    icon=%{_datadir}/icons/hicolor/scalable/apps/rainbow-environment-manager.svg
    test -s "%{buildroot}$icon"
    printf '%s\n' "$icon" >> environment-desktop.files
fi
# Preserve the desktop-entry ID for existing launchers, but update its visible label.
sed -i 's/^Name=.*/Name=Rainbow Environment Manager/' \
    %{buildroot}%{_datadir}/applications/mytop-containers.desktop
# The Fedora path has no spaces. GLib's executable lookup reports the first
# token verbatim, while launch parses quotes; keep both consumers consistent.
sed -i -e 's|^Exec="%{_bindir}/mytop-containers"$|Exec=%{_bindir}/mytop-containers|' \
    -e '/^Categories=/a Actions=Legacy;' "%{buildroot}%{_datadir}/applications/mytop-containers.desktop"
cat >> "%{buildroot}%{_datadir}/applications/mytop-containers.desktop" <<'EOF'

[Desktop Action Legacy]
Name=Open legacy environment controls
Exec=%{_bindir}/mytop-containers --legacy
EOF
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
grep -Fx 'TryExec=%{lavender_prefix}/bin/lavender-shell' "$preview_entry"
grep -Fx 'DesktopNames=Mytop-Lavender;Mytop;KDE;' "$preview_entry"
test -x %{buildroot}%{_bindir}/mytop-session
test -x %{buildroot}%{_bindir}/mytop-compositor
test -x %{buildroot}%{_bindir}/mytop-host-attach
test -x %{buildroot}%{_libexecdir}/mytop-screenshot
test -x %{buildroot}%{_libexecdir}/mytop-private-connect
test -x %{buildroot}%{_libexecdir}/rainbow-launch-icon
test -x %{buildroot}%{_libexecdir}/rainbow-decoration
test -x %{buildroot}%{_datadir}/mytop-session/mytop-lavender-shell
%if 0%{?with_lavender_desktop}
test -x %{buildroot}%{_datadir}/mytop-session/mytop-lavender-user-scope
test -x %{buildroot}%{_datadir}/mytop-session/mytop-lavender-supervise
%endif
test -x %{buildroot}%{_datadir}/mytop-session/mytop-lavender-launcher
test -x %{buildroot}%{_datadir}/mytop-session/mytop-lavender-lock
test -r %{buildroot}%{_datadir}/mytop-session/mytop-lavender-env
grep -Fx 'lavender_prefix=%{lavender_prefix}' %{buildroot}%{_datadir}/mytop-session/mytop-lavender-env
test -s %{buildroot}%{_datadir}/mytop-session/lavender-wallpaper.svg
test -s %{buildroot}%{lavender_prefix}/share/xdg-desktop-portal/mytop-lavender-portals.conf
test -x %{buildroot}%{_datadir}/mytop-session/mytop-lavender-autostart
test -x %{buildroot}%{_datadir}/mytop-session/mytop-lavender-bus-run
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
%if 0%{?with_lavender_desktop}
/bin/sh -n "%{buildroot}%{_datadir}/mytop-session/mytop-lavender-user-scope"
%endif
/bin/sh -n "%{buildroot}%{_datadir}/mytop-session/mytop-lavender-env"
/bin/sh -n "%{buildroot}%{_datadir}/mytop-session/mytop-lavender-autostart"
/bin/sh -n "%{buildroot}%{_datadir}/mytop-session/mytop-lavender-bus-run"
/bin/sh -n "%{buildroot}%{_bindir}/mytop-session"
/bin/sh tests/session/bus-run.sh "%{buildroot}%{_datadir}/mytop-session/mytop-lavender-bus-run"
/bin/sh tests/session/shared-stores.sh "%{buildroot}%{_datadir}/mytop-session/mytop-lavender-env"
/bin/sh tests/session/user-scope.sh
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
%{_bindir}/mytop-host-attach
%{_libexecdir}/mytop-screenshot
%{_libexecdir}/mytop-private-connect
%{_libexecdir}/rainbow-launch-icon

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
%{_libexecdir}/rainbow-decoration
%{_datadir}/mytop-session/mytop-lavender-env
%{_datadir}/mytop-session/mytop-lavender-shell
# Historical A4 intentionally keeps its older session source.
%if 0%{?with_lavender_desktop}
%{_datadir}/mytop-session/mytop-lavender-user-scope
%{_datadir}/mytop-session/mytop-lavender-supervise
%endif
%{_datadir}/mytop-session/mytop-lavender-launcher
%{_datadir}/mytop-session/mytop-lavender-lock
%{_datadir}/mytop-session/mytop-lavender-autostart
%{_datadir}/mytop-session/mytop-lavender-power-check
%{_datadir}/mytop-session/mytop-lavender-diagnose
%{_datadir}/mytop-session/mytop-lavender-bus-run
%dir %{_prefix}/lib/systemd/user/drkonqi-coredump-launcher@.service.d
%{_prefix}/lib/systemd/user/drkonqi-coredump-launcher@.service.d/10-lavender-session.conf
%{_prefix}/lib/systemd/user/lavender-session.target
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

%files -n rainbow-environment-tools -f environment-desktop.files
%license container-desktop/LICENSE
%{_bindir}/mytop-containers
%{_libexecdir}/rainbow-environment-manager-legacy

%if 0%{?with_obs_capture_draft}
%files -n mytop-obs-capture-draft
%license LICENSE
%{_datadir}/mytop-obs-capture-draft/
%{_datadir}/xdg-desktop-portal/portals/mytop.portal
%{_datadir}/xdg-desktop-portal/mytop-lavender-screencast-portals.conf
%endif
