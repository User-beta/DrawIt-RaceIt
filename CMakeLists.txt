cmake_minimum_required(VERSION 3.20)
project(DrawItRaceIt LANGUAGES C CXX RC)

# ---- Version from the VERSION file
file(READ "${CMAKE_SOURCE_DIR}/VERSION" DRAWIT_VERSION)
string(STRIP "${DRAWIT_VERSION}" DRAWIT_VERSION)
# Test builds of another version (the update test builds a "newer" copy): -DDRAWIT_VERSION_OVERRIDE=1.2.3
set(DRAWIT_VERSION_OVERRIDE "" CACHE STRING "Build as this version instead of the VERSION file (tests only)")
if(DRAWIT_VERSION_OVERRIDE)
    set(DRAWIT_VERSION "${DRAWIT_VERSION_OVERRIDE}")
endif()
if(NOT DRAWIT_VERSION MATCHES "^([0-9]+)\\.([0-9]+)\\.([0-9]+)$")
    message(FATAL_ERROR "VERSION must look like 1.2.3 (found '${DRAWIT_VERSION}')")
endif()
set(DRAWIT_VERSION_MAJOR ${CMAKE_MATCH_1})
set(DRAWIT_VERSION_MINOR ${CMAKE_MATCH_2})
set(DRAWIT_VERSION_PATCH ${CMAKE_MATCH_3})
configure_file(game/version.h.in "${CMAKE_BINARY_DIR}/generated/version.h" @ONLY)
# The release notes go into the game itself (What's new popup, update log): always in the installer
# and the portable zip, and the shipped data folder stays exactly the repository's data\.
file(READ "${CMAKE_SOURCE_DIR}/RELEASE_NOTES.md" DRAWIT_RELEASE_NOTES)
string(FIND "${DRAWIT_RELEASE_NOTES}" ")DRAWIT_NOTES" DRAWIT_NOTES_CLASH)
if(NOT DRAWIT_NOTES_CLASH EQUAL -1)
    message(FATAL_ERROR "RELEASE_NOTES.md must not contain ')DRAWIT_NOTES'")
endif()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/RELEASE_NOTES.md")
configure_file(game/release_notes_text.h.in "${CMAKE_BINARY_DIR}/generated/release_notes_text.h" @ONLY)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

# Our own C++ subset: no exceptions, no RTTI. Everything is linked statically so the game only
# needs DLLs that are part of Windows.
add_compile_options(
    $<$<COMPILE_LANGUAGE:CXX>:-fno-exceptions>
    $<$<COMPILE_LANGUAGE:CXX>:-fno-rtti>
    $<$<COMPILE_LANGUAGE:CXX>:-Wall>
    $<$<COMPILE_LANGUAGE:CXX>:-Wextra>
    $<$<COMPILE_LANGUAGE:CXX>:-Wno-unused-parameter>
    $<$<COMPILE_LANGUAGE:CXX>:-Wno-missing-field-initializers>
    $<$<COMPILE_LANGUAGE:CXX>:-Wno-unused-function>
)
add_link_options(-static -fuse-ld=lld)
add_compile_definitions(UNICODE _UNICODE)

# ---- Portable core (no operating system headers)
add_library(drawit_core STATIC
    engine/base/base.cpp
    engine/base/sha256.cpp
    engine/math/math.cpp
    engine/io/json.cpp
    engine/io/sharecode.cpp
    engine/math/spline.cpp
    engine/gfx/proctex.cpp  # procedural textures: portable (the scenery meshes read their repeat sizes)
)

# ---- Track model, pipeline and generators (portable, unit tested)
add_library(drawit_track STATIC
    game/track/track_doc.cpp
    game/track/generators.cpp
)
target_link_libraries(drawit_track PUBLIC drawit_core)

