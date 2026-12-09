#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# The app's libraries for the minimum macOS (15.0), into <deps dir>/lib (default build/deps):
#   SDL3     built from its source release with MACOSX_DEPLOYMENT_TARGET=15.0 (Homebrew's targets the build Mac's macOS)
#   MoltenVK Homebrew's (its own build targets macOS 12: checked with otool below)
#   tools/build_deps.sh [deps dir]
# The SDL3 source archive must be in <deps dir>/src (fetched once by hand; its SHA-256 is checked here):
#   https://github.com/libsdl-org/SDL/releases/download/release-$SDL_VER/SDL3-$SDL_VER.tar.gz
# NFSC_DEPS_FROM_HOMEBREW=1 copies Homebrew's SDL3 instead (a dev DMG for this Mac only; make_dmg.sh refuses it for a release).
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
DEPS="$(mkdir -p "${1:-$ROOT/build/deps}" && cd "${1:-$ROOT/build/deps}" && pwd)"
SDL_VER=3.4.20
SDL_SHA256="${NFSC_SDL3_SHA256:-f3bb06f55bed9557227a700af2ea62e49497ebdf58037732a731a5fb3ef8581f}"   # of SDL3-3.4.20.tar.gz
MIN=15.0
mkdir -p "$DEPS/lib" "$DEPS/src" "$DEPS/share/licenses"
minos() { otool -l "$1" | awk '/LC_BUILD_VERSION/{f=1} f&&/minos/{print $2; exit}'; }
older_or_equal() { [ "$(printf '%s\n%s\n' "$1" "$2" | sort -V | head -1)" = "$1" ]; }

if [ "${NFSC_DEPS_FROM_HOMEBREW:-0}" = 1 ]; then
  cp -f "$(realpath /opt/homebrew/opt/sdl3/lib/libSDL3.0.dylib)" "$DEPS/lib/libSDL3.0.dylib"
  echo "note: Homebrew's SDL3 (minos $(minos "$DEPS/lib/libSDL3.0.dylib")): runs on this Mac's macOS only"
else
  TGZ="$DEPS/src/SDL3-$SDL_VER.tar.gz"
  [ -f "$TGZ" ] || { echo "missing $TGZ (see the header)"; exit 1; }
  sha="$(shasum -a 256 "$TGZ" | cut -d' ' -f1)"
  [ -n "$SDL_SHA256" ] && [ "$sha" != "$SDL_SHA256" ] && { echo "SDL3 archive SHA-256 $sha, expected $SDL_SHA256"; exit 1; }
  echo "SDL3 $SDL_VER source SHA-256 $sha"
  rm -rf "$DEPS/src/SDL3-$SDL_VER" && tar -xzf "$TGZ" -C "$DEPS/src"
  MACOSX_DEPLOYMENT_TARGET=$MIN cmake -S "$DEPS/src/SDL3-$SDL_VER" -B "$DEPS/src/sdl-build" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=$MIN \
    -DCMAKE_C_COMPILER="$(xcrun -f clang)" -DSDL_SHARED=ON -DSDL_STATIC=OFF -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF \
    -DCMAKE_INSTALL_PREFIX="$DEPS" >/dev/null
  cmake --build "$DEPS/src/sdl-build" >/dev/null && cmake --install "$DEPS/src/sdl-build" >/dev/null
  cp "$DEPS/src/SDL3-$SDL_VER/LICENSE.txt" "$DEPS/share/licenses/SDL3-LICENSE.txt"
  printf 'SDL3 %s, source %s, SHA-256 %s, built for macOS %s\n' "$SDL_VER" "SDL3-$SDL_VER.tar.gz" "$sha" "$MIN" \
    > "$DEPS/share/licenses/README-deps.txt"
fi
cp -f "$(realpath /opt/homebrew/lib/libMoltenVK.dylib)" "$DEPS/lib/libMoltenVK.dylib"
mvk="$(brew list --versions molten-vk 2>/dev/null | awk '{print $2}')"
cp -f "$(brew --prefix molten-vk)/LICENSE" "$DEPS/share/licenses/MoltenVK-LICENSE.txt" 2>/dev/null || true
printf 'MoltenVK %s (Homebrew bottle), minos %s\n' "$mvk" "$(minos "$DEPS/lib/libMoltenVK.dylib")" >> "$DEPS/share/licenses/README-deps.txt"
for f in "$DEPS/lib/libSDL3.0.dylib" "$DEPS/lib/libMoltenVK.dylib"; do
  m="$(minos "$f")"; echo "$(basename "$f"): minos $m"
  older_or_equal "$m" "$MIN" || echo "WARNING: $(basename "$f") needs macOS $m (> $MIN)"
done
