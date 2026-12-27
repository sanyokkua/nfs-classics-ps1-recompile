# Need for Speed II (PlayStation): port log

Status: version 0.2.0. Installs and runs. Races were played, and scripted races run at Original, 60 and 120 fps. Tournaments to the end, split screen, the link cable, replays at 60 fps and every track and car are not tested.

This log holds each problem of this game with its cause, its fix and the evidence. What all five games share is in [PORTING-nfs1.md](PORTING-nfs1.md). Addresses and disc: [game notes](games/nfs2.md), [research](RESEARCH-nfs2.md). Settings: [settings audit](settings-audit-nfs2.md).

Words used here: a **step** is one run of the game's simulation. A **field** is one refresh of the console's screen (59.83 a second, 566,121 cycles of the emulated processor). **Headless** means without a window. The **scripted race** is `games/nfs2/tests/race_pad.txt`. `NFSC_*` names are test switches (`games/nfs2/hooks.c`, `runtime/`).

## The program

Disc: PlayStation, USA, SLUS-00276. The program is `SLUS_002.76` (813,056 B), the front end is `FRONT.BIN` (154,688 B). `games/nfs2/game.json` holds the SHA-1 of both, and the installer checks them. The translator finds 1,985 functions and 34 jump tables, with 0 problems.

| Problem | Cause | Fix |
|---|---|---|
| Menus jump into zeros at `0x80010008` | the front end is a second code file (`FRONT.BIN`), loaded over a zero region of the program | `recomp.json` `"overlays"` names file and base. The translator merges it into the image before it looks for functions. Only a region that is all zeros may take one |
| Crash after the first logo: execution at `0x80000000` | BIOS calls that the first game never made: A0 `setjmp`, `strlen`, `printf`; B0 `puts` | added to `runtime/bios/psx_bios.c`, with more string, memory and card calls of the same tables |
| Interpreter stuck at `0x800b5e4c` | a jump table whose base register is an operand of `addu` (`addu t0, t0, v0`, then `lw`): the table finder lost the base | `find_jump_table` follows both operands of `addu` |
| `0x80091838` runs in the interpreter | the return point of `setjmp` in `0x800917d0` is reached only through a saved `ra` | seed in `recomp.json` |

Check of the whole race: the scripted race without a window, 3,600 frames, ends with the same picture (320x240, hash `f4c78eaf34281b83`) and the same cycle count (2,038,587,864) in 0.1.0 and 0.2.0. The sound of the race is equal sample by sample.

## Game timing

The race loop `0x80077c18` runs the fixed simulation step `0x80077848` until the processed tick (`0x800e5d38`) has caught up with the timer tick (`0x800f0180`). Then it draws one picture (`0x80073574`). More than 16 ticks behind, it drops ticks.

- The steps run at about 64 a second (one step every 529,200 cycles).
- The game draws 34 to 40 pictures a second in a race. The emulated processor and graphics chip set that limit. The simulation does not depend on it.

## 60 and 120 fps

Inside the race loop only, the emulated processor runs at 1 cycle per instruction (`psx_cpi4 = 1`, normally 4) and the graphics chip draws 8 times faster (`hw_set_gpu_speed(3)`). So the game has time for more pictures. The steps still run on the timer's ticks.

The hook on `0x80073574` then draws one picture per field, or two at 120 fps. Each picture has its own time on the clock of the steps, two steps behind the newest one:

1. All words that only steps write are set to their value after step i + 1.
2. The cars and the camera are placed between step i and step i + 1.
3. The picture is drawn.
4. Every word that the picture did not write gets its true value back. The simulation never reads a placed value.

### What is placed between two steps

| What | Where |
|---|---|
| Cars | the table of pointers at `0x800f7270`, ended by 0. In the scripted race: 11 records of 0x678 bytes, at `0x8019af0c + k * 0x678` |
| In each car | the drawn position `+0x9c..a4` (16.16) and three matrices `+0xc4`, `+0x118`, `+0x188` (3x3, 16.16, by rows) |
| Camera | position `0x800bc30c..14`, matrix `0x800bc324..44`. The car it follows: pointer at `0x800bc2fc` |
| Not placed | `0x800e4f58..60` (jumps by metres between steps: it made the camera cut in 114 of 3,500 steps), `0x800bc370..9c` (four track points), `0x800bc3a0..b4` (changes in jumps every few steps), counters, flags, pointers |

These were found with the read trace (`-DPSX_READTRACE`, `NFSC_RT=<step>`): the words a step changed that the next picture reads.

