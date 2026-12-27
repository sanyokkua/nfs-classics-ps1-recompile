#!/bin/bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 sanyokkua and contributors
# Builds and runs the tests of the PlayStation layer: run.sh [folder for the programs, kept: only what changed is built]
# Every file is compiled once, JOBS at a time (2).
set -euo pipefail
here="$(cd "$(dirname "$0")/.." && pwd)"
out="${1:-$(mktemp -d)}"
mkdir -p "$out"
cat > "$out/Makefile" <<MAKE
FLAGS = -std=c++20 -O1 -Wall -Wextra -Werror -fobjc-arc -MMD
METAL = -framework Metal -framework Foundation -framework CoreGraphics -framework ImageIO
GPU = gp0.o precise.o wide.o draw_list.o recording.o
TESTS = gte_test timers_test mdec_test pads_test spu_test kernel_test cd_test dma_test machine_test gpu_test sound_queue_test gp0_test draw_list_test recording_test renderer_test picture_test
vpath %.cpp $here/gpu $here/tests
vpath %.c $here/cpu $here/hw $here/kernel $here/tests
vpath %.mm $here/gpu $here/tests $here/tools
all: \$(TESTS:%=%.ok) replay
%.ok: %
	./\$<
	@touch \$@
gp0_test draw_list_test recording_test: %: %.o \$(GPU)
	clang++ \$^ -o \$@
sound_queue_test: sound_queue_test.o
	clang++ \$^ -o \$@
picture_test: picture_test.o
	clang++ \$^ \$(METAL) -o \$@
renderer_test replay: %: %.o renderer.o \$(GPU)
	clang++ \$^ \$(METAL) -o \$@
gte_test: gte_test.o gte.o
timers_test: timers_test.o timers.o
mdec_test: mdec_test.o mdec.o
pads_test: pads_test.o pads.o
spu_test: spu_test.o spu.o
cd_test: cd_test.o cd.o
dma_test: dma_test.o dma.o
machine_test: machine_test.o machine.o sio1.o
gpu_test: gpu_test.o gpu.o
kernel_test: kernel_test.o kernel.o strings.o files.o cards.o port.o
gte_test timers_test mdec_test pads_test spu_test kernel_test cd_test dma_test machine_test gpu_test:
	clang \$^ -lm -o \$@
%.o: %.c
	clang -std=c11 -O1 -Wall -Wextra -Werror -MMD -c \$< -o \$@
%.o: %.cpp
	clang++ \$(FLAGS) -c \$< -o \$@
%.o: %.mm
	clang++ \$(FLAGS) -c \$< -o \$@
.SECONDARY:
-include \$(wildcard *.d)
MAKE
rm -f "$out"/*.ok                               # every test runs every time
make -s -C "$out" -j "${JOBS:-2}" all
python3 -I "$here/tests/recomp_test.py" "$out/recomp"
