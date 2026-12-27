# Need for Speed: High Stakes (PlayStation): port log

Status: version 0.2.0. Partly tested: races were played; tournaments to the end and split screen are not tested. 60 and 120 fps are
experimental: motion can be uneven.

This log holds what is special for this game: each problem, its cause, the fix and the evidence. What all five games share is in
[Architecture](architecture.md) and in the logs of the first three games ([1](PORTING-nfs1.md), [II](PORTING-nfs2.md),
[III](PORTING-nfs3.md)). Facts about the disc: [RESEARCH-nfs4.md](RESEARCH-nfs4.md). Settings:
[settings-audit-nfs4.md](settings-audit-nfs4.md).

**How the numbers were made.** "Headless" is the game without a window (`nfs4-headless`), with the scripted buttons of
`games/nfs4/tests/race_pad.txt`: Start pulses through the menus from field 1000, Cross held from field 4000. A field is one picture of the
television signal, 566,121 cycles of the emulated processor. A step is one step of the race. Race state is compared at equal steps (`NFSC_STEPDUMP`), never at
equal fields: the race starts at another field when a setting changes.

## 1. Disc and program

- The disc starts `SLUS_008.26` (30,720 B). It is only a loader: it runs `cdrom:nfs4.exe`.
- The program that is translated is `NFS4.EXE` (1,245,184 B). The front end is the overlay `FRONT.BIN` (281,048 B).
- `games/nfs4/game.json` names all three with their SHA-1. `mac/ps1_disc.py` finds the game by the loader (`boot_sha1`), then checks
  `NFS4.EXE` (`exe_sha1`) and `FRONT.BIN`.
- The app icon comes from the player's disc: picture `ztitle.psh` in the archive `ZZZFE.VIV`.
- Translated: `NFS4.EXE` with `FRONT.BIN` at `0x80010000`: 3,512 functions, 52 jump tables, 0 problems.

## 2. Start of the game

| Problem | Cause | Fix |
|---|---|---|
| Menus jump into zeros at `0x80010000` | the front end `FRONT.BIN` belongs into a region of zeros at the start of `NFS4.EXE` | `"overlays"` in `recomp.json`, base `0x80010000` (2,496 of 2,586 internal calls land on function starts) |
| Boot hangs in the game's pad driver (`0x80105ad4`, timeout helper `0x8010cc64`) | the driver times the pad port with root counter 2, which stayed 0. The emulated counters count only after a mode write; the game never writes one, and the runtime's BIOS does not either | the hook on the entry point `0x800e4c38` writes mode 0 to the three counters, then runs the game |
| Crash at boot: unknown BIOS call | A0:26, `tolower` | added in `runtime/bios/psx_bios.c` |
| Hang after loading, code interpreted | 7 switch tables that the translator does not find. For a base set far from the `jr` it gets only the `lui` half (`0x80050000`) | listed in `recomp.json` `"jump_tables"`; 25 more function starts in `"seeds"` |

Messages at boot that recover by themselves: `CD timeout: CD_cw:(CdlNop)` near field 500, `CdRead: retry` near field 900, `VSync: timeout`
during the movies. Their cause was not looked for.

**"Loading" at the title, about 15 s.** It is not the disc. The parts are about 300 fields of title music, a fixed wait of 1.5 s
(`0x80034938`, 192 ticks), and the memory card probe (`0x8002752c`: each port is polled for up to 1 s while `0x800f07fc` says 6, busy). After it come
front end files with gaps of 15 to 45 fields between reads. It is the same with a card inserted. A drive 8 times as fast moved the card probe only 54 fields
earlier. Not changed. Not compared with a console.

## 3. Race timing

| What | Address |
|---|---|
| Race loop | `0x800b7a20` |
| Simulation step, 64 a second | `0x800b754c` |
| Step count | `0x8011f368` |
| Timer tick, 128 a second, counted by the callback of root counter 2 (`0x800f4c84`) | `0x8013ef8c` |
| Picture; draws each view with `0x800b4024` | `0x800b4170` |
| View builder: fills a view struct (pointer in `a1`) from the camera | `0x80085a2c` |
| Car list, ends with 0, at most 27 pointers. In a record: position +0xa0..+0xa8, orientation +0xf0..+0x110 | `0x80110ca0` |
| Camera position; camera matrix | `0x80110578..80`; `0x801105a0..c0` |

