# Need for Speed: High Stakes (PlayStation): port log

NFS High Stakes (PS1, SLUS-00826) on the same recompiler, runtime and installer as NFS1-NFS III (`PORTING-nfs1.md` to
`PORTING-nfs3.md`). Only what is new or different for this game is here. Every number is measured.
Status: boots to the title, menus, memory card and a race (headless, windowed, installed from the DMG); 60 fps and
widescreen in; in the installer; no play-test by hand yet.

## Sources

The same pins as NFS1. Disc: PlayStation, USA, SLUS-00826. The boot executable `SLUS_008.26` (30,720 B) is only a
loader of `NFS4.EXE` (1,245,184 B); the front end is the overlay `FRONT.BIN` (281,048 B). All three are checked by
SHA-1 in `games/nfs4/disc.json`. Research: `RESEARCH-nfs4.md`.

## 1. Bring-up (2026-12-06)

Recompiler: `NFS4.EXE` with `FRONT.BIN` at `0x80010000`: 3,512 functions, 52 jump tables, 0 problems.

| Blocker | Cause | Fix |
|---|---|---|
| The disc's boot program is not the game | `SLUS_008.26` only loads `cdrom:nfs4.exe` | recompile `NFS4.EXE`; the importer matches the disc by the loader's SHA-1 (`boot_sha1`), then reads `exe_name` from the disc and checks it against `exe_sha1` (`mac/import_disc.py`) |
| Menus jump into zeros at `0x80010000` | front end overlay `FRONT.BIN` in the zero region at the start of `NFS4.EXE` | `recomp.json` `"overlays"`, base `0x80010000` (2,496 of 2,586 internal calls land on function starts) |
| Boot hangs in the game's pad driver (`0x80105ad4`, timeout helper `0x8010cc64`) | the driver times the pad port with root counter 2, which stayed 0: Beetle counts only after a mode write, the game never writes one and the HLE BIOS does not either | entry hook `0x800e4c38` writes mode 0 to the three counters, then runs the game |
| Crash at boot: unknown A0 call | A0:26 `tolower` | added to the HLE BIOS (PCSX-ReARMed semantics) |
| Hangs after loading, code interpreted | 7 switch tables the finder misses: for a base set far from the `jr` it returns only the `lui` half (`0x80050000`) | `recomp.json` `"jump_tables"` (7 tables, found by sweeping interpreted `jr` sites); 25 seeds |

Shared changes: `mac/import_disc.py` (`boot_sha1`/`exe_name`), `runtime/bios/psx_bios.c` (A0:26), `tools/disc_icon.py`
(the icon may be a member of an EA `.VIV` archive: `ZZZFE.VIV` member `ztitle.psh`). All additive.

Boot messages that recover by themselves: `CD timeout: CD_cw:(CdlNop)` near field 500, `CdRead: retry` near 900,
`VSync: timeout` during the movies. Not investigated further.

The title shows "loading" for about 15 s: the game probes both memory card ports with 1 s timeouts (`0x8002752c`
via `0x800f07fc`) and then waits a fixed 1.5 s (`0x80034938`); the same with a card inserted. Not compared with a
console.

## 2. Game timing (measured 2026-12-06)

The race loop `0x800b7a20` runs the simulation step `0x800b754c` (64 a second) on the 128 Hz tick `0x8013ef8c`
(counted by the root-counter-2 callback `0x800f4c84`); the step count is `0x8011f368` (128 Hz units, a step on even
counts). The picture `0x800b4170` draws each view with `0x800b4024`; the view builder `0x80085a2c` fills a view struct
(pointer in `a1`) from the camera. A picture costs about 400,000-460,000 emulated cycles (a field is 566,121).
Original: at most one picture per step, up to 64 a second, so on a 60 Hz screen some are never shown; 122 of 901 race
fields had no new picture. In busy scenes the game does not fit a picture in every step (§10, P4-5).

Records (read-trace, `-DPSX_READTRACE`): car list `0x80110ca0` (null-terminated, at most 27): position +0xa0..+0xa8,
orientation +0xf0..+0x110. Camera: `0x80110578..80`, matrix `0x801105a0..c0`.

## 3. 60 fps (2026-12-06)

The NFS III method unchanged: inside the race only, CPU 4x and GPU 8x faster; the picture hook draws exactly one picture
per field (waiting in emulated time for the next field); what it shows is placed by time: the field's display time minus
3 steps, converted to a step position with tick times smoothed on a line. Car and camera state of the two steps around
it are blended into RAM for the picture only and put back after it.

