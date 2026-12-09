# Need for Speed III: Hot Pursuit (PlayStation): port log

NFS III (PS1, SLUS-00620) on the same recompiler, runtime and installer as NFS1 and NFS II (`PORTING-nfs1.md`,
`PORTING-nfs2.md`). Only what is new or different for this game is here. Every number is measured.
Status: boots to the title, menus and a race (headless and windowed); 60 fps and widescreen in; no play-test yet;
not in the installer or the DMG yet.

## Sources

The same pins as NFS1. Disc: PlayStation, USA, SLUS-00620; `SLUS_006.20` 1,144,832 B and the overlay `FRONT.BIN`
224,240 B, both checked by SHA-1 in `games/nfs3/disc.json`. Research: `RESEARCH-nfs3.md`.

## 1. Bring-up (2026-12-05)

Recompiler: 2,434 functions, 46 jump tables, 0 problems.

| Blocker | Cause | Fix |
|---|---|---|
| Menus jump into zeros at `0x80010008` | front end overlay `FRONT.BIN` (as NFS II) | `recomp.json` `"overlays"`, base `0x80010008` (2,156 of 2,167 internal calls land on function starts) |
| Crash at boot: unknown A0 calls | BIOS calls NFS1/NFS II never made: A0 `strchr`/`index` (0x1e/0x1c), `strrchr`/`rindex` (0x1f/0x1d) | added to the HLE BIOS (PCSX-ReARMed semantics) |
| Menu screens empty, code interpreted | the return point of `setjmp` (A0:13) at `0x800cc6f4` is reached only through a saved `ra` | seed in `recomp.json` |
| Menu dispatch interpreted | a jump table at `0x800f0388` whose base is in `s7` (set far away): the finder cannot see it. The base is `lui 0x8005` + `addiu -0x69a4` = `0x8004965c` (signed immediate; first read as `0x8005965c`) | `recomp.json` `"jump_tables"`: `{"800f0388": ["8004965c", 17]}` |
| Road drawn as a blue checkerboard | A0:24 `strstr` missing: track texture names were not found | added to the HLE BIOS. The checkerboard left at the start is the real start/finish grid |

Shared runtime changes, all additive: `runtime/bios/psx_bios.c` (A0 0x1c-0x1f, 0x24); `runtime/host_headless.c`
(`--dump-from N`); `runtime/psx_rec.h` (read-trace builds only: the map also marks writes, bit 2 = read before any
write). NFS1 determinism hash unchanged (`2ea0755af4f89a5b`); NFS II determinism and BIOS tests pass.

## 2. Game timing (measured 2026-12-05)

The race loop `0x8009c4e8` runs the simulation step `0x8009bf24` until the processed step `0x801083e0` reaches the
target `0x801083dc`, then draws one picture with `0x800992f8`. The target is 2 x the timer tick `0x80125ff4` (32 Hz,
counted by `0x8009cbb8`), plus 1 when more VSyncs (`0x800f95b8`, counted every 2nd call of `0x8007a9a4`) than steps
passed: 64 steps a second. A step whose tick `0x801083bc` is more than 16 behind `0x80125e14` is dropped. A picture
costs about 640,000 emulated cycles, more than a field (566,121): Original draws 51-64 pictures per 60 fields,
unevenly (288 pictures in 300 fields).

Records: car pointers at `0x800f95cc` (null-terminated; 2 cars in the default single race, records `0x8011daf8` and
`0x8011e504`, stride 0xa0c): position (16.16) +0x98..+0xa0, orientation matrix +0xe4..+0x104, its previous-step copy
+0x1c8..+0x1e8. Camera: position `0x800f7a9c..a4`, matrix `0x800f7ab4..d4` (row 0 = camera-space X), a second position
`0x800f5fc4..cc`. Found with the read-trace (`NFSC_RT`, `-DPSX_READTRACE`).

## 3. 60 fps (2026-12-05)