- The loop runs the steps that are due, then draws one picture. A picture costs about 400,000 to 460,000 cycles, less than a field.
- So Original draws at most one picture a step, up to 64 a second. On a 60 Hz screen some are never shown, and 122 of 901 race fields
  had no new picture.
- Game pictures per 60 fields after the race start (headless, `NFSC_FLIPS`): Hot Pursuit 52 to 66 (64 in 63 of 111 windows), Test Drive 52 to 65.

## 4. 60 and 120 fps

### How it works

- Only inside the race. The emulated processor runs 4 times and the graphics chip 8 times as fast, so a picture fits into a field.
- The hook on the picture draws one picture per field (120 fps: two, the second after `hw_present_mid`) and waits in emulated time
  for the next field.
- What a picture shows is placed by time alone: the display time minus a fixed lag, converted to a step position with the timer ticks. The tick times are
  smoothed on a line, because the interrupt is taken a little late by a changing amount.
- Cars and camera of the two steps around that position are blended into memory for the picture only. The true values are put back after it. The
  race never reads the blended ones.
- Step p is due at tick 2p + K. K is the largest value of the last 32 steps. Taken over the whole race it includes the countdown,
  and the pictures trail by 8.8 steps.
- When the Mac is late, the shared frame-rate plan (`hw_field_plan`) steps down. The race loop still needs its picture; it is drawn blended at the same lag, never as the newest
  step.

### Lag

The lag is 2.5 steps, 39 ms. Pictures that had to hold the newest step, because the blend asked for a step not yet computed (headless):

| Lag in steps | Test Drive at 60 fps, 4,000 race fields | Hot Pursuit at 60 fps, 7,000 | Hot Pursuit at 120 fps |
|---|---|---|---|
| 1.5 | 1,235 | 2,390 | 598 |
| 2 | 1 | 0 | 9 |
| 2.5 | 0 | 0 | 8 |
| 3 | 0 | 0 | 9 |

The 8 to 9 at 120 fps come after cuts.

### Camera cuts

**Problem.** Wrong views for one picture at camera cuts. At the end of a police stop one picture looked into the sky from the place of the stop (field 7554).

**Cause.** The picture itself computes the camera matrix, from the camera position and the camera mode `0x801105e4`. A blended position of some steps ago was
drawn with the newest mode. In the mode word, bits 0 to 7 are the view (0x04 chase, 0x5a the next view with Triangle, 0x79 the police scene, 0x20 before
the start). Bits 8 to 15 count down by one a step after a change of view. Bit 27 is a flag. `0x8013f140` is 1 while the police hold the car.

**Fix.** A cut is any of these; the picture then shows the newest step as the game has it:

- the camera mode (without its count) or the police hold changes between the two steps or the newest one;
- the car list changes;
- the camera moves over 3 m in one step or its matrix turns over a quarter. The chase camera's largest real move was 1.11 m in a
  race of 7,000 steps; the cuts measured 6.7, 27 and 60 m.

Two more rules:

- A blended picture whose main view turns more than 30 degrees from the last one is built again from the newest step. Real turns were at most
  7.4 degrees a picture, spins included. This check never fired in the runs.
- After a picture of the newest step, the next ones run at half speed until they are back at the lag. The shown time never goes backwards. Holding the newest step instead shows
  views in the order A-B-A-B at 120 fps, because the newest step keeps moving.

**Evidence.** Hot Pursuit on Landstrasse, headless: the same buttons plus Down twice on the race type menu (fields 2420 and 2460). The car crashes
at race time 0:30 and gets a police warning (fields 7313 to 7556, steps 2456 to 2713). Fields 5000 to 12000, 7,001 pictures at 60 fps:

| | 60 fps | 120 fps |
|---|---|---|
| Views that flash for one picture | 0 | 0 |
| Pictures that go back / ahead of both neighbours (`tools/present_stats.py --lag 1`) | 0 / 0 | 0 / 0 (13,702 pictures) |
| Order of views at the end of the stop | as Original | as Original |
| Positions and orientations of the cars at steps 1000 to 4500 (8 dumps) against Original | equal | equal |

