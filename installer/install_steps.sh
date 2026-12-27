#!/bin/bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 sanyokkua and contributors
# The install script of the porting kit's installer, for the five games of this repo (from the kit's one for Xbox ports). It ships as
# kit/bin/install_steps.sh.
#
# The installer app runs it with PORT_SOURCE, PORT_APP, PORT_DATA, PORT_SAVES, PORT_LOGS, PORT_KIT, PORT_WORK,
# PORT_MODE (install|rebuild|reinstall) and PORT_JOBS set (and PORT_GAME=<games[].id>), and reads its stdout lines (porting kit,
# docs/release-and-installer.md section 2.4): STEP, PROGRESS, CREATED, LOG, ERROR, DONE.
#
# Rules this script keeps:
#  - every path it creates inside a target or PORT_WORK is announced with CREATED before it is written;
#  - the player's saves and settings are never announced (they are kept on a rollback and on Remove), and the new
#    app is built in PORT_WORK and swapped into PORT_APP as the very last action.
set -u

APP_VERSION_FILE="VERSION"

# A folder given with a slash at its end: the names made from it ("<data>.part", "<app>/Contents/") would miss.
while [[ "${PORT_DATA:-}" == ?*/ ]]; do PORT_DATA="${PORT_DATA%/}"; done
while [[ "${PORT_APP:-}" == ?*/ ]]; do PORT_APP="${PORT_APP%/}"; done

fail() { echo "ERROR $1"; exit 1; }
created() { echo "CREATED $1"; }
make_dir() { [ -d "$1" ] || { created "$1"; mkdir -p "$1" || fail "Could not create $1."; }; }
run_step() { echo "STEP $1"; "step_$1"; echo "DONE $1"; }
GAME="${PORT_GAME:-}"

# Runs a command and passes its stdout lines (PROGRESS, ERROR, ...) on. When it fails, the script ends: with the
# command's own ERROR line, or with the message given as the first argument when it printed none.
run_relayed() {
  local fallback="$1" line rc=1 saw_error=0
  shift
  while IFS= read -r line; do
    case "$line" in
      "@exit "*) rc="${line#@exit }" ;;
      ERROR*) saw_error=1; echo "$line" ;;
      *) echo "$line" ;;
    esac
  done < <("$@"; echo "@exit $?")
  [ "$rc" = 0 ] && return 0
  [ "$saw_error" = 1 ] && exit 1
  fail "$fallback"
}

step_clt() {
  if ! { dir="$(xcode-select -p 2>/dev/null)" && [ -d "$dir" ] && xcrun --find clang >/dev/null 2>&1 &&
         /usr/bin/python3 -IB -c pass >/dev/null 2>&1; }; then
    fail "Apple's Command Line Tools are missing. Open Terminal, type: xcode-select --install   Wait until it finishes, then press Try again."
  fi
}

# The game's title (games/<id>/game.json); "the game" when it cannot be read.
game_title() {
  /usr/bin/python3 -IB -c 'import json,sys; print(json.load(open(sys.argv[1]))["title"])' \
    "$PORT_KIT/games/$GAME/game.json" 2>/dev/null || echo "the game"
}

# True while a program from inside the installed app runs (the game). It writes its settings on quit and its saves
# while it plays, so they must not move under it, and its app is the one being replaced.
game_running() {
  local cmd
  [ -d "$PORT_APP" ] || return 1
  while IFS= read -r cmd; do
    case "$cmd" in "$PORT_APP/Contents/"*) return 0 ;; esac
  done < <(/bin/ps -axww -o command= 2>/dev/null)
  return 1
}

quit_message() { echo "Quit $(game_title) first (it is running), then press Try again."; }

# At the end of the app step, while Stop still works: the player may have started the game during the build. Waits
# up to PORT_GAME_WAIT seconds (default 10 minutes) for it to quit.
wait_for_game() {
  local waited=0 limit="${PORT_GAME_WAIT:-600}"
  game_running || return 0
  echo "PROGRESS 95 Waiting: Quit $(game_title) to finish the install."
  while game_running; do
    [ "$waited" -ge "$limit" ] && fail "$(quit_message)"
    sleep 1; waited=$((waited + 1))
  done
}

