# Settings audit: Need for Speed III: Hot Pursuit (nfs3)

Version 0.2.0. One row for each setting that is special in this game: what it does and the proof. All other settings are the same in the five games. Their rows are in the first game's audit: [picture](settings-audit-nfs1.md#picture), [effects](settings-audit-nfs1.md#effects), [sound](settings-audit-nfs1.md#sound), [controls](settings-audit-nfs1.md#controls), [speed](settings-audit-nfs1.md#speed).

Choices in **bold** are the defaults. The key is the name in `player/settings.ini`. Causes and longer evidence: [PORTING-nfs3.md](PORTING-nfs3.md).

How it was measured: the scripted race `games/nfs3/tests/race_pad.txt`. "Headless" means without a window. Two settings are compared at the same step of the simulation (`NFSC_STEPDUMP`), never at the same field.

## Settings of this game

| Section | Setting | Choices | Key | What it does here | Proof | Open |
|---|---|---|---|---|---|---|
| Graphics | Widescreen | **Off (4:3)**, 16:9, 16:10 | `NFSC_WIDESCREEN` | races, at once. The X row of the camera matrix `0x800f7ab4` is scaled by 3/4 or 5/6 for the picture only. The HUD keeps its 4:3 shape and place | car records equal at steps 100, 300, 600 and 900; other differences only in picture buffers, stack and interrupt scratch. Picture at 16:9: [country road](screenshots/nfs3/02-gameplay-country-road.webp) | split screen not tested |
| Graphics | Frame Rate | **Original**, 60 fps, 120 fps | `NFSC_FRAME_RATE` | races, at once. Original: the game's own 51 to 64 pictures per 60 fields, unevenly. 60 and 120: cars and camera are placed between two steps, 3.0 steps behind at 60 and 3.6 at 120; the race itself runs as before. 120 needs a 120 Hz screen, VSync and the hardware renderer, else it is 60 | headless, in 1,551 fields: 1,551 pictures at 60, 3,101 at 120; 0 out of order, also with forced late fields; car records equal at steps 100 to 900. On a 120 Hz screen (M1 Pro, 3x, 16:9): 60 at Original and at 60, 120 at 120 | experimental: motion can be uneven. Police scenes and split screen were not checked at 60 and 120 |
| Graphics | Frame Rate, changed in a race | | `NFSC_FRAME_RATE` | Original to 60 or 120 while driving | step-written words equal, except those that also differ when the race starts at 60 or 120, and picture buffers and interrupt scratch at one step | the order of pictures on the screen after a change: not measured in this version |
| Tweaks | Fast Loading | **Off**, 2x, 4x, 8x | `NFSC_FAST_LOADING` | reads files faster; music keeps its speed | a race load takes 705 fields at Off, 568 at 2x, 508 at 4x, 478 at 8x; the 837 race reads give the same bytes, 0 disc errors | one load per factor |
| Tweaks | Skip Logo Movies | **Off**, On | `NFSC_SKIP_INTRO` | presses Start while the first movies play. From the next start | title at field 1020, not 6920; menu at 1450, not 7350; the same menu and choice | |

## Shared settings: what was measured in this game

| Setting | Key | Proof in this game | Open |
|---|---|---|---|
| Resolution Scale | `NFSC_INTERNAL_RESOLUTION` | the base picture in a race is 320x240, so 4x is 1280x960 | |
| Precise Vertices | `NFSC_PRECISE_VERTICES` | near fences and walls keep straight textures (race frame 5380, 4x); last picture and cycles of the race unchanged | |
| Show FPS | `NFSC_FPS_COUNTER` | in a race at Original: 60 pictures a second, the slowest 20 ms | |
| Controller Type: NeGcon | `NFSC_CONTROLLER` | the stick turns the wheel in a race; the menus work with it from the start. The right trigger is the button I, which accelerates here: 75 km/h with I held, reverse gear with II | the Analog Pad type is not offered in this game |
| Taken over from 0.1.0 | | after an update, resolution, widescreen and volume had the values chosen in 0.1.0 | |

The effect of the other picture, effect and sound settings: not measured in this game in this version.