### The pause panel over the race at 120 fps

**Cause.** The picture `0x800b4170` takes an argument in `a0`: 0 draws the race. Another value draws the pause panel and sets a flag at gp+0xe84; the next race call then
returns at once and draws nothing. The second call in a field did not set `a0` again and drew the pause panel: 6,996 of 7,001 race pictures had it.

**Fix.** The hook passes the game's own argument on every call. A call for the pause panel is drawn once, not blended, with no second picture.

**Evidence.** The search finds the panel in 32 of 7,001 race pictures at 120 fps. These are false finds in dark scenes; Original has 32 to 34 of them. In a pause (Start at field 6000,
Continue at 6300) it is in 299, 298 and 301 pictures at Original, 60 and 120 fps. At 60 fps the first field of the pause shows one race picture without the panel; Original
shows one with an empty panel box there.

### The race stays the same

- Two runs at Original are identical. Car positions are equal at Original, at 60 fps and at 60 fps with 16:9 (steps 1000 and 1300).
- Words that differ: those the picture writes in the car records (+0xc8..+0xd4, +0x1e8..+0x214, +0x864, +0x868, not written by
  the step), the picture's buffers, the stack, and the step-written words `0x8010f6f8..718`, `0x8014f8c8..e0`, `0x8014f928`. The last group is not explained; the
  positions are not affected.
- At 60 fps (headless, race fields 5400 to 6399) there is exactly one picture per field, 0 missing, 0 doubled. The shown position moves 1.054 to 1.073 steps per
  field. The camera's motion changes by 1.0 % from field to field (Original: 24.0 %).
- Mac late, forced with `NFSC_FORCE_LATE=1:5600-5800`: 60 fps goes to Original at field 5607 and back at 5861; 120 fps goes to 60, Original, 60 (5861), 120 (5921).
  0 pictures back, 0 ahead, 0 flashes. Late in every 7th field for a whole race: stays at Original, 0 back, 0 ahead.
- Frame Rate switched from Original to 60 and to 120 at race field 6000: 0 pictures back, 0 ahead, no crash. After the switch, only those step-written words differ from Original that also
  differ in a run at 60 or 120 from the start.

## 5. Widescreen

**The view.** Scaling the camera matrix (`0x801105a0`) does nothing in the chase view. Instead the output of the view builder `0x80085a2c` is scaled, only inside the picture.
It is the camera's X row and its copies (offsets 0x0c, 0x10, 0x14, 0x30, 0x3c, 0x48, 0x54, 0x60, 0x6c, 0x78), times 3/4 for 16:9 and 5/6 for 16:10.
Projection, culling and clipping then all see one wider camera.

**The race display (timer, dials, map).** A race picture is several lists for the graphics chip. The 2D lists come first; each starts with an environment packet of 6 words (E3 E4 E5 E1 E2 E6). They are:

- the contents of the minimap (drawing area: a box of 45x48);
- the display over the whole buffer: timer, gear and km/h, frame of the tachometer, music box, frame of the minimap;
- the tachometer's dial and needle (a box of 28x28);
- two empty lists.

The scene follows, with an environment of 9 words. Between 4:3 and wide every packet of the scene differs, and the 2D lists are equal (`NFSC_LIST_LOG`, fields 5399 and 5400).

The hook marks every packet of the 2D lists, and the renderer draws them narrower, so they keep their 4:3 shape and place. For a box the hook also moves the left edge of
the drawing area out until the box is centred on the buffer, and puts the word back at the next list. In the original nothing is drawn left of these boxes.

**Evidence.**

- The race pictures of this version at 16:9 show timer, speed, dial, music box and map whole and in their frames
  ([village](screenshots/nfs4/02-gameplay-village.webp), [sunset](screenshots/nfs4/03-gameplay-sunset.webp)).
- The race is the same: at step 500 the positions and orientations of the 7 cars are equal at 4:3, 16:9 and 16:10.

**Not checked:** pictures at 16:10 in this version; the needle at low revs (the wider box could show a part of it left of the dial); split screen; the pause menu in a race, whose
lists have the same 6-word start and would be narrowed too. The game has no mirror and no cockpit view.

