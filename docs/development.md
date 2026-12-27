# Development

Build, run, test and release. How the parts fit together: [Architecture](architecture.md). Rules: [AGENTS.md](../AGENTS.md).

## What you need

- A Mac with Apple Silicon, macOS 15 or newer, Apple's Command Line Tools and [Homebrew](https://brew.sh).
- Your own disc images of supported versions ([game notes](README.md#for-developers-and-ai-agents)).

## Build and run

From the root of the repository. One build is one game, `nfs1` to `nfs5`; the example is `nfs1`.

```sh
brew install sdl3 cmake ninja
cmake -S . -B build -G Ninja -DNFSC_GAME=nfs1 -DNFSC_EXE=<SLUS_002.04 from your disc>
cmake --build build
HOME=<throwaway folder> ./build/nfs1 --disc <disc.cue>
./build/nfs1-headless <SLUS_002.04> <disc.cue> --frames 3000   # no window
```

`NFSC_EXE` is the program file from the disc; `tools/psxdisc.py` reads it out of the image. The generated C goes to `build/gen/` and is never committed.

## Tests

```sh
cmake -B build -DNFSC_TEST_DISC=<disc.cue> && ctest --test-dir build   # unit tests, then the game twice headless and in a window
engine/ps1/tests/run.sh                                        # the PlayStation layer, no disc
installer/test.sh
/usr/bin/python3 -IB -m unittest discover -s tests -p 'test_*.py'
```

The window tests take 85 to 110 s each (`games/<id>/tests/gate.cmake`). `build/cpu_diff` compares every translated function with the interpreter; it takes hours.

## Diagnostics

| Variable | What it does |
|---|---|
| `NFSC_NO_UI=1` | the installer without a window |
| `NFSC_IMPORT_ISO`, `NFSC_INSTALL_DIR`, `NFSC_DATA_DIR` | its disc image, app folder, data folder |
| `NFSC_ACTION` | `install`, `rebuild` or `remove` |
| `NFSC_GAME` | which game the installer acts on |
| `NFSC_DELETE_SAVES=1` | `remove` also deletes saves and settings |
| `NFSC_STOP_AFTER=<step>` | stop after an install step |
| `NFSC_OVERLAY_SCRIPT="<seconds>:<action>,..."` | drive the settings menu |
| `NFSC_OVERLAY_SHOT=<prefix>` | save pictures of it |
| `NFSC_BUILD_JOBS=<n>` | jobs of the compile step |
| `NFSC_EXE`, `NFSC_DISC` | the game's program and disc image |
| `NFSC_LOG_STDERR=1` | log to the terminal, not to `game.log` |
| `NFSC_EXIT_AFTER=<s>` | quit after that many seconds |
| `NFSC_PAD_SCRIPT`, `NFSC_AXIS_SCRIPT`, `NFSC_VPAD_SCRIPT` | scripted buttons, sticks, virtual controller |
| `NFSC_TEST_SET="<frame>:key=value;..."` | change settings during a run |
| `NFSC_SHOT_FRAMES`, `NFSC_SHOT_DIR` | save pictures of the window |
| `NFSC_WINDOW_SIZE=<w>x<h>` | window size |
| `NFSC_AUDIO_TAP=<file>`, `NFSC_TRACE_AUDIO=1` | record the sound; log it |
| `NFSC_TRACE_PRESENT`, `NFSC_TRACE_PICTURES`, `NFSC_TRACE_PACE`, `NFSC_TRACE_LOAD` | timing logs |
| `NFSC_NO_DISPLAY_LOCK=1`, `NFSC_OVERLAY_NO_PAUSE=1` | pace by the clock only; the menu does not pause |
| `NFSC_GTE=beetle\|own\|both` | which geometry unit runs |

Every setting also has a variable named after its key, for example `NFSC_RENDERER=software` (`runtime/host/settings.cpp`).
With a throwaway `HOME` the installer refuses `/Applications`: set `NFSC_INSTALL_DIR` too.

## Make the installer

```sh
tools/build_deps.sh    # SDL3 into build/deps
tools/make_dmg.sh      # into build/dmg/; checks that no game code is inside
NFSC_DEV_DMG=1 tools/make_dmg.sh   # for tests on this Mac: uncommitted sources allowed
```

## Release

1. Change `VERSION`, `installer/installer.json` and `CHANGELOG.md`.
2. `python3 tools/kit_check.py .` and `tools/publish_check.sh`.
3. In the porting kit: `/usr/bin/python3 -IB tools/docs_check.py --release <this repo>`.
4. Make the installer, install from it with a throwaway `HOME` and `NFSC_INSTALL_DIR`, play.
5. Push, tag and release only after explicit approval.

The full list: the porting kit's [release-and-installer.md](https://github.com/sanyokkua/porting-kit/blob/main/docs/release-and-installer.md).