# ---- Driving simulation: track world, vehicle physics, autopilot, timing, ghosts (portable,
# deterministic, unit tested; the headless drive test runs it without a window)
add_library(drawit_sim STATIC
    game/track/track_world.cpp
    game/track/track_banking.cpp
    game/track/track_mesh.cpp
    game/track/track_structures.cpp
    game/track/circuit_detail.cpp
    game/track/landscape.cpp
    game/track/terrain.cpp
    game/track/terrain_mesh.cpp
    game/track/scenery.cpp
    game/track/scenery_mesh.cpp
    game/vehicle/ground.cpp
    game/vehicle/car.cpp
    game/vehicle/autopilot.cpp
    game/vehicle/car_mesh.cpp
    game/vehicle/car_geom.cpp
    game/vehicle/car_formula.cpp
    game/vehicle/car_kart.cpp
    game/vehicle/car_rally.cpp
    game/race/timing.cpp
    game/race/ghost.cpp
    game/race/drive_session.cpp
)
target_link_libraries(drawit_sim PUBLIC drawit_track)

# ---- Engine (talks to the platform only through engine/platform.h and engine/gfx/gfx.h)
add_library(drawit_engine STATIC
    engine/input/input.cpp
    engine/gfx/draw2d.cpp
    engine/gfx/render3d.cpp
    engine/perf.cpp
    engine/ui/font.cpp
    engine/ui/ui.cpp
    engine/audio/audio.cpp
)
target_link_libraries(drawit_engine PUBLIC drawit_core)

# ---- The game for Windows
add_executable(DrawIt-RaceIt WIN32
    game/game.cpp
    game/settings.cpp
    game/theme.cpp
    game/sounds.cpp
    game/screens/home.cpp
    game/screens/settings_screen.cpp
    game/screens/misc_screens.cpp
    game/screens/update_log.cpp
    game/release_notes.cpp
    game/screens/tracks_screen.cpp
    game/track_library.cpp
    game/track/track_store.cpp
    game/input_script.cpp
    game/screens/editor_screen.cpp
    game/screens/scene_test.cpp
    game/screens/drive_screen.cpp
    game/track/terrain_view.cpp
    game/track/scenery_view.cpp
    game/drive_test.cpp
    game/engine_sound.cpp
    platform/win32/win32_main.cpp
    platform/win32/win32_system.cpp
    platform/win32/win32_d3d11.cpp
    platform/win32/win32_fonts.cpp
    platform/win32/win32_audio.cpp
    platform/win32/win32_gamepad.cpp
    platform/win32/win32_image.cpp
    platform/win32/win32_net.cpp
    game/updater.cpp
    res/app.rc
)
target_include_directories(DrawIt-RaceIt PRIVATE "${CMAKE_BINARY_DIR}/generated" "${CMAKE_SOURCE_DIR}/res")
target_link_options(DrawIt-RaceIt PRIVATE -municode)
target_link_libraries(DrawIt-RaceIt PRIVATE drawit_engine drawit_sim drawit_track
    d3d11 dxgi dwrite windowscodecs ole32 shell32 user32 gdi32 winmm uuid winhttp bcrypt)
# Game data next to the exe. Runs on every build (not only when the exe is relinked), and starts
# from an empty folder so files removed from data\ do not linger in the build.
add_custom_target(drawit_data ALL
    COMMAND ${CMAKE_COMMAND} -E rm -rf "$<TARGET_FILE_DIR:DrawIt-RaceIt>/data"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_SOURCE_DIR}/data" "$<TARGET_FILE_DIR:DrawIt-RaceIt>/data"
    COMMENT "Copying game data")
add_dependencies(DrawIt-RaceIt drawit_data)

# ---- Unit tests
add_executable(drawit_tests
    tests/test_main.cpp
    tests/test_core.cpp
    tests/test_spline.cpp
    tests/test_sharecode.cpp
    tests/test_track.cpp
    tests/test_generators.cpp
    tests/test_vehicle.cpp
    tests/test_world.cpp
    tests/test_terrain.cpp
    tests/test_crossings.cpp
    tests/test_scenery.cpp
    tests/test_banking.cpp
    tests/test_release_notes.cpp
    game/release_notes.cpp
)
target_link_libraries(drawit_tests PRIVATE drawit_core drawit_sim drawit_track)
# Tests that read the shipped game data (circuit detail files) find it here.
target_compile_definitions(drawit_tests PRIVATE "DRAWIT_SOURCE_DIR=\"${CMAKE_SOURCE_DIR}\"")
enable_testing()
add_test(NAME unit COMMAND drawit_tests)
