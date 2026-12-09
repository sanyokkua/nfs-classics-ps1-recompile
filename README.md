# Need for Speed Classics PS1 for Mac

Electronic Arts' five PlayStation *Need for Speed* games, running natively on Apple Silicon Macs. One repository, one
installer; the disc you choose says which game is built.

## What it is

The game's own program, translated into C/C++ and compiled for your Mac. It is not an emulator: there is no virtual
PlayStation, the game runs as a normal Mac app, with the disc's own levels, voices, music and movies. A runtime stands in
for the console (its kernel, graphics chip, audio, controllers), with a settings menu over the game: widescreen (16:9
and 16:10), up to 8x the PlayStation's resolution, texture filtering, anti-aliasing, picture effects, 60 and 120 fps
(experimental), and button remapping.

Built on:
- [Beetle PSX](https://github.com/libretro/beetle-psx-libretro) (Mednafen PSX by the Mednafen Team, libretro fork): the
  PlayStation's graphics chip, sound chip, CD drive, video decoder, geometry engine, timers, pads and memory cards;
- [SwanStation](https://github.com/libretro/swanstation) (libretro fork of Connor McLaughlin's DuckStation from before its licence change): the hardware renderer
  (Vulkan) with precise vertices, texture filtering and anti-aliasing;
- [PCSX-ReARMed](https://github.com/notaz/pcsx_rearmed)'s high-level BIOS (`psxbios.c`): no Sony BIOS needed;
- psxrecomp, this repository's own recompiler (written here; not related to the PolyForm-licensed project of the same name) for the PlayStation's MIPS R3000A;
- [SDL3](https://github.com/libsdl-org/SDL), [MoltenVK](https://github.com/KhronosGroup/MoltenVK),
  [Dear ImGui](https://github.com/ocornut/imgui), and the installer model of
  [NFSU2Deadware](https://github.com/LeoDeadware/NFSU2Deadware).

The games are made by the [porting kit](https://github.com/sanyokkua/porting-kit). The same games for the PC are in
[nfs-classics-pc-recompile](https://github.com/sanyokkua/nfs-classics-pc-recompile).

## Status

Version 0.1.0 (2026-12-09), the first public release. Played by the repository owner on an M1 Pro.

| Game | App name | USA disc | Status |
|---|---|---|---|
| Road & Track Presents: The Need for Speed (1995) | Need for Speed (PS1) | SLUS-00204 | playable at Original |
| Need for Speed II (1997) | Need for Speed II (PS1) | SLUS-00276 | playable at Original |
| Need for Speed III: Hot Pursuit (1998) | Need for Speed III (PS1) | SLUS-00620 | playable at Original |
| Need for Speed: High Stakes (1999) | Need for Speed High Stakes (PS1) | SLUS-00826 | playable at Original |
| Need for Speed: Porsche Unleashed (2000) | Need for Speed Porsche Unleashed (PS1) | SLUS-01104 | playable at Original; small visual problems |

- **Original** (the console's own frame rate) is the tested mode and the default.
- **60 and 120 fps are experimental in every game:** pacing can be uneven. The menu labels say "(experimental)".
- **Porsche Unleashed** has small visual problems, otherwise it is fine. At 120 fps it often drops to about 80 pictures
  a second.
- Not checked: split screen, link-cable 2P, every track and car, tournaments to the end, replays at 60 fps.
- It is an experiment, worked on when time allows; it is **not actively supported**.
- Apple Silicon and **macOS 15 or newer** only, and only the **USA PlayStation** discs (SLUS-00204, the original and
  the Greatest Hits pressing are the same; SLUS-00276; SLUS-00620; SLUS-00826; SLUS-01104).

How it was made, step by step: [docs/PORTING-nfs1.md](docs/PORTING-nfs1.md), [docs/PORTING-nfs2.md](docs/PORTING-nfs2.md), [docs/PORTING-nfs3.md](docs/PORTING-nfs3.md), [docs/PORTING-nfs4.md](docs/PORTING-nfs4.md), [docs/PORTING-nfs5.md](docs/PORTING-nfs5.md). Changes per version: [CHANGELOG.md](CHANGELOG.md).

## Install and play

You need:
- an **Apple Silicon Mac** (M1 or newer) with **macOS 15 or newer**;
- **Apple's Command Line Tools** (the installer offers to install them);
- free disk space: about 1 GB (the disc image, 640 MB, is copied; the translated code and its build are removed after the
  install);
- your own disc image of the **USA release** of *Road & Track Presents: The Need for Speed*, *Need for Speed II* or
  *Need for Speed III: Hot Pursuit*, *Need for Speed: High Stakes* or *Need for Speed: Porsche Unleashed*: the
  `.cue` file with its `.bin` track (or a single-track `.bin`; Porsche Unleashed: the `.cue` of all 15 tracks, its
  music is on the CD audio tracks). Nothing of the game is included: the installer builds it on your Mac from your
  disc.

1. Download `nfs-classics-ps1-recompile-<version>.dmg` from [Releases](https://github.com/sanyokkua/nfs-classics-ps1-recompile/releases), open it and drag
   **Need for Speed Classics PS1 Installer** to Applications.
2. **Open it.** The installer isn't notarized by Apple, so the first time macOS refuses. Close that message (don't move it
   to the Trash), go to **System Settings > Privacy & Security**, scroll to the message about it, click **Open Anyway** and
   confirm.
3. **Apple's Command Line Tools.** The game is compiled with them. If they aren't installed, macOS offers to install them:
   click Install, and the installer goes on by itself when they are there.
4. **Choose your disc image's `.cue` file.** The installer recognises the game by its program's SHA-1, copies the image
   into `~/Library/Application Support/<game>/game` (`<game>` is the app's name, for example `Need for Speed (PS1)`), translates the game's program and compiles it (about
   10 seconds on an M1 Pro). A window shows how far it is.
5. **Need for Speed (PS1)** (or **Need for Speed II (PS1)**, **Need for Speed III (PS1)**, **Need for Speed High Stakes (PS1)**, **Need for Speed Porsche Unleashed (PS1)**) is put in Applications (in `~/Applications` when Applications isn't writable) and opens. Play it
   from there. You can delete your disc image and the installer afterwards; opening the installer again offers Play or
   Rebuild for an installed game (no disc needed), or a new disc.

The app's icon is the game's own title picture, taken from your disc when the app is built.

### Controls

A controller works as the PlayStation pad (A = Cross, B = Circle, X = Square, Y = Triangle). The keyboard:

| Key | PlayStation | | Key | PlayStation |
|---|---|---|---|---|
| Arrow keys | D-pad | | Q / W | L1 / R1 |
| Z | Cross | | 1 / 2 | L2 / R2 |
| X | Circle | | Enter | Start |
| A | Square | | Right Shift | Select |
| S | Triangle | | Tab (hold) | fast forward |

Cmd+F or Alt+Enter switches window and full screen.

### The settings menu

| | Controller | Keyboard and mouse |
|---|---|---|
| Open and close | **Back + Start** together | **F1** (on a MacBook **fn+F1**) or **Cmd+,** |
| Choose a setting | D-pad or left stick up/down | arrows up/down, or the mouse |
| Change it | D-pad or left stick left/right, **A** | arrows left/right, Return, or click the arrows |
| Change page | **LB / RB** | Q / E |
| Close | **B** | Esc |

While the menu is open the game gets no input. Under the list, the chosen setting says what it does and when it applies.
At the bottom: **Reset page**, **Close** and **Quit Game**.

Every row was checked in the game ([docs/settings-audit.md](docs/settings-audit.md)).

Every game has the same pages and rows; the game-specific rows are marked.

| Page | Setting | Choices (default in bold) | What it does |
|---|---|---|---|
| Display | Display | **Window**, Full Screen | |
| Display | Aspect Ratio | **4:3**, Stretch, Integer Scale | |
| Display | VSync | Off, **On** | on a 60 or 120 Hz display, the game keeps step with the screen so each picture stays on screen equally long (the sound speed follows by a fraction of a percent) |
| Display | Show FPS | **Off**, On | the game's own pictures per second |
| Display | Widescreen | **Off (4:3)**, 16:9, 16:10 | races fill a 16:9 or 16:10 screen with a wider view; menus stay 4:3, the HUD keeps its 4:3 shape and place (NFS1 and NFS II: the cockpit dashboard is widened at its outer edges) |
| Display | Frame Rate | **Original**, 60 fps (experimental), 120 fps (experimental) | Original is the tested mode: the console's own pictures per second (NFS1 33, NFS II 35-40, NFS III 51-64, High Stakes 64, Porsche Unleashed 30; on a 60 Hz screen some are never shown). 60 fps draws one picture per screen refresh with the cars and camera placed between the game's steps; 120 fps draws two per refresh on a 120 Hz display with VSync on and the hardware renderer (elsewhere it runs as 60 fps). The race itself runs as at Original. Pacing can be uneven. If the Mac cannot keep up, the game steps down for a while (120 to 60, 60 to Original) |
| Graphics | Renderer | **Hardware**, Software | Hardware draws on the Mac's GPU (sharper, lighter, the rows below); Software is the PlayStation's own drawing, pixel for pixel. Next start |
| Graphics | Internal Resolution | Native (1x), 2x, **4x**, 8x | the 3D scene at a multiple of 320x240 (Software stops at 4x) |
| Graphics | Texture Filtering | **Nearest**, Bilinear, JINC2, xBR | smoother textures; the HUD text softens too (Hardware) |
| Graphics | Anti-Aliasing (MSAA) | **Off**, 2x, 4x | smooth polygon edges (Hardware) |
| Graphics | Post Anti-Aliasing (FXAA) | **Off**, On | smooths edges in the finished picture, with either renderer, at almost no cost |
| Graphics | Precise Vertices | Off, **On** | exact corner positions for the 3D scene: no wobbling textures, steadier polygons (Hardware) |
| Graphics | Dithering | Off, **On** | the PlayStation's colour dither; Off gives smooth gradients |
| Graphics | Scaling Filter | Nearest, **Bilinear**, Sharp Bilinear | how the picture is scaled to the window |
| Effects | Sharpening | **Off**, Low, Medium, High | brings back detail scaling softens (contrast-adaptive) |
| Effects | Bloom | **Off**, Low, Medium, High | a glow around bright parts |
| Effects | Color Style | **Original**, Vivid, Warm, Cool, Cinematic | colour grading of the whole picture |
| Effects | Brightness, Contrast, Saturation, Gamma | -3 to +3, **0** | fine picture adjustments |
| Effects | Vignette | **Off**, Low, Medium, High | darker corners, like a camera lens |
| Effects | Debanding | **Off**, Low, Medium, High | smooths the steps in skies and dark gradients |
| Effects | Lens Flare | **Off**, Low, Medium, High | ghosts and a halo from bright lights, mirrored across the picture |
| Effects | Chromatic Aberration | **Off**, Low, Medium, High | red and blue split a little towards the edges |
| Effects | Film Grain | **Off**, Low, Medium, High | fine moving noise, like film |
| Effects | CRT Effect | **Off**, Scanlines, CRT | |
| Audio | Master Volume | 0% to **100%** | music and effects have their own volumes in each game's options |
| Controls | Controller | **Digital Pad**, NeGcon (analog steering) | NeGcon: the left stick steers by degrees, the right trigger accelerates and the left trigger brakes (every game here supports Namco's NeGcon) |
| Controls | Stick Dead Zone | 0% to 25%, **10%** | how far the left stick moves before the game sees it |
| Controls | Button rows | any PlayStation button | button remapping: any PlayStation button on any pad button. High Stakes also has "Analog Pad (DualShock)" under Controller |
| Game | Fast Loading | NFS1: Off, **On**; NFS II: **Off**, On; High Stakes: **Off**, 2x, 4x; NFS III, Porsche Unleashed: **Off**, 2x, 4x, 8x | the disc read faster while a race loads (for example NFS1 10 s instead of 14 s); only speeds that gave no disc errors |
| Game | Skip Intro Movies | **Off**, On | goes straight to the title screen (saves 30 s to 2 minutes per start); next start |
| Advanced | Memory Cards, Logs | | open the folder in Finder |

### Saving and quitting

The game saves records and settings on its memory card (Options > Memory Card), a file in your player folder
(`saves/memcard0.mcr`, written 2 s after the game's last write and when you quit). Quit with **Quit Game** in the settings
menu, Cmd+Q or by closing the window.

### Your files

| Folder | What |
|---|---|
| `~/Library/Application Support/Need for Speed (PS1)/game/` | your disc image (`disc.cue`, `disc.bin`) and its program (`game.exe`); the other games, in the same layout: `.../Need for Speed II (PS1)/game/`, `.../Need for Speed III (PS1)/game/`, `.../Need for Speed High Stakes (PS1)/game/` (with `NFS4.EXE` as `game.exe`), each with its front end `FRONT.BIN`; `.../Need for Speed Porsche Unleashed (PS1)/game/` with its 15 track files and 17 code files (`*.BIN`) |
| `.../saves/memcard0.mcr` | the memory card (standard 128 KB `.mcr`, readable by PlayStation memory-card tools) |
| `.../player/settings.ini` | the settings menu's choices |
| `.../logs/` | the game's logs |
| `~/Library/Application Support/Need for Speed Classics PS1 Installer/` | the installer's log and work folder |

To remove the game, delete **Need for Speed (PS1)** from Applications and those folders.

Every app's name ends in "(PS1)", so the PC ports of the same games get their own apps and folders. Builds before
2026-12-09 used the name without "(PS1)": on its first start a game copies `saves/` and `player/` from that old folder
when its `game/` holds this PS1 disc, and leaves the old folder as it was (the log says what it copied, or why not).
Delete the old app and folder once you are happy.


### Known issues

- **60 and 120 fps are experimental** in every game: pacing can be uneven. Use Original if it bothers you. If the Mac
  cannot keep up, the game steps down for a while (120 to 60, 60 to Original).
- **Porsche Unleashed:** small visual problems. At 120 fps it often drops to about 80 pictures a second (in a test on
  2026-12-09: four drops to 60 in 33 s). The other games held 108 to 120 at 120 fps in that test (an M1 Pro, 120 Hz
  screen, other work running on the Mac).
- Only the USA discs. NFS1's European and Japanese discs are recognised and refused; other discs of the five games are
  refused as unknown.
- Precise vertices cover the 3D scene; the HUD and menus are 2D and unchanged. A thin seam can show on a guard rail.
- Widescreen widens races only; menus stay 4:3. In NFS II's cockpit view the rear-view mirror is still stretched, and at
  16:9 a second mirror shows at the far left behind the rev counter: the game's own, drawn because the view is
  wider (most likely the left door mirror; not confirmed).
- NFS II at 16:9: on some stretches a thin wedge at the far left or right edge, next to the car, is not drawn (the game
  drops nearby pieces of the track it would not show at 4:3).
- The first time a new kind of scene is drawn with a setting, the graphics driver compiles its shaders: a single
  hitch of 15-40 ms, not repeated on later runs (macOS keeps the compiled shaders).
- The hardware renderer's cost grows with internal resolution, and xBR texture filtering is the most expensive setting.
  When the Mac's graphics chip cannot keep up (on an M1 Pro: NFS II at 4x with xBR and 4x anti-aliasing in crash
  smoke), the game shows fewer pictures for a moment instead of slowing down; 2x, or 4x without xBR, keeps 60.
- High Stakes shows "loading" for about 15 s at the title while the game looks for memory cards. The menu music of
  NFS III pauses on the memory card screen and comes back after it.
- Moving saves from an old-name folder (builds before 2026-12-09, see "Your files") was not tried when the app was
  started from Finder.
- Not checked: split screen (also in 16:9 and at 60 fps), link-cable 2P, every track and car, tournaments to the end,
  replays at 60 fps, the movies.
- In the settings menu, a long help text can run over the Reset page / Close / Quit Game buttons (the help box has a fixed height).

## Screenshots

| Game | Race | Race | Settings menu |
|---|---|---|---|
| NFS1 | ![NFS1 race](docs/screenshots/nfs1-race.webp) | ![NFS1 race, second view](docs/screenshots/nfs1-race-2.webp) | ![NFS1 settings menu](docs/screenshots/nfs1-settings.webp) |
| NFS II | ![NFS II race](docs/screenshots/nfs2-race.webp) | ![NFS II race, second view](docs/screenshots/nfs2-race-2.webp) | ![NFS II settings menu](docs/screenshots/nfs2-settings.webp) |
| NFS III | ![NFS III race](docs/screenshots/nfs3-race.webp) | ![NFS III race, second view](docs/screenshots/nfs3-race-2.webp) | ![NFS III settings menu](docs/screenshots/nfs3-settings.webp) |
| High Stakes | ![High Stakes race](docs/screenshots/nfs4-race.webp) | ![High Stakes race, second view](docs/screenshots/nfs4-race-2.webp) | ![High Stakes settings menu](docs/screenshots/nfs4-settings.webp) |
| Porsche Unleashed | ![Porsche Unleashed race](docs/screenshots/nfs5-race.webp) | ![Porsche Unleashed race, second view](docs/screenshots/nfs5-race-2.webp) | ![Porsche Unleashed settings menu](docs/screenshots/nfs5-settings.webp) |

## How it works

The PlayStation runs one MIPS R3000A program from the disc. A Mac cannot run MIPS code, so the installer translates the
game's program into C once (psxrecomp: one C function per game function; NFS1 has 1,837) and compiles it with clang. The
console around the program is replaced by a runtime: Beetle PSX's hardware (graphics chip timing and memory, sound, CD
drive reading your disc image, pads, memory card), SwanStation's Vulkan renderer drawing the same graphics commands at
up to 8x (or Beetle's software renderer at up to 4x), a high-level BIOS, and a Mac host (SDL3 window, sound and controllers;
the picture through Vulkan on MoltenVK with the post effects and the settings menu). A few hooks per game (`games/<game>/hooks.c`, NFS1 shown here)
add what the original lacks: 60 fps by interpolation, 16:9, fast loading and the exact positions of the game's own
projected vertices for the precise-vertex renderer. Details:
[docs/PORTING-nfs1.md](docs/PORTING-nfs1.md).

## Architecture

### From your disc to the app (once, when you install)

```mermaid
flowchart LR
    ISO["your disc image<br/>(.cue + .bin)"] -->|"which game: the program's SHA-1"| GAME["the disc image<br/>Application Support"]
    GAME -->|"the game's program"| RC["psxrecomp<br/>(Python, in the kit)"]
    RC --> SRC["the game's code as C"]
    SRC --> CLANG["clang<br/>(Command Line Tools)"]
    KIT["installer kit: the runtime as static libraries,<br/>SDL3, MoltenVK"] --> CLANG
    CLANG --> APP["Need for Speed (PS1).app"]
```

### The repository

| Folder | What |
|---|---|
| `runtime/` | the runtime: CPU support and interpreter, `hw/` (Beetle PSX glue), `bios/` (HLE BIOS), `host/` (the Mac app), `render/swan/` (the hardware renderer glue) |
| `recomp/` | psxrecomp, the recompiler |
| `games/<game>/` | per game: the disc check, the recompiler's config, hooks and settings rows |
| `thirdparty/beetle-psx/` | the vendored Beetle PSX files |
| `thirdparty/swanstation/` | the vendored SwanStation files (its Vulkan GPU renderer) |
| `overlay/` | the settings menu (Dear ImGui; Metal or Vulkan backend), its options table and font |
| `installer/`, `mac/` | the installer app and the scripts it runs on the player's Mac (disc import and check, build, icon, app) |
| `tools/` | the kit and DMG (`kit.py`, `make_dmg.sh`, `build_deps.sh`), the smoke test (`smoke.sh`), the publish check (`publish_check.sh`), and helpers: the disc reader and icon (`psxdisc.py`, `disc_icon.py`), the SwanStation shader compiler (`swan_spirv.py`), the present-trace summary (`present_stats.py`) |
| `tests/` | unit tests and `dmg_no_game_code.sh`: the DMG holds no game code or data |
| `docs/` | how the port was made, where the vendored upstream came from (`upstream-patches/`), the settings audit |

Everything the port is built from is in this repository; nothing is cloned at build time. The repository and the DMG hold no
game files and no translated code.

### Build from source (macOS, Apple Silicon)

```sh
brew install sdl3 molten-vk glslang cmake ninja vulkan-headers
cmake -S . -B build -G Ninja -DNFSC_GAME=nfs1 -DNFSC_EXE=<your disc's SLUS_002.04>
cmake --build build && ./build/nfs1 --disc <your disc.cue>
./build/nfs1-headless <SLUS_002.04> <disc.cue> --frames 3000   # no window: tests
cmake -B build -DNFSC_TEST_DISC=<your disc.cue> && (cd build && ctest)   # the gate (below)
tools/build_deps.sh      # SDL3 for macOS 15 (its source archive in build/deps/src first)
tools/make_dmg.sh        # the installer DMG, checked by tests/dmg_no_game_code.sh
NFSC_DEV_DMG=1 tools/make_dmg.sh   # a DMG for this Mac's own tests (uncommitted sources allowed)
tools/publish_check.sh   # before a push: no game files, nothing large, no secrets
```

**The gate** (`ctest`, about 3 minutes): `bios_test` and `hw_smoke` (unit tests), `determinism` (the headless game runs
a scripted race start twice: the same last frame and cycle count), `smoke_hardware` and `smoke_software` (label
`window`: the game boots in a throwaway HOME, the scripted pad starts a race, the race start is captured and not black,
at most 2 audio underruns, and the game quits with exit code 0). `cpu_diff` (every recompiled function against the
interpreter) is run by hand: it takes hours.

**Diagnostics.** The installer: `NFSC_IMPORT_ISO=<.cue>`, `NFSC_INSTALL_DIR=<folder>`, `NFSC_REBUILD=<game id>`,
`NFSC_NO_UI=1`, `NFSC_BUILD_JOBS=<n>`. The game: `NFSC_LOG_STDERR=1`, `NFSC_TRACE_AUDIO=1`, `NFSC_PAD_SCRIPT`,
`NFSC_EXIT_AFTER=<s>`, `NFSC_RENDERER=hardware|software`, `NFSC_UPSCALE=<1-8>`, `NFSC_PGXP=0|1`, `NFSC_HW_FILTER=<0-3>`,
`NFSC_HW_MSAA=<1|2|4>`. The overlay: `NFSC_OVERLAY_SCRIPT="<seconds>:<action>,..."` and `NFSC_OVERLAY_SHOT=<prefix>`.

## Thanks

To everyone whose work this is built on:

| Project | Author | What it gives this port | License |
|---|---|---|---|
| [NFSU2Deadware](https://github.com/LeoDeadware/NFSU2Deadware) | LeoDeadware | the installer model, kit and icon scripts the series adapts | MIT |
| [Dear ImGui](https://github.com/ocornut/imgui) | Omar Cornut | the settings menu's drawing | MIT |
| [SpeedBreaker](https://github.com/SpeedBreakerProject) | project(u) and contributors | the settings menu's design | GPL-3.0-or-later |
| [Beetle PSX](https://github.com/libretro/beetle-psx-libretro) / Mednafen | the Mednafen Team, libretro contributors | the PlayStation hardware | GPL-2.0-or-later |
| [SwanStation](https://github.com/libretro/swanstation) | Connor McLaughlin (DuckStation), libretro contributors; Vulkan helpers from Dolphin | the hardware renderer | GPL-3.0 (helpers GPL-2.0-or-later) |
| PGXP in [SwanStation](https://github.com/libretro/swanstation) (`pgxp.h`) | iCatButler | precise vertices (the 3D scene without wobble) | GPL-2.0-or-later |
| [ScaleFish](https://github.com/BreadFish64/ScaleFish) (`dimensional_array.h`) | BreadFish64 | a helper in SwanStation's renderer | MIT |
| [libretro-common](https://github.com/libretro/libretro-common) | the RetroArch team | threads and file streams for Beetle PSX | MIT |
| [PCSX-ReARMed](https://github.com/notaz/pcsx_rearmed) `psxbios.c` | Ryan Schultz, the PCSX-df and PCSX teams, notaz and contributors | the high-level BIOS | GPL-2.0-or-later |
| [SDL3](https://github.com/libsdl-org/SDL) | Sam Lantinga and contributors | window, sound, controllers | Zlib |
| [MoltenVK](https://github.com/KhronosGroup/MoltenVK) | the Khronos Group | Vulkan on Metal | Apache-2.0 |
| [psx-spx](https://psx-spx.consoledev.net/) | Martin Korth (no$psx) and contributors | the hardware reference | documentation |

The license texts are in [LICENSES/](LICENSES/) and in the installer (`Contents/Resources/kit/licenses/`); details in
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## License

GPL-3.0-or-later ([COPYING](COPYING), [NOTICE](NOTICE)). The vendored files keep their authorship; where they came from is in
[docs/upstream-patches/](docs/upstream-patches/). The development history was squashed into the 0.1.0 commit; every change to
a vendored file is listed on its page there (marked in the files with `nfs-classics:` comments or `#ifdef NFSC_SWAN`).
**If you reuse this code,
keep the credit to those projects and their links.**

## Legal notice

Unofficial fan project, not affiliated with or endorsed by the game's developers or publishers or by Sony Interactive Entertainment.
Need for Speed is a trademark of Electronic Arts Inc. Road & Track is a trademark of Hearst. PlayStation is a trademark of Sony Interactive Entertainment. This repository and its releases
contain no game code and no game data: you need your own legally obtained copy of the game, and the game is built from it
on your own Mac.
