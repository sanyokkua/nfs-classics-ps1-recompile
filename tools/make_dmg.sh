#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# The players' DMG: "Need for Speed Classics PS1 Installer.app" with its kit (the recompiler, the runtime as static
# libraries, the app's libraries for macOS 15+). No game code and no game data: the installer recompiles and builds the
# game on the player's Mac from their own disc image. Checked by tests/dmg_no_game_code.sh before it is called done.
#   tools/build_deps.sh && tools/make_dmg.sh   -> build/dmg/nfs-classics-ps1-recompile-<version>.dmg (+ .sha256)
# NFSC_DEV_DMG=1: allow uncommitted sources and libraries that need a newer macOS (a DMG for this Mac's own tests).
# Extracted from github.com/sanyokkua/hp7-dh-part2-x360-port's tools/make_dmg.sh (GPL-3.0-or-later); the DMG model
# comes from NFSU2Deadware (MIT, LICENSES/MIT-NFSU2Deadware.txt).
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"; cd "$ROOT"
export PATH="/opt/homebrew/bin:$PATH"
VERSION="$(cat VERSION)"
NAME="Need for Speed Classics PS1"
SLUG="nfs-classics-ps1-recompile"
BUNDLE_ID="io.github.sanyokkua.nfs-classics-ps1"
OUT=build/dmg; STAGE="$OUT/stage"; APP="$STAGE/$NAME Installer.app"; KIT="$APP/Contents/Resources/kit"
DMG="$OUT/$SLUG-$VERSION.dmg"
DEPS="$ROOT/build/deps"
DEV="${NFSC_DEV_DMG:-0}"
if [ "$DEV" != 1 ]; then
  [ -z "$(git status --porcelain -- runtime recomp games mac installer tools overlay thirdparty LICENSES CMakeLists.txt VERSION CHANGELOG.md)" ] \
    || { echo "uncommitted changes in the kit's sources: commit them first"; exit 1; }
fi
for f in "$DEPS/lib/libSDL3.0.dylib" "$DEPS/lib/libMoltenVK.dylib"; do
  [ -f "$f" ] || { echo "missing $f: run tools/build_deps.sh first"; exit 1; }
  m="$(otool -l "$f" | awk '/LC_BUILD_VERSION/{f=1} f&&/minos/{print $2; exit}')"
  if [ "$(printf '%s\n15.0\n' "$m" | sort -V | head -1)" != "$m" ] && [ "$m" != "15.0" ]; then
    [ "$DEV" = 1 ] && echo "note: $(basename "$f") needs macOS $m: this DMG is for this Mac only" \
      || { echo "$(basename "$f") needs macOS $m (> 15.0): build it with tools/build_deps.sh"; exit 1; }
  fi
done

# the runtime, game-free, with the player's compiler (Apple's clang), for macOS 15, no paths of this Mac
CC="$(xcrun -f clang)"; CXX="$(xcrun -f clang++)"
MAP="-ffile-prefix-map=$ROOT=. -ffile-prefix-map=$ROOT/build/kit=build"
cmake -S . -B build/kit -G Ninja -DCMAKE_BUILD_TYPE=Release -DNFSC_EXE= \
  -DCMAKE_C_COMPILER="$CC" -DCMAKE_CXX_COMPILER="$CXX" -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=15.0 \
  -DCMAKE_C_FLAGS="$MAP" -DCMAKE_CXX_FLAGS="$MAP" >/dev/null
cmake --build build/kit --target psx_cpu psx_bios psx_hw beetle_psx psx_host swan_render

rm -rf "$OUT" && mkdir -p "$APP/Contents/MacOS"
python3 -I tools/kit.py build/kit "$DEPS" "$KIT"
mkdir -p "$KIT/mac" "$KIT/licenses"
cp mac/import_disc.py mac/build_game.sh mac/assemble_app.sh "$KIT/mac/"
cp installer/install.sh "$APP/Contents/MacOS/installer" && chmod 755 "$APP/Contents/MacOS/installer"
cp installer/clt.sh installer/progress.js "$KIT/"
echo "$VERSION" > "$KIT/VERSION"
cat > "$APP/Contents/Info.plist" <<PLIST
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
  <key>CFBundleName</key><string>$NAME Installer</string>
  <key>CFBundleIdentifier</key><string>$BUNDLE_ID.installer</string>
  <key>CFBundleExecutable</key><string>installer</string>
  <key>CFBundlePackageType</key><string>APPL</string>
  <key>CFBundleShortVersionString</key><string>$VERSION</string>
  <key>CFBundleVersion</key><string>$VERSION</string>
  <key>LSMinimumSystemVersion</key><string>15.0</string>
</dict></plist>
PLIST
# licences and notices
cp -R LICENSES/. "$KIT/licenses/"
[ -f "$DEPS/share/licenses/README-deps.txt" ] && cp "$DEPS/share/licenses/README-deps.txt" "$KIT/licenses/"
cp COPYING NOTICE THIRD_PARTY_NOTICES.md "$KIT/"
echo "$NAME for Mac $VERSION ($(git rev-parse --short HEAD)): the source of everything in this kit is https://github.com/sanyokkua/$SLUG/tree/v$VERSION (vendored upstreams and their origin: docs/upstream-patches/)" > "$KIT/SOURCE.txt"
codesign --force --sign - "$APP" >/dev/null 2>&1
cp docs/dmg/read-me-first.txt "$STAGE/Read me first.txt"
cp THIRD_PARTY_NOTICES.md "$STAGE/Third-party notices.md"
ln -s /Applications "$STAGE/Applications"
hdiutil create -quiet -volname "$NAME" -srcfolder "$STAGE" -fs HFS+ -format UDZO "$DMG"
(cd "$OUT" && shasum -a 256 "$(basename "$DMG")" > "$(basename "$DMG").sha256")
tests/dmg_no_game_code.sh "$DMG"
echo "dmg: $DMG ($(du -h "$DMG" | cut -f1))"
