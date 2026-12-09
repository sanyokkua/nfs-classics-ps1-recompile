# Need for Speed II (PlayStation): port log

NFS II (PS1, SLUS-00276) as a native Mac app, on the same recompiler, runtime and installer as NFS1
(`PORTING-nfs1.md`). Only what is new or different for this game is here. Every number is measured.
Status: playable from boot to race; release with both games built, not published.

## Sources

The same pins as NFS1 (`PORTING-nfs1.md`, "Sources"). Disc: PlayStation, USA, SLUS-00276; `SLUS_002.76` 813,056 B and
the overlay `FRONT.BIN` 154,688 B, both checked by SHA-1 in `games/nfs2/disc.json`. Research: `RESEARCH-nfs2.md`.

## 1. Bring-up (2026-12-05)

| Blocker | Cause | Fix |
|---|---|---|
| Menus jump into zeros at `0x80010008` | the front end is an overlay (`FRONT.BIN`) loaded over a zero region of the executable | the recompiler merges overlays (`recomp.json` `"overlays"`: file and base) into the image before it finds functions; only an all-zero region may take one |
| Crash after the first logo: execution at `0x80000000` | BIOS calls NFS1 never made: A0 `setjmp`, `strlen`, `printf`; B0 `puts` | added to the HLE BIOS with PCSX-ReARMed semantics (A0 atoi, setjmp, strcat, strcmp, strncmp, strcpy, strncpy, strlen, toupper, bzero, memcpy, memset, memchr, rand, printf; B0 putchar, puts, rename, delete, undelete, GetC0Table, GetB0Table) |
| Interpreter stuck at `0x800b5e4c` | a jump table whose base register is an `addu` operand (`addu t0, t0, v0` then `lw`): the table finder lost the base | `find_jump_table` follows both `addu` operands |
| `0x80091838` interpreted | the return point of `setjmp` in `0x800917d0` is reached only through a saved `ra` | seed in `recomp.json` |

Result: 1,984 functions, 34 jump tables, 0 problems (NFS1 unchanged: 1,837 functions, 34 tables). Boots through the
logos, the intro movie (MDEC), title, menus, loading and a race; sound throughout (non-zero RMS in every second of a
headless run).

## 2. Game timing (measured 2026-12-05)

The race loop `0x80077c18` runs the fixed simulation step `0x80077848` until the processed tick (`0x800e5d38`) has
caught up with the timer tick (`0x800f0180`, about 64 per second), then draws one picture (`0x80073574`). More than
16 ticks behind, it drops ticks. Pictures: 34-40 per second in a race, bound by both the emulated CPU and the GPU
(the simulation does not depend on the picture rate).

## 3. 60 fps (2026-12-05)

Because the simulation runs on timer ticks, a faster console draws more pictures without changing the race: inside the
race loop only, the emulated CPU runs at 1 cycle per instruction (`psx_cpi4 = 1`, normally 4) and the GPU draws 8x
faster (`hw_set_gpu_speed(3)`). The game then draws one picture per simulation step (64 per second; each field shows the
newest). Proof that the race is unchanged: RAM before and after simulation steps 400, 700 and 1,000 (`NFSC_STEPDUMP`),
Original vs 60 fps: among the words a step writes, only stack words (`0x801ffxxx`) differ. Two Original runs are
identical.

Blended pictures (play-test round 1, section 10): the simulation runs at 63.8 steps per second (two steps per timer
tick of `0x800f0180`), the display at 59.94 fields. One picture per step left about four fields a second showing two
steps of motion. The render hook `0x80073574` now draws one picture per field (later calls in the same field return at
once) and writes into RAM, for that picture only, the car and camera state blended between two recorded steps; the true
values go back after it. (The word list below was replaced on 2026-12-09, section 17: it did not hit the car records.) The sim position advances by the measured steps per field each field and is pulled by 1/32
towards half a step behind the newest step. Blended words, found with the read-trace (`-DPSX_READTRACE`,
`NFSC_RT=<step>`: the RAM words a step changed that the next picture reads): per car (8 blocks of `0x678` from
`0x8019a218`) the position `+0x10..+0x18` (16.16), the matrix `+0x38..+0x58`, its previous-step copy `+0xfc..+0x11c`,
`+0x74`, `+0x98..+0xa0`, `+0x218`, `+0x220`, `+0x22c`, `+0x260`; the camera position `0x800bc30c..14`, matrix
`0x800bc324..44`, and the triples `0x800bc370..78`, `0x800e5aec..b00`. A car or the camera that moved more than 4 m or
turned more than a quarter in one step is not blended. Not blended: counters, flags, pointers, and `0x800bc3a0..b4` (six
words that change in jumps every few steps; blending them made the camera jump). Tests: `NFSC_TRACE_FPS60=1`,
`NFSC_FPS60_ALPHA=<0..1>`.

Picture placement (play-test rounds 2 and 3, sections 11 and 12): exactly one picture per field, finished in that
field. A picture that would not finish in the current field (cycles into the field + 1.1 x the average picture cost
past 566,121) waits in emulated time for the next field to start (cycles advanced, events polled, as NFS1's render
waits), then draws. The sim position advances by the fields between pictures as placed. Tests: `NFSC_FPS60_NOWAIT=1`
(0.0.4's placement), `NFSC_FIELD_DUMP=<file>` (host: every field's software-renderer picture as 160x120 grey).

## 4. Widescreen (2026-12-05, reworked in round 2)

