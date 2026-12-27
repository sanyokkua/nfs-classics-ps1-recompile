# SPDX-License-Identifier: GPL-3.0-or-later
# PlayStation hardware library (runtime/psx_hw.h) on the vendored Beetle PSX devices. Builds standalone:
#   cmake -S runtime/hw -B <build> -G Ninja && ninja -C <build> && ctest --test-dir <build>
cmake_minimum_required(VERSION 3.20)
project(psx_hw C)

set(REPO ${CMAKE_CURRENT_SOURCE_DIR}/../..)
set(BEETLE ${REPO}/thirdparty/beetle-psx)

option(NFSC_OWN_TIMERS "The kit's timers in the place of Beetle's" OFF)
option(NFSC_OWN_MDEC "The kit's movie decoder in the place of Beetle's" OFF)
option(NFSC_OWN_PADS "The kit's controller port and memory cards in the place of Beetle's" OFF)
option(NFSC_OWN_SPU "The kit's sound chip in the place of Beetle's" OFF)
option(NFSC_OWN_CD "The kit's CD drive in the place of Beetle's" OFF)
option(NFSC_OWN_HARDWARE "Only the kit's parts: none of the vendored devices" OFF)
if(NFSC_OWN_HARDWARE)
    set(KIT ${REPO}/engine/ps1)
    # beetle_psx keeps its name, empty, until the last vendored device is gone: tools/kit.py links it
    file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/none.c "extern int nothing_vendored;\n")
    add_library(beetle_psx STATIC ${CMAKE_CURRENT_BINARY_DIR}/none.c)
    add_library(psx_hw STATIC console.c policy.c disc.c ${KIT}/cpu/gte.c ${KIT}/hw/cd.c ${KIT}/hw/dma.c ${KIT}/hw/gpu.c
                ${KIT}/hw/machine.c ${KIT}/hw/mdec.c ${KIT}/hw/pads.c ${KIT}/hw/sio1.c ${KIT}/hw/spu.c ${KIT}/hw/timers.c)
    set_source_files_properties(${KIT}/hw/spu.c PROPERTIES COMPILE_DEFINITIONS PSX_SPU_FITTED)
    target_include_directories(psx_hw PUBLIC ${REPO} ${REPO}/runtime ${KIT}/cpu)
    target_link_libraries(psx_hw PUBLIC beetle_psx)
    target_compile_options(psx_hw PRIVATE -O2 -fno-common -Wall -Wextra)
    set_target_properties(psx_hw PROPERTIES C_STANDARD 11 C_EXTENSIONS ON)
    return()   # the tests below are the vendored devices'; the kit has those of its own parts
endif()
add_library(beetle_psx STATIC
    $<IF:$<BOOL:${NFSC_OWN_CD}>,${CMAKE_CURRENT_SOURCE_DIR}/cd.c,${BEETLE}/mednafen/psx/cdc.c>
    ${BEETLE}/mednafen/psx/dma.c
    $<IF:$<BOOL:${NFSC_OWN_PADS}>,${CMAKE_CURRENT_SOURCE_DIR}/pads.c,${BEETLE}/mednafen/psx/frontio.c>
    ${BEETLE}/mednafen/psx/gpu.c              # includes gpu_polygon.c, gpu_sprite.c, gpu_line.c, gpu_thread.c
    ${BEETLE}/mednafen/psx/gpu_polygon_sub.c
    ${BEETLE}/mednafen/psx/gte.c
    ${BEETLE}/mednafen/psx/irq.c
    $<IF:$<BOOL:${NFSC_OWN_MDEC}>,${CMAKE_CURRENT_SOURCE_DIR}/mdec.c,${BEETLE}/mednafen/psx/mdec.c>
    ${BEETLE}/mednafen/psx/sio.c
    $<IF:$<BOOL:${NFSC_OWN_SPU}>,${CMAKE_CURRENT_SOURCE_DIR}/spu.c,${BEETLE}/mednafen/psx/spu.c>
    $<IF:$<BOOL:${NFSC_OWN_TIMERS}>,${CMAKE_CURRENT_SOURCE_DIR}/timers.c,${BEETLE}/mednafen/psx/timer.c>
    ${BEETLE}/libretro-common/rthreads/rthreads.c
    ${BEETLE}/libretro-common/rthreads/retro_eventcount.c
    $<$<BOOL:${NFSC_OWN_TIMERS}>:${REPO}/engine/ps1/hw/timers.c>
    $<$<BOOL:${NFSC_OWN_MDEC}>:${REPO}/engine/ps1/hw/mdec.c>
    $<$<BOOL:${NFSC_OWN_PADS}>:${REPO}/engine/ps1/hw/pads.c>
    $<$<BOOL:${NFSC_OWN_SPU}>:${REPO}/engine/ps1/hw/spu.c>
    $<$<BOOL:${NFSC_OWN_CD}>:${REPO}/engine/ps1/hw/cd.c>)