The NFS1 method from the start (no feedback loop): inside the race only, the emulated CPU runs 4x and the GPU 8x
faster, the picture hook draws exactly one picture per field (waiting in emulated time for the next field when this one
has its picture, NFS II round 3), and what it shows is placed by time alone: the field's display time (its end) minus
a fixed lag (3 steps), converted to a step position with the timer ticks' times. The car and camera state of the two
steps around it is blended into RAM for the picture only and put back after it.

Two lessons (also for NFS1/NFS II):
- **Tick times jitter.** The tick interrupt is taken at the next event poll, so the raw cycle time of a tick is late by
  a varying amount: the shown position then moved 0.97-1.18 steps per field instead of 1.07. Fix: tick times follow a
  line (predicted from the last tick and the period, corrected by 1/8 of each error, period by 1/64). After: see the
  table below.
- **Step labels.** The loop counts a step after the step function returns (`0x801083e0` + 1 in the hook); with the
  count from before, a fixed-alpha test was always "unblended".

Evidence (scripted race `games/nfs3/tests/race_pad.txt`, headless, every field dumped; `NFSC_TRACE_FPS60=1`):

| Measure (race fields 5450-5800 unless noted) | Original | 60 fps | 60 fps + widescreen |
|---|---|---|---|
| Pictures per field (fields 3917-5999) | 51-64 per 60 | exactly 1 (0 missing, 0 doubled) | exactly 1 |
| Shown step position per field (race) | | 1.056-1.072 steps (raw tick times: 0.97-1.18) | same |
| Held at the newest step / unblended (race) | | 0 / 0; minimum slack 0.10 steps | 0 / 0 |
| Shown camera: fields repeating the previous position | 13 | 0 | |
| Shown camera: mean change of the per-field motion | 27.2% | 3.3% | |
| Picture metric (`rev.py`, grey crop): repeats / reversals / uneven | 14 / 10 / 16.6% | 0 / 16 / 4.9% | 0 / 16 / 4.9% |

Reversals cluster where the car runs on grass along fence posts (periodic scenery fools the metric); the shown
camera is even there. NFS1's 60 fps on the same metric: 4 reversals, 0.6% uneven.

Race unchanged (`NFSC_STEPDUMP`, RAM before and after race steps 300, 600, 900): two Original runs are identical; Original
vs 60 fps and vs 60 fps + widescreen differ only in the picture's double-buffer slots (`0x8012dxxx`, swapped by picture
parity), stack words and an interrupt's scratch (`0x8000e2xx`, `0x8010ddxx`, written during step 900 only in the run
where the interrupt fell inside it). Car records and every other word a step writes are equal.

Not solved: the alpha pair test (a picture of step n at alpha 0 against step n-1 at alpha 1, same state) matches within
300 pixels for about 1 in 4 pairs; in the others the view differs slightly. The read-before-write trace of the picture
shows only per-field counters (`0x800f95b4`/`b8`, `0x80125cf8`, `0x80126a10..18`) and the picture's own buffers
differing; blending the rotation copies `0x8010c130..98` and car words +0x1ec..+0x218 changed nothing (the picture
rewrites them), nor did restoring the scratchpad. The true pictures of consecutive steps show the same irregularity, so
part of it is the game's own. Shown camera motion per field is even (table).

## 4. Widescreen (2026-12-05)

The NFS II way: for the race picture only, row 0 of the camera matrix (`0x800f7ab4..bc`, camera-space X) is scaled by
3/4 and put back after it; `hw_set_wide_frames` widens the output. Checked on a race picture: the view is wider and
geometry at both sides (a pole on the left, trees on the right) is drawn, nothing missing. Row 1 (`0x800f7ac0`) is not
the X axis (the picture narrows vertically). Not checked on screen by the owner.

## 5. Settings rows

Graphics: Widescreen (Off / 16:9 / 16:10), Frame Rate (Original / 60 fps / 120 fps); Game: Fast Loading (Off / 2x /
4x / 8x), Skip Intro Movies (2026-12-08, section 9).

## 6. Gate (2026-12-05)

`games/nfs3/tests`: Start pulses through the menus, Cross from field 3900 (the race starts at about field 4400);
5,400 fields, shot at 5,200. `ctest` (2026-12-05, after the 60 fps and widescreen commit): determinism (5 separate runs, same picture hash),
smoke_hardware, smoke_software, hw_smoke, bios_test: 5/5 pass. NFS1 and NFS II determinism and BIOS tests pass on
the same tree.

