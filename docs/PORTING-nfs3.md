# Need for Speed III: Hot Pursuit (PlayStation): port log

Status: version 0.2.0. Installs and runs. Races were played, and scripted races run at Original, 60 and 120 fps. Tournaments to the end, split screen, the link cable, replays at 60 fps and every track and car are not tested.

This log holds each problem of this game with its cause, its fix and the evidence. What all five games share is in [PORTING-nfs1.md](PORTING-nfs1.md). The engine is that of [Need for Speed II](PORTING-nfs2.md), one generation on. Addresses and disc: [game notes](games/nfs3.md), [research](RESEARCH-nfs3.md). Settings: [settings audit](settings-audit-nfs3.md).

Words used here: a **step** is one run of the game's simulation. A **field** is one refresh of the console's screen (59.83 a second, 566,121 cycles of the emulated processor). **Headless** means without a window. The **scripted race** is `games/nfs3/tests/race_pad.txt`. `NFSC_*` names are test switches (`games/nfs3/hooks.c`, `runtime/`).

## The program

Disc: PlayStation, USA, SLUS-00620. The program is `SLUS_006.20` (1,144,832 B), the front end is `FRONT.BIN` (224,240 B). `games/nfs3/game.json` holds the SHA-1 of both, and the installer checks them. The translator finds 2,434 functions and 46 jump tables, with 0 problems.

| Problem | Cause | Fix |
|---|---|---|
| Menus jump into zeros at `0x80010008` | the front end is a second code file (`FRONT.BIN`), as in NFS II | `recomp.json` `"overlays"`, base `0x80010008` (2,156 of 2,167 internal calls land on function starts) |
| Crash at the start: unknown BIOS calls | A0 `strchr`/`index` (0x1e/0x1c) and `strrchr`/`rindex` (0x1f/0x1d), which the first two games never made | added to `runtime/bios/psx_bios.c` |
| Menu screens empty, code interpreted | the return point of `setjmp` (A0:13) at `0x800cc6f4` is reached only through a saved `ra` | seed in `recomp.json` |
| Menu dispatch interpreted | a jump table at `0x800f0388` whose base is in `s7`, set far away. The base is `lui 0x8005` + `addiu -0x69a4` = `0x8004965c` (the immediate is signed; read without the sign it gives `0x8005965c`) | `recomp.json` `"jump_tables"`: `{"800f0388": ["8004965c", 17]}` |
| Road drawn as a blue checkerboard | A0:24 `strstr` was missing: the names of the track's textures were not found | added to the BIOS |

67 defaults of tail jumps and 132 other jump targets were not found ahead and not classified. They run in the interpreter if the game reaches them.

Check of the whole race: the scripted race without a window, 5,400 frames, ends with the same picture (320x240, hash `d5a4287f38d88963`) and the same cycle count in 0.1.0 and 0.2.0. The sound of the race is equal sample by sample.

## Game timing

The race loop `0x8009c4e8` runs the simulation step `0x8009bf24` until the processed step `0x801083e0` reaches the target `0x801083dc`. Then it draws one picture with `0x800992f8`.

- The target is 2 x the timer tick `0x80125ff4` (32 Hz, counted by `0x8009cbb8`), plus 1 when more vertical syncs (`0x800f95b8`, counted every second call of `0x8007a9a4`) than steps have passed. That makes 64 steps a second.
- A step whose tick `0x801083bc` is more than 16 behind `0x80125e14` is dropped.
- A picture costs about 640,000 cycles, more than a field (566,121). So Original draws 51 to 64 pictures per 60 fields, unevenly (288 pictures in 300 fields).

