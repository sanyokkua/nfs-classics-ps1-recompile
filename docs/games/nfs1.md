# Game notes: Road & Track Presents: The Need for Speed (PlayStation)

Facts about this game for developers and AI agents. How each was found: [the log](../PORTING-nfs1.md).

Status in 0.2.0: installs, runs and was played in races, also at 60 and 120 fps.

## The game

| | |
|---|---|
| Developer, publisher | Pioneer Productions with EA Canada; Electronic Arts |
| Year | 1996 (US PlayStation release, see [research](../RESEARCH-nfs1.md)) |
| Engine | EA ORIGAMI (porting kit: `docs/engines/`) |
| Original picture and speed | race 320×240, menus 512×240; 33.3 game steps a second on a 60 Hz field |
| Files on the disc | one program, no code files loaded later; textures `.PSH`, tracks `.TRI`, sound `.VH`/`.VB`, music `.CNK`, movies in `MOVIES/` |

## Supported discs

| Version | Works | Program | SHA-1 of the program |
|---|---|---|---|
| USA (SLUS-00204, Original and Greatest Hits, Redump 14125) | yes | `SLUS_002.04` | `d8603521392560b763e03c2d1f77c276d14e3640` |

How the installer recognises the disc: by the SHA-1 of the program the disc starts, then of each listed code file (`mac/ps1_disc.py`). European and Japanese program names are recognised and refused.

## What is special in this game

- The race is a fixed step on a timer: 33.3 steps a second, one picture each. The pictures do not depend on processor speed.
- The picture render changes a value that the race reads. Extra pictures at 60 and 120 fps save and restore it.
- The NeGcon accelerates with button II, so the right trigger is mapped to it.
- The car starts in neutral and needs one shift up (R1), also with an automatic gearbox.
- Saves: the memory card entry `BASLUS-00204`.
- Its own settings: Widescreen, Frame Rate, Fast Loading (on by default), Skip Logo Movies.

## Traps

| What happens | Why | What to do |
|---|---|---|
| The player's car leaves the line it takes at Original | extra renders advance `GP+0x858` | each extra render gets the value of the first |
| At 60 or 120 fps a wall or the road is stretched over the view for one picture | `GP+0x15A0` was put back after an extra render: it numbers the road pieces the render splits, and a piece met corners with the same number from the picture before | never put it back; only the render reads it |
| At 60 or 120 fps a car beside the camera is missing for one picture | `0x800517d4` counts it as behind the camera while it is less than 2.6 m into the camera's slice | in extra renders it stays in the camera's slice |
| Disc errors with faster loading | at 3x and more a sector of the old read arrives after the next seek | Fast Loading stays at 2x |

## Addresses and hooks

Valid only for the program above. How we know: read in the code, seen in a run, or concluded.

| What | Address | How we know |
|---|---|---|
| Simulation step | `0x80017ff4` | read in the code |
| Race loop | `0x8001819c` | read in the code |
| Race render | `0x80048574` | seen in a run |
| Sim tick | `0x800dc1c4` | seen in a run |
| Random numbers of the race | `0x800db6bc`, `0x800db6c0` | seen in a run |
| Frame counter | `0x800dc448` | seen in a run |
| One-file disc read (fast loading) | `0x800142a8` | seen in a run |
| Projection centre of the mirror view | `0x8001a484` | read in the code |

## Fixes

| Problem | Cause | Fix | Log |
|---|---|---|---|
| Player car blinks at 60 fps | the distance along the track piece was not blended | blend it too | [log](../PORTING-nfs1.md) |
| Saves never reached the disk | the card was written only on a device change count | force the save, flush on quit | [log](../PORTING-nfs1.md) |
| Saved resolution not applied at start | the value was read before the settings were loaded | read it when the game thread starts | [log](../PORTING-nfs1.md) |
| Stretched cockpit mirror in widescreen | the mirror view was narrowed like the road | leave the mirror view 4:3 and keep its frame in place | [log](../PORTING-nfs1.md) |