## 7. Not done / not verified

- Installer and DMG entry, icon (`disc.json` has none), sound, music, movies and memory card checks.
- Cop chases (Hot Pursuit), traffic, split screen, other tracks and cars: not run.
- Unresolved `psx_dispatch` targets: 67 tail-jump defaults and 132 others, not classified (they run through the
  interpreter if reached).
- No owner play-test; 60 fps and widescreen not seen on a real screen by anyone.

## 8. Test pass and release build (2026-12-06)

Scripted exploration of every menu and mode (no hand play): intro movies, every options screen (audio, display,
cameras, controllers, memory card, user name, credits), single race, Hot Pursuit, tournament and knockout start,
practice set-up, pause menu (sliders, restart, quit to race summary), attract demo, memory card save and load across
restarts, the software renderer, 16:9 and 60 fps: all work, every run exits 0 with 0 audio underruns.
- Menu music stops while the Memory Card screen is open and returns after it (audio tap: silent seconds 38-56 on that
  screen, music again after leaving): the game stops its music stream for card access. Not compared with a console.
- The Credits screen waits for Right on each card. Not compared with a console.
- NeGcon: I accelerates, II brakes and reverses (race, one trigger held: I 75 km/h, II reverse gear).
- Performance, hardware 4x, JINC2, MSAA 4x, 16:9, 60 fps, 1280x720 window on an M1 Pro: a new picture on all 4,502 race
  fields in both of two runs; GPU waits over 10 ms only on the first run (shader compiles, not repeated) and at two
  menu screen changes (15-20 ms, both runs). Memory steady.
- Installed from the 0.0.7 DMG in a throwaway HOME (12 s), icon from `ZZTITLE.PSH`; the installed app raced 2,042
  fields at those settings with a new picture on each; `dmg_no_game_code` PASS with the NFS III folder (its
  `game.exe` and `FRONT.BIN` code windows checked).

Not reached: a finished lap with real times, cops seen in Hot Pursuit, split screen, link cable.

## 9. Remaster pass (2026-12-08)

Headless counts on the scripted race (`tests/race_pad.txt`); the machine was heavily loaded, so no fps from wall time.

**16:10.** Race unchanged: step dumps (RAM before and after race steps 100, 300, 600, 900) at widescreen 0, 0 again, 1,
2. The words a step writes are equal between 0 and 0 again at every step; 16:9 and 16:10 differ from 0 only in the
picture's double-buffer slots (`0x8012dxxx`), stack words (`0x801ffdxx`) and the interrupt scratch (`0x8000e2xx`, step
900), the same classes as the 60 fps proof; car records equal at every step.