Beetle's GTE widescreen hack (screen X times 3/4 after projection) left both sides of the picture empty: the game
culls and clips in camera space against its 4:3 view, so nothing past the old edge was drawn. The first fix scaled the
first row of every matrix the game handed the GTE (SetRotMatrix `0x80095e78`, SetTransMatrix `0x80095ea8`) and the CPU
projector's input (section 8). It missed the game's own culling: the track sections and objects the game picks before any
GTE work are chosen with the camera matrix, so buildings at the sides and a patch in the middle distance were missing
(round 2, section 11). Now the render hook `0x80073574` scales the X row of the camera matrix itself (`0x800bc324..2c`,
3x3 16.16) by 3/4 for the race picture only and puts it back after; every later path (section choice, object culling,
GTE matrices, the CPU projector, the sky) sees a view 4/3 wider. `hw_set_wide_frames` widens the output. Menus stay 4:3.
The dashboard and HUD were stretched (2D) until the remaster pass (section 16: HUD narrowed, dashboard edge-filled).

## 5. Installer (2026-12-05)

`games/nfs2/disc.json` lists `"overlays": {"FRONT.BIN": <SHA-1>}`; `mac/import_disc.py` extracts each listed overlay
next to `game.exe` after checking its SHA-1 (a different overlay is "edition not supported"), where the recompiler
reads it. The icon is the title picture `ZZTITLE.PSH` entry `back` (16-bit, 512x256; `tools/disc_icon.py` reads type
0x42 now), crop 256 at x 128. `tests/dmg_no_game_code.sh` checks every game's folder and takes code windows from each
code file (exe and overlays).

## 6. Sound, music, movies, memory card (2026-12-05)

- Music: no CD audio. The front end plays `ZZSHOW.MUS` with `ZZSHOW.MAP`; a race streams its music interleaved in the
  track's `.TRM` file, steered by `ZTRnnROK.MAP` / `ZTRnnTEC.MAP` (rock / techno), per the executable's format strings
  `%str%02d.trm`, `%str%02drok.map`. `NFSC_TRACE_CD=1` (new: logs the start of each run of CD sectors) shows the race
  reading `ZTR00.TRM` all through the race, and `ZTR00TEC.MAP` at its start.
- Movies: the intro movie (`MOVIES/LOGOVA.XA`, MDEC) plays at boot. The other 12 movies are not checked.
- Memory card, round trip (headless with `--card`): Options > memory card > save settings shows "saving settings",
  "settings saved"; the card then holds `BASLUS-00276`. Speedometer set to km/h and saved; a fresh boot with that card
  shows "speedometer : kmh" in Options (the default is mph); booting does not write the card.

## 7. Settings rows

All rows proven by same-frame A/B shots: `settings-audit.md`, NFS2 section. Precise vertices cover the GTE's vertices.
The game also has a CPU projector (`0x800a87a8`: x·H/z plus a centre, H at `0x800d59f4`): not hooked for precise vertices.

## 8. Widescreen wedge (fixed 2026-12-05; replaced by the camera fix in round 2, section 4)

At 16:9 a wedge of the clear colour showed at the far left or right edge next to the car (Mediterraneo start: left
cliff and right colonnade; Proving Grounds frames 4000 and 4600). Cause: the CPU projector `0x800a87a8` (screen = centre
+ x·H/z, called from `0x80062ce8`) projects the corners of polygons the game clips at the near plane (z = 600) and the
sky ring; their camera-space X does not come from the GTE, so the matrix hooks did not narrow it, and those polygons
were drawn for a 4:3 view. The near-plane input X was identical with 16:9 on and off. Its hook now narrows the input X
by 3/4 for the call. Same frames after: the cliff and the colonnade reach the edges; no wedge at 4200 and 4600.

## 9. Gate and release (2026-12-05)

- Gate (`ctest`): NFS1 5/5 (smoke on both renderers 86 s each) and NFS2 5/5 (76 s each) after every shared change
  (recompiler overlays and jump tables, BIOS calls, `hw_set_wide_frames`, per-game gate settings).
- DMG 0.0.2 (6.0 MB) with both games: `tests/dmg_no_game_code.sh` PASS with both imported game folders (55 files, 521
  known hashes, 168 code windows from NFS1's exe and NFS2's exe and `FRONT.BIN`).
- Clean install in a throwaway HOME from the DMG's installer (`NFSC_NO_UI=1`): NFS1 8.8 s, NFS2 8.5 s; Rebuild of NFS2
  works with no disc. The installed NFS2 app reaches the race (same picture at frame 4000 as the dev build, 0 audio
  underruns, exit 0); the installed NFS1 app starts and quits cleanly.
- Not published.
- DMG 0.0.3 (6.0 MB, after play-test round 1): `dmg_no_game_code` PASS (55 files, 521 known hashes, 168 code windows).
  Clean install in a throwaway HOME (`NFSC_NO_UI=1`): NFS2 9 s, NFS1 12 s. The installed NFS2 app with the owner's
  settings reaches the race and the pause menu (text intact), 12 audio underruns in 118 s, exit 0; the installed NFS1
  app starts and quits cleanly. Gates after all changes: NFS1 5/5, NFS2 5/5. Not published.
- DMG 0.0.4 (6.0 MB, after play-test round 2; SHA-256 starts 019ca0005c66b01e): `dmg_no_game_code` PASS (55 files, 521 known
  hashes, 168 code windows). The first build's clean install failed to link (the installer's link line lacked
  `-framework CoreVideo`, new with the display link); fixed in `mac/build_game.sh`. Clean install in a throwaway HOME
  (`NFSC_NO_UI=1`): NFS2 10 s, NFS1 11 s. The installed NFS2 app with the owner's settings: 1,183 of 1,479 race pictures
  two refreshes apart (80 %), 0 audio underruns, exit 0; the installed NFS1 app runs and quits cleanly. Not published.

## 10. Owner's play-test, round 1 (2026-12-05)

Settings: hardware renderer 4x, dithering on, precise vertices, xBR, MSAA 4x, 16:9, 60 fps; full screen, stretch,
sharp bilinear, sharpen and bloom high, vivid colour (M1 Pro).

