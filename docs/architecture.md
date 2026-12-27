# Architecture

How the port works. Building it: [Development](development.md). Facts about one game: [its notes](README.md#for-developers-and-ai-agents).

## In short

The game's program was written for the PlayStation's MIPS R3000A processor. The installer translates it once into C
(`psxrecomp`, one C function for each function of the game) and compiles it on the player's Mac. A runtime stands in for
the console: its BIOS, graphics chip, sound chip, CD drive, video decoder, geometry unit, timers, controllers and memory
cards. The BIOS is written in C, so no BIOS file is needed. The picture is drawn with Metal. Hand-written hooks per game add
widescreen, more pictures per second and faster loading.

## From your disc to the app

Once, when the player installs:

```mermaid
flowchart LR
    ISO["disc image<br/>(PlayStation)"] -->|"check by SHA-1, copy"| GAME["disc image and program"]
    GAME -->|"the game's program"| RC["translator (psxrecomp)"]
    RC --> SRC["the program as C"]
    SRC --> CLANG["clang<br/>(Command Line Tools)"]
    KIT["from the installer: runtime libraries,<br/>settings menu, SDL3"] --> CLANG
    CLANG --> APP["the app"]
    GAME -->|"title picture"| APP
```

## While you play

```mermaid
flowchart TB
    INPUT["controller, keyboard"] --> MENU["settings menu<br/>(main thread)"]
    INPUT --> CODE["the game's program and hooks<br/>(game thread)"]
    CODE --> SYS["BIOS, CD drive, memory card, timers"]
    CODE --> GFX["graphics: Metal or software"]
    CODE --> SND["sound chip"]
    GFX --> SCREEN["screen<br/>(presented by the main thread)"]
    MENU --> SCREEN
```

The main thread reads events, draws the settings menu and presents pictures. The game thread runs the translated program and
the console's hardware. While the menu is open, the game thread waits.

## Parts

| Part | Where | What it does |
|---|---|---|
| Translator | `engine/ps1/recomp/psxrecomp.py` | MIPS to C, run by the installer |
| CPU side | `runtime/psx_cpu.c`, `engine/ps1/cpu/` | interrupts, calls, the interpreter for code the translator left |
| System | `runtime/bios/psx_bios.c` | the BIOS, adapted from PCSX-ReARMed |
| Console hardware | `runtime/hw/`, `thirdparty/beetle-psx/` | Beetle PSX's chips: graphics timing and software drawing, sound, CD, video, geometry, timers, controllers |
| Graphics | `engine/ps1/gpu/`, `engine/ps1/host/` | the Metal renderer and the picture effects |
| Host | `runtime/host/` | window, pacing, sound output, controllers, folders, settings rows |
| Games | `games/<id>/` | disc check (`game.json`), translator settings (`recomp.json`), hooks, the game's own settings |
| Settings menu | `overlay/`, `runtime/host/settings.cpp`, `games/<id>/main.c` | |
| Installer | `installer/`, `mac/` | |

`engine/ps1/` also holds new versions of several chips (`hw/`, `cpu/gte.c`) and of the BIOS (`kernel/`). They are not in use: CMake options
`NFSC_OWN_*` are off and `NFSC_GTE` is `beetle` unless set.

The files listed in `kit.lock` are the porting kit's and are the same in every port.

## Different from the console

- The picture can be drawn at up to 8 times the console's resolution, and wider in races.
- 60 and 120 fps place cars and camera between the game's steps; the race itself steps as on the console.
- With VSync on a 60 or 120 Hz screen the game keeps step with the screen, so it runs a fraction of a percent off the console's speed.
- Fast Loading reads the disc faster only while the game loads a file.
- Split screen at widescreen or 60 fps is not tested.