New for this game: the step target is `tick - 2 x (steps + 1)`; its lag K was first the maximum over the whole race,
which includes the countdown, so pictures trailed by 8.8 steps. Now K is the maximum over the last 32 steps.

Evidence (`games/nfs4/tests/race_pad.txt`, headless, `NFSC_TRACE_FPS60=1`):

| Measure (race fields 5400-6399) | Original | 60 fps |
|---|---|---|
| Pictures per field | 64 a second; 122 of 901 fields without a new one | exactly 1 (0 missing, 0 doubled) |
| Shown step position per field | | 1.054-1.073 steps; slack 0.15-1.39 |
| Held at the newest step / unblended / cuts | | 0 / 0 / 0 |
| Shown camera: mean change of the per-field motion | 24.0% | 1.0% |

Race unchanged (`NFSC_STEPDUMP`, RAM after steps 1000 and 1300): two Original runs identical; Original vs 60 fps and vs
60 fps + 16:9: car positions equal. Different: words the picture writes in the car records (+0xc8..+0xd4,
+0x1e8..+0x214, +0x864/+0x868, not written by the step), the picture's buffers, the stack, and step-written words
`0x8010f6f8..718`, `0x8014f8c8..e0`, `0x8014f928` (not explained; the positions are not affected).

## 4. Widescreen (2026-12-06)

Scaling row 0 of the camera matrix (`0x801105a0`) did nothing for the chase view. Instead the view builder's output
is scaled: in the picture only, its camera-space X row (struct offsets 0x0c, 0x10, 0x14, 0x30, 0x3c, 0x48, 0x54, 0x60,
0x6c, 0x78) by 3/4, plus `hw_set_wide_frames`. Checked on race pictures (bumper and chase view, 60 fps on and off): wider
view, both sides drawn, cars in proportion. Not checked on a real screen by anyone.

## 5. Settings rows

Display: Widescreen (Off / 16:9 / 16:10), Frame Rate (Original / 60 fps / 120 fps). Game: Skip Intro Movies, Fast Loading (§9). NeGcon: the default (gas on I) is right
for this game.

## 6. Gate (2026-12-06)

`games/nfs4/tests`: Start pulses through the menus from field 1000, Cross held from field 4000 (the race starts near
field 4900); 5,600 fields, shot at 5,400. `ctest` after the 60 fps and widescreen commit: determinism, smoke_hardware,
smoke_software, hw_smoke, bios_test: 5/5 pass.

## 7. Test pass (2026-12-06)

Scripted runs only:
- Intro movies, title, game setup, game options (audio, display, controller, memory card, user name, credits), track
  select, single race (Landstrasse); Triangle switches the camera (bumper, chase).
- Memory card: Options > Memory Card on an empty card says "no save file found"; Save writes "NFS: HIGH STAKES" (the
  card file holds `BASLUS-00826NFS4`); after a restart the save is listed with its animated icon, Load asks "are you
  sure", Save asks to overwrite. With a save on the card the boot takes about 2 s longer.
- NeGcon: I accelerates (90 km/h), II brakes and reverses (reverse gear, 19 km/h).
- Performance, hardware 4x, JINC2, MSAA 4x, 16:9, 60 fps, 1280x720 window on an M1 Pro, two runs of 150 s: a new
  picture on every race field after the start (fields 4916-8979 and 4916-9000; the race's first 30 fields, while it
  starts, show one picture); 0 doubled. GPU waits median 0.12-0.16 ms; over 10 ms only once, in run 1, in the menus
  (76 ms, a VRAM read-back right after the driver reported "exceeded compiled variants footprint limit"); run 2 max
  5.8 ms. 0 audio underruns.
- Installed from the DMG in a throwaway HOME (14 s), icon from `ZZZFE.VIV`'s `ztitle.psh`; the installed app raced
  (61 km/h at field 5600, 0 underruns); `dmg_no_game_code` PASS with the NFS4 folder installed.
- **On screen, by display present times** (after merging the adaptive present lead; `NFSC_TRACE_PRESENT=1`
  "shown id .. at ..", 120 Hz display, 1280x720 window, race from field 5000, 16:9, 60 fps, 4x, MSAA 4x): heavy settings
  (xBR, FXAA, sharpening and bloom High, Vivid) 3,941 gaps between new pictures, 26 not 2 refreshes (0.7%: 12 x 1,
  10 x 3, 3 x 4); JINC2 4,000 gaps, 11 not 2 (0.3%). The lead grew by one refresh once in each run. NFS II after its
  fix: 3.5-5.1% at heavy settings. 0 audio underruns. `ctest` 5/5 after the merge.
