# Settings audit: Need for Speed II (nfs2)

Version 0.2.0. One row for each setting that is special in this game: what it does and the proof. All other settings are the same in the five games. Their rows are in the first game's audit: [picture](settings-audit-nfs1.md#picture), [effects](settings-audit-nfs1.md#effects), [sound](settings-audit-nfs1.md#sound), [controls](settings-audit-nfs1.md#controls), [speed](settings-audit-nfs1.md#speed).

Choices in **bold** are the defaults. The key is the name in `player/settings.ini`. Causes and longer evidence: [PORTING-nfs2.md](PORTING-nfs2.md).

How it was measured: the scripted race `games/nfs2/tests/race_pad.txt`. "Headless" means without a window. Two settings are compared at the same step of the simulation (`NFSC_STEPDUMP`), never at the same field.

## Settings of this game

| Section | Setting | Choices | Key | What it does here | Proof | Open |
|---|---|---|---|---|---|---|
| Graphics | Widescreen | **Off (4:3)**, 16:9, 16:10 | `NFSC_WIDESCREEN` | races, at once. The X row of the camera matrix `0x800bc324` is scaled by 3/4 or 5/6 for the picture only. The HUD keeps its 4:3 shape and place, the dashboard reaches the edges | of the 136 to 215 words that steps 200, 400, 700 and 1,000 write, only stack words differ from 4:3. Picture at 16:9: [cockpit](screenshots/nfs2/02-gameplay-cockpit.webp) | the mirrors are stretched (1.83 times at 16:9, 1.5 times at 16:10). HUD rule checked with one car. Split screen not tested. A thin wedge at the edge, seen in 0.1.0, was not looked at again |
| Graphics | Frame Rate | **Original**, 60 fps, 120 fps | `NFSC_FRAME_RATE` | races, at once. Original: the game's own 34 to 40 pictures a second. 60 and 120: cars and camera are placed between two steps; the race itself runs as before. 120 needs a 120 Hz screen, VSync and the hardware renderer, else it is 60 | headless: the car's size changes by more than 15 % in 1.5 % (60) and 1.1 % (120) of pictures, Original 1.7 %; 0 pictures out of order; step-written words at steps 200 to 1,000 equal except stack words. On a 120 Hz screen (M1 Pro, 3x, 16:9): 60 at Original and at 60, about 117 at 120 | experimental: motion can be uneven |
| Graphics | Frame Rate, changed in a race | | `NFSC_FRAME_RATE` | Original to 60 or 120 while driving | step-written words equal, except those that also differ when the race starts at 60 or 120 | the order of pictures on the screen after a change: not measured in this version |
| Tweaks | Fast Loading | **Off**, On | `NFSC_FAST_LOADING` | On reads files twice as fast | a race loads in 451 fields, not 540 (7.5 s, not 9 s); same sector runs, 0 disc errors, race state equal | one load per factor. Menu music with it on: not checked by ear |
| Tweaks | Skip Logo Movies | **Off**, On | `NFSC_SKIP_INTRO` | presses Start while the first movies play. From the next start | title at field 950, not about 8,300; the menu stays on its first item | |

## Shared settings: what was measured in this game

| Setting | Key | Proof in this game | Open |
|---|---|---|---|
| Resolution Scale | `NFSC_INTERNAL_RESOLUTION` | the base picture in a race is 320x240, so 4x is 1280x960 | |
| Precise Vertices | `NFSC_PRECISE_VERTICES` | at 16:9 and 4x: no light line across the near road in twelve frames from 3600 to 4700 | corners from the game's processor projector `0x800a87a8` are not covered |
| Show FPS | `NFSC_FPS_COUNTER` | in a race at Original: 38 pictures a second, the slowest 49 ms | |
| Controller Type: NeGcon | `NFSC_CONTROLLER` | the stick turns the wheel in a race; the menus work with it from the start. The right trigger is the button I, which accelerates here: 154 km/h with I held, 0 with II | the Analog Pad type is not offered in this game |
| Taken over from 0.1.0 | | after an update, resolution, widescreen and volume had the values chosen in 0.1.0 | |

The effect of the other picture, effect and sound settings: not measured in this game in this version.
