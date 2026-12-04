set -e
TOOL=/srv/mer/toolings/SailfishOS-5.0.0.62
CROSS=$TOOL/opt/cross/bin/aarch64-meego-linux-gnu
MOC=$TOOL/usr/lib/qt5/bin/moc
export LD_LIBRARY_PATH=$TOOL/usr/lib64

mkdir -p /root/crossbin
for t in as ld ar ranlib nm strip objcopy objdump gcc g++; do
    ln -sf "$CROSS-$t" /root/crossbin/$t
done
export PATH=/root/crossbin:$PATH
export COMPILER_PATH=/root/crossbin

cd /src
BUILD=/root/build
rm -rf "$BUILD"
mkdir -p "$BUILD"

COMMON="--sysroot=/sysroot -fPIC -O2 -I/src/src -I/sdl3/include -I/sysroot/usr/include"
CORE="$COMMON -std=gnu++17 -DPULSAR_WAYLAND_SHM=1 -DPULSAR_PULSE_ROUTE=1"
QT_INC="-I/sysroot/usr/include/qt5 -I/sysroot/usr/include/qt5/QtCore \
        -I/sysroot/usr/include/qt5/QtGui -I/sysroot/usr/include/qt5/QtQml \
        -I/sysroot/usr/include/qt5/QtQuick -I/src/sailfish/src"
QT_FLAGS="$COMMON -std=gnu++17 $QT_INC -I$BUILD"

CORE_SRC="src/gfx/frame.cpp src/gfx/palette.cpp src/gfx/screen.cpp \
          src/game/game.cpp src/game/screens.cpp \
          src/data/game_data.cpp src/data/terrain_stream.cpp \
          src/data/sprites.cpp src/data/generated_levels.cpp \
          src/assets/font.cpp src/platform/sdl3_audio.cpp src/i18n.cpp"

for f in $CORE_SRC; do
    o=$BUILD/$(basename "$f" .cpp).o
    $CROSS-g++ $CORE -c "$f" -o "$o"
done

$MOC sailfish/src/GameItem.h -o $BUILD/moc_GameItem.cpp
$MOC sailfish/src/plugin.cpp -o $BUILD/plugin.moc

$CROSS-g++ $QT_FLAGS -c sailfish/src/GameItem.cpp -o $BUILD/GameItem.o
$CROSS-g++ $QT_FLAGS -c $BUILD/moc_GameItem.cpp -o $BUILD/moc_GameItem.o
$CROSS-g++ $QT_FLAGS -c sailfish/src/plugin.cpp -o $BUILD/plugin.o

$CROSS-g++ --sysroot=/sysroot -shared -o /out/libpulsar2.so $BUILD/*.o \
    -L/sdl3lib -lSDL3 -L/sysroot/usr/lib64 -L/sysroot/lib64 \
    -Wl,-rpath-link,/sysroot/usr/lib64 -Wl,-rpath-link,/sysroot/lib64 \
    -lQt5Quick -lQt5Qml -lQt5Gui -lQt5Core -lpulse -lrt -lm -lpthread -ldl \
    -lstdc++ -Wl,-rpath,/usr/share/harbour-pulsar2/lib

$CROSS-strip --strip-unneeded /out/libpulsar2.so || true
file /out/libpulsar2.so
$CROSS-readelf -d /out/libpulsar2.so | grep -E "NEEDED|RUNPATH|RPATH"
echo "=== PLUGIN DONE ==="
