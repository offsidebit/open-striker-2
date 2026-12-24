cmake_minimum_required(VERSION 3.16)
project(vs2 CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(PkgConfig REQUIRED)
pkg_check_modules(SDL2 REQUIRED sdl2)

set(GEN ${CMAKE_CURRENT_SOURCE_DIR}/gen)   # generated from the user's disc, never committed
if(NOT EXISTS ${GEN}/image/game_image.cpp)
  message(FATAL_ERROR "gen/image/game_image.cpp missing - run ./build.sh with your disc image first")
endif()

# The embedded program image.
add_library(vs2image STATIC ${GEN}/image/game_image.cpp)
target_include_directories(vs2image PRIVATE src/hw src/cpu)

# Dreamcast hardware and CPU services.
add_library(vs2hw STATIC
  src/hw/mem.cpp src/hw/holly.cpp src/hw/ta.cpp src/hw/aica.cpp src/hw/aica_dsp.cpp src/hw/bios.cpp src/hw/boot.cpp
  src/hw/sound_driver.cpp src/hw/sound_driver_voice.cpp src/hw/sound_driver_notes.cpp
  src/hw/sound_driver_seq.cpp src/hw/sound_driver_ics.cpp src/hw/sound_driver_a123.cpp
  src/cpu/sh4core.cpp)
target_include_directories(vs2hw PUBLIC src/cpu src/hw src/port)
target_include_directories(vs2hw PRIVATE src/render)   # frame.h: the lists carry finished vertices
target_compile_options(vs2hw PRIVATE -Wall -Wextra -Wshadow)
target_link_libraries(vs2hw PUBLIC vs2image)

set(PLATFORM_SOURCES src/platform/main.cpp src/platform/input.cpp src/platform/bindings.cpp src/platform/joysticks.cpp src/platform/diagnostics.cpp
                     src/platform/ta_decoder.cpp src/platform/pvr_render.cpp src/platform/texture_cache.cpp
                     src/platform/png.cpp src/render/frame.cpp src/render/frame_builder.cpp src/render/scene_state.cpp src/render/frame_hash.cpp src/render/gl_renderer.cpp
                     src/render/texture_uploads.cpp src/render/quality.cpp
                     src/render/texture_upscale.cpp src/render/gpu_models.cpp src/platform/state_hash.cpp)

# ---------------------------------------------------------------------------
# The game: the hand-rewritten game modules, the native port layer and the runner for original code that has no
# rewrite (src/cpu/original.cpp).
file(GLOB_RECURSE GAME_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/src/game/*.cpp)
add_executable(vs2
  ${PLATFORM_SOURCES}
  src/cpu/rc_runtime.cpp src/cpu/original.cpp
  src/port/tasks.cpp src/port/idle.cpp
  ${GAME_SOURCES})
target_include_directories(vs2 PRIVATE src/platform src/render src/game ${SDL2_INCLUDE_DIRS})
target_link_libraries(vs2 PRIVATE vs2hw ${SDL2_LIBRARIES} GL z)
# Game code must round every float operation like the SH-4: never fuse a * b + c into one FMA, whatever the target.
target_compile_options(vs2 PRIVATE -ffp-contract=off -Wall -Wextra -Wshadow)
option(VS2_ADDRESS_CHECK "List loads and stores of game memory whose address is a device's (src/game/guest.h)" OFF)
if(VS2_ADDRESS_CHECK)
    target_compile_definitions(vs2 PRIVATE VS2_ADDRESS_CHECK)
endif()

# Asset inspection tool (validates the extraction and the asset database: run tools/gen_asset_db.py first).
add_executable(vs2tool EXCLUDE_FROM_ALL
  tools/vs2tool/src/main.cpp tools/vs2tool/src/assets.cpp tools/vs2tool/src/scan.cpp
  tools/vs2tool/src/hle/gdfs.cpp tools/vs2tool/src/cpu/sh4.cpp
  tools/vs2tool/src/assets/pol.cpp tools/vs2tool/src/assets/dtpk.cpp tools/vs2tool/src/assets/tex.cpp)
target_include_directories(vs2tool PRIVATE tools/vs2tool/include ${GEN})
target_compile_options(vs2tool PRIVATE -Wall -Wextra)

# The launcher: the disc, the options and the controls in a window, then it starts the game (vs2 next to it).
pkg_check_modules(FREETYPE2 freetype2)
pkg_check_modules(FONTCONFIG fontconfig)
if(FREETYPE2_FOUND AND FONTCONFIG_FOUND)
  add_executable(vs2-launcher src/launcher/launcher.cpp src/platform/bindings.cpp src/platform/joysticks.cpp)
  target_include_directories(vs2-launcher PRIVATE src/platform ${SDL2_INCLUDE_DIRS} ${FREETYPE2_INCLUDE_DIRS} ${FONTCONFIG_INCLUDE_DIRS})
  target_link_libraries(vs2-launcher PRIVATE ${SDL2_LIBRARIES} ${FREETYPE2_LIBRARIES} ${FONTCONFIG_LIBRARIES})
endif()
