# Settings audit: Need for Speed: High Stakes (nfs4)

Version 0.2.0. This file holds the settings that are special in this game, and what was measured here. The settings that are the same in all five games are in
[the first game's audit](settings-audit-nfs1.md): [Picture](settings-audit-nfs1.md#picture), [Effects](settings-audit-nfs1.md#effects),
[Sound](settings-audit-nfs1.md#sound), [Controls](settings-audit-nfs1.md#controls), [Speed](settings-audit-nfs1.md#speed).

"Headless" is a scripted run without a window. Race state is compared at equal steps of the race, never at equal times. Details of each proof:
[PORTING-nfs4.md](PORTING-nfs4.md), section in brackets. Defaults are in **bold**.

## Settings of this game

| Section | Setting | Choices | Key in settings.ini | What it does | Proof |
|---|---|---|---|---|---|
| Graphics | Widescreen | **Off (4:3)**, 16:9, 16:10 | `NFSC_WIDESCREEN` | Races show a wider view. Timer, dials and map keep their shape. Menus stay 4:3 | 16:9: seen in race pictures of this version. Headless: 7 cars equal at step 500 at all three choices (5). The picture at 16:10: not measured in this version |
| Graphics | Frame Rate | **Original**, 60 fps, 120 fps | `NFSC_FRAME_RATE` | Original: up to 64 pictures a second. 60 and 120 place cars and camera between the steps. Experimental. 120 needs a 120 Hz screen, VSync on and Renderer Hardware; elsewhere it is 60 | see [below](#frame-rate) |
| Tweaks | Fast Loading | **Off**, 2x, 4x | `NFSC_FAST_LOADING` | Reads the disc faster while a race loads | Headless: first race step at field 4,879 (Off), 4,672 (2x), 4,566 (4x), so 3.5 s and 5 s sooner. No new disc errors, race state equal at step 500. One load per choice (7) |
| Tweaks | Skip Logo Movies | **Off**, On | `NFSC_SKIP_INTRO` | Presses Start while the movies before the title play. Works from the next start | Headless: title at field 1,340 instead of 7,300; the next menu is the same (7) |
| Controls | Controller Type | **Digital Pad**, NeGcon (analog steering), Analog Pad (DualShock) | `NFSC_CONTROLLER` | Only this game offers Analog Pad: the left stick steers by degrees | Analog Pad: heading 95.9, 122.6, 167.2 and 234.3 degrees with the stick at the centre, 96, 64 and 0. NeGcon: I accelerates to 90 km/h, II brakes and reverses (9) |

## Frame Rate

| Check | Result |
|---|---|
| New game pictures a second, last 20 s of a race; M1 Pro, full screen, 3x, 16:9 | Original 44 to 62 (mean 57), 60 fps 58 to 62 (mean 60.0), 120 fps 117 to 121 (mean 119.8). Measured before the last corrections to the picture |
| Order of pictures, Hot Pursuit with a police stop, headless | 60 and 120 fps: 0 back, 0 ahead of both neighbours, 0 wrong views |
| Race against Original, 8 dumps at steps 1000 to 4500, headless | positions and orientations of the cars equal at 60 and 120 fps |
| Pause at 120 fps, headless | the panel shows only in the pause |
| Mac too slow, forced, headless | steps down from 120 to 60 to Original and comes back; no picture out of order |
| Switch in a race | no crash; no state differs that does not differ in a run with 60 or 120 from the start |
| Known issue | motion can be uneven; the cause is not known |

## Shared settings measured in this game

The picture of a race is 320x240 at 1x (Original) and 1280x960 at the default 4x.

| Section | Setting | Key in settings.ini | What was measured here |
|---|---|---|---|
| Graphics | Precise Vertices | `NFSC_PRECISE_VERTICES` | On: the corners of near walls and fences have one depth scale. The headless race is unchanged. Details: [PORTING-nfs4.md](PORTING-nfs4.md#6-precise-vertices-near-walls-and-fences) |
| Graphics | Resolution Scale | `NFSC_INTERNAL_RESOLUTION` | The value chosen in 0.1.0 is taken over by the update (tested with 2x) |
| Sound | Master Volume | `NFSC_VOLUME` | The value chosen in 0.1.0 is taken over by the update (tested with 30%) |

The update test covered Widescreen too (16:9). What the other shared settings do is not measured in this game in this version.
