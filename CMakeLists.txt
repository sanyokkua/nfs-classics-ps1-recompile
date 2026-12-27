# SPDX-License-Identifier: GPL-3.0-or-later
# Need for Speed Classics PS1 (PlayStation ports). One build = one game:
#   cmake -S . -B build -G Ninja -DNFSC_GAME=nfs1 -DNFSC_EXE=/path/to/SLUS_002.04
# The executable comes from the player's own disc; the generated C goes to <build>/gen and is never committed.
cmake_minimum_required(VERSION 3.20)
project(nfs_classics C CXX OBJCXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 20)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

set(NFSC_GAME "nfs1" CACHE STRING "game folder under games/")
set(NFSC_EXE "" CACHE FILEPATH "the game's PS-X EXE (from the player's disc)")
find_package(Python3 REQUIRED COMPONENTS Interpreter)

set(NFSC_TEST_DISC "" CACHE FILEPATH "your disc's .cue: the tests that run the game (skipped without it)")
enable_testing()
set(BUILD_TESTING ON)   # runtime/bios's own test
add_subdirectory(runtime/hw)
add_subdirectory(runtime/bios)

# What the graphics chip is told, taken apart (the kit's PlayStation layer), and the tests' recorder of it. No window, no Metal.
set(PS1_GPU engine/ps1/gpu)
add_library(ps1_gpu STATIC ${PS1_GPU}/gp0.cpp ${PS1_GPU}/precise.cpp ${PS1_GPU}/wide.cpp ${PS1_GPU}/draw_list.cpp
  ${PS1_GPU}/recording.cpp runtime/gpu_record.cpp)
target_include_directories(ps1_gpu PUBLIC engine runtime)

add_library(psx_cpu STATIC runtime/psx_cpu.c engine/ps1/cpu/psx_interp.c)
target_include_directories(psx_cpu PUBLIC runtime engine/ps1/cpu)

if(NFSC_EXE)
  set(GEN_DIR ${CMAKE_BINARY_DIR}/gen)
  set(GAME_CFG ${CMAKE_SOURCE_DIR}/games/${NFSC_GAME}/recomp.json)
  execute_process(
    COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/engine/ps1/recomp/psxrecomp.py ${NFSC_EXE} ${GAME_CFG} ${GEN_DIR}
    RESULT_VARIABLE gen_rc)
  if(NOT gen_rc EQUAL 0)
    message(FATAL_ERROR "psxrecomp failed")
  endif()
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    ${NFSC_EXE} ${GAME_CFG} ${CMAKE_SOURCE_DIR}/engine/ps1/recomp/psxrecomp.py)
  file(GLOB GEN_SRC ${GEN_DIR}/rec_*.c)
  # Generated code: large functions, labels everywhere. -O1 keeps compile time low with little runtime cost.
  # Hooks around recompiled functions (recomp.json "hooks"): the game's own C, compiled with the generated code.
  set(GAME_HOOKS "")
  if(EXISTS ${CMAKE_SOURCE_DIR}/games/${NFSC_GAME}/hooks.c)
    set(GAME_HOOKS ${CMAKE_SOURCE_DIR}/games/${NFSC_GAME}/hooks.c)
  endif()
  add_library(game_rec STATIC ${GEN_SRC} ${GEN_DIR}/rec_table.c ${GAME_HOOKS})
  target_include_directories(game_rec PRIVATE runtime engine/ps1/cpu ${GEN_DIR})
  target_compile_options(game_rec PRIVATE -O1 -w)

  add_executable(${NFSC_GAME}-headless runtime/host_headless.c)
  target_link_libraries(${NFSC_GAME}-headless PRIVATE ps1_gpu psx_cpu game_rec psx_bios psx_hw psx_bios psx_cpu game_rec)
  set_target_properties(${NFSC_GAME}-headless PROPERTIES LINKER_LANGUAGE CXX)

  add_executable(cpu_diff tests/cpu_diff.c engine/ps1/cpu/psx_interp.c)
  target_include_directories(cpu_diff PRIVATE runtime engine/ps1/cpu)
  target_link_libraries(cpu_diff PRIVATE game_rec)
endif()

# The windowed game (SDL3, Metal, settings menu).
add_subdirectory(runtime/host)
if(NFSC_EXE)
  add_executable(${NFSC_GAME} games/${NFSC_GAME}/main.c)
  target_include_directories(${NFSC_GAME} PRIVATE runtime overlay engine/ps1/cpu)
  target_link_libraries(${NFSC_GAME} PRIVATE psx_host psx_cpu game_rec psx_bios psx_hw psx_bios psx_cpu game_rec)
endif()

# The settings: the rows, and the file of version 0.1.0
add_executable(settings_test tests/settings_test.cpp runtime/host/settings.cpp overlay/core/overlay_core.cpp overlay/core/overlay_draw.cpp
  overlay/core/resolution_scale.cpp overlay/input/input_map.cpp overlay/input/consoles.cpp)
target_include_directories(settings_test PRIVATE engine runtime runtime/host overlay)
target_compile_definitions(settings_test PRIVATE OVERLAY_PREFIX="NFSC" OVERLAY_PORT_VERSION="test")
add_test(NAME settings COMMAND settings_test)

# The gate (ctest): unit tests always; with NFSC_TEST_DISC the game runs. "window" tests open a window (about 85 s).
if(NFSC_EXE AND NFSC_TEST_DISC)
  set(RACE_PAD ${CMAKE_SOURCE_DIR}/games/${NFSC_GAME}/tests/race_pad.txt)
  include(${CMAKE_SOURCE_DIR}/games/${NFSC_GAME}/tests/gate.cmake)   # GATE_FRAMES, GATE_SHOT, GATE_SECONDS
  add_test(NAME determinism COMMAND ${CMAKE_SOURCE_DIR}/tests/determinism.sh $<TARGET_FILE:${NFSC_GAME}-headless>
           ${NFSC_EXE} ${NFSC_TEST_DISC} ${RACE_PAD} ${GATE_FRAMES})
  foreach(r hardware software)
    add_test(NAME smoke_${r} COMMAND ${CMAKE_SOURCE_DIR}/tools/smoke.sh $<TARGET_FILE:${NFSC_GAME}> ${NFSC_EXE}
             ${NFSC_TEST_DISC} ${RACE_PAD} ${r} ${GATE_SHOT} ${GATE_SECONDS})
  endforeach()
  set_tests_properties(smoke_hardware smoke_software PROPERTIES LABELS window TIMEOUT 200 RUN_SERIAL TRUE)
endif()
