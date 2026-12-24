cmake_minimum_required(VERSION 3.16)
project(vs2 CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

# ./build.sh --tuned: link-time optimization, and code laid out from a profile of the game playing itself (generate, then
# use; the profile lies next to the objects). Together 12% less CPU than a plain build.
option(VS2_LTO "Optimize across the whole program at link time" OFF)
set(VS2_PROFILE "" CACHE STRING "generate: a build that records a profile when it runs; use: a build from that profile")
if(VS2_LTO)
  add_compile_options(-flto=auto)
  add_link_options(-flto=auto)
  set(CMAKE_AR ${CMAKE_CXX_COMPILER_AR})
  set(CMAKE_RANLIB ${CMAKE_CXX_COMPILER_RANLIB})
endif()
if(VS2_PROFILE STREQUAL "generate")
  add_compile_options(-fprofile-generate -fprofile-update=prefer-atomic)
  add_link_options(-fprofile-generate)
elseif(VS2_PROFILE STREQUAL "use")
  add_compile_options(-fprofile-use -fprofile-correction -Wno-missing-profile)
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
target_compile_options(vs2image PRIVATE -fno-lto)   # its data is assembler

# Dreamcast hardware and CPU services.
add_library(vs2hw STATIC
  src/hw/mem.cpp src/hw/holly.cpp src/hw/ta.cpp src/hw/aica.cpp src/hw/aica_dsp.cpp src/hw/bios.cpp src/hw/boot.cpp
  src/hw/memory_card.cpp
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
# These read and write the same SH-4 registers as floats and as words through separate pointers.
set(REGISTER_LEVEL engine/block_header_steps gfx/matrix_bank gfx/matrix_register_ops gfx/model_emit_leaves
                   gfx/model_leaf_24 gfx/model_mesh_commands gfx/model_mesh_draw gfx/model_mesh_leaves gfx/model_specular
                   gfx/model_store_s16_vertex gfx/model_strip_emit gfx/model_strip_emit_faded gfx/model_strip_leaves
                   gfx/s16_vertex_store gfx/s16_vertex_transform)
foreach(source ${REGISTER_LEVEL})
  set_source_files_properties(src/game/${source}.cpp PROPERTIES COMPILE_OPTIONS -fno-strict-aliasing)
endforeach()
add_executable(vs2
  ${PLATFORM_SOURCES}
  src/cpu/rc_runtime.cpp src/cpu/original.cpp
  src/port/tasks.cpp src/port/idle.cpp
  ${GAME_SOURCES})
target_include_directories(vs2 PRIVATE src/platform src/render src/game ${SDL2_INCLUDE_DIRS})
target_link_libraries(vs2 PRIVATE vs2hw vs2image ${SDL2_LIBRARIES} GL z)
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