## 6. Precise Vertices: near walls and fences

**Problem.** Near walls and fences had badly bent textures (the house wall on the right, race frame 5574, 4x).

**Cause.** The game projects the corners of a polygon with its scene matrix. It cuts near polygons into smaller ones (`0x800c6970`, `0x800ca380`) in a view space
enlarged four times, and projects the new corners (`0x800c6014`) with an identity matrix. The position on the screen is the same, but the depth is four times as large. One polygon got corners
of both kinds. Measured by caller over a race picture: ratio 4.0 in these functions, 1.0 everywhere else.

**Fix.** `hw_precise_enlarged` divides the depth by four inside the two functions.

**Evidence.** The near house wall in the race picture of this version has a straight texture ([village](screenshots/nfs4/02-gameplay-village.webp)). The last picture and the cycle count of the headless race are unchanged: the simulation does not see the fix.

**Not a fault:** the road at the start of Landstrasse is purple and the walls are near white. These are the game's own sunset colors; they are there with the picture effects off too.

## 7. Loading and movies

**Fast Loading.** The race load `0x800a4d1c` (from the choice of the track to the countdown) and the set-up `0x800a4a0c` read the disc faster (`hw_set_cd_speed`). Music keeps its speed. The memory
card is not touched. Headless:

| Speed | Real | 2x | 3x | 4x | 8x |
|---|---|---|---|---|---|
| Field of the first race step | 4,879 | 4,672 | 4,597 | 4,566 | 4,520 |

- The load starts near field 3,285: 1,594 fields at the real speed, 1,281 at 4x.
- No disc errors beyond the two boot messages of section 2, which come at the real speed too.
- The race state at step 500 is equal at all five speeds. One load per speed was measured. The menu offers 2x and 4x.

**Skip Logo Movies.** The runtime presses Start, 4 fields in 8, while movies play before the title. The title comes at field 1,340 instead of 7,300. The Game Setup menu after it is the same;
2.2 % of its pixels differ, its animation.

## 8. Memory card

- An empty card: Options > Memory Card says "no save file found".
- Save writes "NFS: HIGH STAKES"; the card file then holds `BASLUS-00826NFS4`. Saving again asks before it overwrites.
- After a restart the save is listed with its moving icon. Loading asks "are you sure", then says "loaded successfully".
- With a save on the card the boot takes about 2 s longer.

## 9. Controllers

**NeGcon.** Button I accelerates (90 km/h). Button II brakes, then reverses (19 km/h). So the right trigger on I is right for this game.

**Analog Pad (DualShock).** The game steers by degrees with the left stick. Left stick up and down and the right stick do nothing; the accelerator stays on Cross. The menus work with it. The pad's answer in the
game's buffer `0x801488ac` is `73 5A`, the buttons, then right X, right Y, left X, left Y. The runtime must send the sticks in this order.

| Left stick X | Centre | 96 | 64 | 0 | D-pad left |
|---|---|---|---|---|---|
| Heading in degrees after 160 fields of steering | 95.9 | 122.6 | 167.2 | 234.3 | 237.5 |

## 10. Checks of this version

| Check | Result |
|---|---|
| Headless race against version 0.1.0 | last picture and cycle count equal |
| Sound of that race against 0.1.0 | equal, sample by sample |
| New game pictures a second in the last 20 s of a race; M1 Pro, full screen, 3x, 16:9 | Original 44 to 62 (mean 57), 60 fps 58 to 62 (mean 60.0), 120 fps 117 to 121 (mean 119.8); 0 sound gaps. Measured before the last corrections to the picture |
| Installer: install, start, Rebuild, Remove, update from 0.1.0, a wrong disc | pass; card and settings kept |
| Test numbers (`games/nfs4/tests/gate.cmake`) | 5,600 headless fields; the window test takes its picture at field 5,400 |

## 11. Not tested, open

- Not run: tournaments to the end, special events, split screen, replays, link cable, every track and car. The picture draws both views of split screen, so widescreen
  and 60 fps should cover both; not checked.
- Motion at 60 and 120 fps can be uneven. The cause is not known.
- The step-written words that differ at 60 fps (section 4) are not explained.
- The "loading" of about 15 s at the title is not compared with a console.
