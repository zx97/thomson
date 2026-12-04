# 12 — Packaging and release checklist

Five targets are built from the same sources: Windows x86_64, Android
arm64-v8a, Sailfish OS armv7hl and aarch64, plus a source tarball.  The
detailed, machine-specific commands are in `dist/BUILD.md` (local, not
tracked); this note records the rules and the parts that must not be lost.

## 1. Always build in release mode

```bash
cmake -S . -B build-release -DCMAKE_BUILD_TYPE=Release -DPULSAR_RELEASE=ON
cmake --build build-release -j
```

`PULSAR_RELEASE=ON` removes every debug/cheat/capture option (`--debug`,
`--fps`, `--no-confirm`, `--infinite-lives`, `--start-level`, `--lateral-rockets`,
`--autopilot-play`, `--fast`, `--strips`, `--strip`, `--terrain`,
`--quit-prompt`, `--state`, `--idle`, `--autopilot`, `--demo`, `--screens`,
`--menu-test`, `--stream-vram`) and rejects unknown options.  A package built
without it is a test build and must not be published.

`make release` does the same through the Makefile.

## 2. Common dependencies

* SDL3 **3.4.x**, vendored and built per target (shared on Windows,
  `libSDL3.so` bundled on Linux/Sailfish, Java/NDK on Android).
* CMake ≥ 3.20.
* **No game data.**  The port decodes the terrain, the objects and the
  sprites from the player's own `pulsar.bin`, and draws the title, the menu
  and the HUD itself.  `work/game.dat` is a local test fixture only: the
  development build may load it (with a warning and a "DONNEES DE DEMO" line
  on the title), a release build never looks at it and refuses to start
  without `pulsar.bin`.

## 3. Per-target notes (1.1.1, built 2026-12-05)

The 1.1.1 packages were built with **SDL3 3.4.22** (source tarball from the
SDL release page) and no game data.  The commands below are the ones that
worked; `dist/BUILD.md` keeps the local copy.

### Windows (x86_64)

Fedora 43 container (podman), mingw-w64 GCC 15.2, CMake/Ninja:

```
cmake -S SDL3 -B sdl3 -G Ninja -DCMAKE_SYSTEM_NAME=Windows \
  -DCMAKE_C_COMPILER=x86_64-w64-mingw32-gcc \
  -DCMAKE_CXX_COMPILER=x86_64-w64-mingw32-g++ \
  -DSDL_SHARED=ON -DSDL_STATIC=OFF -DSDL_TESTS=OFF \
  -DCMAKE_INSTALL_PREFIX=sdl3-install -DCMAKE_BUILD_TYPE=Release
cmake --build sdl3 -j && cmake --install sdl3
cmake -S . -B app -G Ninja -DCMAKE_SYSTEM_NAME=Windows \
  -DCMAKE_CXX_COMPILER=x86_64-w64-mingw32-g++ \
  -DCMAKE_PREFIX_PATH=sdl3-install -DPULSAR_RELEASE=ON
cmake --build app -j
```

Package: `pulsar2.exe`, `SDL3.dll`, `LICENSE`, `NOTICE`, `README.md`.

### Android (arm64-v8a)

SDL3's `android-project` template, NDK **27.0.12077973**, Gradle 8.11.1,
AGP 8.9.1, Java 21.  `CMakeLists.txt` builds `libmain.so` when `ANDROID` is
set and uses the SDL3 target provided by the template:

```
cp -r SDL3/android-project project
cp -r SDL3 project/app/jni/SDL
cp -r src CMakeLists.txt project/app/jni/src/pulsar2/
# app/jni/src/CMakeLists.txt: add_subdirectory(pulsar2 pulsar2)
gradle -PBUILD_WITH_CMAKE assembleRelease
zipalign -p 4 app-release-unsigned.apk aligned.apk
apksigner sign --ks ~/.android/debug.keystore --ks-pass pass:android \
  --ks-key-alias androiddebugkey --out pulsar2-1.1.0-android-arm64.apk aligned.apk
```