**Widescreen HUD (partly done).** A race picture goes to the GPU as two linked lists: the 3D view (first packet a
9-word drawing environment; 3,500-3,850 packets) and the 2D (first packet a 6-word environment; about 100 packets,
always at `0x129d20`), sent at the start of the next picture over the buffer drawn before. Listing 650 fields (607
pictures) in all four views (bumper, near chase, far chase, hood; Triangle changes view) gave exactly these two kinds.
The 2D list is all HUD and equal at widescreen 0 and 1 (`listan.py`); it has three sections: the minimap lines (drawing
area = the map box, 45x57 px at x 255), the tachometer needle and dial face (area = the dial box at x 178), and the
rest over the whole screen. No cockpit or mirror in this game. `hud_list` marks every packet of the 2D list
(`NFSC_TRACE_HUD=1`: 95-101 packets per picture, 0 in the 3D list).
Result (windowed, hardware 4x, frames 4790 bumper and 5000 chase; `nfs3_hud_*_4x3_16x9_16x10.png`): time, laps,
speed, gear, best lap, position and the frames of the map and the dial keep their 4:3 shape and place; the map's
content and the dial's face do not: the renderer narrows a marked packet around the centre of its own drawing area,
which for those two sections is the small box, so their content lands 30 px (16:9) / 20 px (16:10, at 320 px) right
of its frame. Fixed in the renderer (`gpu_hw.cpp`, 2026-12-08): a narrowed (not edge-fill) packet in a drawing area
narrower than 90 % of the display is narrowed around the centre of the picture buffer that holds it, and the box's
scissor is narrowed the same way. Windowed shots after the fix (frames 4790/5000, 16:9 and 16:10): map and dial inside
their frames. NFS1, NFS2, NFS4 and NFS5 shots unchanged or better (NFS5's minimap now in its frame).

**120 fps.** Frame Rate "2": after the first picture of a field, `hw_present_mid()`; if it returns 1 a second picture,
blended for half a field later. The picture function `0x800992f8` takes an argument (a0 picks its path); the second
call needs the same a0 and ra (first try without: each second picture stalled the game 20-100 fields, 4 flips per 60
fields). The 3.0-step lag leaves too little slack for the later picture: 3.6 steps at 120 fps.
Evidence (headless, `NFSC_MID_FORCE=1`): 120 flips per 60 fields in every window from 4800 to 5460 (Original 51-56),
2 pictures on 1,582 race fields (1 on the first), shown step position +0.521..0.537 steps per picture, minimum slack
0.35 steps, held 2 (race start), unblended 0. Race unchanged (step dumps 100-900, Original vs 120): the words a step
writes differ only in the same classes as 60 fps (double-buffer slots, stack, `0x8000e2xx` at step 900); car records
equal. Not seen on a 120 Hz display.

**Skip Intro Movies.** `hw_set_intro_skip(0x0008)` (Start; tests: `NFSC_SKIP_INTRO=0008`). Headless, no pad: the
title ("Loading") at field 6920, the Game Setup menu at 7350. Start: title 1020, menu 1450 (5,900 fields, 98 s
earlier); the menu is the same screen and selection (150 fields after it appears: 0.7 % pixels differ, its
animation). Cross skips less (the intro movie starts, title after 1200, no menu by 1700). Picture:
`nfs3_intro_skip_title_menu.png`.

**Fast Loading.** `0x800da1f4` is the game's file read (a0 file, a1 buffer, a2 bytes; it waits for the drive). Found
with temporary probes: the race load `0x8008af6c` (652 fields) calls it 838 times, 538 fields inside it. The drive is
faster only inside it (`hw_set_cd_speed`). `NFSC_TRACE_READS=1` prints each read with an FNV checksum of the bytes.

| Factor | Race load (first read to first race step) | Fields inside reads | Reads, same bytes as 1x | libcd errors |
|---|---|---|---|---|
| 1x | 705 fields | 538 | 854 | 0 |
| 2x | 568 | 401 | 853 + 1 | 0 |
| 4x | 508 | 341 | 854 | 0 |
| 8x | 478 | 309 | 853 + 1 | 0 |
| 16x | (not offered) | 296 | 853 + 1 | 0 |

"+ 1": read 16 (a small file before the race, 124-284 bytes instead of 156): the menus are reached at other fields,
so the script's presses land on other screens (the race load starts from the 2950 press instead of the 3200 one); the
837 race reads are the same bytes. libcd errors: its own messages (`CdRead: retry`, `DiskError`, `sector error`) in
the log, 0 in every run. No read during a race (XA music streams at real speed anyway). Offered: Off / 2x / 4x / 8x,
default Off.

Not verified: 120 fps on a 120 Hz display; fast loading over
many loads (one boot and one race load per factor, 5 factors), audio during loading at 4x/8x on a windowed run;
split screen HUD; the pause menu over a 16:9 race (it is in the 2D list, so it is narrowed).

## 10. Play-test fixes: 60/120 fps (2026-12-08/09)

The owner's play-test (`nfs3ps.mov`): clean at Original, but at 120 fps 156 out-of-line pictures a minute (the 3D a few
steps ahead of both neighbours), the readout 61-77 instead of 120. Causes and fixes, all in `games/nfs3/hooks.c`
(no runtime change):