| State | Where |
|---|---|
| Cars | pointers at `0x800f95cc`, ended by 0. The default single race has 2, at `0x8011daf8` and `0x8011e504`, 0xa0c apart |
| In each car | position `+0x98..+0xa0` (16.16), matrix `+0xe4..+0x104`, its copy from the step before `+0x1c8..+0x1e8` |
| Camera | position `0x800f7a9c..a4`, matrix `0x800f7ab4..d4` (row 0 is the camera's X), a second position `0x800f5fc4..cc`, view mode `0x800f7a90`, followed car `0x800f7a88` |

Found with the read trace (`-DPSX_READTRACE`, `NFSC_RT=<step>`).

## 60 and 120 fps

Inside the race only, the emulated processor runs 4 times and the graphics chip 8 times faster. The hook on the picture draws exactly one picture per field, or two at 120 fps. When this field has its picture, it waits in emulated time for the next one.

What a picture shows is placed by time alone: the time it reaches the screen, minus a fixed lag, turned into a place between two steps. The cars and the camera are placed there for the picture only, and the true values go back after it.

### Problems and fixes

| Problem | Cause (measured) | Fix |
|---|---|---|
| Uneven motion: 0.97 to 1.18 steps per field, not 1.07 | the interrupt of a tick is taken at the next event poll, so its time is late by a varying amount | the tick times follow a line: predicted from the last tick and the period, corrected by 1/8 of each error (the period by 1/64) |
| A test with a fixed place never placed anything | the loop counts a step only after the step function returns | the hook uses `0x801083e0` + 1 |
| Pictures a few steps ahead of both neighbours | a late field drew the newest step, 3.0 to 3.6 steps ahead of the others; the next picture jumped back | a late field gets one picture less (at 60 none: the last picture stays). The runtime's plan (`hw_field_plan`) steps down from 120 to 60 to Original when the Mac stays late. No picture is drawn behind the last one shown |
| 0.6 steps back and forth at 120 | the lag changed between 3.0 and 3.6 steps from field to field, with the lock to the screen | one lag for each setting: 3.0 at 60, 3.6 at 120. With 3.0 at 120 only 0.10 steps are left |
| Matrices between two steps are not rotations | each word was placed for itself | a car or the camera is placed as one group. Its matrices get right angles again (Gram-Schmidt, with row lengths between the two), when both ends are rotations |
| Something that jumped stood at another time than the rest | it was left at the newest step | moved more than 8 m or turned more than a quarter in one step: shown at the nearer of the two steps. If the camera jumps, changes its view mode or its car, or the followed car jumps, the whole picture is shown at the nearer step |
| Some words stayed at the newest step | per car `+0xbc`, `+0x3e4`, `+0x42c`, `+0x440`, `+0x858`, `+0x85c`, and `0x801083b8`, `0x80123468`: the picture reads them and never writes them | shown at the nearer step |
| At 120 each second picture stalled the game for 20 to 100 fields | the picture function takes an argument (a0 chooses its path), and the first call overwrites it | a0 to a3 and ra are kept and put back before the second call |
| A second picture also in the pause menu | the step stands still there | no second picture while the step has not moved for 4 fields |

The camera setup `0x800729dc` (a0 player, a1 view record `0x800fd73c`, a2 mode) copies the camera's position into the view record. It may move it away from walls (`0x80071874`, state `0x800f7bb4..c8`), finds the camera's piece of track (`0x8006a428`, `0x800f7ae0..`) and builds or copies the matrix (`0x80072548` when `0x800f7b88` is set). It reads nothing else of the step state. So placing cars and camera before the whole picture gives the same result as placing them there. It is hooked for `NFSC_TRACE_VIEW=1` only.

### Evidence

Headless, scripted race, fields 4450 to 6000 (`NFSC_TRACE_PICTURES=1`, `tools/present_stats.py --lag 1`). "Back / ahead": pictures that step back, or lie ahead of both neighbours. `NFSC_FORCE_LATE` makes fields late, `NFSC_FPS60_LOCKLOSS` leaves out the second picture in a share of fields.

| Run | Mode in force | Pictures | Back / ahead |
|---|---|---|---|
| Original | Original | 1,473 new in 1,551 | 0 / 0 |
| 60 | 60 | 1,551 | 0 / 0 |
| 120 (`NFSC_MID_FORCE=1`) | 120 | 3,101 (1,550 second pictures) | 0 / 0 |
| 60, every 10th field late | 60 (6 late in 60: stays) | 1,396, 155 fields repeat | 0 / 0 |
| 60, every 7th late | 60, then Original | 1,471 | 0 / 0 |
| 120, every 7th late, 20 % lock loss | 120, 60, Original | 1,470 | 0 / 0 |
| 120, every 3rd late in fields 4500 to 4700 | 120, 60, Original, back to 60 at 4756 and 120 at 4816 | 2,786 | 0 / 0 |
| 120, every 30th late, 2 % lock loss | 120 | 3,022 | 0 / 0 |
| 120, pause menu (fields 5100 to 5400) | 120, one picture a field | 301, no second ones | 0 / 0 |

Before the rule for late fields, 10 % late fields gave 141 pictures ahead at 60, and 142 at 120 with 20 % lock loss, in 1,400 fields each.

- **Even motion:** 1.061 to 1.072 steps per field at 60, 0.528 to 0.536 per picture at 120 (1st to 99th percentile).
- **The race is unchanged.** Memory before and after steps 100, 300, 600 and 900 (`NFSC_STEPDUMP`): two Original runs are identical. 60, 120 and runs with late fields and changes of mode differ from Original only in the picture's double buffer (`0x8012cxxx`, `0x8012dxxx`), stack words (`0x801ffdxx`) and an interrupt's scratch (`0x8000e2xx`, `0x8010ddxx`, at step 900). Car records are equal at every step.
- **A change of Frame Rate in a race** (Original to 60 and to 120 at field 5800, memory every 50 steps): equal, except words that also differ when the race starts at 60 or 120, and 533 words at step 3150: the double buffer `0x8012f000` to `0x80130fff` and the interrupt's scratch. They are gone at the next check.
- **On the screen** (M1 Pro, 120 Hz, full screen, 3x, 16:9): 60 pictures a second at Original and at 60 fps, 120 at 120 fps. At Original part of them are repeats. Heavy settings are in the [player guide](player-guide.md#picture-and-speed): 120 at 6x with Nearest; with 6x and xBR it falls to 60.

**Two pictures of one step are not always the same.** The picture of step n as the older of two steps was compared with the picture of step n as the newer one, 560 pairs: 203 (36 %) match within about 300 pixels. The camera setup gets the same input in both, but its matrix differs by up to 350 of 65,536. It reads counters of the field (`0x800f95b4`, `0x80125cf8`, `0x80126a10..18`, `0x80126008`, `0x80126114`) and state that the picture itself keeps (`0x801083e4..0x80108794`). This is the game's own behavior. Placing step state cannot change it.

## Widescreen

As in NFS II: for the race picture only, the X row of the camera matrix (`0x800f7ab4..bc`) is scaled by 3/4 (16:9) or 5/6 (16:10) and put back after it. The view is wider, and things at both sides are drawn. The row at `0x800f7ac0` is not the X axis: scaling it makes the picture narrower from top to bottom. A picture: [country road at 16:9](screenshots/nfs3/02-gameplay-country-road.webp).

**The race is unchanged:** at steps 100, 300, 600 and 900, 16:9 and 16:10 differ from 4:3 only in the double buffer, stack words and the interrupt's scratch. Car records are equal.

**HUD.** A race picture goes to the graphics chip as two lists:

| List | First packet | Content |
|---|---|---|
| 3D view | a drawing environment of 9 words | 3,500 to 3,850 packets |
| 2D | a drawing environment of 6 words | about 100 packets, all HUD: the lines of the map (area 45x57 at x 255), the needle and face of the dial (area at x 178), the rest over the whole screen |

This holds in all four views (650 fields with 607 pictures looked at). The game has no cockpit and no mirror. The hook marks each packet of the 2D list, and the renderer draws it at its 4:3 shape and place (`NFSC_TRACE_HUD=1`: 95 to 101 packets a picture). The pause menu is in the same list.

The map and the dial have small drawing areas of their own. Made narrower around the middle of that area, their content stood 30 pixels right of the frame at 16:9 and 20 at 16:10. So the renderer moves a small area (under 90 % of the picture's width) around the middle of the whole picture (`engine/ps1/gpu/wide.cpp`).

## Precise vertices

**Near walls and fences had badly bent textures** (the white fence beside the road, race frame 5380, 4x). There were two causes:

1. The game projects a polygon's corners with its scene matrix. But it cuts near polygons (`0x800b1168`, `0x800b3c18`) in a view enlarged four times, and projects the new corners (`0x800b084c`) with an identity matrix. The place on the screen is the same, the depth is four times as large. The renderer put both into one polygon. Measured by caller over a race picture: 4.0 in these functions, 1.0 everywhere else. Fix: `hw_precise_enlarged` divides the depth inside them.
2. The game works out some of the new corners itself, so they are never projected. A far point on the same pixel gave them its depth (11,619 beside 225). Fix: the renderer leaves the depth out for such a polygon.

The simulation does not see either change: the last picture and the cycles of the race are the same.

## Loading and movies

**Fast Loading.** `0x800da1f4` is the game's file read (a0 file, a1 buffer, a2 bytes) and waits for the drive. The race load `0x8008af6c` calls it 838 times. The drive is faster only inside it (`hw_set_cd_speed`). `NFSC_TRACE_READS=1` lists each read with a checksum of its bytes.

| Factor | Race load (fields, first read to first step) | Fields inside reads | Reads with the same bytes as 1x | Disc errors |
|---|---|---|---|---|
| 1x | 705 | 538 | 854 | 0 |
| 2x | 568 | 401 | 853 + 1 | 0 |
| 4x | 508 | 341 | 854 | 0 |
| 8x | 478 | 309 | 853 + 1 | 0 |

"+ 1" is one small file before the race (124 to 284 bytes, not 156): the menus come at other fields, so the script's presses land on other screens. The 837 reads of the race are the same bytes. No file is read during a race. 2x, 4x and 8x are offered. One load was measured for each factor.

**Skip Logo Movies** presses Start while a movie plays. The title shows at field 1020, not at 6920; the Game Setup menu at 1450, not at 7350. That is 5,900 fields (98 s) earlier, with the same menu and choice. Cross skips less.

## What belongs to the game

| Seen | Why it is no fault of the port |
|---|---|
| Blue and white squares over the road at the start | the start grid. The PC version of Hometown has the same band |
| A dark area with leaves at the top corners near the stone bridge | the underside of the arch with ivy. It is the same at Original |
| The pause menu at Original changes pictures very often (448 times in 60 fields) | the game redraws a panel that does not move. 250 of 250 fields are identical at Original, 60 and 120 |

Two things were not compared with a console: the menu music stops while the Memory Card screen is open and comes back after it, and the Credits screen waits for Right on each card.

## Controllers and memory card

- With the NeGcon type the stick steers by degrees. The button I accelerates, II brakes and reverses: with one trigger held, I gives 75 km/h and II the reverse gear.
- The memory card entry is `BASLUS-00620`. In 0.2.0 a saved setting (skill level) was kept over a restart, and the card was unchanged after an update from 0.1.0.

## Not verified

- Tournaments to the end, split screen, the link cable, replays at 60 fps, every track and car.
- Police scenes (fined, arrested) and police cars at 60 and 120 fps. Only the general rules for jumps cover them.
- Pacing on a 60 Hz screen.
- The sound while loading at 4x and 8x, by ear.
