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

#-- -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- -
#Generated code that does not depend on the timing model : the embedded
#program image.
add_library(vs2image STATIC ${GEN}/image/game_image.cpp)
target_include_directories(vs2image PRIVATE src/hw src/cpu)

# Dreamcast hardware and CPU services, built twice: for the game with the
# synchronous timing model (docs/06, "Timing"), and for the development tools
# on the reference interpreter, whose clock is the instruction count.
function(vs2_hw_library name sync)
  add_library(${name} STATIC
    src/hw/mem.cpp src/hw/holly.cpp src/hw/ta.cpp src/hw/aica.cpp src/hw/bios.cpp src/hw/boot.cpp
    src/hw/sound_driver.cpp src/hw/sound_driver_voice.cpp src/hw/sound_driver_notes.cpp
    src/hw/sound_driver_seq.cpp src/hw/sound_driver_ics.cpp src/hw/sound_driver_a123.cpp
    src/cpu/sh4core.cpp src/cpu/interp.cpp
)
  target_include_directories(${name} PUBLIC src/cpu src/hw src/port PRIVATE ${GEN}/interp)
  target_compile_options(${name} PRIVATE -Wall -Wextra -Wshadow)
  target_link_libraries(${name} PUBLIC vs2image)
  if(sync)
    target_compile_definitions(${name} PUBLIC VS2_TIMING_SYNC)
  endif()
endfunction()
vs2_hw_library(vs2hw ON)
vs2_hw_library(vs2hw_interp OFF)

set(PLATFORM_SOURCES src/platform/main.cpp src/platform/input.cpp src/platform/bindings.cpp src/platform/joysticks.cpp src/platform/diagnostics.cpp
                     src/platform/ta_decoder.cpp src/platform/pvr_render.cpp src/platform/texture_cache.cpp
                     src/platform/png.cpp src/render/frame.cpp src/render/frame_builder.cpp src/render/scene_state.cpp src/render/frame_hash.cpp src/render/gl_renderer.cpp
                     src/render/texture_uploads.cpp src/render/quality.cpp
                     src/render/texture_upscale.cpp src/render/gpu_models.cpp src/platform/state_hash.cpp)

# ---------------------------------------------------------------------------
# The game: statically recompiled SH-4 code, the native port layer and the
# hand-rewritten game modules.
# VS2_RECOMP_DIR: generated SH-4 code to build; the default is the pruned set in gen/recomp, the rewrite checker
# builds an unpruned copy (tools/check_build.sh) because it runs the original bodies of the rewritten functions.
set(VS2_RECOMP_DIR ${GEN}/recomp CACHE PATH "directory with the generated SH-4 functions")
file(GLOB RC_SOURCES ${VS2_RECOMP_DIR}/*.cpp)
file(GLOB_RECURSE GAME_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/src/game/*.cpp)
if(RC_SOURCES)
  add_executable(vs2
    ${PLATFORM_SOURCES}
    src/cpu/rc_runtime.cpp src/devtools/fpscr_audit.cpp
    src/port/tasks.cpp src/port/idle.cpp
    ${GAME_SOURCES}
    ${RC_SOURCES})
  target_compile_definitions(vs2 PRIVATE VS2_RECOMP)
  target_include_directories(vs2 PRIVATE src/platform src/render src/game ${VS2_RECOMP_DIR} ${SDL2_INCLUDE_DIRS})
  target_link_libraries(vs2 PRIVATE vs2hw ${SDL2_LIBRARIES} GL z)
  set_source_files_properties(${RC_SOURCES} PROPERTIES COMPILE_OPTIONS "-O2;-fno-strict-aliasing;-w")
  # Game code - generated and rewritten - must round every float operation
  # like the SH-4: never fuse a * b + c into one FMA, whatever the target.
  target_compile_options(vs2 PRIVATE -ffp-contract=off)
  # Hand-written code builds warning-clean (the generated files above opt out with -w).
  target_compile_options(vs2 PRIVATE -Wall -Wextra -Wshadow)
endif()

# ---------------------------------------------------------------------------
# Development builds on the reference interpreter: the headless boot tracer
# that ./build.sh runs before recompiling, and an interpreted SDL build.
add_executable(vs2_headless src/devtools/main_headless.cpp)
target_link_libraries(vs2_headless PRIVATE vs2hw_interp)

add_executable(vs2_interp ${PLATFORM_SOURCES})
target_include_directories(vs2_interp PRIVATE src/platform src/render src/game src/hw src/cpu ${SDL2_INCLUDE_DIRS})
target_link_libraries(vs2_interp PRIVATE vs2hw_interp ${SDL2_LIBRARIES} GL z)

# Asset inspection tool (validates the extraction and the asset database).
add_executable(vs2tool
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
