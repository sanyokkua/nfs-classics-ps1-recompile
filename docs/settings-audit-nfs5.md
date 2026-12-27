# Settings audit: Need for Speed: Porsche Unleashed (nfs5)

Version 0.2.0. This file holds the settings that are special in this game, and what was measured here. The settings that are the same in all five games are in
[the first game's audit](settings-audit-nfs1.md): [Picture](settings-audit-nfs1.md#picture), [Effects](settings-audit-nfs1.md#effects),
[Sound](settings-audit-nfs1.md#sound), [Controls](settings-audit-nfs1.md#controls), [Speed](settings-audit-nfs1.md#speed).

"Headless" is a scripted run without a window. Race state is compared at equal steps of the race, never at equal times. Details of each proof:
[PORTING-nfs5.md](PORTING-nfs5.md), section in brackets. Defaults are in **bold**.

## Settings of this game

| Section | Setting | Choices | Key in settings.ini | What it does | Proof |
|---|---|---|---|---|---|
| Graphics | Widescreen | **Off (4:3)**, 16:9, 16:10 | `NFSC_WIDESCREEN` | Races show a wider view. Top bar, dials and map keep their shape. Menus stay 4:3 | 16:9: seen in race pictures of this version. Headless: camera and car nodes equal at steps 100 to 400 at all three choices (6). The picture at 16:10: not measured in this version |
| Graphics | Frame Rate | **Original**, 60 fps, 120 fps | `NFSC_FRAME_RATE` | Original: 30 pictures a second. 60 and 120 place cars and camera between the steps. Experimental. 120 needs a 120 Hz screen, VSync on and Renderer Hardware; elsewhere it is 60 | see [below](#frame-rate) |
| Tweaks | Fast Loading | **Off**, 2x, 4x, 8x | `NFSC_FAST_LOADING` | Reads files from the disc faster, in the menus too. CD music keeps its speed | Headless: race load 824, 665, 580 and 546 fields (13.7 s at Off, 9.7 s at 4x). No repeated read in 52 file reads each; music and engine sound present at 4x and 8x (8) |
| Tweaks | Skip Logo Movies | **Off**, On | `NFSC_SKIP_INTRO` | Presses Start while the movies before the title play. Works from the next start | Headless: title at field 1860; without it the INTRO movie alone runs over 90 s (8) |
| Controls | Controller Type | **Digital Pad**, NeGcon (analog steering) | `NFSC_CONTROLLER` | NeGcon: the stick steers by degrees, the right trigger (I) accelerates, the left one (II) brakes | I: 32 mph 0.75 s after the start; II held through the countdown: gear R, 0 mph (10). Steering by degrees: not measured in this game |

## Frame Rate

| Check | Result |
|---|---|
| New game pictures a second, last 20 s of a race; M1 Pro, full screen, 3x, 16:9 | Original 29.7 to 31.8 (mean 30.0), 60 fps 59 to 62 (mean 60.0), 120 fps 120. Measured before the last corrections to the picture |
| 60 fps with 8x, xBR, MSAA 2x, Bloom and Sharpening High, FXAA; same Mac, full screen, 16:9 | about 60 pictures a second |
| Race against Original, 18.9 minutes, 169 dumps, headless | the four cars equal at every dump, lap records at the same steps, at 60 and 120 fps |
| What differs | picture buffers, voices of the sound chip, positions of the CD and graphics queues |
| Order of pictures, headless | 0 back, 0 ahead of both neighbours |
| Pause, 120 chosen in the pause menu, Restart Race, demo races, headless | work; no crash, no stall |
| Not checked | the player's own finish and the results screen, by script |
| Known issue | motion can be uneven; the cause is not known |

## Shared settings measured in this game

The picture of a race is 320x240 at 1x (Original) and 1280x960 at the default 4x.

| Section | Setting | Key in settings.ini | What was measured here |
|---|---|---|---|
| Graphics | Precise Vertices | `NFSC_PRECISE_VERTICES` | On (the default): thin light strips flicker in the far road and the rear lights of a car ahead bend. Off: both are gone. Seen in the harbour town at 8x. Open: [PORTING-nfs5.md](PORTING-nfs5.md#7-precise-vertices-strips-in-the-far-road-open) |
| Graphics | Resolution Scale | `NFSC_INTERNAL_RESOLUTION` | The value chosen in 0.1.0 is taken over by the update (tested with 2x) |
| Sound | Master Volume | `NFSC_VOLUME` | The value chosen in 0.1.0 is taken over by the update (tested with 30%) |

The update test covered Widescreen too (16:9). What the other shared settings do is not measured in this game in this version.