Positions are placed linearly. Each matrix element is placed linearly, then each row is scaled to a length between the two steps' lengths. The rows are not made orthogonal: the cars' matrices are not all pure rotations. With forced right angles, the car's area lay between the two step pictures in 61 % of pictures at alpha 0.5; without, in 96 %.

A car that moved more than 4 m or turned more than a quarter in one step is drawn as at step i + 1. If that is the car the camera follows, or the camera itself jumped, nothing is placed in that picture. The same holds when the followed car is not in the table or its matrix rows do not have unit length.

### Problems on the way

| Problem | Cause (measured) | Fix |
|---|---|---|
| About four jerks a second: "back, then sharply forward" | 64 steps against 60 fields. With one picture per step, about four fields a second showed two steps of motion. A first rule placed pictures by a predicted end. A picture that cost less than expected finished a field early: 58 of 1,200 fields had two pictures and 2 had none, and 856 of 1,256 pictures stood at the newest step | a picture that would not finish in this field waits in emulated time for the next one. After: one picture in each of 1,200 fields, 1.018 to 1.089 steps per field, none backwards |
| The picture still jumps sideways and back about every 14 frames | only a list of words was placed. The rest of the camera and car state stayed at the newest step, and four times a second the two parts were one step apart | the whole state is set to one step before the placing. `NFSC_FPS60_NOSTAGE=1` leaves that out, for comparison |
| The view twitches left and right | the game aims its chase and bumper cameras along the track section the car is on. The view turns about 1° at once every 5 to 11 steps, and the camera moves 11 to 12 cm sideways with it. The original does the same, but at 60 fps it shows | for the picture only, the camera's direction follows the game's through two easing stages (0.2 per field each). More than about 10° or 2 m off, the game's camera is taken as it is. `NFSC_CAM_SMOOTH=0` turns it off |
| The player's car swells and shrinks at 120 fps | the hook placed fixed offsets in 8 blocks from `0x8019a218`. Those were not the drawn positions of the cars. The camera moved between steps and the cars did not, so the distance changed by up to about 1 m at 230 km/h from picture to picture | the cars come from the game's own table (above). The camera's position is not eased any more: easing it moved the camera against the car (size changes over 15 % in 1.9 % of pictures at 120 fps, 0.5 % without) |
| At 120 fps the second picture draws the wrong thing | the picture function reads its call's registers, and the first call overwrites them | the registers are kept and put back before the second call |

Lesson: do not list words by hand when the game has a table of its cars. A list that hits other data can look right for a long time.

### Evidence

The size of the player's car in each picture (`NFSC_TRACE_CARBOX=1`), taken from the console's own drawing list, so it does not depend on the renderer. Scripted race, near chase view, headless, fields 2,900 to 14,000 (3.1 minutes of race). "Spikes" are pictures where the size is off both neighbours.

| Mode | Pictures | Area changes over 15 % | Spikes | Car missing |
|---|---|---|---|---|
| Original | 8,828 | 1.7 % | 174 (2.0 %) | 0 |
| 60 fps before the fix | 10,558 | 15.6 % | 489 | 0 |
| 120 fps before the fix | 19,022 | 35.4 % | 6,029 (32 %) | 0 |
| 60 fps | 10,558 | 1.5 % | 194 (1.8 %) | 0 |
| 120 fps | 19,032 | 1.1 % | 300 (1.6 %) | 0 |