- Settings menu in a race: all six pages open and draw (Display, Graphics, Effects, Audio, Controls, Advanced;
  no Game page, this game has no game-specific rows); the run exits 0, 0 underruns.
- Software renderer (`renderer=software`), windowed: the race draws (shot at field 5400), 0 underruns.

## 8. Not done / not verified

- No play-test by hand; 60 fps and widescreen not seen on a real screen by anyone.
- Not run: tournament, special events, pursuit, split screen (the picture draws two views; the widescreen hook and the blend
  should cover both, not checked), replays, mirrors, link cable, other tracks and cars.
- Loading a save: the confirmation was reached; that the loaded data is in use was not checked.
- The unexplained step-written words in §3.

## 9. Remaster pass (2026-12-08)

All runs headless unless named windowed; scripted input `games/nfs4/tests/race_pad.txt`; throwaway HOME. The machine
was under other load: no wall-clock fps numbers, only counters and emulated fields.

**Widescreen HUD (16:9 and 16:10).** A race picture is several GPU lists (`NFSC_LIST_LOG`, fields 5399-5400): first five
2D lists, each opened by a 6-word environment packet (E3 E4 E5 E1 E2 E6), then the scene (9-word environment; every
packet differs between 4:3 and wide, the 2D lists are equal). The 2D lists: the minimap's map (drawing area a 45x48
box), the HUD (whole buffer: timer, gear and km/h, tachometer frame, music box, minimap frame), the tachometer dial and
needle (a 28x28 box), two empty ones. The list hook marks every packet of a 2D list. The hardware renderer narrows a
marked packet around its drawing area's centre, so a boxed list would stay at its 4:3 screen place instead of moving
with its frame; the hook moves the box's left edge out until the box is centred on the buffer (the GPU's copy of
the E3 word, put back at the next list). Nothing is drawn left of those boxes in the original (the map and the dial start at
the box's left edge), so the software renderer's picture is the same. The right edge, which clips, stays: up to
3 native pixels of the map texture beyond the box can show past the frame (not seen in the shots).
Shots (windowed, hardware 4x, field 5400): `nfs4_hud_4x3_16x9_16x10.png`. Not seen: the needle at low revs (the
widened box could show up to 5 pixels of needle left of the dial when it points almost straight up), split screen, the
pause menu in a race (its 6-word lists would be narrowed too). No mirror or cockpit view on PS1.

**16:10.** Race unchanged: step dumps at step 500 (widescreen 0, 0 again, 1, 2): the 7 cars' positions and orientations
are equal in all four; 1 car-record word differs (picture-written); 16:10 differs from 16:9 only in picture words.

**120 fps** (Frame Rate "120 fps", value 2; with `hw_present_mid`). The 60 fps blend is placed by time, so a second
picture per field is placed half a field earlier. First try: 90 pictures per 60 fields, because the game's picture
function returns at once (3 cycles, nothing drawn) while the GPU still draws the last one, even at the fastest GPU
speed (8x): every other field lost its first picture. The hook now waits 2048 emulated cycles and calls it again
(1,490 waits in a 6,400-field run, one per two fields). Result (`NFSC_MID_FORCE=1`, race fields 5,100-6,400):
`NFSC_FLIPS` 120 per 60 fields every second (60 fps: 60; Original: 56-65); 2 pictures in each of 1,000 fields; shown
position advances 0.521-0.538 steps per picture (64/120 = 0.533); 0 held, 0 unblended. Race unchanged: step dumps at
steps 500 and 800, Original, Original again, 60 fps, 120 fps: car positions and orientations equal (1 picture-written
word differs). Not verified: on a 120 Hz screen (headless only).

**DualShock analog: offered** (Controller row: Digital, NeGcon, Analog Pad (DualShock)). The runtime sent the sticks
swapped: `hw.c` put left X into Beetle's stick 0, which goes out first, where the DualShock protocol has right X (seen in
the game's pad buffer `0x801488ac`: `73 5A`, buttons, 4 analog bytes). Fixed in `hw.c` (`a[0..3]` in order; no game
offered the analog pad before, so nothing relied on the old order). NFS4 steers by degrees with the left stick: heading
after 160 fields of steering (race start, field 5560): centre 95.9 deg, x=96 122.6, x=64 167.2, x=0 234.3; full digital
Left 237.5. After the fix, car 0's X at step 800 with the stick from field 5400: centre 259, x=64 294, x=0 326. Left Y
and the right stick do nothing in the game; gas stays on Cross. The menus work with the analog pad.

