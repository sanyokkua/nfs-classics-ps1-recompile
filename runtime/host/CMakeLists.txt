# SPDX-License-Identifier: GPL-3.0-or-later
# psx_host: the windowed macOS host (SDL3 window, input, audio; the picture through Metal; the kit's settings menu).
# Provides int host_main(int argc, char **argv, const char *game_title) and the host_* callbacks of psx_hw.h.
list(APPEND CMAKE_PREFIX_PATH /opt/homebrew)
find_package(SDL3 REQUIRED CONFIG)

set(HOST_DIR ${CMAKE_CURRENT_LIST_DIR})
set(PS1_DIR  ${HOST_DIR}/../../engine/ps1)
set(OVERLAY_BACKEND metal)
set(OVERLAY_SDL 3)
set(OVERLAY_OPTIONS_SRC ${HOST_DIR}/settings.cpp)
include(${HOST_DIR}/../../overlay/overlay.cmake)

add_library(psx_host STATIC
  ${HOST_DIR}/host.cpp ${HOST_DIR}/gpu.mm ${PS1_DIR}/gpu/renderer.mm ${PS1_DIR}/host/picture.mm ${OVERLAY_SOURCES})
target_include_directories(psx_host PUBLIC ${HOST_DIR} ${HOST_DIR}/.. ${HOST_DIR}/../../engine/ps1/cpu ${OVERLAY_DIR} PRIVATE ${OVERLAY_INCLUDE_DIRS})
target_compile_definitions(psx_host PRIVATE OVERLAY_PREFIX="NFSC" ${OVERLAY_DEFINITIONS})
set_source_files_properties(${HOST_DIR}/gpu.mm ${PS1_DIR}/gpu/renderer.mm ${PS1_DIR}/host/picture.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
# Keep in step with mac/build_game.sh
target_link_libraries(psx_host PUBLIC ps1_gpu SDL3::SDL3 pthread objc ${OVERLAY_LIBRARIES} "-framework AppKit" "-framework CoreVideo")

# Test app: stub hardware and CPU, a moving test pattern and a tone.
add_executable(host_demo ${HOST_DIR}/../../tests/host_demo.c)
target_link_libraries(host_demo PRIVATE psx_host)
