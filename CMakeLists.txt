cmake_minimum_required(VERSION 3.20)
project(sh3nx C)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

file(GLOB GEN CONFIGURE_DEPENDS src/recomp/gen/*.c)
file(GLOB RT CONFIGURE_DEPENDS src/runtime/*.c src/win32/*.c src/d3d8/*.c src/game/*.c)

add_executable(sh3 ${GEN} ${RT})
target_include_directories(sh3 PRIVATE src/recomp/gen)
# Lifted code relies on wrapping arithmetic and type punning through guest memory.
target_compile_options(sh3 PRIVATE -fwrapv -fno-strict-aliasing)
# Profile-guided optimisation (as in LostOdysseyRecomp's cmake/LoSwitchPgo.cmake): GEN is a training build that
# saves its counters to sdmc:/switch/sh3-nx/pgo/; USE compiles with them (SH3_PGO_DIR, the folder of .gcda files).
set(SH3_PGO "OFF" CACHE STRING "OFF, GEN or USE")
set(SH3_PGO_DIR "${CMAKE_SOURCE_DIR}/pgo" CACHE PATH "SH3_PGO=USE: the folder with the profile")
if(SH3_PGO STREQUAL "GEN")
  # Not atomic: threads may lose a few increments, which does not change a layout. No value profiling: libgcov
  # reads tpidr_el0 for it, which Horizon leaves 0.
  target_compile_options(sh3 PRIVATE -fprofile-prefix-path=${CMAKE_BINARY_DIR} -fprofile-generate=/pgo
                         -fprofile-update=single -fno-profile-values)
  target_compile_definitions(sh3 PRIVATE SH3_PGO_GEN=1)
  target_link_options(sh3 PRIVATE -fprofile-generate)
elseif(SH3_PGO STREQUAL "USE")
  target_compile_options(sh3 PRIVATE -fprofile-prefix-path=${CMAKE_BINARY_DIR} -fprofile-use=${SH3_PGO_DIR}
                         -fprofile-correction -fprofile-partial-training -Wno-missing-profile -Wno-coverage-mismatch
                         -freorder-functions -fno-profile-reorder-functions -freorder-blocks-and-partition)
endif()
set_source_files_properties(${GEN} PROPERTIES COMPILE_OPTIONS "-w")
# The launcher's images are built into the binary (src/d3d8/launcher.c).
file(SHA1 ${CMAKE_SOURCE_DIR}/assets/splash.bmp SPLASH_SHA1)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS assets/splash.bmp)
set_source_files_properties(src/d3d8/launcher.c PROPERTIES COMPILE_DEFINITIONS
                            "SRC_DIR=\"${CMAKE_SOURCE_DIR}\";SPLASH_SHA1=\"${SPLASH_SHA1}\""
                            OBJECT_DEPENDS "${CMAKE_SOURCE_DIR}/assets/splash.bmp;${CMAKE_SOURCE_DIR}/assets/logo.bmp;${CMAKE_SOURCE_DIR}/assets/font.bmp")

if(NINTENDO_SWITCH)
  # Built with the devkitPro toolchain (tools/build-switch.sh); OpenGL comes through EGL and mesa.
  target_include_directories(sh3 PRIVATE ${DEVKITPRO}/portlibs/switch/include)
  # FFmpeg (devkitPro's switch-ffmpeg) decodes the FMVs (src/win32/movie.c).
  target_link_libraries(sh3 PRIVATE avformat avcodec swscale swresample avutil dav1d bz2 z
                        SDL2 EGL glapi drm_nouveau stdc++ pthread m)
  nx_generate_nacp(sh3.nacp NAME "Silent Hill 3" AUTHOR "cutarev, squallsama" VERSION "0.06-switch2")
  nx_create_nro(sh3 OUTPUT sh3-nx.nro NACP sh3.nacp NOICON)
else()
  # GL is loaded at run time through SDL (src/d3d8/gl.c), so nothing links libGL.
  find_package(SDL2 REQUIRED)
  target_link_libraries(sh3 PRIVATE SDL2::SDL2 m pthread)
endif()