**Skip intro movies** (Game page, default Off; Start, held 4 fields in 8 while MDEC movies play). Title screen at field
1,340 instead of 7,300 (Cross: 1,440); the Game Setup menu after the title is the same picture (2.2 % of pixels differ,
its animation); `[psx_hw] intro movies over at field 1591`.

**Fast loading** (Game page Off / 2x / 4x, default Off). The race load `0x800a4d1c` (track choice to countdown) and the
set-up `0x800a4a0c` run with CD data reads faster (`hw_set_cd_speed`). First race step: real 4,879, 2x 4,672, 3x 4,597,
4x 4,566, 8x 4,520 (the load starts near field 3,285: 1,594 -> 1,281 fields at 4x). Disc errors: every run prints only
the two boot messages it prints at the real speed (`CD timeout: CD_cw:(CdlNop)`, one `CdRead: retry`, both before the
race load); race state at step 500 equal at 1x, 2x, 3x, 4x and 8x. Only one race load per speed measured. The
memory card is not touched (the speed is only on inside the race load; not re-tested).
The title's "loading" is not the disc: about 300 fields of title music, a fixed 1.5 s wait (`0x80034938`, 192 ticks),
then the card probe (`0x8002752c`: each port polled up to 1 s while `0x800f07fc` says 6, busy), then front-end files
with 15-45 field gaps between reads. A global 8x drive moved the card probe only 54 fields earlier. Not changed.

`ctest` (build-nfs4, final build): 6/6 pass.

## 10. Play-test fixes (2026-12-08/09)

From the owner's recording `nfs4ps.mov` (findings P4-1 to P4-7). All runs headless unless named windowed; throwaway
HOME. New scripted race: **Hot Pursuit** on Landstrasse (the gate's pad script plus Down twice on the race-type menu,
fields 2420 and 2460): police are on the track; holding Cross the car crashes at race 0:30 and gets a police
"Warning" stop (fields 7313-7556, steps 2456-2713). The default race type is Test Drive (no police).

**P4-1, wrong views at camera cuts (60/120 fps).** Write/read traces over the stop:
- The picture, not the step, computes the camera matrix `0x801105a0..c0` (it writes it in almost every picture).
  It uses the camera mode `0x801105e4`: view in bits 0-7 (0x04 chase, 0x5a the next Triangle view, 0x79 the police
  scene, 0x20 before the start), a count in bits 8-15 that runs down by one per step after a view change, a flag in
  bit 27. `0x8013f140` is 1 while the police hold the car.
- The blend drew the camera position 3 steps back with the newest mode: at the end of the stop one picture looked into
  the sky from the stop's place (field 7554). The old cut test (8 m, a quarter turn) did not see it: the position had
  not moved.
- Fix (`games/nfs4/hooks.c`): the mode words (count masked off) are in the snapshot. A cut is any of:
  - a mode change between the two steps or the newest one;
  - a change of the car list;
  - a camera move over 3 m in one step (the chase camera's largest real move: 1.11 m in a 7,000-step race; the cuts
    measured 6.7, 27 and 60 m; 6.7 m passed the old 8 m test) or a matrix turn over a quarter.
  A cut picture shows the newest step as the game has it.
- Confidence check in the view builder `0x80085a2c`: a blended picture whose main view turns more than 30 degrees from
  the last picture (real turns: at most 7.4 degrees a picture, spins included) puts the newest step back and builds the
  view again from it. 0 failures in every run so far.
- After any newest-step picture (cut, failed check, or an Original picture of the frame-rate plan), the next pictures
  run at half speed until they are back at the lag: the shown step never goes back. The first version (hold the newest
  step until the blend passed it) showed A-B-A-B views at 120 fps after the stop's start, because the newest step
  keeps moving.

