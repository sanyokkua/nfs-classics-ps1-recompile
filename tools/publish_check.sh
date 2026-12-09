#!/bin/bash
# Before a push or a release: what git would publish holds no game files, no recompiled code, nothing large, no secrets
# and no path of this Mac; COPYING is there.   tools/publish_check.sh
# Extracted from github.com/sanyokkua/hp7-dh-part2-x360-port's tools/publish_check.sh (GPL-3.0-or-later).
set -euo pipefail
cd "$(dirname "$0")/.."
fail=0
bad() { echo "FAIL: $1"; fail=1; }
[ -f COPYING ] || bad "no COPYING"
FILES="$(git ls-files --cached --others --exclude-standard)"
while IFS= read -r f; do
  [ -n "$f" ] || continue
  case "$f" in
    game/*|game-*/*|build/*|private/*|gen/*|gen-*/*|*/gen/*) bad "not ours to publish: $f" ;;
    *.iso|*.ISO|*.xex|*.XEX|*.xexp|*.xbe|*.XBE|*.elf|*.ELF|*.big|*.BIN|*.bin|*.xmv|*.wmv|*.dmg|*.pdb|SLUS_*|SLES_*|SLPS_*|SCUS_*|*/SLUS_*|*/SLES_*|*/SLPS_*|*/SCUS_*|*.cue|*.CUE|*.exe|*.EXE|*.cpe|*.CPE|*.psh|*.PSH|*.tri|*.TRI|*.xa|*.XA|*.str|*.STR|*.viv|*.VIV|*.vb|*.VB|*.vh|*.VH|*.cnk|*.CNK|*.mcd|*.mcr|*.srm) bad "a game or binary file: $f" ;;
    *recomp_*.c|*recomp_dispatch*|rec_*.c|*/rec_*.c|rec_table.c|*/rec_table.c) bad "recompiled code: $f" ;;
  esac
  [ -f "$f" ] || continue
  size=$(stat -f %z "$f")
  [ "$size" -le 2000000 ] || bad "larger than 2 MB: $f ($size bytes)"
  grep -qIF "$HOME" "$f" 2>/dev/null && bad "this Mac's home path in $f"
  grep -qIE "(ghp_|github_pat_|sk-ant-|AKIA)[A-Za-z0-9_]{16,}|BEGIN (RSA|OPENSSH) PRIVATE KEY" "$f" 2>/dev/null && bad "a secret in $f"
done <<< "$FILES"
[ $fail -eq 0 ] && echo "publish_check: PASS ($(echo "$FILES" | wc -l | tr -d ' ') files)" || { echo "publish_check: FAILED"; exit 1; }