# Why the disc image cannot be used, in `disc_problem`; empty when it can.
check_disc() {
  local answer verdict game
  disc_problem=""
  answer="$(/usr/bin/python3 -IB "$PORT_KIT/bin/probe" "${PORT_SOURCE:-}")" ||
    { disc_problem="The disc image could not be read. Check that the file is still there and try again."; return; }
  verdict="$(printf '%s' "$answer" | /usr/bin/python3 -IB -c 'import json,sys; print(json.load(sys.stdin)["verdict"])')"
  game="$(printf '%s' "$answer" | /usr/bin/python3 -IB -c 'import json,sys; print(json.load(sys.stdin).get("game_id", ""))')"
  if [ "$verdict" != ok ]; then
    disc_problem="$(printf '%s' "$answer" | /usr/bin/python3 -IB -c 'import json,sys; print(json.load(sys.stdin).get("message", ""))')"
    disc_problem="${disc_problem:-That disc image is not the one this port supports.}"
  elif [ "$game" != "$GAME" ]; then
    disc_problem="This disc image now holds another game than the one chosen. Start the installer again and pick your disc image."
  fi
  disc_problem="${disc_problem//[[:cntrl:]]/ }"     # one protocol line, whatever a file on the disc is called
}

step_disc() {
  restore_old_app      # a run that died between the two moves of swap_app left the only app in the work folder
  game_running && fail "$(quit_message)"
  if [ "$PORT_MODE" != rebuild ]; then
    # the probe already said ok when the disc was chosen; the player may have moved or swapped the file since
    if [ -e "${PORT_SOURCE:-}" ] || [ "$PORT_MODE" = install ]; then check_disc; else disc_problem="It was not found."; fi
    [ -n "$disc_problem" ] || return 0
    # Reinstall uses the disc image of the first install and never asks for one. When it cannot be used (or was never
    # known: an install the 0.1.0 installer made), the installed game files do; step_copy then copies nothing of the disc's.
    [ "$PORT_MODE" = reinstall ] || fail "$disc_problem"
    echo "LOG The disc image of the first install cannot be used ($disc_problem) Using the installed game files."
    PORT_MODE=rebuild
  fi
  # the game's files are in place: is it all there that the build starts from?
  run_relayed "The game files in $PORT_DATA could not be checked." /usr/bin/python3 -IB "$PORT_KIT/mac/copy_disc.py" --check "$PORT_DATA" "$GAME"
}

step_copy() {
  [ "$PORT_MODE" != rebuild ] || return 0        # the disc's files are there
  # copy_disc.py fills "<data>/.installing" and moves the files into place; it clears that up itself when it fails or is stopped
  trap 'rm -rf "$PORT_DATA/.installing"; exit 143' TERM INT
  [ -e "$PORT_DATA" ] || created "$PORT_DATA"
  run_relayed "The game files could not be copied from the disc image." \
    /usr/bin/python3 -IB "$PORT_KIT/mac/copy_disc.py" "$PORT_SOURCE" "$PORT_DATA" "$GAME"
  trap - TERM INT
}

step_translate() {
  make_dir "$PORT_WORK"
  run_relayed "The game's program could not be translated." \
    bash "$PORT_KIT/mac/build_game.sh" translate "$PORT_KIT" "$GAME" "$PORT_DATA" "$PORT_WORK"
}

step_compile() {
  make_dir "$PORT_WORK"
  NFSC_BUILD_JOBS="${PORT_JOBS:-}" run_relayed "The game code could not be compiled." \
    bash "$PORT_KIT/mac/build_game.sh" compile "$PORT_KIT" "$GAME" "$PORT_WORK" "$PORT_WORK/$GAME"
}

