# SPDX-License-Identifier: GPL-3.0-or-later
# PlayStation hardware library (runtime/psx_hw.h) on the vendored Beetle PSX devices. Builds standalone:
#   cmake -S runtime/hw -B <build> -G Ninja && ninja -C <build> && ctest --test-dir <build>
cmake_minimum_required(VERSION 3.20)
project(psx_hw C)

set(REPO ${CMAKE_CURRENT_SOURCE_DIR}/../..)
set(BEETLE ${REPO}/thirdparty/beetle-psx)

add_library(beetle_psx STATIC
    ${BEETLE}/mednafen/psx/cdc.c
    ${BEETLE}/mednafen/psx/dma.c
    ${BEETLE}/mednafen/psx/frontio.c
    ${BEETLE}/mednafen/psx/gpu.c              # includes gpu_polygon.c, gpu_sprite.c, gpu_line.c, gpu_thread.c
    ${BEETLE}/mednafen/psx/gpu_polygon_sub.c
    ${BEETLE}/mednafen/psx/gte.c
    ${BEETLE}/mednafen/psx/irq.c
    ${BEETLE}/mednafen/psx/mdec.c
    ${BEETLE}/mednafen/psx/sio.c
    ${BEETLE}/mednafen/psx/spu.c
    ${BEETLE}/mednafen/psx/timer.c
    ${BEETLE}/libretro-common/rthreads/rthreads.c
    ${BEETLE}/libretro-common/rthreads/retro_eventcount.c)
target_include_directories(beetle_psx PUBLIC
    ${BEETLE} ${BEETLE}/mednafen ${BEETLE}/libretro-common/include)
# Wrapping signed arithmetic as upstream; its warnings are upstream's. HAVE_THREADS builds the GPU thread and its band
# lanes (gpu_thread.c on libretro-common rthreads).
target_compile_options(beetle_psx PRIVATE -O2 -fwrapv -fno-common -w)
target_compile_definitions(beetle_psx PUBLIC HAVE_THREADS=1)
find_package(Threads REQUIRED)
target_link_libraries(beetle_psx PUBLIC Threads::Threads)
set_target_properties(beetle_psx PROPERTIES C_STANDARD 11 C_EXTENSIONS ON)

add_library(psx_hw STATIC hw.c cd_image.c beetle_env.c)
target_include_directories(psx_hw PUBLIC ${REPO}/runtime)
target_link_libraries(psx_hw PUBLIC beetle_psx)
target_compile_options(psx_hw PRIVATE -O2 -fno-common -Wall -Wextra)
set_target_properties(psx_hw PROPERTIES C_STANDARD 11 C_EXTENSIONS ON)

enable_testing()
add_executable(hw_smoke ${REPO}/tests/hw_smoke.c)
target_link_libraries(hw_smoke PRIVATE psx_hw)
target_compile_options(hw_smoke PRIVATE -fno-common -Wall -Wextra)
set_target_properties(hw_smoke PROPERTIES C_STANDARD 11 C_EXTENSIONS ON)
add_test(NAME hw_smoke COMMAND hw_smoke)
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
