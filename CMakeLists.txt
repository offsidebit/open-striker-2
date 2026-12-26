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
pkg_check_modules(SDL2 REQUIRED IMPORTED_TARGET sdl2)
set(OpenGL_GL_PREFERENCE LEGACY)
find_package(OpenGL REQUIRED)
find_package(Threads REQUIRED)

# The game's calculations must give the same bits everywhere: never a * b + c in one step (the SH-4 rounds both), and
# char is signed as on x86.
add_compile_options(-ffp-contract=off -fsigned-char)
if(WIN32)
  enable_language(RC)
  set(WINDOWS_RESOURCES src/platform/windows.rc)   # UTF-8 file names
  add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN __USE_MINGW_ANSI_STDIO=1)
endif()
if(NOT CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
  find_path(SIMDE_INCLUDE_DIR simde/x86/sse2.h)   # src/cpu/simd.h
  if(NOT SIMDE_INCLUDE_DIR)
    message(FATAL_ERROR "This processor needs the SIMDe headers: install the package simde (libsimde-dev on Debian and Ubuntu)")
  endif()
  include_directories(SYSTEM ${SIMDE_INCLUDE_DIR})
endif()

find_package(ZLIB REQUIRED)

# Dreamcast hardware and CPU services.
add_library(vs2hw STATIC
  src/hw/mem.cpp src/hw/holly.cpp src/hw/ta.cpp src/hw/aica.cpp src/hw/aica_dsp.cpp src/hw/bios.cpp src/hw/boot.cpp
  src/hw/memory_card.cpp src/port/host_posix.cpp src/port/host_windows.cpp
  src/hw/sound_driver.cpp src/hw/sound_driver_voice.cpp src/hw/sound_driver_notes.cpp
  src/hw/sound_driver_seq.cpp src/hw/sound_driver_ics.cpp src/hw/sound_driver_a123.cpp
  src/cpu/sh4core.cpp)
target_include_directories(vs2hw PUBLIC src/cpu src/hw src/port)
target_include_directories(vs2hw PRIVATE src/render)   # frame.h: the lists carry finished vertices
target_compile_options(vs2hw PRIVATE -Wall -Wextra -Wshadow)
target_link_libraries(vs2hw PRIVATE ZLIB::ZLIB)

set(PLATFORM_SOURCES src/platform/main.cpp src/platform/input.cpp src/platform/bindings.cpp src/platform/joysticks.cpp src/platform/diagnostics.cpp
                     src/platform/ta_decoder.cpp src/platform/pvr_render.cpp src/platform/texture_cache.cpp
                     src/platform/png.cpp src/render/frame.cpp src/render/frame_builder.cpp src/render/scene_state.cpp src/render/frame_hash.cpp src/render/gl_renderer.cpp
                     src/render/texture_uploads.cpp src/render/quality.cpp
                     src/render/texture_upscale.cpp src/render/gpu_models.cpp src/platform/state_hash.cpp)

# ---------------------------------------------------------------------------
# The game: the hand-rewritten game modules and the native port layer. Two programs share these objects: the game,
# vs2, which is native code only, and vs2-check, which can also run the original code (src/cpu/original.cpp) to
# compare the rewrites with it (tools/check.sh).
file(GLOB_RECURSE GAME_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/src/game/*.cpp)
# These read and write the same SH-4 registers as floats and as words through separate pointers.
set(REGISTER_LEVEL engine/block_header_steps gfx/matrix_bank gfx/matrix_register_ops gfx/model_emit_leaves
                   gfx/model_leaf_24 gfx/model_mesh_commands gfx/model_mesh_draw gfx/model_mesh_leaves gfx/model_specular
                   gfx/model_store_s16_vertex gfx/model_strip_emit gfx/model_strip_emit_faded gfx/model_strip_leaves
                   gfx/s16_vertex_store gfx/s16_vertex_transform)
foreach(source ${REGISTER_LEVEL})
  set_source_files_properties(src/game/${source}.cpp PROPERTIES COMPILE_OPTIONS -fno-strict-aliasing)
endforeach()
add_library(vs2game OBJECT
  ${PLATFORM_SOURCES}
  src/cpu/rc_runtime.cpp
  src/port/tasks.cpp src/port/idle.cpp
  ${GAME_SOURCES})
target_include_directories(vs2game PUBLIC src/platform src/render src/game)
target_link_libraries(vs2game PUBLIC vs2hw PkgConfig::SDL2 OpenGL::GL ZLIB::ZLIB Threads::Threads)
target_compile_options(vs2game PRIVATE -Wall -Wextra -Wshadow)
add_executable(vs2 src/cpu/no_original.cpp ${WINDOWS_RESOURCES})
add_executable(vs2-check EXCLUDE_FROM_ALL src/cpu/original.cpp ${WINDOWS_RESOURCES})
foreach(program vs2 vs2-check)
  target_link_libraries(${program} PRIVATE vs2game)
  target_compile_options(${program} PRIVATE -Wall -Wextra -Wshadow)
endforeach()
option(VS2_ADDRESS_CHECK "List loads and stores of game memory whose address is a device's (src/game/guest.h)" OFF)
if(VS2_ADDRESS_CHECK)
    target_compile_definitions(vs2game PRIVATE VS2_ADDRESS_CHECK)
endif()

# The launcher: the disc, the options and the controls in a window, then it starts the game (vs2 next to it).
pkg_check_modules(FREETYPE2 IMPORTED_TARGET freetype2)
if(NOT WIN32 AND NOT APPLE)
  pkg_check_modules(FONTCONFIG IMPORTED_TARGET fontconfig)
endif()
if(FREETYPE2_FOUND AND (FONTCONFIG_FOUND OR WIN32 OR APPLE))
  add_executable(vs2-launcher WIN32 src/launcher/launcher.cpp src/platform/bindings.cpp src/platform/joysticks.cpp
                              src/port/host_posix.cpp src/port/host_windows.cpp ${WINDOWS_RESOURCES})
  target_include_directories(vs2-launcher PRIVATE src/platform src/port)
  target_link_libraries(vs2-launcher PRIVATE PkgConfig::SDL2 PkgConfig::FREETYPE2)
  if(WIN32)
    target_link_libraries(vs2-launcher PRIVATE comdlg32)
  elseif(NOT APPLE)
    target_link_libraries(vs2-launcher PRIVATE PkgConfig::FONTCONFIG)
  endif()
endif()