| Cause (measured) | Fix |
|---|---|
| A late host field (`hw_running_late`) drew the newest step, 3.0-3.6 steps ahead of the lagged series; the next picture jumped back | a late field draws nothing (the last picture stays); late in 8 of 60 fields: one mode down (120 -> 60 -> Original pacing), held 2 s (4, 8 .. 32 s when it drops again within 30 s of coming back), up again when the last 60 fields had at most 1 late (the shared `hw_field_plan`; a game-local copy until 2026-12-09, see section 11); no picture is drawn behind the last one shown |
| At 120 the lag switched per field between 3.0 and 3.6 steps with the display lock (0.6 steps back and forth) | one lag per row: 3.0 at 60, 3.6 at 120, whatever the mode in force |
| Matrices lerped word by word (not a rotation at mid alpha) | each record (car, camera) blended as one group: positions lerped, the 3x3 matrices re-orthonormalised (Gram-Schmidt, row lengths lerped) when both ends are rotations |
| A record that jumped (crash reset, view change) was left at the newest step (a mixed time base) | cut rules: a record that moved > 8 m or turned > a quarter in one step is shown at the nearer of the two steps; when the camera jumps, changes view mode (`0x800f7a90`) or followed car (`0x800f7a88`), or the followed car jumps, the whole picture is shown at the nearer step |
| Per-car words +0xbc, +0x3e4, +0x42c, +0x440, +0x858, +0x85c and `0x801083b8`, `0x80123468` (read, never written by the picture; read-trace of an alpha pair) stayed at the newest step | shown at the nearer step, put back after the picture |
| 120 fps mid picture also in the pause menu | no second picture while the step does not advance (4 fields) |

