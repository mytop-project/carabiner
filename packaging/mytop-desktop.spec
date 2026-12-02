Name:           mytop-compositor
Version:        0.1
Release:        %{build_release}.unstable%{?dist}
Summary:        Mytop native Wayland compositor
License:        GPL-3.0-only
URL:            https://github.com/mytop-project/mytop-compositor
Source0:        compositor.tar.gz
Source1:        desktop-session.tar.gz
Source2:        wlr-layer-shell-unstable-v1.xml
BuildRequires:  gcc
BuildRequires:  make
BuildRequires:  meson
BuildRequires:  pkgconfig(libdrm)
BuildRequires:  pkgconfig(pixman-1)
BuildRequires:  pkgconfig(wayland-protocols) >= 1.39
BuildRequires:  pkgconfig(wayland-scanner)
BuildRequires:  pkgconfig(wayland-server)
BuildRequires:  pkgconfig(wlroots-0.19)
BuildRequires:  pkgconfig(xkbcommon)

%description
Mytop's standalone Wayland compositor for native Linux desktops.

%package -n mytop-desktop-session
Summary:        Native Mytop LXQt desktop session
Requires:       %{name}%{?_isa} = %{version}-%{release}
Requires:       dbus-tools
Requires:       foot
Requires:       lxqt-panel
Requires:       lxqt-qtplugin
Requires:       lxqt-runner
Requires:       lxqt-session
Requires:       pcmanfm-qt
Requires:       qt6-qtwayland
Requires:       swaylock
Requires:       xdg-utils
Recommends:     xdg-desktop-portal-lxqt
Recommends:     xdg-desktop-portal-gtk
Recommends:     mytop-container-tools

%description -n mytop-desktop-session
Display manager entry and session files for running the LXQt desktop
on the native Mytop compositor.

%package -n mytop-container-tools
Summary:        Native desktop controls for Mytop containers
Requires:       mytop-container-agent
Requires:       jq
Requires:       kdialog

%description -n mytop-container-tools
Desktop launcher for inspecting, starting, and stopping the container
configured in the Mytop user service.

%prep
%setup -q -n compositor
tar -xf %{SOURCE1}
mkdir -p wlroots/protocol
cp %{SOURCE2} wlroots/protocol/

%build
%meson -Dwlroots_source_dir="$PWD/wlroots"
%meson_build

%install
%meson_install
%make_install -C desktop/desktop-linux PREFIX=%{_prefix}
session_manifest="%{_builddir}/mytop-preview-session.files"
: > "$session_manifest"
if [ -f "%{buildroot}%{_datadir}/wayland-sessions/mytop-native-plasma.desktop" ]; then
    printf '%s\n' '%{_datadir}/wayland-sessions/mytop-native-plasma.desktop' >> "$session_manifest"
fi
if [ -f "%{buildroot}%{_datadir}/xdg-desktop-portal/mytop-plasma-portals.conf" ]; then
    printf '%s\n' '%{_datadir}/xdg-desktop-portal/mytop-plasma-portals.conf' >> "$session_manifest"
fi
rm %{buildroot}%{_datadir}/wayland-sessions/mytop.desktop \
   %{buildroot}%{_datadir}/wayland-sessions/mytop-lxqt.desktop \
   %{buildroot}%{_datadir}/wayland-sessions/mytop-native.desktop
rm %{buildroot}%{_datadir}/xdg-desktop-portal/mytop-portals.conf \
   %{buildroot}%{_datadir}/mytop-session/{sway.conf,waybar.json,native-waybar.json,style.css}

%files
%license LICENSE
%doc README.md
%{_bindir}/mytop-compositor

%files -n mytop-desktop-session -f %{_builddir}/mytop-preview-session.files
%license desktop/LICENSE
%{_bindir}/mytop-session
%{_datadir}/mytop-session/
%{_datadir}/wayland-sessions/mytop-native-lxqt.desktop
%{_datadir}/xdg-desktop-portal/mytop-lxqt-portals.conf

%files -n mytop-container-tools
%license desktop/LICENSE
%{_bindir}/mytop-containers
%{_datadir}/applications/mytop-containers.desktop
