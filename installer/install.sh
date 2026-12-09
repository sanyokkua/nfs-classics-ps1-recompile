#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Need for Speed Classics PS1 Installer: the bundle's executable. One installer for every game of this repo; the disc the
# player picks says which game is built, on the player's Mac, from their own disc image:
#   1. Apple's Command Line Tools (clt.sh)
#   2. the disc image (.cue + tracks): mac/import_disc.py finds the game by its boot executable's SHA-1 and copies the
#      image to ~/Library/Application Support/<game title>/game
#   3. the game's program translated to C and compiled with clang (mac/build_game.sh)
#   4. "<game title>.app" in /Applications (~/Applications when /Applications isn't writable), then opened
# Running it again offers Play / Rebuild for an installed game (no disc needed) or a new disc.
# The installer holds no game code or data.
# Extracted from github.com/sanyokkua/nfsu2-xbox-port's installer/install.sh (GPL-3.0-or-later), the same flow as
# github.com/sanyokkua/nfs-hp2-ps2-port's; originally based on NFSU2Deadware's tools/dmg (MIT, LICENSES/MIT-NFSU2Deadware.txt).
# Environment: NFSC_IMPORT_ISO=<.cue|.bin> (no file dialog), NFSC_INSTALL_DIR=<folder> (where the app goes),
# NFSC_REBUILD=<game id> (rebuild an installed game, no dialog), NFSC_NO_UI=1 (no dialogs, no progress window, no
# opening: tests), NFSC_BUILD_JOBS=<n>.
set -uo pipefail
RES="$(cd "$(dirname "$0")/../Resources" && pwd)"
KIT="$RES/kit"
VERSION="$(cat "$KIT/VERSION")"
NAME="Need for Speed Classics PS1"
ROOT_DIR="$HOME/Library/Application Support"
INST="$ROOT_DIR/$NAME Installer"         # the installer's own log and build folder
WORK="$INST/build"
mkdir -p "$INST/logs" "$WORK"
LOG="$INST/logs/install.log"
PROG="$WORK/progress.txt"
exec >"$LOG" 2>&1
echo "installer $VERSION, macOS $(sw_vers -productVersion), $(date)"
: > "$PROG"

ui() { [ -z "${NFSC_NO_UI:-}" ]; }
alert() { ui && /usr/bin/osascript -e "display alert \"$NAME\" message \"$1\" as critical" >/dev/null 2>&1; echo "alert: $1"; }
fail() { echo "100 ERROR: $1" >> "$PROG"; alert "$1

The log: ~/Library/Application Support/$NAME Installer/logs/install.log"; exit 1; }
say() { echo "$1 $2" >> "$PROG"; echo "== $2"; }
progress_window() { ui && { /usr/bin/osascript -l JavaScript "$KIT/progress.js" "$PROG" >/dev/null 2>&1 & }; }
json() { /usr/bin/python3 -I -c 'import json,sys; print(json.load(open(sys.argv[1]))[sys.argv[2]])' "$1" "$2"; }

# where the app goes
if [ -n "${NFSC_INSTALL_DIR:-}" ]; then DEST="${NFSC_INSTALL_DIR}"
elif [ -w /Applications ]; then DEST=/Applications
else DEST="$HOME/Applications"; fi
mkdir -p "$DEST"

# the games already imported (their disc's executable still matches the manifest)
imported() {   # <game id> -> 0 when its game folder holds the checked executable
  local t; t="$(json "$KIT/games/$1/disc.json" title)"
  [ "$(shasum -a 1 "$ROOT_DIR/$t/game/game.exe" 2>/dev/null | cut -d' ' -f1)" = "$(json "$KIT/games/$1/disc.json" exe_sha1)" ] \
    && [ -f "$ROOT_DIR/$t/game/disc.cue" ]
}
GAME_ID="${NFSC_REBUILD:-}"
if [ -z "$GAME_ID" ] && [ -z "${NFSC_IMPORT_ISO:-}" ] && ui; then
  titles=()
  for d in "$KIT"/games/*/; do id="$(basename "$d")"; imported "$id" && titles+=("$(json "$d/disc.json" title)"); done
  if [ ${#titles[@]} -gt 0 ]; then
    list=""; for t in "${titles[@]}"; do list="$list\"$t\", "; done
    pick=$(/usr/bin/osascript -e "choose from list {${list}\"A new disc...\"} with title \"$NAME\" with prompt \"Play or rebuild an installed game, or add a game from its disc:\" default items {\"${titles[0]}\"}" 2>/dev/null)
    [ -z "$pick" ] || [ "$pick" = "false" ] && exit 0
    if [ "$pick" != "A new disc..." ]; then
      for d in "$KIT"/games/*/; do [ "$(json "$d/disc.json" title)" = "$pick" ] && GAME_ID="$(basename "$d")"; done
      if [ -d "$DEST/$pick.app" ]; then
        choice=$(/usr/bin/osascript -e "button returned of (display dialog \"$pick is installed in $DEST.\" buttons {\"Rebuild\", \"Quit\", \"Play\"} default button \"Play\" with title \"$NAME\")" 2>/dev/null)
        case "$choice" in
          Play) open "$DEST/$pick.app"; exit 0 ;;
          Rebuild) ;;
          *) exit 0 ;;
        esac
      fi
    fi
  fi