The camera setup is `0x800729dc` (a0 player, a1 view record `0x800fd73c`, a2 mode): it copies the camera position
into the view record, may move it from walls (`0x80071874`, persistent state `0x800f7bb4..c8`), finds the camera's
track slice (`0x8006a428`, `0x800f7ae0..`), builds the matrix by a look-at (`0x80072548`, when `0x800f7b88` is set)
or copies it (`0x800f7ab4`, or the followed car's for mode 1), applies the 0xee66 vertical aspect and the
translation. Hooked for `NFSC_TRACE_VIEW=1` only. Blending the camera and car records before the whole picture (as
before) is equivalent to blending at this hook: the setup reads nothing else of the step state.

**Evidence, headless** (scripted race, fields 4450-6000, trace `NFSC_TRACE_FPS60=1`; "out-of-line" = a picture's
shown step ahead of both neighbours; test switches `NFSC_FPS60_LATE=<%>` (game-local, replaced by the runtime's
`NFSC_FORCE_LATE` in section 11) and `NFSC_FPS60_LOCKLOSS=<%>` make a share of fields late or without the 120 Hz lock):

| Run | Before: out-of-line / backward steps | After: out-of-line / backward | After: pictures |
|---|---|---|---|
| 60 fps | 0 / 0 | 0 / 0 | 1,550 blended, 1 per field, +1.061..1.072 steps (p1-p99) |
| 120 fps (`NFSC_MID_FORCE=1`) | 0 / 0 | 0 / 0 | 3,100, +0.528..0.536 |
| 60, 10 % late | 141 / 142 (in 1,400 fields) | 0 / 0 | 284 blended, 43 left out, 1,201 Original pacing (5 falls, 4 returns) |
| 120, 10 % late, 20 % lock loss | 142 / 143 | 0 / 0 | as above |
| 60, 3 % late | | 0 / 0 | 1,506 blended, 44 left out, no fall |
| 120, 2 % lock loss | | 0 / 0 | 3,070 |

The frame-difference metric of the porting kit's play-test tools on every field's dump gives the same: 16 out-of-line before (60, 10 %
late), 0 after; its remaining single hits are in Original pictures (also in a plain Original run) or periodic fence
posts with an even trace.

**Evidence, windowed** (owner's settings: hardware 4x, xBR, MSAA 2x, FXAA, Sharp Bilinear, Sharpening/Bloom/Debanding
High, Vivid, 16:10, VSync; 1600x1000 window on the 120 Hz built-in display; scripted race, 270 s). The Mac was
under other load (load average 40-128), so the host was late far more often than on an idle Mac:

| Run | Late fields | Out-of-line / backward (trace) | Pictures |
|---|---|---|---|
| Before, 60 | 28 % | 679 / 680 in 11,521 fields | 7,164 blended, 4,327 newest-step |
| Before, 120 | 71 % | 1,313 / 1,313 in 9,466 fields; 29 lag switches | 3,694 blended, 7,582 newest-step |
| After, 60 | 19 % | 0 / 0 in 11,669 fields | 6,644 blended, 5,163 Original pacing, 110 left out, 25 waits; 8 falls to Original and 8 returns |
| After, 120 | 12.5 % (race) | 0 / 0 in 11,985 fields | 10,334 blended, 2,468 Original pacing, 607 left out; 62 falls 120 -> 60 and 62 returns, 3 to Original; 62.1 pictures per 60 fields |
| After, 120 at 8x internal resolution (forced late) | 26 % | 0 / 0 in 3,314 fields | 120 -> 60 -> Original within the first seconds, then 3,212 Original pictures, 26 blended, 19 left out: repeats only |
| After, 60 at light settings (2x, no xBR/MSAA/effects) | 0.4 % | 0 / 0 in 7,978 fields | 6,931 blended (87 %), 983 Original pacing (3 falls, 3 returns), 100 left out; 59.6 pictures per 60 fields |

The after-runs were made before the hold doubling (2 s -> up to 32 s on repeated drops) was added; headless with it:
60, 120, 60 at 10 % and 3 % late, 120 at 10 % late with 20 % lock loss: 0 / 0 out-of-line.

**Race unchanged.** Step dumps (RAM before and after race steps 100, 300, 600, 900): Original twice identical; 60,
120, 60 with 10 % late fields (falls to Original pacing and back, the CPU speed switched mid-race) and 120 with 5 %
late and 5 % lock loss differ from Original only in the known classes (picture double-buffer slots
`0x8012cxxx`/`0x8012dxxx`, stack `0x801ffdxx`, the interrupt scratch `0x8000e2xx`/`0x8010ddxx` at step 900); car
records equal at every step. `ctest -LE window` 4/4; the determinism hash `d5a4287f38d88963` is the same as before the
change (same frames, same cycles).

**Alpha 0 against the true picture** (the 2026-12-05 "matches 1 in 4"). Pair test: the picture of step n at alpha 0
(state n, drawn when n+1 is the newest) against the picture of step n at alpha 1 (drawn when n is the newest), 560
pairs, frame dumps: within ~300 pixels before 129 (23 %), after the nearer-step words 203 (36 %). Read-trace of a
pair (`-DPSX_READTRACE`, `NFSC_PICDUMP`): every word the picture reads that differs between the two is now either a
per-field counter (`0x800f95b4`, `0x80125cf8`, `0x80126a10..18`, `0x80126008`, `0x80126114`), a buffer or link word of
the picture's own lists, or state the picture writes itself and keeps between pictures (`0x801083e4..0x80108794`, not
written by a step). The camera setup gets the same inputs in both (`NFSC_TRACE_VIEW`: equal camera words, equal view
position) but builds a slightly different matrix (elements differ by up to 350 of 65,536): the look-at reads that per-field and
per-picture state. So two pictures of the same step drawn in different fields differ by the game's own per-field
behaviour, not by a mixed time base; this is not fixable by placing step state and is left.

**P3-2 (120 fps below 120).** Windowed at the owner's settings before the fix, per 60 fields (60 s of race): 67.5
pictures, 7.5 fields with two, the display lock (2 refreshes a field) held in only 9 fields, the host late in most:
the readout's 61-77. Two hardware renders a field at these settings do not fit on this Mac under load; the policy now
runs 60 or Original instead of mixing, and the Frame Rate help says 120 needs about twice the drawing time. The row is
marked "120 fps (experimental)": not verified on an idle Mac at 120 Hz.

**P3-3 (pause readout 436-844).** The pause menu at Original: 448 display flips per 60 fields (the game redraws its
static panel about 7.5 times a field); at 60 and 120 the hook draws one or two a field. The panel is static: 250 of
250 fields identical at Original, 60 and 120, so its speed cannot differ. No game change; the readout counts flips, a
shared counter fix (ps1-shared).

