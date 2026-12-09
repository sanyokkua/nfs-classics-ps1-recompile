#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Builds one game's program on the player's Mac from their own disc's executable:
#   build_game.sh <kit> <game id> <game dir> <work dir> <program out> [progress file]
# 1. recomp/psxrecomp.py turns <game dir>/game.exe into C (<work dir>/gen),
# 2. Apple's clang compiles it with the game's hooks.c and main.c (one job per performance core),
# 3. the result is linked with the kit's runtime libraries and SDL3 (from the app's Frameworks).
# Progress lines "N text" (N 10..94) go to the progress file. Nothing the build makes is kept but the program.
set -euo pipefail
KIT="$1"; GAME_ID="$2"; GAME="$3"; WORK="$4"; OUT="$5"; PROG="${6:-/dev/null}"
G="$KIT/games/$GAME_ID"
[ -f "$G/recomp.json" ] || { echo "no game $GAME_ID in the kit"; exit 1; }
say() { echo "$1 $2" >> "$PROG"; echo "== $2"; }
JOBS="${NFSC_BUILD_JOBS:-$(sysctl -n hw.perflevel0.physicalcpu 2>/dev/null || sysctl -n hw.ncpu)}"
SDK="$(xcrun --show-sdk-path)"
CC=(xcrun clang -isysroot "$SDK" -arch arm64 -mmacosx-version-min=15.0)

rm -rf "$WORK" && mkdir -p "$WORK/gen" "$WORK/obj"
say 10 "Translating the game's program to C"
/usr/bin/python3 -I "$KIT/recomp/psxrecomp.py" "$GAME/game.exe" "$G/recomp.json" "$WORK/gen"

say 20 "Compiling the game (this takes a minute)"
# Generated code: large functions, labels everywhere; -O1 keeps the compile short with little runtime cost.
srcs=("$WORK"/gen/rec_*.c "$G/hooks.c" "$G/main.c")
total=${#srcs[@]}
export OBJ="$WORK/obj" GEN="$WORK/gen" KIT
: > "$OBJ/done"
printf '%s\0' "${srcs[@]}" | xargs -0 -P "$JOBS" -I{} bash -c '
  s="$1"; shift; o="$OBJ/$(basename "${s%.c}").o"
  "$@" -std=gnu11 -O1 -w -I"$KIT/include" -I"$KIT/include/host" -I"$GEN" -c "$s" -o "$o" || exit 255
  echo x >> "$OBJ/done"' _ {} "${CC[@]}" \
  &
pid=$!
while kill -0 $pid 2>/dev/null; do
  n=$(wc -l < "$WORK/obj/done" | tr -d " ")
  say $((20 + 70 * n / total)) "Compiling the game ($n of $total files)"
  sleep 2
done
wait $pid || { echo "compile failed"; exit 1; }

say 92 "Linking"
L="$KIT/lib"
xcrun clang++ -isysroot "$SDK" -arch arm64 -mmacosx-version-min=15.0 -o "$OUT" "$WORK"/obj/*.o \
  "$L/libpsx_host.a" "$L/libswan_render.a" "$L/libpsx_cpu.a" "$L/libpsx_bios.a" "$L/libpsx_hw.a" "$L/libbeetle_psx.a" \
  "$L/libpsx_bios.a" "$L/libpsx_cpu.a" \
  "$KIT/Frameworks/libSDL3.0.dylib" -Wl,-rpath,@executable_path/../Frameworks -lpthread -lobjc -framework Foundation -framework CoreVideo
say 94 "Built"
