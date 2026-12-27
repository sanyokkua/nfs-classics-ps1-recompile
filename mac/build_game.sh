#!/bin/bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 sanyokkua and contributors
# Builds a game's program on the player's Mac from their own disc's executable (Apple's Command Line Tools only):
#   build_game.sh translate <kit> <game id> <game folder> <work>     game.exe and its overlays to C (<work>/gen)
#   build_game.sh compile   <kit> <game id> <work> <program>         the C with the game's hooks.c and main.c, linked with the kit's libraries
# Output: `PROGRESS <0-100> <text>` lines, on failure one `ERROR <message>` line and exit 1. NFSC_BUILD_JOBS=<n> sets the jobs.
set -euo pipefail
die() { echo "ERROR $1"; exit 1; }
[ $# -eq 5 ] || { sed -n '4,7p' "$0" >&2; exit 2; }
MODE="$1" KIT="$2" G="$2/games/$3"

translate() {      # <game folder> <work>
  rm -rf "$2/gen" && mkdir -p "$2/gen"
  echo "PROGRESS 10 Translating the game's program to C"
  /usr/bin/python3 -I "$KIT/recomp/psxrecomp.py" "$1/game.exe" "$G/recomp.json" "$2/gen" >&2 || die "The game's program could not be translated."
  echo "PROGRESS 100 Translated"
}

compile_one() { nice -n 10 "$CC" "${FLAGS[@]}" -c "$1" -o "$OBJ/$(basename "${1%.c}").part" 2>>"$OBJ/compile.log" &&
                mv "$OBJ/$(basename "${1%.c}").part" "$OBJ/$(basename "${1%.c}").o"; }

compile() {        # <work> <program>
  local work="$1" out="$2" jobs sources n made pid lib libs=()
  CC="$(xcrun -f clang)" || die "No clang was found (Command Line Tools)."
  SDK="$(xcrun --sdk macosx --show-sdk-path)" || die "No macOS SDK was found (Command Line Tools)."
  OBJ="$work/obj"
  rm -rf "$OBJ" && mkdir -p "$OBJ"
  # -O1: the generated functions are large and full of labels; more costs minutes and gives little
  FLAGS=(-isysroot "$SDK" -arch arm64 -mmacosx-version-min=15.0 -std=gnu11 -O1 -w "-I$KIT/include" "-I$KIT/include/host" "-I$work/gen")
  jobs="${NFSC_BUILD_JOBS:-$(/usr/sbin/sysctl -n hw.perflevel0.physicalcpu 2>/dev/null || /usr/sbin/sysctl -n hw.ncpu)}"
  sources=("$work"/gen/rec_*.c "$G/hooks.c" "$G/main.c")
  n=${#sources[@]}
  # a few loops of this shell instead of xargs: the flags stay an array, whatever the folders are called
  ( workers=()                                   # their ids: "jobs -p" forgets one that has ended, and with it that it failed
    trap 'kill ${workers[@]+"${workers[@]}"} 2>/dev/null; exit 143' TERM INT
    for ((j = 0; j < jobs; j++)); do
      ( for ((i = j; i < n; i += jobs)); do compile_one "${sources[i]}" || exit 1; done ) &
      workers+=($!)
    done
    failed=0
    for p in "${workers[@]}"; do wait "$p" || failed=1; done
    exit $failed ) &
  pid=$!
  trap 'kill $pid 2>/dev/null; exit 143' TERM INT
  while kill -0 $pid 2>/dev/null; do
    made=$(find "$OBJ" -maxdepth 1 -name '*.o' | wc -l | tr -d ' ')
    echo "PROGRESS $((95 * made / n)) Compiling: $made of $n"
    sleep 1
  done
  wait $pid || { tail -20 "$OBJ/compile.log" >&2; die "Compiling the game failed (the log has the compiler's message)."; }
  trap - TERM INT
  echo "PROGRESS 96 Linking"
  while IFS= read -r lib; do libs+=("$KIT/lib/$lib"); done < "$KIT/lib/order.txt"
  "$(xcrun -f clang++)" -isysroot "$SDK" -arch arm64 -mmacosx-version-min=15.0 -o "$out" "$OBJ"/*.o "${libs[@]}" "$KIT/Frameworks/libSDL3.0.dylib" \
    -Wl,-rpath,@executable_path/../Frameworks -framework Foundation -framework AppKit -framework CoreVideo -framework Metal -framework QuartzCore \
    -lobjc >&2 || die "Linking the game failed."
  echo "PROGRESS 100 Built"
}

[ -f "$G/recomp.json" ] || die "This installer has no game $3."
case "$MODE" in
  translate) translate "$4" "$5" ;;
  compile) compile "$4" "$5" ;;
  *) die "build_game.sh: $MODE?" ;;
esac
