# AGENTS.md: Need for Speed Classics PS1 (PlayStation) for Mac

Instructions for AI agents and developers. Players: see [README.md](README.md).

## This port

| | |
|---|---|
| Game ids | `nfs1`, `nfs2`, `nfs3`, `nfs4`, `nfs5` (the folders in `games/`) |
| Platform, engine | PlayStation; `nfs1` EA ORIGAMI, `nfs2` to `nfs4` EA Seattle NFS II, `nfs5` Eden Studios |
| Version, state | see `VERSION`; playable, partly tested (see the README) |
| Default branch | `main` |
| Variables | `NFSC_*` |
| Sibling ports | the PC versions of the same games: `nfs-classics-pc-recompile` |
| GitHub description | Need for Speed Classics PS1 (PlayStation) as a native Apple Silicon Mac app. Unofficial, no game files. |
| GitHub topics | `macos` `apple-silicon` `static-recompilation` `recompilation` `game-port` `ps1` `playstation` `need-for-speed` `nfs` `metal` |

## Read before you work

1. [docs/README.md](docs/README.md): all documents. Always read the notes of the game you work on (`docs/games/<id>.md`): disc,
   traps, addresses.
2. [docs/troubleshooting.md](docs/troubleshooting.md): what is known to be broken.
3. [docs/development.md](docs/development.md): build, test, diagnostics. [docs/architecture.md](docs/architecture.md): how it works.
4. For the cause and evidence of a fix: `docs/PORTING-<id>.md`. For a setting: `docs/settings-audit-<id>.md`.
5. The porting kit (https://github.com/sanyokkua/porting-kit): `docs/shared-code.md`, `docs/documentation-standard.md`,
   the files for this platform, engine and game in `docs/platforms/`, `docs/engines/` and `docs/games/`; when something fails,
   `docs/top-issues.md` and `docs/pitfalls.md`.

## Rules

- No game code or data in any commit or release (discs, `.bin`/`.cue`, `SLUS_*`, `NFS4.EXE`, game files, `rec_*.c`).
- No physics or gameplay change in the default. A setting may only make the game better; what cannot be proven is off by
  default and marked experimental. Choices rise from left to right, the original first.
- A change that can touch logic, clock, input or graphics commands: `tests/determinism.sh` must give the same result before
  and after, and pictures at the same steps must match or each difference be explained.
- Throwaway `HOME` for every run of a built game or the installer. Never touch real saves. Never run Windows
  executables. Stop only your own processes, by id, never by name pattern.
- Own code only: no code from other ports; ideas and facts may be used. Draw with Metal directly. Never use DuckStation
  code of its newer licence, or code of the PolyForm-licensed project named psxrecomp.
- Small commits on a feature branch. No push, tag, release or repository change without explicit approval, each time. No
  attribution lines in commits.
- Licence: see LICENSE, NOTICE and THIRD_PARTY_NOTICES.md; keep every licence and credit.

## Shared code

- The files listed in `kit.lock` are the porting kit's and are **never edited here**.
- A shared fix goes into the kit first, with its test, then to all ports in batches (the kit's `tools/kit_sync.py pull`).
  `tools/kit_check.py` stops a push or a DMG while a shared file differs.
- This repo owns: `games/<id>/`, `installer/installer.json`, `docs/`, README, CHANGELOG, VERSION, licences and notices.
- It also owns `runtime/`, `thirdparty/`, `mac/`, `tools/` and `tests/`, next to the kit's files in them.
- A settings row or a runtime fix found in one game is checked in the other ported games.

## Commands

From the repo root; disc files go to an ignored folder. More: [docs/development.md](docs/development.md).

```sh
cmake -S . -B build -G Ninja -DNFSC_GAME=nfs1 -DNFSC_EXE=<SLUS_002.04>
cmake --build build
cmake -B build -DNFSC_TEST_DISC=<disc.cue> && ctest --test-dir build
engine/ps1/tests/run.sh
installer/test.sh
/usr/bin/python3 -IB -m unittest discover -s tests -p 'test_*.py'
tools/build_deps.sh && tools/make_dmg.sh                     # installer DMG, checked for game code
python3 tools/kit_check.py .
tools/publish_check.sh                                       # before every push
```

## Traps

- Look at the pictures of a smoke run: a run can pass and still draw the wrong picture.
- A headless run counts as progress only while it matches its reference: race state at equal steps (`NFSC_STEPDUMP`), the last picture and cycle count (`tests/determinism.sh`), captured pictures.
- The game picks its loading picture by the clock: runs that differ in load timing part by some frames. Compare by race state.
- A saved setting is also its variable: `NFSC_*` set by hand wins at the start.
- Traps of one game go to its game notes.

## Done means

Go through this list before you say that a piece of work is done:

- [ ] **Proven:** the problem was reproduced before the fix and is gone after it, at the reported place, in several runs. The evidence
      is in `docs/PORTING-<id>.md`.
- [ ] **Checked:** tests, `tools/kit_check.py` and `tools/publish_check.sh` pass.
- [ ] **This repo's docs are right:** changelog, player guide, troubleshooting, game notes, settings audit, `.recomp*.json`; the
      README only when a player notices the change. Which file for what: the kit's `docs/documentation-standard.md`, section 10.
- [ ] **The porting kit has what you learned:** each finding and fix another port can use, in the kit's `docs/games/`,
      `docs/engines/`, `docs/platforms/`, `docs/top-issues.md` or `docs/lessons-learned.md`. Do it now, not at the end of the project.
- [ ] **Cleaned up:** your build folders, logs, captures, copies of game files, worktrees and merged branches are gone, and
      `git status` is empty. Not yours, or not sure: leave it and say so. Never delete disc images, saves or recordings.
- [ ] **Reported:** what was not checked, and which branches are not pushed.