# The icon is the game's title picture, read from the player's disc (the DMG has none). Without it the app has no icon.
make_icon() {
  local set="$PORT_WORK/app.iconset" s
  /usr/bin/python3 -IB "$PORT_KIT/tools/disc_icon.py" "$PORT_DATA/disc.cue" "$PORT_KIT/games/$GAME/game.json" "$PORT_WORK/icon.png" >&2 || return 1
  mkdir -p "$set"
  for s in 16 32 128 256 512; do
    sips -z $s $s "$PORT_WORK/icon.png" --out "$set/icon_${s}x${s}.png" >/dev/null 2>&1
    sips -z $((s * 2)) $((s * 2)) "$PORT_WORK/icon.png" --out "$set/icon_${s}x${s}@2x.png" >/dev/null 2>&1
  done
  iconutil -c icns "$set" -o "$PORT_WORK/app.icns" >&2
}

step_app() {
  local icon=-
  # The folder PORT_APP sits in is made by the installer. PORT_APP itself is untouched until the swap in step_finish.
  make_dir "$PORT_WORK"
  # a leftover from a run that died without a rollback must not block this one
  rm -rf "$PORT_WORK/app.new"
  make_dir "$PORT_WORK/app.new"
  if make_icon; then icon="$PORT_WORK/app.icns"; else echo "LOG The disc's title picture could not be read: the app gets no icon."; fi
  echo "PROGRESS 50 Assembling the app"
  bash "$PORT_KIT/mac/assemble_app.sh" "$PORT_KIT/games/$GAME/game.json" "$PORT_WORK/$GAME" "$PORT_KIT/Frameworks" "$icon" "$PORT_WORK/app.new" \
    "$(cat "$PORT_KIT/$APP_VERSION_FILE")" || fail "The app could not be put together."
  wait_for_game
}

step_finish() {
  # The commit: the installer offers no Stop here, and a Stop signal sent just before is ignored from the first line,
  # so the run never ends after the swap and before DONE (the player would have the new app while the installer
  # reports a rollback). Everything that can fail comes before the swap.
  trap '' TERM INT
  game_running && fail "$(quit_message)"
  # the build work goes; the new app waits in PORT_WORK/app.new for the swap
  find "$PORT_WORK" -mindepth 1 -maxdepth 1 ! -name app.new -exec rm -rf {} +
  [ -d "$PORT_WORK/app.new" ] || fail "The new app was not built."
  swap_app
  # the signals stay ignored to the end of the script: Finish is the last step, and a Stop sent just before it began
  # may still arrive; ending after the swap but before DONE would make the installer roll back the record only
}

# The old app is moved aside inside PORT_WORK, the new one renamed into place, then the old one deleted. Anything that
# fails before the rename leaves the old app where it was. A Stop (TERM, INT) is ignored while the two moves run, and an
# EXIT trap puts the old app back if the script ends with no app in place. app.old is not announced (a rollback must
# never delete the only app), and PORT_APP is announced once the rename has worked.
restore_old_app() {
  if [ ! -e "$PORT_APP" ] && [ -e "$PORT_WORK/app.old" ]; then mv "$PORT_WORK/app.old" "$PORT_APP"; fi
}

swap_app() {
  trap '' TERM INT
  trap restore_old_app EXIT
  if [ -e "$PORT_APP" ]; then
    mv "$PORT_APP" "$PORT_WORK/app.old" || fail "The old app could not be moved aside: $PORT_APP"
  fi
  # on another volume mv copies, and a full disk leaves half an app: it goes, and the old one comes back (the EXIT trap)
  mv "$PORT_WORK/app.new" "$PORT_APP" || { rm -rf "$PORT_APP"; fail "The new app could not be put in place: $PORT_APP"; }
  created "$PORT_APP"
  trap - EXIT
  rm -rf "$PORT_WORK/app.old"
  rmdir "$PORT_WORK" 2>/dev/null || true   # nothing is left in it
}

# when sourced (by the tests), only the functions are defined
[ "${BASH_SOURCE[0]}" = "$0" ] || return 0
for id in clt disc copy translate compile app finish; do run_step "$id"; done
exit 0