- **Text missing or blinking in pop-ups** (car showcase stats page, hardware renderer only). SwanStation batches
  primitives and drew them only when the batch was full or the VRAM state changed; at a field end the shown buffer could
  lack the last batch (the text). VRAM, textures and CLUT matched the software renderer. Fix: `Field()` flushes the batch
  before `UpdateDisplay()` (DuckStation does the same at vblank). Same frame after: the text shows.
- **Edges at 16:9**: section 8.
- **Not smooth / judder** (63-65 pictures per second on a 60 Hz screen): section 3, blended pictures. One picture per
  field; camera motion per field uneven in 11 of 1,099 fields (race start, a view change) against 186 before.
- **Frame drops in crashes and smoke.** Measured with `NFSC_TRACE_LOAD=1` (host time per field outside the pacing wait),
  scripted Mediterraneo race, 1728x1084 window: owner's settings 22.7 ms per field on average (above 16.7 ms in 16 of 20
  one-second windows, 157-185 audio underruns); xBR off 8.9 ms; MSAA off 14.7 ms; 2x 7.6 ms; post-processing off 21.8 ms.
  A profile showed the game thread waiting 52 % of the time for SwanStation's command buffer fence: the GPU is fill-rate
  bound (cost follows the pixel count), mostly by xBR at 4x. Fixes: (1) the host sets `hw_host_late` when a field ends
  more than 4 ms after its time, the renderer reports a field-end wait for the GPU above 10 ms (`swan_busy`), and the NFS
  II render hook leaves the picture out while either holds (`hw_running_late`), so the emulation and the sound keep time;
  (2) SwanStation's context has 3 command buffers instead of 2, so the GPU may run two fields behind before the emulation
  waits. Owner's settings after: 10.7 ms per field, 1 slow window of 27, 15 underruns (single pictures of 40-60 ms in
  crash smoke), 76 % of the race's fields get a new picture. 2x with the same settings: 2,076 of 2,077, 0 underruns.
  A fence query instead of the wait time was wrong: MoltenVK reports completion late, and at 2x (normal field-end waits
  2-8 ms) one picture in seven was left out.
- **Sky turning with the camera** at 16:9: the sky ring is drawn through the CPU projector (section 8), so it was
  projected for 4:3 while the world was narrowed. After the fix the sky and horizon of a 16:9 frame match the 4:3 frame.
  Not confirmed by the owner yet.

## 11. Owner's play-test, round 2 (2026-12-05)

DMG 0.0.3. Settings: hardware renderer 4x, dithering off, precise vertices, JINC2, MSAA 4x, 16:9, 60 fps; full screen,
integer scale, sharp bilinear, sharpen and bloom high, vivid, VSync on (M1 Pro, 120 Hz ProMotion). Report: geometry
missing at the 16:9 edges and a hole in the middle distance, stutter all the time, a hang when changing settings to
8x + xBR + MSAA in a race.

- **Hang on settings change** (hardware renderer). Lock-order inversion: the overlay applies rows inside the presenter
  while holding `swan_queue_lock`; the game thread's field end held `s_cfg_mutex` while `UpdateSettings` took
  `swan_queue_lock`. Fix: copy the pending config under `s_cfg_mutex`, release it, then apply. Test hook
  `NFSC_TEST_SET="frame:key=value,...;+ms:..."` (rows by settings.ini key, applied from the presenter as the overlay
  does) and `NFSC_TEST_CFG_SLOW_MS`. Before: with a 300 ms apply and changes 100 ms apart the game hung (killed by
  timeout). After: two runs finished, including quick changes to 8x + xBR + MSAA 4x; applies took 59-552 ms.
- **16:9 geometry missing** (side buildings, a patch in the middle distance). The game picks sections and objects with
  its camera matrix before any GTE work; the GTE-matrix and CPU-projector hooks did not reach that. Fix: section 4
  (camera matrix X row). Same frames 16:9 vs 4:3 (Mediterraneo, frames 5200 and 7200): the old 16:9 frame lacked the left
  cliff and side buildings and had a hole the 4:3 frame does not have; now everything in the 4:3 frame is in the 16:9
  one, with wider sides. The sky and horizon match the 4:3 frame. The owner's exact town spots (0:33-0:41 of the
  recording, chase view) were not reproduced: the scripted car crashes earlier.
- **Stutter.** Measured on screen: `VK_GOOGLE_display_timing` (MoltenVK) gives each present's actual time;
  `NFSC_TRACE_PRESENT` logs `vkpresent id N new 0|1` and `shown id N at ms`; counted refreshes between new pictures in
  the race (from field 5300). Three causes:
  1. A picture started late in a field finished in the next, which then had none (four-refresh holds): section 3,
     placement by finishing field. Holds 99 -> 1 in 27 s.
  2. The 59.83 Hz clock pacing drifted against the 120 Hz refreshes: pictures shown for one or three refreshes. Fix:
     the host starts each field on a display refresh (CVDisplayLink), presents only new pictures, each with
     `desiredPresentTime` on its refresh; the sound speed follows its queue (`SDL_SetAudioStreamFrequencyRatio`, ±2 %).
     Refreshes are numbered by host time / period: `videoTime / videoRefreshPeriod` counted 123.5 a second on this
     ProMotion display (shown pictures: 60.3 a second), the locked game ran 3 % fast and the sound queue overflowed
     (19 drops in 75 s); by host time: 120.0 a second, 0 drops.
  3. GPU load at the heaviest settings (pictures left out, round 1).

  | Run (race, 115 s script) | New pictures 2 refreshes apart | Sound drops |
  |---|---|---|
  | 2x, clock pacing (as 0.0.3) | 1238 / 1460 (85 %) | 0 |
  | 2x, display lock | 1601 / 1601 (100 %) | 0 |
  | owner's settings, clock pacing | 905 / 1483 (61 %) | - |
  | owner's settings, display lock | 1222 / 1505 (81 %) | 0 |

  `NFSC_NO_DISPLAY_LOCK=1` goes back to clock pacing.
