# AGENTS.md: Need for Speed Classics PS1 for Mac

Guide for coding agents. Players' guide: [README.md](README.md).

## What this repo is

Five PlayStation *Need for Speed* games as native Apple Silicon macOS apps, made by **static recompilation**: an own
recompiler (`recomp/psxrecomp.py`, MIPS R3000A to C) plus a runtime that replaces the console (Beetle PSX hardware,
SwanStation Vulkan renderer on MoltenVK, a high-level BIOS, SDL3, a Dear ImGui settings overlay). Players supply their
own disc: the DMG holds an installer and a kit, no game code and no game data. The installer checks the disc by SHA-1,
recompiles, compiles with the Command Line Tools clang and assembles the app. License GPL-3.0-or-later.

Made with the [porting kit](https://github.com/sanyokkua/porting-kit) (docs: `docs/platforms/ps1.md`,
`docs/games/nfs1-ps1.md` .. `nfs5-ps1.md`, `docs/process.md`, `docs/agent-workflow.md`). The PC versions of the same
games: [nfs-classics-pc-recompile](https://github.com/sanyokkua/nfs-classics-pc-recompile).

## Status (v0.1.0, 2026-12-09)

| Game id | Game | Disc | Status |
|---|---|---|---|
| nfs1 | Road & Track Presents: The Need for Speed | SLUS-00204 | playable at Original |
| nfs2 | Need for Speed II | SLUS-00276 | playable at Original |
| nfs3 | Need for Speed III: Hot Pursuit | SLUS-00620 | playable at Original |
| nfs4 | Need for Speed: High Stakes | SLUS-00826 | playable at Original |
| nfs5 | Need for Speed: Porsche Unleashed | SLUS-01104 | playable at Original; small visual problems; 120 fps often about 80 |

60 and 120 fps are experimental in every game (pacing can be uneven); Original is the tested default. App names end in
"(PS1)" (for example `Need for Speed Porsche Unleashed (PS1)`), so they do not clash with the PC ports.

## Layout

| Folder | What |
|---|---|
| `recomp/` | psxrecomp, the recompiler (Python) |
| `runtime/` | the runtime: CPU support, `hw/` (Beetle PSX glue), `bios/` (HLE BIOS), `host/` (the Mac app), `render/swan/` |
| `games/<id>/` | per game: `disc.json` (disc check), `recomp.json`, `hooks.c`, `main.c` (settings rows), `tests/` |
| `installer/`, `mac/` | the installer app and the scripts it runs on the player's Mac |
| `overlay/` | the settings menu (Dear ImGui) |
| `tools/` | kit, DMG, `publish_check.sh`, `smoke.sh` |
| `tests/` | unit tests, `determinism.sh`, `dmg_no_game_code.sh` |
| `docs/` | `PORTING-nfs<N>.md`, `RESEARCH-nfs<N>.md`, `settings-audit.md`, `upstream-patches/`, `dmg/` |
| `thirdparty/` | vendored Beetle PSX and SwanStation files (nothing is fetched at build time) |

## Build, test, DMG

```sh
brew install sdl3 molten-vk glslang cmake ninja vulkan-headers
cmake -S . -B build -G Ninja -DNFSC_GAME=nfs1 -DNFSC_EXE=<SLUS_002.04 from your disc>
cmake --build build && ./build/nfs1 --disc <disc.cue>
./build/nfs1-headless <exe> <disc.cue> --frames 3000          # no window
cmake -B build -DNFSC_TEST_DISC=<disc.cue> && (cd build && ctest)   # the gate, about 3 minutes
tools/build_deps.sh                      # SDL3 built for macOS 15
tools/make_dmg.sh                        # release DMG (clean committed sources); runs tests/dmg_no_game_code.sh
NFSC_DEV_DMG=1 tools/make_dmg.sh         # dev DMG for this Mac (uncommitted sources allowed)
tests/dmg_no_game_code.sh <dmg>          # the DMG holds no game code or data
tools/publish_check.sh                   # before a push: no game files, nothing large, no secrets or local paths
```

`NFSC_GAME` is `nfs1` .. `nfs5`. `cpu_diff` (every recompiled function against the interpreter) is run by hand and takes
hours. Diagnostics (env variables `NFSC_*`) are listed in README.md, "Build from source".

## Working rules

- Never commit game data, disc images, executables (`SLUS_*`, `NFS4.EXE`, `.exe`), `.bin`/`.cue` files or generated
  recompiler output (`rec_*.c`). Run `tools/publish_check.sh` before every push.
- Test in a throwaway `HOME`. Never touch real saves in `~/Library/Application Support/<game>/`; work on copies.
- No physics or gameplay changes: the race must run as at Original (60/120 fps only place cars and camera between steps).
- Never use DuckStation or psxrecomp (PolyForm) code. Vendored Beetle PSX, SwanStation and PCSX-ReARMed files keep their
  licences and credits ([THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)).
- Measure before claiming; verify a fix in the real app and say what is not verified. A fix that removes a feature is not a
  fix.
- Small commits on a branch. Push and release only with the owner's explicit OK, per action.
- Write facts, not stories: absolute dates, no local paths, no private notes. New lessons go to the porting kit's docs.
- A settings row or a game fix found in one game is checked in the other four.
