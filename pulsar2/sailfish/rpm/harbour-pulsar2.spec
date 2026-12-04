%global __os_install_post %{nil}
%global debug_package %{nil}
Name:       harbour-pulsar2
Version:    1.1.1
Release:    1
Summary:    Pulsar II, native port (Sailfish/QML frontend)
License:    GPL-3.0-or-later
Source0:    %{name}-%{version}.tar.gz
# The old SDL/Wayland package is replaced by this Qt/Silica frontend.
Obsoletes:  pulsar2 < 1.1.0-4
Requires:   sailfishsilica-qt5
Requires:   qt5-qtdeclarative-qmlscene

%description
Pulsar II (Loriciels, 1984) for the Thomson TO7/70, with a native Sailfish
Silica frontend.  It ships no original game data: the levels, objects and
sprites are decoded at start-up from the player's own pulsar.bin or .k7.

%prep
%setup -q

%build

%install
rm -rf %{buildroot}
mkdir -p %{buildroot}
cp -a usr %{buildroot}/

%files
%defattr(-,root,root,-)
/usr/share/harbour-pulsar2
/usr/share/applications/harbour-pulsar2.desktop
/usr/share/icons/hicolor/*/apps/harbour-pulsar2.png
/usr/share/licenses/harbour-pulsar2

%changelog
* Thu Dec 03 2026 manu <manu@localhost> - 1.1.0-1
- Native Silica/QML frontend: fullscreen, landscape, back gesture, in-game volume