- **Fps drop in crash smoke** (`NFSC_TRACE_LOAD=1`, same script). Owner's settings: three one-second windows with 34-37
  new pictures (frames 5580-5700 and 5940-6000, the crash), about 60 elsewhere; field work 5-13 ms on average (10.7 ms in
  round 1), peaks 35-57 ms; 0 sound underruns (15 in round 1). The same run at 2x with every other setting equal: no
  window below 55 pictures, 1584 of 1601 new pictures two refreshes apart. The drop is GPU fill rate at 4x with MSAA 4x
  and the full-screen post passes; the game leaves pictures out rather than slowing down (round 1).
- **Models disappearing, sky turning:** the side and middle-distance losses were the culling above; the sky and
  horizon of a 16:9 frame match the 4:3 frame. Not confirmed by the owner yet.
- **NFS1 on the same host changes** (hardware 2x, 60 fps, 16:9, VSync, full screen, 100 s race script): display lock
  1212 of 1301 new pictures two refreshes apart (93 %), clock pacing 1102 of 1282 (86 %), 0 sound drops both. Settings
  changed six times in a race with a 300 ms slowed apply (8x, xBR, MSAA 4x, 4x, 8x + MSAA 2): no hang, exit 0.
- Gates after all changes: NFS1 5/5, NFS2 5/5.
- Not verified: the owner's exact town spots in chase view; a hand play-test on the owner's display; a 60 Hz display
  (the lock is built for k = 1 too but was only measured at 120 Hz); NFS1's remaining 3-refresh holds (its 60 fps mode
  does not place pictures by finishing field).

## 12. Owner's play-test, round 3 (2026-12-05)

DMG 0.0.4 fixed the 16:9 geometry; the race still jerked, "as if it moves back, then sharply forward", at 4x and also
at 1x, 4:3, filters off. NFS1 smooth. The owner's recording showed the FPS counter at 64.0 in the race (one picture per
step, not per field).

- **Cause.** Round 2 placed each picture by a predicted finish field. A picture that cost less than the estimate
  finished a field early: two pictures in one field, none in the next. The sim position advanced by the fields counted
  from where the last picture really finished, so with about 64 pictures in 60 fields it ran ahead of the steps and was
  clamped to the newest step: unblended, every field showing the newest step as is, so about four fields a second
  showed two steps of motion. Trace (`NFSC_TRACE_FPS60`, scripted Mediterraneo race, software renderer 1x, 1,200 race
  fields): 856 of 1,256 pictures held at the newest step; 58 fields with two pictures, 2 with none; sim steps per shown
  field 1.00-2.12 (57 fields outside 0.9-1.25). A larger lag behind the newest step did not help (50 % still held).
- **Fix.** A picture that would not finish in the current field waits for the next field in emulated time and draws
  then; the position advances by placed fields. Same race: 8 of 1,200 pictures unblended (restarts), one picture in each
  of the 1,200 fields, sim steps per field 1.018-1.089, none backwards, alpha 0-1. Race RAM after steps 400, 700 and
  1,000 equal to Original (every word a step writes). 0 audio underruns.
- **Exact output per field** (`NFSC_FIELD_DUMP`, the owner's crop and metric: a reversal is a field closer to the one
  two before than to the one before), fast stretch before the scripted crash (fields 5650-5950): reversals 1 -> 0,
  uneven steps 17.3 % -> 12.3 %. NFS1 on a fast stretch: 0 and 1.0 %; the rest of NFS II's is scene content (the camera
  state per step is smooth: position steps even, orientation changing every step in turns).
- **Screen recordings** of the scripted race (30 s, ~57 fps capture) did not separate before and after: 1.2-1.8 %
  reversals both ways at 1x and the owner's settings, against NFS1's 0.1 % on its own track. The scripted car spends
  much of it against walls (22-31 km/h), and the frame-difference metric flags that contact jitter; it does not see a
  doubled step. Not a measure of this fix.
- On screen with the hardware renderer at 1x: 2,428 of 2,482 new pictures two refreshes apart; one flip per field in
  1,398 of 1,400 race fields. Owner's settings: fields without a picture are the GPU-load skips (round 1).
- Not verified: a recording of a clean high-speed lap (the owner's kind of driving); the owner's own check.
- DMG 0.0.5 (6.0 MB, SHA-256 starts a5eef33dea36440c): `dmg_no_game_code` PASS (55 files, 521 known hashes, 168 code windows).
  Clean install in a throwaway HOME: NFS2 12 s, NFS1 13 s. The installed NFS2 app (hardware 1x, 60 fps, scripted race):
  one picture in each of 1,200 race fields, sim steps per field 1.018-1.089, 7 unblended, 0 audio underruns, exit 0;
  the installed NFS1 app runs and quits cleanly. Gates: NFS1 5/5, NFS2 5/5. Not published.

## 13. Owner's play-test, round 4 (2026-12-05/06)

DMG 0.0.5: "back and forth" still there, also felt left/right; stutters at the owner's settings (hardware 4x, JINC2,
MSAA 4x, 16:9, 60 fps). The owner's recording (frame by frame, horizon line and car centroid): the horizon jumped 4-6
px of 480, alternating up and down, about every 14 frames.

- **Cause 1: mixed-step picture state.** 0.0.5 drew each picture from the newest step with a list of blended words
  (camera, cars). Every other word the steps write (the rest of the camera and car state the projector and culling read)
  stayed at the newest step. The picture position was pulled toward n-0.5 by a rate term, so it carried the beat of 64
  steps against 60 fields: about four times a second the blended words and the rest disagreed by one step. Measured on
  the camera each picture really used (`fps60: view` trace, scripted race, software 1x): yaw-rate jumps over 0.5° in
  7.0 % of moving fields, lateral jerk over 5 % in 5.0 %, a jump every 15-30 fields.
