# SPDX-License-Identifier: GPL-3.0-or-later
# High-level emulated PlayStation BIOS (kernel). Usable on its own (cmake -S runtime/bios) or via add_subdirectory().
cmake_minimum_required(VERSION 3.20)
project(psx_bios C)

option(NFSC_OWN_BIOS "The kit's kernel in the place of psx_bios.c" OFF)
set(KERNEL ${CMAKE_CURRENT_SOURCE_DIR}/../../engine/ps1/kernel)
if(NFSC_OWN_BIOS)
    add_library(psx_bios STATIC kernel_glue.c psx_threads.c ${KERNEL}/kernel.c ${KERNEL}/strings.c ${KERNEL}/files.c
                ${KERNEL}/cards.c ${KERNEL}/port.c)
    target_compile_definitions(psx_bios PRIVATE PSX_KERNEL_FITTED) # as 0.1.0 ran: no device of the game's own
    target_include_directories(psx_bios PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../..)
else()
    add_library(psx_bios STATIC psx_bios.c psx_threads.c)
endif()
target_include_directories(psx_bios PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/.. ${CMAKE_CURRENT_SOURCE_DIR}/../../engine/ps1/cpu ${CMAKE_CURRENT_SOURCE_DIR})
set_target_properties(psx_bios PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
target_compile_options(psx_bios PRIVATE -Wall -Wextra)

if((PROJECT_IS_TOP_LEVEL OR BUILD_TESTING) AND NOT NFSC_OWN_BIOS) # the kit has the other one's test
    enable_testing()
    add_executable(bios_test ${CMAKE_CURRENT_SOURCE_DIR}/../../tests/bios_test.c)
    target_link_libraries(bios_test PRIVATE psx_bios)
    set_target_properties(bios_test PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
    target_compile_options(bios_test PRIVATE -Wall -Wextra)
    add_test(NAME bios_test COMMAND bios_test)
endif()