fi

# 1. Command Line Tools
bash "$KIT/clt.sh" "$PROG" || fail "Apple's Command Line Tools are needed to build the game. In Terminal: xcode-select --install"

# 2. the disc
if [ -n "$GAME_ID" ]; then
  [ -f "$KIT/games/$GAME_ID/disc.json" ] || fail "No game $GAME_ID in this installer."
  imported "$GAME_ID" || fail "The disc image of $(json "$KIT/games/$GAME_ID/disc.json" title) is not in its folder any more. Run the installer again and choose A new disc."
  progress_window
else
  ISO="${NFSC_IMPORT_ISO:-}"
  if [ -z "$ISO" ]; then
    ui || fail "no disc image (NFSC_IMPORT_ISO)"
    ISO=$(/usr/bin/osascript -e "POSIX path of (choose file with prompt \"Choose your PlayStation disc image of a Need for Speed game (the .cue file, or a single-track .bin):\" of type {\"cue\", \"bin\", \"public.data\"})" 2>/dev/null) || exit 0
  fi
  [ -f "$ISO" ] || fail "No such disc image: $ISO"
  progress_window
  say 2 "Copying the disc image"
  out="$(/usr/bin/python3 -I "$KIT/mac/import_disc.py" "$ISO" "$ROOT_DIR")"
  case $? in
    0) ;;
    3) fail "That file is not a PlayStation disc image this installer reads. Choose the disc's .cue file (or a single-track .bin)." ;;
    4) fail "That disc image is not one of the games this installer builds." ;;
    5) fail "This edition (region) of the game is not supported yet. Supported: the USA disc." ;;
    *) fail "Copying the disc image failed." ;;
  esac
  GAME_ID="$(echo "$out" | sed -n 's/^game=//p')"
fi
TITLE="$(json "$KIT/games/$GAME_ID/disc.json" title)"
GAME="$ROOT_DIR/$TITLE/game"
echo "game: $GAME_ID ($TITLE)"

# 3. the game's program recompiled and compiled
bash "$KIT/mac/build_game.sh" "$KIT" "$GAME_ID" "$GAME" "$WORK/game" "$WORK/$GAME_ID" "$PROG" \
  || fail "Building $TITLE failed."

# 4. the app
say 97 "Putting $TITLE in $DEST"
# The icon is the game's own title picture, read from the player's disc (none ships in the DMG); no icon if it fails.
ICON=-
if /usr/bin/python3 -I "$KIT/tools/disc_icon.py" "$GAME/disc.cue" "$KIT/games/$GAME_ID/disc.json" "$WORK/icon.png" \
    2>/dev/null; then
  rm -rf "$WORK/app.iconset" && mkdir -p "$WORK/app.iconset"
  for s in 16 32 128 256 512; do
    sips -z $s $s "$WORK/icon.png" --out "$WORK/app.iconset/icon_${s}x${s}.png" >/dev/null 2>&1
    sips -z $((s * 2)) $((s * 2)) "$WORK/icon.png" --out "$WORK/app.iconset/icon_${s}x${s}@2x.png" >/dev/null 2>&1
  done
  iconutil -c icns "$WORK/app.iconset" -o "$WORK/app.icns" 2>/dev/null && ICON="$WORK/app.icns"
fi
bash "$KIT/mac/assemble_app.sh" "$WORK/$GAME_ID" "$KIT" "$GAME_ID" "$TITLE" "$DEST/$TITLE.app" "$VERSION" "$ICON" \
  || fail "Putting the app in $DEST failed."
rm -rf "$WORK/game" "$WORK/$GAME_ID" "$WORK/icon.png" "$WORK/app.iconset" "$WORK/app.icns"   # the build's copy of the game's code goes; the disc image stays
say 100 "Done: $TITLE is in $DEST"
echo "installed: $DEST/$TITLE.app"
ui && { sleep 1; open "$DEST/$TITLE.app"; }
exit 0
