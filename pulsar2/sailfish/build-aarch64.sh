#!/bin/bash
# Build the Sailfish Qt/Silica frontend for aarch64:
#   - the QML plugin (game core + GameItem) with the Sailfish Qt 5.6 tooling;
#   - a staged tree with QML, plugin, bundled SDL3, icons and desktop file;
#   - the harbour-pulsar2 RPM.
#
# The QML app is run by qmlscene, like harbour-vela: lipstick then owns the
# window, fullscreen, landscape and the back/close gesture.
set -e

R=$(cd "$(dirname "$0")/.." && pwd)
OUT=${OUT:-/dev/shm/sailqt}
IMAGE=${SFOS_IMAGE:-405bacb044ed}
SYSROOT=${SFOS_SYSROOT:-/dev/shm/opencode/port/sysroot-aarch64-tar}
SDLSRC=${SFOS_SDL_SRC:-/dev/shm/opencode/port/SDL3-3.4.20}
SDLLIB=${SFOS_SDL_LIB:-/dev/shm/opencode/port/out-aarch64}
STAGE=$OUT/stage
SRC=$OUT/src

rm -rf "$OUT"
mkdir -p "$OUT" "$STAGE" "$SRC" "$OUT/pkg"

# 1. Compile the plugin.
podman run --rm -i --security-opt label=disable \
    -v "$R:/src:ro,z" \
    -v "$SDLSRC:/sdl3:ro,z" \
    -v "$SDLLIB:/sdl3lib:ro,z" \
    -v "$SYSROOT:/sysroot:ro,z" \
    -v "$OUT:/out:z" \
    "$IMAGE" bash -s < "$R/sailfish/build-inside.sh"

# 2. Stage the package tree.
install -d "$STAGE/usr/share/harbour-pulsar2/qml/Pulsar" \
           "$STAGE/usr/share/harbour-pulsar2/lib" \
           "$STAGE/usr/share/applications" \
           "$STAGE/usr/share/licenses/harbour-pulsar2"
cp -a "$R"/sailfish/qml/. "$STAGE/usr/share/harbour-pulsar2/qml/"
cp "$OUT/libpulsar2.so" "$STAGE/usr/share/harbour-pulsar2/qml/Pulsar/"
cp -a "$SDLLIB"/libSDL3.so* "$STAGE/usr/share/harbour-pulsar2/lib/"
cp "$R/sailfish/harbour-pulsar2.desktop" "$STAGE/usr/share/applications/"
cp "$R/LICENSE" "$R/NOTICE" "$STAGE/usr/share/licenses/harbour-pulsar2/"

for s in 48 72 86 96 108 128 144 192 256; do
    install -D -m 644 "$R/sailfish/icons/${s}x${s}/harbour-pulsar2.png" \
        "$STAGE/usr/share/icons/hicolor/${s}x${s}/apps/harbour-pulsar2.png"
done

# 3. Source tarball for rpmbuild.
mkdir -p "$SRC/harbour-pulsar2-1.1.1"
cp -a "$STAGE/usr" "$SRC/harbour-pulsar2-1.1.1/"
tar czf "$OUT/harbour-pulsar2-1.1.1.tar.gz" -C "$SRC" harbour-pulsar2-1.1.1

# 4. RPM.
podman run --rm -i --security-opt label=disable \
    -v "$OUT:/out:z" \
    -v "$R/sailfish/rpm:/spec:ro,z" \
    "$IMAGE" bash -s <<'EOF'
set -e
B=/root/rpmbuild
rm -rf "$B"
mkdir -p "$B/BUILD" "$B/RPMS" "$B/SOURCES" "$B/SPECS" "$B/SRPMS"
cp /out/harbour-pulsar2-1.1.1.tar.gz "$B/SOURCES/"
cp /spec/harbour-pulsar2.spec "$B/SPECS/"
rpmbuild -bb --target aarch64-meego-linux --define "_topdir $B" \
    --define "_libdir /usr/lib64" --define "_build_arch aarch64" \
    --define "_host_arch aarch64" --define "_target_arch aarch64" \
    --define "_target_cpu aarch64" "$B/SPECS/harbour-pulsar2.spec"
cp "$(find "$B/RPMS" -name '*.rpm' | head -1)" /out/pkg/
EOF

ls -l "$OUT/pkg/"*.rpm