| Hot Pursuit race, fields 5000-12000 (7,001 pictures) | Original | 60 before | 60 after | 120 after |
|---|---|---|---|---|
| Single-picture view flashes (`ool`, banner rows left out) | 0 | 0 (the wrong view sits at a cut, so the scanner misses it: seen by eye) | 0 | 0 |
| Present trace (`present_stats.py --lag 1`): back / ahead of both | 0 / 0 | | 0 / 0 | 0 / 0 (13,702 pictures) |
| View order at the stop's end (Warning, overhead road, police car) | as the game | sky view instead of the road | as Original | as Original |
| Car positions and orientations at steps 1000-4500 (8 dumps) vs Original | | equal | equal | equal |

Shots: kept outside the repo. Not reproduced: the owner's long alternation during a stop
with the hand icon (our stop is a "Warning"); hypothesis 1 of the findings (a blend between two cameras) is what the
mode check now prevents.

**P4-2, the pause panel at 120 fps: a hook bug, not the presenter.** The race picture `0x800b4170` takes an argument
(a0): 0 draws the race; not 0 draws the pause panel and sets gp+0xe84, after which the next race call returns at once,
drawing nothing. The hook called it a second time in a field (120 fps and its "retry while it returns at once" loop)
without passing a0 again, so the second call drew the pause panel over the running race: headless at 120
(`NFSC_MID_FORCE=1`) the panel was in 6,996 of 7,001 race pictures, also on main. That loop's "returns at once"
was this flag, not a busy GPU. Fix: the hook passes the game's own a0 on every call; a pause-panel call is drawn once,
with no blend and no mid-field picture; the retry loop is gone. After: race pictures with the panel 32 of 7,001 at 120
(the same 32-34 false positives as Original: dark scenes); pause (Start at field 6000, Continue at 6300) panel in
299/298/301 of the pause pictures at Original/60/120. At 60 the first pause field shows one race picture without the
panel (Original shows one with an empty panel box there).

**P4-3, host late.** The hook uses the shared frame-rate plan (`hw_field_plan`, `hw_picture_tag`, ps1-shared). When the
plan says no picture (host late), the race loop still needs one, so it is drawn blended at the same lag; never the
newest step unblended. `NFSC_FORCE_LATE=1:5600-5800`: 60 -> Original at field 5607, back at 5861; 120 -> 60 -> Original
-> 60 (5861) -> 120 (5921); 0 back, 0 ahead, 0 flashes. `NFSC_FORCE_LATE=7` (whole race): the plan stays at Original;
0 back, 0 ahead.

**P4-6, lag.** Pictures held at the newest step (the blend asked for a step not yet computed), headless, 60 fps:

| Lag (steps) | Test Drive, 4,000 race fields | Hot Pursuit, 7,000 | Hot Pursuit at 120 |
|---|---|---|---|
| 1.5 | 1,235 | 2,390 | 598 |
| 2 | 1 | 0 | 9 |
| 2.5 | 0 | 0 | 8 |
| 3 (old) | 0 | 0 | 9 |

The 8-9 at 120 come after cuts (the half-speed catch-up). Default now 2.5 steps (39 ms; was 47 ms).

**P4-5, Original rate.** Game flips per 60 fields after the race start (`NFSC_FLIPS`, headless): Hot Pursuit 52-66
(64 in 63 of 111 windows), Test Drive 52-65. The owner's windowed recording read 40-52 with heavy picture settings and
23% repeated captures; that difference is not explained (not measured windowed here). Help text now says "up to 64 a
second, fewer in busy scenes".

**P4-7, picture checks (windowed, Test Drive start, fields 4960 and 5150).** The road is purple-pink and the walls
near white with Color Style Original, Bloom Off, Sharpening Off, at 1x without precise vertices too: the game's own
sunset colours, not the effects (Vivid only saturates them). No line across the car (Mercedes SLK) at 4x with precise
vertices or at 1x. Not checked: the owner's car (Diablo SV) in the chase view at race 0:42.

**Frame Rate row:** 60 fps proven headless (above). 120 fps is marked experimental in its help text: headless only, the
mid-field pictures are not in the headless dumps (software renderer), and no player has driven it on a 120 Hz screen.

**Mid-race switch Original -> 60/120 (2026-12-09).** Windowed, the overlay's apply path
(`NFSC_TEST_SET="6000:frame_rate=N"`), runs: Original, switched to 60 and to 120 at race field 6000, and 60/120 from the
start; present trace: 0 back / 0 ahead pictures after the switch; no crash or hang; step dumps every 50 steps.
Step-written words after the switch equal to Original except those the runs at 60/120 from the start also change (0
others). No fix needed.
