# Game notes: Need for Speed: Porsche Unleashed (PlayStation)

Facts about this game for developers and AI agents. How each was found: [the log](../PORTING-nfs5.md).

Status in 0.2.0: installs, runs and was played in races.

## The game

| | |
|---|---|
| Developer, publisher | Eden Studios; Electronic Arts |
| Year | 2000 |
| Engine | Eden Studios' own engine (porting kit: `docs/engines/`) |
| Original picture and speed | 30 game steps a second, one picture each |
| Files on the disc | program and 17 code files in `CDEURO/BIN/`; data in `.GRP` packs, movies in `VIDEO/`, 14 CD audio tracks |

## Supported discs

| Version | Works | Program | SHA-1 of the program |
|---|---|---|---|
| USA (SLUS-01104) | yes | `SLUS_011.04` | `5fdbfe88b9ece70c11db970e7bf78b2d1a8f3912` |

Code files the game loads, also checked:

| File | SHA-1 |
|---|---|
| `CDEURO/BIN/GAMEINIT.BIN` | `6d0c91c6e0707e0abae57155f32c5592ada6f719` |
| `CDEURO/BIN/INGAME.BIN` | `7b626d2320556bf562dd24e32b8162c50b4d578d` |
| `CDEURO/BIN/OUTGAME.BIN` | `48219641d8d7a39b4f1af0bf44ae637ab6dfcb1b` |
| `CDEURO/BIN/CHASE.BIN` | `bbcddeaf7f687d6c00eb51897bdc2eae2d7f58c3` |
| `CDEURO/BIN/CR.BIN` | `1218cb01b77fac6697028e095307a1904c40e1b9` |
| `CDEURO/BIN/CTF.BIN` | `8f5c7c4cad032bf03f2b447825ad6267be47ba1d` |
| `CDEURO/BIN/DEMOS.BIN` | `871aa86d03d5af41f5f9e081f004fcafa4aec65a` |
| `CDEURO/BIN/DRACE.BIN` | `52b61baf71250c2449e162266134244d857241bf` |
| `CDEURO/BIN/ETT.BIN` | `5e20d84c7ac1835349bf62f0d9acafa8dc33921a` |
| `CDEURO/BIN/MPEV.BIN` | `1b1b24736f8e7afca858c32744bf13a81126ce8b` |
| `CDEURO/BIN/MQRACE.BIN` | `f8a035d528068db2b325133541a6f6cb93688d8c` |
| `CDEURO/BIN/MTDRIVER.BIN` | `8462d05dae7930b18a03c0255ef8d742a0238a5d` |
| `CDEURO/BIN/PEVT.BIN` | `7b38d11fa66fa3ac91262e0b2c052b2a9867316d` |
| `CDEURO/BIN/RACE.BIN` | `9c093b6ec604c5e7508535a13d5ac3c5d102c62d` |
| `CDEURO/BIN/TDRIVER.BIN` | `674672caba9d9f66d2a8f66ceb2af442dd518946` |
| `CDEURO/BIN/TRY.BIN` | `90393ad2defa7a62381159598634dc19ece2a1f6` |
| `CDEURO/BIN/WE.BIN` | `d9c3afec6d07871bb677687bf0a576abdf8c185a` |

How the installer recognises the disc: by the SHA-1 of the program the disc starts, then of each listed code file (`mac/ps1_disc.py`). The `.cue` file must name all 14 audio tracks.

## What is special in this game

- 17 code files are swapped at run time at three shared addresses, each with its 48-byte header.
- The game rewrites numbers in its own code; the translator reads those from memory.
- The race is loaded on a second thread (BIOS thread calls).
- The race loop does not wait for the display: a hook keeps it at 30 pictures a second.
- CD audio tracks hold the race music.

## Traps

| What happens | Why | What to do |
|---|---|---|
| Wrong textures and models in a race | the code changes its own numbers at run time | the translator finds these stores |
| Race runs 1.4 times too fast | nothing limits the picture rate | wait for two fields after each picture |
| Race load hangs | thread calls of the BIOS were missing | threads in `runtime/bios/psx_bios.c` |

## Addresses and hooks

Valid only for the program above. How we know: read in the code, seen in a run, or concluded.

| What | Address | How we know |
|---|---|---|
| Race loop | `0x80069258` | read in the code |
| Race picture | `0x8004d738` | seen in a run |
| Picture hand-over (`PutDispEnv`) | `0x8005fa8c` | read in the code |
| View matrix scale | `0x80097658`, factor at `0x800b6070` | read in the code |
| File reader (fast loading) | `0x80092ec8` | seen in a run |

## Fixes

| Problem | Cause | Fix | Log |
|---|---|---|---|
| Title froze | a drawing callback ran nested inside another | put the second call off | [log](../PORTING-nfs5.md) |
| Crash at race start in a window | a thread switched inside an interrupt | return with the thread's own registers | [log](../PORTING-nfs5.md) |
| Freeze or crash with 60 and 120 fps | more than positions was changed between steps | place only cars, wheels and camera | [log](../PORTING-nfs5.md) |