- **Fix 1** (`games/nfs2/hooks.c`): (a) the picture position comes from emulated time: the time the picture is shown
  (end of its field) minus the step clock's anchor, over the measured step period (529,200 cycles), two steps behind
  the newest; the anchor follows the steps' own times. (b) Whole-state staging: the hook learns which RAM words steps
  write and which are also written outside steps (interrupts, the race loop), and before each picture sets every
  step-only word to the newer step of the pair (i + 1; this said "older" until 2026-12-09, the code always took the newer), then blends the listed words; after the picture every word the picture
  did not write gets its true value back. The simulation never sees a staged value: step-written race RAM equal to
  Original (fps60 off) at steps 400 and 1,000. After: yaw-rate jumps 3.2 %, lateral jerk 1.9 %, no regular jumps.
  `NFSC_FPS60_NOSTAGE=1` gives the 0.0.5 path for A/B.
- **Cause 2: the camera follows track sections.** NFS II's chase and bumper cameras turn in steps of about 1° every
  5-11 steps (the heading of the track section), and the camera position moves 11-12 cm sideways at those steps. The
  original 30 fps game does the same; at 60 fps with smooth motion around it, it reads as a left/right twitch.
- **Fix 2** (engine tweak, 60 fps mode only): the picture's camera is smoothed: orientation by a two-stage filter
  (k = 0.2, kept orthonormal), position by an alpha-beta filter (no lag at steady speed). Restarts on a camera cut
  (over 10° or 2 m). Hardware 4x, scripted race: yaw changes 0.1-0.17° per field instead of 1° steps; lateral jerk over
  5 % 4.4 % -> 1.2 %; worst sideways deviation 10.6 -> 3.9 cm. `NFSC_CAM_SMOOTH=0` turns it off for tests.
- **Cause 3: GPU stalls (the stutters).** SwanStation refreshed its VRAM read copy whenever the texture page changed
  and the page overlapped anything drawn since the last refresh. NFS II's HUD draws small pieces inside the frame
  buffer, so this fired about 20 times a field; each refresh ends the render pass and resolves MSAA. At the owner's
  settings: GPU waits over 10 ms in 35 fields (up to 29 ms), 58 pictures left out in an 80 s race. Host work is
  6.6-7.2 ms a field of 16.7; the game was never CPU-bound.
- **Fix 3** (`thirdparty/swanstation/src/core/gpu_hw.cpp`, patch 4 in `upstream-patches/swanstation.md`): refresh
  only when the primitive's own texels (UV bounds + 2) or palette touch drawn VRAM. Same race and settings: 0.56
  refreshes a field, 0 waits over 10 ms (max 7.9 ms), 0 pictures left out, one new picture in every race field
  (1,613 of 1,613).
- **Found on the way: the rear-view mirrors.** NFS II draws the mirror view and then uses it as a texture from the page
  already in use. The old check never refreshed for that, so the hardware renderer showed the mirrors grey (no MSAA) or
  black; Fix 3 refreshes it. With JINC2 the mirrors stayed black: the JINC2 weight was 0/0 = NaN where a pixel centre
  lands exactly on a texel centre (a 1:1 copy). Patched shader template and rebuilt SPIR-V (patch 5,
  `tools/swan_spirv.py`; the unpatched template rebuilds byte-identical). Checked against the software renderer at the
  same frame: mirrors show the road behind at 1x, 4x, MSAA, Bilinear, xBR, JINC2. In 0.0.5 they were broken at every
  hardware setting.
- Picture A/B (hardware 4x JINC2 MSAA, frames 600-3,300): byte-identical before and after Fix 3; from frame 3,600 the
  mirrors differ (fixed), later frames differ by timing (the old build left pictures out).
- Final run, owner's settings, scripted race: speed change over 10 % in 1.5 % of moving fields, yaw-rate jumps over
  0.5° 3.9 % (in clusters of 4 fields after the scripted crash; likely the scripted steering, not checked), lateral jerk over 5 % 1.1 %.
- Not verified: the owner's own play-test; a 60 Hz display; NFS1 with the shared SwanStation patches beyond its gate.
- DMG 0.0.6 (6.0 MB, SHA-256 starts 78593d5d142b05bb): `dmg_no_game_code` PASS (55 files, 521 known hashes, 168 code windows).
  Clean install in a throwaway HOME: NFS2 10 s, NFS1 9 s. The installed NFS2 app at the owner's settings, scripted
  race: one new picture in 1,611 of 1,612 race fields (the one missing is the first race field), 0 audio underruns,
  mirrors drawn, exit 0. Gates: NFS1 5/5, NFS2 5/5. Not published.

## 14. Test pass, 0.0.7 (2026-12-06)

Scripted exploration (no hand play): intro movies, every menu (game setup, location, player car with showcase, opponents,
options incl. controllers, audio, memory card, credits), single race on all 6 tracks, tournament, knockout, practice,
head-to-head, pause menu, race summary and replay, memory card save and load across restarts, the software renderer,
NeGcon menus and races: all work, every run exits 0 with 0 audio underruns.
- At 16:9 a second mirror shows at the far left behind the rev counter in the cockpit view. Explained in section 16:
  it is the car's left door mirror, drawn by the game at 4:3 too (partly off screen); not a fault.