The manifest keeps `org.libsdl.app`, versionCode 3, versionName 1.1.1, label
"Pulsar II" and the port's launcher icons.  **The signing key is a new debug
key**: the old app must be uninstalled before installing this one.

### Sailfish OS (armv7hl and aarch64)

Built in the Sailfish SDK container image that the previous session used
(`/srv/mer` present, `sb2` and the 5.0.0.62 toolings):

* **aarch64**: cross toolchain `aarch64-meego-linux-gnu-*` from
  `/srv/mer/toolings/SailfishOS-5.0.0.62/opt/cross/bin`, full SDK sysroot
  (`sysroot-aarch64-tar`, which has the Wayland headers) mounted at
  `/sysroot`; the game is linked against the prebuilt `libSDL3.so.0.4.20` with
  `-Wl,--allow-shlib-undefined`, an RPATH of `/usr/lib64/pulsar2`, and
  `-DPULSAR_WAYLAND_SHM=ON` (links `wayland-client` and `rt`).
  `rpmbuild --target aarch64-meego-linux` with `_libdir=/usr/lib64`.
* **armv7hl**: `sb2 -t SailfishOS-5.0.0.62-armv7hl -m sdk-build` builds the
  game against the prebuilt armv7hl `libSDL3.so.0.4.20` (no SDL3 rebuild, so
  no zypper step), RPATH `/usr/lib/pulsar2`, also with
  `-DPULSAR_WAYLAND_SHM=ON`.  The armv7 target ships the Wayland runtime but
  not `wayland-devel`: the build copies the architecture-independent
  `wayland-client*.h` headers and adds a `libwayland-client.so` dev symlink,
  then `rpmbuild` runs inside the target.

**Why the fallback exists.**  SDL3's Wayland video driver has no window
framebuffer, and Sailfish's libhybris EGL rejects SDL's `wl_egl_window` (it
expects an `ANativeWindow`), so `SDL_CreateRenderer` fails on the phone with
"Couldn't find matching render driver".  With `PULSAR_WAYLAND_SHM` the game
uses SDL's software renderer on its own ARGB surface and presents that
surface through `wl_shm` on SDL's own `wl_surface`; input, audio and the
window stay SDL's.  The desktop file carries `[X-Sailjail]
Sandboxing=Disabled` and the game starts fullscreen.

Both RPMs install `pulsar2`, `/usr/lib*/pulsar2/libSDL3.so*`, the desktop
file, hicolor icons, LICENSE and NOTICE; there is **no** `game.dat`.

### Releases

The packages are attached to the GitHub release of the `thomson` repository
(`pulsar2-<version>` tag): Windows zip, Linux tar.gz, Android APK, Sailfish
RPM and the source archive.  The release notes say where to get `pulsar.bin`
(DCMOTO) and that no game data is shipped.

## 4. Release checklist

- [ ] `make release -j` passes; `./build-release/pulsar2 --help` lists no
      debug option.
- [ ] `python3 tools/check_stream_port.py`, `tools/check_object_tables.py`,
      `tools/check_sprites.py` and `tools/check_no_assets.py` end with
      `tout concorde`.
- [ ] A headless smoke test runs on each target (`--idle 600` or equivalent,
      no window), and `./pulsar2` with no data plays the generated levels.
- [ ] The package contains **no** `.k7`, `.7z`, `.bin`, `pulsar.bin`,
      `game.dat`, PNG or PPM: only the executable, SDL3, the licence files
      and the README.  `tools/check_no_assets.py` proves it for the
      executable.
- [ ] `NOTICE` and `README` describe how the user supplies `pulsar.bin` and
      what happens without it.
- [ ] The repository history contains no game image; the release is made
      from a fresh single commit, not from the development tree.

## 5. Current state

**1.1.1** is published as a GitHub release of the `thomson` repository:
Windows, Linux, Android, Sailfish aarch64 packages and the source archive,
all rebuilt without any game data and checked with
`tools/check_no_assets.py` (no data-like window of `pulsar.bin` or `game.dat`
in the executable, in the Windows `.exe` or in the Android libraries).
