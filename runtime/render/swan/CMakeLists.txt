# SPDX-License-Identifier: GPL-3.0-or-later
# swan_render: SwanStation's Vulkan GPU (thirdparty/swanstation, GPL-3.0) as the hardware renderer. See swan_render.h.
set(SWAN ${CMAKE_CURRENT_LIST_DIR}/../../../thirdparty/swanstation)
find_path(SWAN_VULKAN_HEADERS vulkan/vulkan.h HINTS /opt/homebrew/include REQUIRED)
add_library(swan_render STATIC
  ${CMAKE_CURRENT_LIST_DIR}/swan_render.cpp ${CMAKE_CURRENT_LIST_DIR}/vulkan_loader.cpp
  ${SWAN}/src/common/log.cpp
  ${SWAN}/src/common/state_wrapper.cpp ${SWAN}/src/common/string.cpp ${SWAN}/src/common/string_util.cpp
  ${SWAN}/src/common/timer.cpp
  ${SWAN}/src/common/vulkan/builders.cpp ${SWAN}/src/common/vulkan/context.cpp
  ${SWAN}/src/common/vulkan/embedded_shaders.cpp ${SWAN}/src/common/vulkan/shader_cache.cpp
  ${SWAN}/src/common/vulkan/staging_buffer.cpp ${SWAN}/src/common/vulkan/staging_texture.cpp
  ${SWAN}/src/common/vulkan/stream_buffer.cpp ${SWAN}/src/common/vulkan/texture.cpp ${SWAN}/src/common/vulkan/util.cpp
  ${SWAN}/src/core/gpu.cpp ${SWAN}/src/core/gpu_commands.cpp ${SWAN}/src/core/gpu_hw.cpp
  ${SWAN}/src/core/gpu_hw_vulkan.cpp ${SWAN}/src/core/host_display.cpp)
target_compile_definitions(swan_render PRIVATE NFSC_SWAN RETRO_ATOMIC_FORCE_GCC_NEW VK_USE_PLATFORM_METAL_EXT)
# the shim folder first: its headers stand in for SwanStation's emulator-wide ones
target_include_directories(swan_render
  PUBLIC  ${CMAKE_CURRENT_LIST_DIR}
  PRIVATE ${CMAKE_CURRENT_LIST_DIR}/shim ${SWAN}/src ${SWAN}/dep/vulkan-loader/include
          ${SWAN}/../beetle-psx/libretro-common/include
          ${SWAN_VULKAN_HEADERS})
target_compile_options(swan_render PRIVATE -w)
# libretro-common threads (SwanStation's pipeline-compile worker): from Beetle PSX's build when there is one.
if(TARGET beetle_psx)
  target_link_libraries(swan_render PUBLIC beetle_psx)
else()
  target_sources(swan_render PRIVATE ${SWAN}/../beetle-psx/libretro-common/rthreads/rthreads.c)
  target_compile_definitions(swan_render PRIVATE HAVE_THREADS=1)
endif()