- **Fixed places** (`NFSC_FPS60_ALPHA`, camera easing off, 3,300 pictures). Alpha 1 equals Original at the same step: the car's box is within 1 pixel in 99.0 %. Alpha 0 equals the step before: box 97.7 %, area within 3 % in 98.9 %. Alpha 0.5 lies between the two: area 96.3 %, box 95.3 %. Which words cause the rest was not traced.
- **Camera:** between the two step cameras in 4,522 of 4,522 in-between pictures.
- **Order** (`NFSC_TRACE_PICTURES`, `tools/present_stats.py --lag 1`), headless at 60 and 120: 0 pictures back, 0 ahead of both neighbours. With forced late fields (`NFSC_FORCE_LATE=1:4000-4300`) the game goes 120, 60, Original and back to 120: also 0 and 0.
- **The race is unchanged.** Memory before and after steps 200, 400, 700 and 1,000 (`NFSC_STEPDUMP`), Original against 60 and 120: of the 136 to 216 words a step writes, only stack words differ (0, 1, 0, 6). The processed tick is 650, 750, 900 and 1050/1051.
- **A change of Frame Rate in a race** (Original to 60 and to 120 at field 4600): the words a step writes are equal to Original, except those that also differ when the race starts at 60 or 120.
- **Second picture:** a picture costs 170,000 to 229,000 cycles (10th to 90th percentile of 1,709 pictures) of a field's 566,121. Headless with `NFSC_MID_FORCE=1`: 120 pictures per 60 fields in 19 of 23 windows, 111 to 119 in the rest.
- **On the screen** (M1 Pro, 120 Hz, full screen, 3x, 16:9): 60 pictures a second at Original and at 60 fps, about 117 at 120 fps. At Original part of them are repeats. Heavy settings are in the [player guide](player-guide.md#picture-and-speed): 112 to 120 at 6x with Nearest or 4x with xBR; with 6x and xBR it falls to 60.

### When the Mac is late

The runtime's plan (`hw_field_plan`) decides once per field. A field is late when it ends more than 4 ms after its time, or when the renderer had to wait more than 2 ms for the graphics chip. A late field gets one picture less (none at 60, one at 120), so game and sound keep their speed. Late in 8 of 60 fields: one mode down (120, 60, Original), and up again later.

In this game, Original by that rule draws one picture every second field, with the same two steps of lag. A change of the lag in a race would move the picture. `NFSC_NO_GPU_SKIP=1` never leaves a picture out.

### Pacing on the screen

The console's 59.83 fields a second drift against a 60 or 120 Hz screen. Paced by the clock, some pictures show for one or three refreshes at 120 Hz, not two. So with VSync on, the host starts each field on a refresh, and the speed of the sound follows its queue (at most 2 %).

The refreshes are numbered by the host's time divided by the period. The screen's own count (`videoTime / videoRefreshPeriod`) gave 123.5 a second on a 120 Hz ProMotion screen. The game then ran 3 % fast, and 19 sound packets were dropped in 75 s. By host time: 120.0 a second and no drops. `NFSC_NO_DISPLAY_LOCK=1` goes back to the clock.

When more than 5 % of 120 timed pictures reach the screen late, pictures are shown one refresh later from then on.

## Widescreen

The game picks track sections and objects with its camera matrix, before it projects anything. It also projects some polygons on the processor: `0x800a87a8` (screen = centre + x·H/z, H at `0x800d59f4`, called from `0x80062ce8`) handles corners cut at the near plane (z = 600) and the ring of the sky.

| Tried | Result |
|---|---|
| Scale the projected X only | both sides of the picture are empty: the game culls against its 4:3 view |
| Scale the matrices given to the geometry unit (`0x80095e78`, `0x80095ea8`) | wedges of clear color beside the car, the sky turns with the camera, buildings at the sides and a patch in the middle distance are missing |
| Scale the X row of the camera matrix (`0x800bc324..2c`) for the race picture only, and put it back after | every later path sees one wider camera: section choice, culling, both projectors, the sky |

The last one is the fix: 3/4 for 16:9, 5/6 for 16:10. Menus stay 4:3.

**The race is unchanged:** among the 136 to 215 words that steps 200, 400, 700 and 1,000 write, 16:9 and 16:10 differ from 4:3 only in stack words.

**Widescreen switched off during a race changed the camera** (fixed in 0.2.0). The code that puts the row back looked at the setting. The menu could change it between the two moments, and then the scaled row stayed. Now the hook remembers that it scaled the row.

**Open:** in 0.1.0, on some stretches, a thin wedge at the far left or right edge beside the car was not drawn at 16:9: the game drops near pieces of track that it would not show at 4:3. The code for this is the same. It was not looked at again in this version.

### Dashboard, HUD and mirrors

The race picture calls `0x8007337c` four times: 0 the race view, 1 the rear view and the two door mirrors, 2 the car's inside and the HUD, 3 the end. All packets go into one list (tail pointer `0x800dcba8`; part 2 builds its packets from `0x80010008`, the region of the front end). Each part opens with a drawing environment packet (E3h).

| Part | How it is known | At 16:9 and 16:10 |
|---|---|---|
| Race view | first part | wider view |
| Rear view | drawn into picture memory at (0,128), 74x29 | not changed |
| Door mirrors | a black quad and the rear view as a flipped quad each, x -25..49 and 271..345 of 320 | edge fill |
| Dashboard | the 2D part up to its first packet with a palette at x 240 | edge fill: the middle keeps its shape, the outer part reaches the edges |
| HUD | from that packet on | 4:3 shape and place |

`NFSC_TRACE_HUD=1` counts the packets: cockpit view 65 edge fill, 47 to 51 HUD, 4 mirror; chase view 39 to 48 HUD. The chase and bumper views have no mirror and no dashboard. A race view under 200 lines high (split screen) is left as it is; that is not tested. The palette rule was checked with one car, in the cockpit and chase views. A picture: [cockpit at 16:9](screenshots/nfs2/02-gameplay-cockpit.webp).

**The mirrors are stretched** (not solved). The rear view uses a matrix of its own, which was not found: at frame 4000 its fixed packets (the car's own body) are the same with widescreen on and off, while all 597 packets of the race view differ. So its content is made for 4:3. Edge fill stretches it 1.83 times at 16:9 and 1.5 times at 16:10. Drawn narrow (`NFSC_MIRROR_MODE=1`) it keeps its shape but no longer fills its housing. A right mirror needs a wider rear view, with its culling.

**The mirror at the far left** behind the rev counter is the car's left door mirror. The game draws it at 4:3 too, mostly off the screen.

A rule for a renderer: the game draws the rear view and then reads it as a texture in the same picture. What was just drawn must be visible to the next polygons. The renderer starts a new pass when a polygon reads what this pass has drawn (`engine/ps1/gpu/draw_list.h`).

## Precise vertices

**A light line across the near road.** The game draws one picture over several fields and projects the next one meanwhile. The table of exact places forgot a corner at the end of a field. So two rows of road tiles of one picture stood on two points (186.16, 365.26 and 186.87, 365.72 for pixel 186, 365), and the sky showed between them. Now a place holds until the game shows another part of the picture memory (`PreciseTable::next_picture`). At 16:9 and 4x, frames 3800 and 4400: a line before, none after. None in twelve frames from 3600 to 4700.

**Not covered:** the processor projector `0x800a87a8` is not hooked, so its corners have no exact place of their own.

## Loading and movies

**Fast Loading.** `0x800a3168` reads from an open file of the game's own file system (`0x800a0f9c` and below). All files of the start, the menus and the race load go through it: 92 reads up to the race. The music of a race does not. The drive is faster only inside this function.

| Factor | Race load (fields) | Sector runs | Repeated reads | Disc errors | Race state |
|---|---|---|---|---|---|
| 1x | 540 | 173 | 43 | 0 | - |
| 2x | 451 | 173 | 43 | 0 | equal |
| 3x | 421 | 217 | 87 | 0 | equal |
| 4x | 407 | 214 | 84 | 0 | equal |
| 8x | 369 | 295 | 168 | 0 | equal |

From 3x on, the drive gives sectors before the game is ready, and the game reads them again. So only 2x is offered. It saves 89 of 540 fields (1.5 s). Disc errors are counted where the CD library's handler `0x8008dda4` prints "DiskError: " (`0x8008f4a4`). "Equal": the words written by steps 200 and 400 differ only in stack words. One load was measured for each factor. The menu music with Fast Loading on was not checked by ear.

**Skip Logo Movies** presses Start while a movie plays. Start held for 2 or 3 fields is ignored; held for 4 of 8 or 6 of 8 it ends the movie at once. Cross held for 12 fields does not. So the runtime holds Start for 4 fields in every 8, and stops 30 fields after the last movie picture. The title shows at field 950, not at about 8,300: about 2 minutes saved. The press does not reach the menu: it was still on its first item at field 2200.

**Movies:** 13 files in `MOVIES/`. `LOGOVA.XA` plays at the start. The other 12 were not checked.

## Sound and music

There is no CD audio. The front end plays `ZZSHOW.MUS` with `ZZSHOW.MAP`. A race streams its music from the track's `.TRM` file, steered by `ZTRnnROK.MAP` (rock) or `ZTRnnTEC.MAP` (techno). `NFSC_TRACE_CD=1` shows the race reading `ZTR00.TRM` all through, and `ZTR00TEC.MAP` at its start.

## Controllers and memory card

- The game's own controller screen offers digital layouts only. With the NeGcon type the stick steers by degrees. The button I accelerates: with one trigger held, I gives 154 km/h and II gives 0.
- The memory card entry is `BASLUS-00276`. Speedometer set to km/h and saved: a fresh start with that card shows km/h (the default is mph). Starting the game does not write the card. In 0.2.0 a saved setting was kept over a restart, and the card was unchanged after an update from 0.1.0.

## Not verified

- Tournaments to the end, split screen, the link cable, replays at 60 fps, every track and car.
- 60 and 120 fps in the cockpit and bumper views with the size measure above (it was made in the near chase view).
- Pacing on a 60 Hz screen.
- Widescreen with split screen, and the HUD rule with other cars.
- The thin wedge at 16:9, and a mirror with the right shape.
