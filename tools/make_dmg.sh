#!/bin/bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 sanyokkua and contributors
# Makes the installer DMG: build/dmg/nfs-classics-ps1-recompile-<version>.dmg and its .sha256.
#   tools/make_dmg.sh                  from committed sources, for macOS 15 and later
#   NFSC_DEV_DMG=1 tools/make_dmg.sh   for tests on this Mac: uncommitted changes and an SDL3 for a newer macOS are allowed
# Needs CMake, Ninja, and SDL3 in build/deps (tools/build_deps.sh). At the end the DMG is searched for game code.
set -euo pipefail
[ $# -eq 0 ] || { sed -n '4,7p' "$0" >&2; exit 2; }

PORT="$(cd "$(dirname "$0")/.." && pwd -P)"
cd "$PORT"
BUILD="$PORT/build/kit"
OUT="$PORT/build/dmg"
KIT="$OUT/kit"
SDL="$PORT/build/deps/lib/libSDL3.0.dylib"
TARGET=15.0
PATH="$PATH:/opt/homebrew/bin"

stop() { echo "make_dmg.sh: $1" >&2; exit 1; }
# A rule for released DMGs; a test DMG only gets a note.
release_rule() {
  [ "${NFSC_DEV_DMG:-}" = 1 ] || stop "$1"
  echo "make_dmg.sh: test DMG, not for release: $1" >&2
}
config() { /usr/bin/python3 -IB -c 'import json, sys; print(json.load(open("installer/installer.json"))[sys.argv[1]])' "$1"; }

# 1. Can a DMG be made from this?
VERSION="$(cat VERSION)"
TITLE="$(config title)"
CONFIG_VERSION="$(config version)"
[ "$CONFIG_VERSION" = "$VERSION" ] || stop "installer/installer.json has version $CONFIG_VERSION, VERSION has $VERSION"

/usr/bin/python3 -IB tools/kit_check.py || stop "the shared code is not the porting kit's (see above)"

# all that goes into the DMG or decides how it is built: SOURCE.txt names the commit it comes from
changes="$(git status --porcelain --untracked-files=all -- engine runtime games mac installer tools overlay thirdparty docs LICENSES \
  CMakeLists.txt VERSION CHANGELOG.md README.md LICENSE NOTICE THIRD_PARTY_NOTICES.md kit.lock)"
[ -z "$changes" ] || release_rule "uncommitted changes:
$changes"

[ -f "$SDL" ] || stop "no $SDL: run tools/build_deps.sh first"
minos="$(otool -l "$SDL" | awk '/LC_BUILD_VERSION/ { found = 1 } found && $1 == "minos" { print $2; found = 0 }' | sort -V | tail -1)"
[ -n "$minos" ] || stop "$SDL does not say which macOS it needs"
newest="$(printf '%s\n' "$TARGET" "$minos" | sort -V | tail -1)"
[ "$newest" = "$TARGET" ] || release_rule "$SDL needs macOS $minos, newer than $TARGET: make it with tools/build_deps.sh"

# 2. The runtime, without a game. The compiled files must not name the folders of this Mac.
# The build folder is inside the port's: its rule comes last, because the last one that fits is used.
CC="$(xcrun -f clang)"
CXX="$(xcrun -f clang++)"
FLAGS="\"-ffile-prefix-map=$PORT=.\" \"-ffile-prefix-map=$BUILD=build\""
cmake -S "$PORT" -B "$BUILD" -G Ninja -DCMAKE_BUILD_TYPE=Release -DNFSC_EXE= \
  -DCMAKE_C_COMPILER="$CC" -DCMAKE_CXX_COMPILER="$CXX" -DCMAKE_OBJCXX_COMPILER="$CXX" \
  -DCMAKE_C_FLAGS="$FLAGS" -DCMAKE_CXX_FLAGS="$FLAGS" -DCMAKE_OBJCXX_FLAGS="$FLAGS" \
  -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET="$TARGET"
cmake --build "$BUILD" --target psx_cpu psx_bios psx_hw beetle_psx psx_host ps1_gpu

# 3. The kit, with the licenses of all that is in it
rm -rf "$OUT"
mkdir -p "$OUT"
/usr/bin/python3 -IB tools/kit.py "$BUILD" "$PORT/build/deps" "$KIT"
mkdir "$KIT/licenses"
cp LICENSES/* "$KIT/licenses/"
cp LICENSE NOTICE THIRD_PARTY_NOTICES.md "$KIT/"
COMMIT="$(git rev-parse --short HEAD)"
echo "$TITLE for Mac $VERSION ($COMMIT): the source of everything in this kit is https://github.com/sanyokkua/nfs-classics-ps1-recompile/tree/v$VERSION (vendored upstreams and their origin: docs/upstream-patches/)" > "$KIT/SOURCE.txt"

# 4. The installer app, the DMG, and the search for game code in it
DMG="$OUT/nfs-classics-ps1-recompile-$VERSION.dmg"
installer/build_installer.sh "$OUT/stage" --config "$PORT/installer/installer.json" --changelog "$PORT/CHANGELOG.md" --kit "$KIT"
installer/dmg/pack_dmg.sh "$OUT/stage" "$DMG"
/usr/bin/python3 -IB tests/dmg_no_game_code.py "$DMG" || stop "the check for game code failed: do not give this DMG to anyone"
echo "$DMG ($(du -h "$DMG" | cut -f1 | tr -d ' '))"