- The game's own controller screen offers digital layouts only; NeGcon twist steers by degrees, I accelerates.
- Performance at the owner's settings (4x, JINC2, MSAA 4x, 16:9, 60 fps) with the settings read at start, three runs of
  the scripted race: two with a new picture on every race field and no GPU wait over 10 ms; one with 42 reused
  pictures and 37 waits of 10-42 ms in groups of three consecutive fields over 9 seconds, then none. The race is
  deterministic and the other runs have no wait at those fields, so the GPU time went elsewhere (another app or the
  GPU's power state); not explained. Changing filter or MSAA during a race recompiles every pipeline: a few waits after
  that (the driver logs "exceeded compiled variants footprint limit").

## 15. Owner's play-test, round 5 (2026-12-06): 60 fps jerk on a 120 Hz screen

Report: NFS1 and NFS III smooth; NFS II jerks, only with 60 fps on. Screen recording of a race on the built-in 120 Hz
(ProMotion) display; player settings: hardware renderer 4x, xBR, MSAA 2x-4x, FXAA, precise vertices, sharpening and bloom
High, Vivid, 16:9.

Measured with the display's own present times (VK_GOOGLE_display_timing, `NFSC_TRACE_PRESENT=1`: "shown id .. at ..
asked .."), throwaway HOME, the player's settings.ini, 1728x1080 window, race by `race_pad.txt`:

- The times asked are exactly 2 refreshes apart; MoltenVK shows a timed present one refresh after the time asked
  (3,756 of 4,192). In the race 43 % of new pictures came one refresh later still, so the next one came one refresh
  after it: on screen 8 and 25 ms instead of 16.7 (36-41 % of gaps; NFS1 0-8 %, NFS III 5-13 % in older runs).
- Not the CPU side: the game thread takes 5.5 ms a field (median) and the present call goes out about 22 ms before the
  time asked, late pictures or not. A third swapchain image: 31.6 % (no change).
- The GPU: the post passes off, 35.3 %; a 960x600 window, 56.6 %; MSAA off, 42.3 %; xBR off, 13.2 %; xBR and MSAA off,
  0.3 %. At 4x, xBR in the hardware renderer makes the GPU work of a 60 fps field close to a field, so some pictures
  finish after their refresh. Original mode draws about half as many pictures.
- A lead of 3 refreshes (`NFSC_PRESENT_LEAD=3`): 3.5 %.

Fix (runtime, all games): the presenter counts timed presents shown more than 4 ms after the time asked plus the
smallest delay seen; more than 5 % of 120 late and the lead grows by one refresh (log: "[host] N of 120 pictures reached
the screen late: shown one refresh later"). After: the player's settings 3.5 % and 5.1 % (two runs; the lead grew at
boot and at the race start), light settings (no xBR, no MSAA) 0.1 % with the lead unchanged; NFS1 1.2 %, NFS III 0.8 %
at the same heavy settings. ctest 5/5 for each game.

Also seen: under other GPU load (another game at 8x, a screen recording) the GPU wait passes 10 ms and NFS II leaves
pictures out (`hw_running_late`, up to 878 in a race; the FPS counter read 44-52 in the owner's recording). Without that
(`NFSC_NO_GPU_SKIP=1`) under the same load the race ran 14 % slow instead. Kept; not changed. Not verified: the owner's
own run with a screen recording after the fix.


## 16. Remaster pass (2026-12-08)

All runs headless with the scripted race (`tests/race_pad.txt`, cockpit view) unless
said otherwise; windowed shots with the hardware renderer at 4x in a throwaway HOME. The machine was heavily loaded:
no wall-clock numbers, only fields, flips and cycles.

**Widescreen HUD, dashboard and mirrors.** How a race picture is built: the render hook `0x80073574` calls
`0x8007337c` four times (pass 0 the race view, 1 the rear-view mirror's 3D and the two door-mirror quads, 2 the car
interior and the HUD, 3 the end); each pass links its packets to one GPU list (tail pointer `0x800dcba8`; pass 2 builds
its packets in a pool at `0x80010008`, the front-end overlay's region). In the list, parts open with an environment
packet (E3h): race view; mirror view (drawing area at VRAM (0,128), 74x29); the door mirrors (each a black quad and the
mirror picture as a flipped textured quad: x -25..49 and 271..345 of 320); the 2D section: interior (32x32 tiles, needle
lines) then the HUD. Every HUD piece in both views uses a palette at VRAM x 240; the interior's are at x 224 or 0. The
list hook (`hud_list`, set from the race hook) marks, with widescreen on: the 2D section from its first packet with a
palette at x 240 as HUD (narrowed to its 4:3 shape and place), everything before it in that section as interior (edge
fill), and the door-mirror quads with edge fill. Chase and bumper views have no mirror or interior: their 2D section is
all HUD. A race view under 200 lines (split screen) is left unmarked (not tested). `NFSC_TRACE_HUD=1` logs the counts:
cockpit view 65 edge, 47-51 HUD, 4 mirror packets per picture; chase view 39-48 HUD packets.
- Shots (same frames; the race clock reads the same in all three): `nfs2_hud_cockpit_4x3_16x9_16x10.png` (window frame
  4250), `nfs2_hud_chase_4x3_16x9_16x10.png` (frame 4600, two Square presses: cockpit -> bumper -> far chase -> near
  chase). The HUD keeps its 4:3 size and place, the dashboard and wheel keep their shape in the middle and reach the
  screen's edges.
- **Rear-view mirror.** The mirror's own 3D view is not widened: in the lists of widescreen 0 and 1 (frame 4000) its
  static packets (the car's own body in the mirror, x 19-52) are word-for-word equal, while all 597 race-view packets
  differ, although the race camera matrix (`0x800bc324`, X row times 3/4) is the same in passes 0 and 1 (logged around
  `0x80050bb4`): the mirror projects with a matrix of its own (not found). Its picture therefore has 4:3 content. Drawn
  narrowed (`NFSC_MIRROR_MODE=1`) the picture is undistorted but no longer fills its housing, which is part of the
  edge-filled interior tiles (gap and wrong sky in the housing: `nfs2_mirror_4x3_edge_narrow.png`, top row: 4:3,
  edge fill, narrowed; bottom row: the left mirror). Edge fill (the default, mode 2) keeps picture and housing together;
  the mirror picture is then stretched 1.83x horizontally at 16:9 (1.5x at 16:10; plain stretch was 1.33x / 1.2x).
  An undistorted mirror needs the mirror view widened by that factor (its matrix, plus its culling): not done.
- **The "second mirror" behind the rev counter** (section 14) is the car's left door mirror: packets 936/937 of the 4:3
  list at frame 4000 (x -25..49, same mirror texture as the right one, x 271..345). It is drawn at 4:3 too, mostly off
  screen; at 16:9 the stretched left edge shows more of it. The game's own object: left as is.

**16:10.** Step dumps at steps 200, 400, 700, 1000 (lead's run, widescreen 0, 0 again, 1, 2): among the words each
step writes (136-215), widescreen 1 and 2 differ from 0 only in stack words; the repeat of 0 is identical. Outside
them, 16:10 differs from 16:9 in picture-written words only (e.g. car block `+0x1b0..+0x1dc`, corner points the
picture computes; `+0x638`). Same-frame shots above.

**120 fps.** Frame Rate gains "120 fps (interpolated)" (settings value 2; 0 and 1 unchanged). After the field's first
blended picture the render hook calls `hw_present_mid()`; when it returns 1 it draws a second picture for half a field
later on the steps' clock, from the call's saved registers (the render's argument selects what it draws: reusing the
clobbered registers drew the wrong path, 7 flips a field-pair and the race starved). Only when it fits in the field:
a picture costs 170,000-229,000 cycles (10th-90th percentile, 1,709 pictures; steps 5,600-18,000) of the field's
566,121 at the 60 fps speed-up (CPU 4x, GPU 8x). The camera smoothing filters take the time between pictures (dt) so
they keep their speed per second. Counted with `NFSC_MID_FORCE=1 NFSC_FLIPS=1` over the race (fields 3000-4400): 120
flips per 60 fields in 19 of 23 windows, 111-119 in the rest (race start); 60 fps: 60 (one window 59); Original 38.
Race unchanged: Original vs 60 vs 120, step-written words at steps 200-1000 differ only in stack words; the processed
tick at each step is the same (650, 750, 900/901, 1050/1051).

**Skip intro movies** (Game page, `skip_intro`, default Off): `hw_set_intro_skip(0x0008)` (Start). Measured with pad
scripts in the intro movie (from field 920): Start held 2 or 3 fields (patterns 2/8, 3/8, 2/4) is ignored; held 4 of 8
or 6 of 8 it ends the movie at once. Cross held 12 fields does not end it. The runtime's press was 2 fields in 8; the
lead changed it to 4 in 8 (runtime, 2026-12-08). Without input the movie runs until about field 8,250 (title screen
first seen at 8,300, every 100 fields dumped); with the skip pattern the title shows at field 950, about 2 minutes
saved. Windowed run with the row switched on (`NFSC_TEST_SET`, no pad): "intro movies over at field 1511", title at
1000 and 1300, main menu at 1700 and still on its first item at 2200: the press does not reach the menu
(`nfs2_skip_intro_fields_700_1000_1300_1700_2200.png`). With presses continuing into the menu (a test pattern to field
2400) the menu does react (it started a race): the runtime stops 30 fields after the last movie frame, before the menu.

**Fast loading** (Game page, `fast_loading`, Off / On = 2x, default Off). `0x800a3168` reads from an open file of the
game's own file system (`0x800a0f9c` and below; found by timing calls around the race load): every file of the boot,
menus and race load goes through it (92 reads up to the race); the race's music streaming does not (no call in the
race). The hook runs the drive at the factor only inside it. A race load (from its first read to the race loop, same
pad script) and its sector runs (`NFSC_TRACE_CD`, `NFSC_TRACE_RACE`: runs started inside the reads; a restart = the
same sector again at once):

| Factor | Race load (fields) | Sector runs | Restarts | Disc errors (INT5) | Race state |
|---|---|---|---|---|---|
| 1x | 540 | 173 | 43 | 0 | - |
| 2x | 451 | 173 | 43 | 0 | equal |
| 3x | 421 | 217 | 87 | 0 | equal |
| 4x | 407 | 214 | 84 | 0 | equal |
| 8x | 369 | 295 | 168 | 0 | equal |

Disc errors are counted where the CD library's interrupt handler `0x8008dda4` prints "DiskError: " (hook on its print
call `0x8008f4a4`); none at any factor. "Race state equal": step-written words at steps 200 and 400 differ only in stack
words. From 3x the drive delivers sectors before the game is ready and the game restarts the read (44-125 more
restarts), as NFS1 does at 3x; so only 2x is offered: 89 fields (1.5 s) of 540 saved, with the same sector runs as 1x.
Boot and menu loads at 2x also went through (one scripted run each factor).

Not verified: a second car or track for the HUD palette rule (checked on the scripted race's car, cockpit and
chase views); split screen; 120 fps on a real 120 Hz display (counted headless with `NFSC_MID_FORCE`); the menu music
(data streaming) with Fast Loading on, by ear; more than one race load per factor; an undistorted mirror.

## 17. Play-test fix round (2026-12-08/09): the car swelled and shrank at 120 fps

Owner's recording (`nfs2ps.mov`, 120 fps segment, chase view, Mediterraneo): the player's car changed size by 20-40 %
between pictures, 25.5 % of consecutive pictures changed size by more than 15 % (Original 1.4-1.5 %).

**Measure.** `NFSC_TRACE_CARBOX=1` logs, per race picture, the screen box and summed polygon area of the player's car
taken from the GPU list (race-view textured polygons with texture page 0x1c/0x1d and a palette at VRAM x 176-207: found
with `NFSC_CARBOX_DUMP=<field>`, 50 polygons inside the car and none outside at the probe picture). Independent of the
renderer and the resolution, so it works headless and in the window. Scripted race (`race_pad.txt`) with Triangle
pressed three times at 3300/3330/3360 (cockpit -> bumper -> far chase -> near chase), headless, fields 2,900-14,000
(3.1 minutes of race), steps from 600:

| Mode | Pictures | Car area change > 15 % | Car-size spikes (one picture off both neighbours) | Car not drawn |
|---|---|---|---|---|
| Original | 8,828 | 1.7 % | 174 (2.0 % of pictures) | 0 |
| 60 fps before | 10,558 | 15.6 % | 489 | 0 |
| 120 fps before (`NFSC_MID_FORCE=1`) | 19,022 | 35.4 % | 6,029 (32 %) | 0 |
| 60 fps after | 10,558 | 1.5 % | 194 (1.8 %) | 0 |
| 120 fps after | 19,032 | 1.1 % | 300 (1.6 %) | 0 |

**Cause.** The hook blended fixed offsets in 8 blocks of 0x678 bytes from `0x8019a218`. In this race the car records
are at `0x8019af0c + k * 0x678` (11 records; the game's own table of pointers at `0x800f7270`, 0-terminated; the
camera's car pointer at `0x800bc2fc`): the blocks were two non-car blocks and parts of six cars (track section numbers,
corner points), never a car's drawn position or matrices, and the last cars not at all. So the camera was interpolated
and the cars stayed at step i + 1: the distance camera -> car changed by up to a step (about 1 m at 230 km/h) from
picture to picture, alternating at 120 fps. Proof: fixed alpha 0 (`NFSC_FPS60_ALPHA=0`, camera smoothing off) against
the true picture of the step before: box within 1 px in 1.6 % of pictures before, 97.7 % after.

Found with the read-trace in near chase view (`NFSC_RT`, debug build `-DPSX_READTRACE`, steps 1500-1502): per car
record the picture reads the drawn position `+0x9c..a4` (16.16), three matrices `+0xc4`, `+0x118`, `+0x188` (3x3,
16.16, row-major), and step-discrete words (`+0x14` section, `+0x18` pointer); of the camera, position `0x800bc30c` and
matrix `0x800bc324`; `0x800e4f58..60` jumps by metres between steps (not interpolated: it made the camera cut in 114
of 3,500 steps); `0x800bc370..9c` are four track points of the camera's section (discrete, no longer blended).

**Fix** (`games/nfs2/hooks.c`):
- The picture is staged at step i + 1 (unchanged), and only the transforms are interpolated between i and i + 1: every
  car from the table (position linear, each matrix element linear and each row scaled back to its interpolated
  length), the camera's position and matrix. The rows are not made orthogonal: the car's matrices are not all pure
  rotations, and orthonormalising them moved the car out of the range between the two steps' pictures (at alpha 0.5:
  car area between the two step pictures in 61 % of pictures with it, 96 % without).
- Cuts: a car that moved more than 4 m or turned more than a quarter in a step is drawn at i + 1; if that car is the
  one the camera follows, or the camera itself cut, or the followed car is not in the table or its matrix rows are not
  of unit length (another layout), nothing is interpolated in that picture (the step picture).
- Camera smoothing (section 13) now turns the orientation only: the position filter moved the camera against the car
  (120 fps: size changes over 15 % in 1.9 % of pictures with it, 0.5 % without; `NFSC_CAM_SMOOTH=2` keeps it for A/B).
  Its velocity gain is scaled by the time between pictures.
- The runtime's frame-rate plan (`hw_field_plan`, ps1-shared): no picture in a late field, the second picture only
  when the plan says 2; when the plan drops to Original, NFS II draws one picture every second field at the same lag
  (changing the lag in a race would move the picture). Every picture is tagged (`hw_picture_tag`).

**Checks after the fix.**
- Fixed alpha (60 fps, smoothing off, 3,300 pictures): alpha 1 equals Original at the same step (box within 1 px
  99.0 %); alpha 0 equals the step before (box 97.7 %, area within 3 % 98.9 %; the rest differ by 1-2 px: words left at i + 1,
  not traced which); alpha 0.5 lies between the two step pictures (area 96.3 %, box 95.3 %).
- Camera position between the two step cameras in 4,522 of 4,522 in-between pictures (120 fps, `NFSC_TRACE_FPS60`).
- Present trace (`NFSC_TRACE_PICTURES`, `tools/present_stats.py --lag 1`): 0 pictures back, 0 ahead of both neighbours
  (headless 60 and 120; window at 120 Hz). Forced late fields (`NFSC_FORCE_LATE=1:4000-4300`): 120 -> 60 -> Original
  and back to 120, 0 back / 0 ahead, car-size changes 0.5 %.
- Race unchanged: step dumps 200, 400, 700, 1000, Original against 60 and 120: among the 136-216 words each step writes
  only stack words differ (0, 1, 0, 6); processed tick 650/750/900/1050-1051.
- Window, 120 Hz display, 1728x1117 points (3456x2104 pixels), 16:10, near chase, 120 fps: light settings (4x,
  bilinear, no MSAA): car-size changes 0.5 %, 64.6 new pictures/s shown, 78.6 % of intervals 8.33 ms. The owner's
  settings (8x, JINC2, MSAA 2x, FXAA, Sharp Bilinear, Sharpening/Bloom High, Vivid): car-size changes 0.7 %, but the
  host was late and the plan ran mostly at Original/60 (27.7 shown pictures/s). The machine had a load average of
  38-50 from other work during both runs, so the rates are not this game's own; not re-measured on an idle Mac.

Not verified: Mediterraneo itself (the scripted race's track; the menu did not take the scripted D-pad presses for
the location page), split screen, replays, the cockpit and bumper views with the new list (the camera is rigid to the
car there), the owner's own play.

**Mid-race switch Original -> 60/120 (2026-12-09).** Windowed, the overlay's apply path
(`NFSC_TEST_SET="4600:frame_rate=N"`), runs: Original, switched to 60 and to 120 at race field 4600, and 60/120 from the
start; present trace: 0 back / 0 ahead pictures after the switch; no crash or hang; step dumps every 50 steps.
Step-written words after the switch equal to Original except those the runs at 60/120 from the start also change (0
others for both switches). No fix needed.
