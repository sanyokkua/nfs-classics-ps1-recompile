# Game notes: Need for Speed III: Hot Pursuit (PlayStation)

Facts about this game for developers and AI agents. How each was found: [the log](../PORTING-nfs3.md).

Status in 0.2.0: installs, runs and was played in races.

## The game

| | |
|---|---|
| Developer, publisher | EA Seattle; Electronic Arts |
| Year | 1998 |
| Engine | EA Seattle NFS II, one generation on (porting kit: `docs/engines/`) |
| Original picture and speed | 64 game steps a second; 51 to 64 pictures per 60 fields |
| Files on the disc | program and front end `FRONT.BIN`; tracks and cars (`.GEO`, `.PSH`), 5 movies in `MOVIES/`, no CD audio |

## Supported discs

| Version | Works | Program | SHA-1 of the program |
|---|---|---|---|
| USA (SLUS-00620) | yes | `SLUS_006.20` | `ef3c954325c7942d72d8e802662c2828e8fcc1ba` |

Code files the game loads, also checked:

| File | SHA-1 |
|---|---|
| `FRONT.BIN` | `c417a32bfb49b4b3acd652a7621c9b47402fb8c4` |

How the installer recognises the disc: by the SHA-1 of the program the disc starts, then of each listed code file (`mac/ps1_disc.py`). Size is not checked beyond the image being complete.

## What is special in this game

- The front end is `FRONT.BIN` at `0x80010008`, as in NFS II.
- A jump table and a `setjmp` return point must be listed in `recomp.json`, or the menus run in the interpreter.
- Saves: the memory card entry `BASLUS-00620`.

## Traps

| What happens | Why | What to do |
|---|---|---|
| Road drawn as a blue checkerboard | the BIOS call `strstr` was missing | keep it in `runtime/bios/psx_bios.c` |
| Uneven motion at 60 fps | the timer tick arrives a little late by varying amounts | smooth the tick times |

## Addresses and hooks

Valid only for the program above. How we know: read in the code, seen in a run, or concluded.

| What | Address | How we know |
|---|---|---|
| Race loop | `0x8009c4e8` | read in the code |
| Simulation step | `0x8009bf24` | read in the code |
| Race render | `0x800992f8` | seen in a run |
| Camera matrix | `0x800f7ab4` | seen in a run |
| Car list | `0x800f95cc` | seen in a run |

## Fixes

| Problem | Cause | Fix | Log |
|---|---|---|---|
| Menus jump into zeros | the front end code file was not loaded | list it as an overlay | [log](../PORTING-nfs3.md) |
| Crash at boot | four BIOS string calls were missing | add them to the BIOS | [log](../PORTING-nfs3.md) |
