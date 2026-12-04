cmake_minimum_required(VERSION 3.20)
project(pulsar2 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

# Inside SDL's android-project template SDL3 is an add_subdirectory target; on
# desktop it comes from the system (or a cross build) through its config file.
if(NOT TARGET SDL3::SDL3)
  find_package(SDL3 CONFIG REQUIRED)
endif()
option(PULSAR_STATIC_SDL "Link SDL3 statically (portable Linux package)" OFF)
# A release build keeps only what a player needs: no test, capture or cheat
# option is compiled in, and the help lists only the real switches.
option(PULSAR_RELEASE "Build without the test and cheat options" OFF)
option(PULSAR_WAYLAND_SHM "Present through wl_shm when SDL has no window renderer" OFF)
option(PULSAR_PULSE_ROUTE "Move the game stream to the default PulseAudio sink" OFF)

set(PULSAR_SOURCES
  src/main.cpp
  src/i18n.cpp
  src/gfx/frame.cpp
  src/gfx/palette.cpp
  src/gfx/screen.cpp
  src/game/game.cpp
  src/game/screens.cpp
  src/data/game_data.cpp
  src/data/terrain_stream.cpp
  src/data/sprites.cpp
  src/data/generated_levels.cpp
  src/assets/font.cpp
  src/platform/sdl3_renderer.cpp
  src/platform/sdl3_audio.cpp
  src/platform/sdl3_dialog.cpp
)

if(ANDROID)
  # SDL's Android activity loads libmain.so and calls SDL_main.
  add_library(main SHARED ${PULSAR_SOURCES})
  target_link_libraries(main PRIVATE SDL3::SDL3)
  target_include_directories(main PRIVATE src)
  target_compile_options(main PRIVATE -Wall -Wextra -Wpedantic)
  if(PULSAR_RELEASE)
    target_compile_definitions(main PRIVATE PULSAR_RELEASE=1)
  endif()
else()
  if(WIN32)
    # GUI subsystem: double-clicking pulsar2.exe opens the game window and
    # nothing else.  A console-subsystem build (the default) leaves an empty
    # terminal window behind the game on Windows.
    add_executable(pulsar2 WIN32 ${PULSAR_SOURCES})
  else()
    add_executable(pulsar2 ${PULSAR_SOURCES})
  endif()
  if(PULSAR_RELEASE)
    target_compile_definitions(pulsar2 PRIVATE PULSAR_RELEASE=1)
  endif()
  target_include_directories(pulsar2 PRIVATE src)
  target_compile_options(pulsar2 PRIVATE -Wall -Wextra -Wpedantic)
  if(PULSAR_STATIC_SDL AND TARGET SDL3::SDL3-static)
    target_link_libraries(pulsar2 PRIVATE SDL3::SDL3-static)
  else()
    target_link_libraries(pulsar2 PRIVATE SDL3::SDL3)
  endif()
  if(PULSAR_WAYLAND_SHM)
    target_compile_definitions(pulsar2 PRIVATE PULSAR_WAYLAND_SHM=1)
    target_link_libraries(pulsar2 PRIVATE wayland-client rt)
  endif()
  if(PULSAR_PULSE_ROUTE)
    target_compile_definitions(pulsar2 PRIVATE PULSAR_PULSE_ROUTE=1)
    target_link_libraries(pulsar2 PRIVATE pulse)
  endif()
endif()
