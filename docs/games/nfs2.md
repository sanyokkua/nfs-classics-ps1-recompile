# Game notes: Need for Speed II (PlayStation)

Facts about this game for developers and AI agents. How each was found: [the log](../PORTING-nfs2.md).

Status in 0.2.0: installs, runs and was played in races.

## The game

| | |
|---|---|
| Developer, publisher | EA Seattle; Electronic Arts |
| Year | 1997 |
| Engine | EA Seattle NFS II (porting kit: `docs/engines/`) |
| Original picture and speed | about 64 game steps a second; 35 to 40 pictures a second in a race |
| Files on the disc | program and front end `FRONT.BIN`; 7 tracks (`.TRK`, `.TRM`), 13 movies in `MOVIES/`, no CD audio |

## Supported discs

| Version | Works | Program | SHA-1 of the program |
|---|---|---|---|
| USA (SLUS-00276) | yes | `SLUS_002.76` | `858fcbe5f4759bdab465020938267517e30a5c3a` |

Code files the game loads, also checked:

| File | SHA-1 |
|---|---|
| `FRONT.BIN` | `56b749b516b714e242122f327f0b61865c749e76` |

How the installer recognises the disc: by the SHA-1 of the program the disc starts, then of each listed code file (`mac/ps1_disc.py`). Size and track count are not checked beyond the image being complete.

## What is special in this game

- The front end is a second code file, `FRONT.BIN`, loaded into a zero region of the program at `0x80010008`.
- Music is streamed from data files, not from CD audio tracks.
- The game projects some polygons on the processor, not the geometry unit. Widescreen scales the camera matrix, which both use.
- Saves: the memory card entry `BASLUS-00276`.
- Its own settings in the code: Widescreen, Frame Rate, Fast Loading (off by default), Skip Logo Movies.

## Traps

| What happens | Why | What to do |
|---|---|---|
| Wedges of clear color and missing scenery at the sides in 16:9 | only the matrices given to the geometry unit were scaled: the track choice, the culling and the processor projector still used a 4:3 view | scale the X row of the camera matrix for the race picture and put it back |
| The mirror is stretched in widescreen | it projects with a matrix that was not found | not solved |

## Addresses and hooks

Valid only for the program above. How we know: read in the code, seen in a run, or concluded.

| What | Address | How we know |
|---|---|---|
| Race loop | `0x80077c18` | read in the code |
| Simulation step | `0x80077848` | read in the code |
| Race render | `0x80073574` | seen in a run |
| Camera matrix | `0x800bc324` | seen in a run |
| Processor projector | `0x800a87a8` | read in the code |

## Fixes

| Problem | Cause | Fix | Log |
|---|---|---|---|
| Buildings and scenery missing at the sides in 16:9 | the game culls with the camera matrix | scale the camera matrix for the race picture | [log](../PORTING-nfs2.md) |
| About four jerks a second at 60 fps | one picture per step showed two steps at times | one picture per field, placed by time | [log](../PORTING-nfs2.md) |