set_source_files_properties(${REPO}/engine/ps1/hw/spu.c PROPERTIES COMPILE_DEFINITIONS PSX_SPU_FITTED)
target_include_directories(beetle_psx PUBLIC
    ${REPO} ${BEETLE} ${BEETLE}/mednafen ${BEETLE}/libretro-common/include)
# Wrapping signed arithmetic as upstream; its warnings are upstream's. HAVE_THREADS builds the GPU thread and its band
# lanes (gpu_thread.c on libretro-common rthreads).
target_compile_options(beetle_psx PRIVATE -O2 -fwrapv -fno-common -w)
target_compile_definitions(beetle_psx PUBLIC HAVE_THREADS=1)
find_package(Threads REQUIRED)
target_link_libraries(beetle_psx PUBLIC Threads::Threads)
set_target_properties(beetle_psx PROPERTIES C_STANDARD 11 C_EXTENSIONS ON)

add_library(psx_hw STATIC hw.c policy.c disc.c cd_image.c beetle_env.c ${REPO}/engine/ps1/cpu/gte.c)
target_include_directories(psx_hw PUBLIC ${REPO}/runtime ${REPO}/engine/ps1/cpu)
target_link_libraries(psx_hw PUBLIC beetle_psx)
target_compile_options(psx_hw PRIVATE -O2 -fno-common -Wall -Wextra)
set_target_properties(psx_hw PROPERTIES C_STANDARD 11 C_EXTENSIONS ON)

enable_testing()
add_executable(hw_smoke ${REPO}/tests/hw_smoke.c)
target_link_libraries(hw_smoke PRIVATE psx_hw)
target_compile_options(hw_smoke PRIVATE -fno-common -Wall -Wextra)
set_target_properties(hw_smoke PROPERTIES C_STANDARD 11 C_EXTENSIONS ON)
add_test(NAME hw_smoke COMMAND hw_smoke)
add_executable(card_file_test ${REPO}/tests/card_file_test.c)
target_link_libraries(card_file_test PRIVATE psx_hw)
set_target_properties(card_file_test PROPERTIES C_STANDARD 11 C_EXTENSIONS ON)
add_test(NAME card_file_test COMMAND card_file_test)
set_tests_properties(hw_smoke PROPERTIES SKIP_RETURN_CODE 77 ENVIRONMENT "NFSC_TEST_DISC=${NFSC_TEST_DISC}")

# The frame-rate policy (hw_field_plan): modes, late fallback and its hold, pause; no disc needed.
add_executable(fps_plan_test ${REPO}/tests/fps_plan_test.c)
target_link_libraries(fps_plan_test PRIVATE psx_hw)
target_compile_options(fps_plan_test PRIVATE -fno-common -Wall -Wextra)
set_target_properties(fps_plan_test PROPERTIES C_STANDARD 11 C_EXTENSIONS ON)
add_test(NAME fps_plan_test COMMAND fps_plan_test)

# Multi-track discs: a synthetic cue sheet (data track + CD audio tracks with stored pregaps); no disc needed.
add_executable(cd_image_test ${REPO}/tests/cd_image_test.c)
target_link_libraries(cd_image_test PRIVATE psx_hw)
target_compile_options(cd_image_test PRIVATE -fno-common -Wall -Wextra)
set_target_properties(cd_image_test PROPERTIES C_STANDARD 11 C_EXTENSIONS ON)
add_test(NAME cd_image_test COMMAND cd_image_test)
