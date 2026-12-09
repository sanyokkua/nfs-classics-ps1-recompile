# SPDX-License-Identifier: GPL-3.0-or-later
# High-level emulated PlayStation BIOS (kernel). Usable on its own (cmake -S runtime/bios) or via add_subdirectory().
cmake_minimum_required(VERSION 3.20)
project(psx_bios C)

add_library(psx_bios STATIC psx_bios.c psx_threads.c)
target_include_directories(psx_bios PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/.. ${CMAKE_CURRENT_SOURCE_DIR})
set_target_properties(psx_bios PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
target_compile_options(psx_bios PRIVATE -Wall -Wextra)

if(PROJECT_IS_TOP_LEVEL OR BUILD_TESTING)
    enable_testing()
    add_executable(bios_test ${CMAKE_CURRENT_SOURCE_DIR}/../../tests/bios_test.c)
    target_link_libraries(bios_test PRIVATE psx_bios)
    set_target_properties(bios_test PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
    target_compile_options(bios_test PRIVATE -Wall -Wextra)
    add_test(NAME bios_test COMMAND bios_test)
endif()