**P3-4 (start grid).** The blue and white checkerboard over the road at the countdown is the game's start grid: the
PC version of Hometown has the same wide checker band at the start (owner's PC screenshot); the PS1 car leaves it
about 1.3 s after GO. The countdown view without the car is the scripted race's bumper view. Game's own.

**P3-5 (dark quad, leaves near the stone bridge).** In the owner's recording the same happens at Original: passing
under the stone arches (lap 1, timer 0:57-0:58, 13 captures a second) the arch's dark underside fills the top corners
and the ivy hangs from it. Game's own geometry, not interpolation.

Not verified: a screen capture with the porting kit's play-test method on the owner's screen (traces and headless frame dumps
used instead); 120 fps with the second picture held on an idle Mac; FINED and arrest scenes (Hot Pursuit) and cop
cars (not in the scripted race; covered only by the generic cut rules); split screen at 60/120.

## 11. The runtime's frame-rate plan (2026-12-09)

The game-local copy of the late policy is gone: the picture hook asks `hw_field_plan(row, newest step 0x801083e0)` once
per field (mode in force, pictures to draw: 0 when late at 60, 1 while the step stands still, as in the pause menu)
and tags every picture with `hw_picture_tag` (the shown step; blended or real). The present trace
(`NFSC_TRACE_PICTURES=1`, `tools/present_stats.py --lag 1`: the screen shows each picture one render later) now sees
NFS III's pictures. Late tests use the runtime's `NFSC_FORCE_LATE=<n>[:<from>-<to>]` (every n-th field);
`NFSC_FPS60_LOCKLOSS=<%>` stays (leaves out the second picture). Headless, fields 4450-6000 (`present_stats --lag 1`:
back steps / ahead of both neighbours; the hook's own trace agrees, 0 out-of-line in every run):

| Run | Plan | Pictures | Back / ahead |
|---|---|---|---|
| Original | Original | 1,473 new in 1,551 hand-overs | 0 / 0 |
| 60 | 60 | 1,551 | 0 / 0 |
| 120 (`NFSC_MID_FORCE=1`) | 120 | 3,101 (1,550 mid-field) | 0 / 0 |
| 60, every 10th field late | 60 (6 late in 60: no drop) | 1,396, 155 fields repeat | 0 / 0 |
| 60, every 7th late | 60 -> Original at field 3969 | 1,471 | 0 / 0 |
| 120, every 7th late, 20 % lock loss | 120 -> 60 -> Original | 1,470 | 0 / 0 |
| 120, every 3rd late in fields 4500-4700 | 120 -> 60 -> Original, back to 60 at 4756, 120 at 4816 | 2,786 | 0 / 0 |
| 120, every 30th late, 2 % lock loss | 120 | 3,022 | 0 / 0 |
| 120, pause menu (fields 5100-5400) | 120, one picture a field | 301, 0 mid-field | 0 / 0 |

Race unchanged: step dumps 100-900 at 60, 60 with every 7th field late and 120 with a late burst and 5 % lock loss
differ from Original only in the known classes; `ctest` 7/7, determinism hash `d5a4287f38d88963` as before.

a0-a3 check (the NFS4 pause-panel bug): the only recompiled function the hooks call twice is the picture
(`0x800992f8`, the 120 fps second picture); a0-a3 and ra are saved before the first call and put back before the
second. Not verified: windowed runs with the plan (the windowed proof of section 10 used the game-local copy, same
rules).

**Mid-race switch Original -> 60/120 (2026-12-09).** Windowed, the overlay's apply path
(`NFSC_TEST_SET="5800:frame_rate=N"`), runs: Original, switched to 60 and to 120 at race field 5800, and 60/120 from the
start; present trace: 0 back / 0 ahead pictures after the switch; no crash or hang; step dumps every 50 steps.
Step-written words equal except those the runs at 60/120 from the start also change, and 533 words at the one step 3150
(both switches the same): the picture double buffer 0x8012f000-0x80130fff and interrupt scratch 0x8010ddxx, gone at the
next dumps. No fix needed.
