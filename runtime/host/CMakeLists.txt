# SPDX-License-Identifier: GPL-3.0-or-later
# psx_host: the windowed macOS host (SDL3 window, input, audio; Vulkan on MoltenVK; the kit's settings overlay).
# Provides int host_main(int argc, char **argv, const char *game_title) and the host_* callbacks of psx_hw.h.
# Works standalone:  cmake -S runtime/host -B ../build-host -G Ninja && cmake --build ../build-host
# (builds the test app host_demo from tests/host_demo.c too).
cmake_minimum_required(VERSION 3.20)
if(NOT CMAKE_PROJECT_NAME)
  project(psx_host_standalone C CXX)
  set(CMAKE_C_STANDARD 11)
  if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE RelWithDebInfo)
  endif()
endif()
set(CMAKE_CXX_STANDARD 17)

list(APPEND CMAKE_PREFIX_PATH /opt/homebrew)
find_package(SDL3 REQUIRED CONFIG)
find_program(GLSLANG_VALIDATOR glslangValidator HINTS /opt/homebrew/bin REQUIRED)
find_path(VULKAN_HEADERS vulkan/vulkan.h HINTS /opt/homebrew/include REQUIRED)

set(HOST_DIR     ${CMAKE_CURRENT_LIST_DIR})
set(RUNTIME_DIR  ${HOST_DIR}/..)
set(OVERLAY_DIR  ${HOST_DIR}/../../overlay CACHE PATH "the kit's overlay folder")
set(IMGUI_DIR    ${OVERLAY_DIR}/third_party/imgui)
set(GEN_DIR      ${CMAKE_CURRENT_BINARY_DIR}/generated)
file(MAKE_DIRECTORY ${GEN_DIR})

# The overlay's font as a C include (Roboto Medium's bytes as 0x.. text).
file(READ ${OVERLAY_DIR}/fonts/Roboto-Medium.ttf OVERLAY_FONT_HEX HEX)
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," OVERLAY_FONT_BYTES "${OVERLAY_FONT_HEX}")
file(WRITE ${GEN_DIR}/overlay_font.inc "${OVERLAY_FONT_BYTES}\n")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${OVERLAY_DIR}/fonts/Roboto-Medium.ttf)

# Shaders: GLSL to SPIR-V C arrays at build time.
set(SHADER_HEADERS "")
foreach(s quad.vert post_scale.frag post_bloom_down.frag post_bloom_up.frag post_final.frag post_fxaa.frag)
  string(REGEX REPLACE "[.]vert$" "_vert" n ${s})
  string(REGEX REPLACE "[.]frag$" "" n ${n})
  add_custom_command(OUTPUT ${GEN_DIR}/${n}.h
    COMMAND ${GLSLANG_VALIDATOR} -V --vn ${n} -o ${GEN_DIR}/${n}.h ${HOST_DIR}/shaders/${s}
    DEPENDS ${HOST_DIR}/shaders/${s} VERBATIM)
  list(APPEND SHADER_HEADERS ${GEN_DIR}/${n}.h)
endforeach()
add_custom_target(psx_host_shaders DEPENDS ${SHADER_HEADERS})

set(PORT_VERSION "dev")
if(EXISTS ${HOST_DIR}/../../VERSION)
  file(STRINGS ${HOST_DIR}/../../VERSION PORT_VERSION LIMIT_COUNT 1)
endif()
execute_process(COMMAND git -C ${HOST_DIR} rev-parse --short HEAD OUTPUT_VARIABLE PORT_COMMIT
                OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
if(NOT PORT_COMMIT)
  set(PORT_COMMIT "local")
endif()

add_library(psx_host STATIC
  ${HOST_DIR}/host.cpp ${HOST_DIR}/host_vk.cpp
  ${IMGUI_DIR}/imgui.cpp ${IMGUI_DIR}/imgui_draw.cpp ${IMGUI_DIR}/imgui_tables.cpp ${IMGUI_DIR}/imgui_widgets.cpp
  ${IMGUI_DIR}/backends/imgui_impl_vulkan.cpp
  ${OVERLAY_DIR}/core-vulkan/overlay_core.cpp ${OVERLAY_DIR}/core-vulkan/overlay_vk.cpp)
add_dependencies(psx_host psx_host_shaders)
if(NOT TARGET swan_render)
  add_subdirectory(${RUNTIME_DIR}/render/swan ${CMAKE_CURRENT_BINARY_DIR}/swan)
endif()
target_include_directories(psx_host
  PUBLIC  ${HOST_DIR} ${RUNTIME_DIR} ${OVERLAY_DIR}
  PRIVATE ${OVERLAY_DIR}/core-vulkan ${IMGUI_DIR} ${IMGUI_DIR}/backends ${GEN_DIR} ${VULKAN_HEADERS})
# Vulkan is loaded by hand (SDL_Vulkan_LoadLibrary: MoltenVK), so nothing links against it.
target_compile_definitions(psx_host PRIVATE IMGUI_IMPL_VULKAN_NO_PROTOTYPES
  NFSC_PORT_VERSION="${PORT_VERSION}" NFSC_PORT_COMMIT="${PORT_COMMIT}")
target_link_libraries(psx_host PUBLIC swan_render SDL3::SDL3 pthread objc "-framework Foundation" "-framework CoreVideo")   # NSProcessInfo activity (no App Nap); display link. Keep in step with mac/build_game.sh
set_source_files_properties(${IMGUI_DIR}/imgui.cpp ${IMGUI_DIR}/imgui_draw.cpp ${IMGUI_DIR}/imgui_tables.cpp
  ${IMGUI_DIR}/imgui_widgets.cpp ${IMGUI_DIR}/backends/imgui_impl_vulkan.cpp PROPERTIES COMPILE_OPTIONS -w)

# Test app: stub hardware and CPU, a moving test pattern and a tone.
if(EXISTS ${HOST_DIR}/../../tests/host_demo.c)
  add_executable(host_demo ${HOST_DIR}/../../tests/host_demo.c)
  target_link_libraries(host_demo PRIVATE psx_host)
endif()
