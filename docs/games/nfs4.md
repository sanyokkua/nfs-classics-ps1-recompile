# Game notes: Need for Speed: High Stakes (PlayStation)

Facts about this game for developers and AI agents. How each was found: [the log](../PORTING-nfs4.md).

Status in 0.2.0: installs, runs and was played in races.

## The game

| | |
|---|---|
| Developer, publisher | Electronic Arts; Electronic Arts |
| Year | 1999 |
| Engine | EA Seattle NFS II, the generation after NFS III (porting kit: `docs/engines/`) |
| Original picture and speed | 64 game steps a second; up to 64 pictures a second, fewer in busy scenes |
| Files on the disc | a small loader, `NFS4.EXE` and `FRONT.BIN`; data in `.VIV` archives, movies in `MOVIES/`, no CD audio |

## Supported discs

| Version | Works | Program | SHA-1 of the program |
|---|---|---|---|
| USA (SLUS-00826) | yes | `SLUS_008.26` (loader), `NFS4.EXE` | loader `a2af9e9389d49ecffb20021857f295019bcfc73c`; program `a5e2f0c5c4a630dc627509ed541907e9cd97c3a9` |

Code files the game loads, also checked:

| File | SHA-1 |
|---|---|
| `FRONT.BIN` | `db9f8467d12000b49197a37cf6df7df68e0eff52` |

How the installer recognises the disc: by the SHA-1 of the program the disc starts, then of each listed code file (`mac/ps1_disc.py`). The disc is found by the loader's SHA-1; `NFS4.EXE` is checked next.

## What is special in this game

- The disc starts a loader. The program that is translated is `NFS4.EXE`.
- The only game here that also offers the Analog Pad (DualShock) in the code.
- The title shows "loading" for about 15 s while the game looks for memory cards.

## Traps

| What happens | Why | What to do |
|---|---|---|
| Boot hangs in the controller driver | a timer the game never starts stayed at zero | the hook at `0x800e4c38` starts it |
| Widescreen does nothing in the chase view | scaling the camera matrix has no effect | scale the view builder's output |

## Addresses and hooks

Valid only for the program above. How we know: read in the code, seen in a run, or concluded.

| What | Address | How we know |
|---|---|---|
| Race loop | `0x800b7a20` | read in the code |
| Simulation step | `0x800b754c` | read in the code |
| Race render | `0x800b4170` | seen in a run |
| View builder | `0x80085a2c` | read in the code |
| Car list | `0x80110ca0` | seen in a run |

## Fixes

| Problem | Cause | Fix | Log |
|---|---|---|---|
| Menus jump into zeros | the front end code file was not loaded | list it as an overlay | [log](../PORTING-nfs4.md) |
| Hang after loading | seven jump tables were missed | list them in `recomp.json` | [log](../PORTING-nfs4.md) |
| Pause panel over the race at 120 fps | the pause panel call ran twice | draw it once | [log](../PORTING-nfs4.md) |
