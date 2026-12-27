# Road & Track Presents: The Need for Speed (PlayStation): port log

Status: version 0.2.0. Races are played, also at 60 and 120 fps. Not tested: tournaments to the end, split screen, the link cable, every track and car, replays at 60 fps, Macs other than an M1 Pro.

This log explains each problem of the game (USA disc, SLUS-00204) with its cause, its fix and the evidence. Every number is measured. Short facts and addresses: [game notes](games/nfs1.md). Disc and program: [RESEARCH-nfs1.md](RESEARCH-nfs1.md). Each setting: [settings-audit-nfs1.md](settings-audit-nfs1.md). How the parts fit together: [architecture.md](architecture.md).

"Field" is one screen period of the console, 59.826 a second. "Step" is one step of the race's simulation. "Headless" is the game without a window (`nfs1-headless`).

## Parts

| Part | Where |
|---|---|
| Recompiler, own code | `engine/ps1/recomp/psxrecomp.py`, settings for this game in `games/nfs1/recomp.json` |
| CPU side: interrupts, calls, interpreter for code that is not translated | `runtime/psx_cpu.c`, `engine/ps1/cpu/` |
| Console devices: GPU timing and software drawing, SPU, CD, MDEC, GTE, timers, pads, cards | `runtime/hw/`, `thirdparty/beetle-psx/` ([source and changes](upstream-patches/beetle-psx.md)) |
| BIOS calls in C, no BIOS file needed | `runtime/bios/psx_bios.c` ([source and changes](upstream-patches/pcsx-rearmed-bios.md)) |
| Metal renderer and picture effects, own code | `engine/ps1/gpu/`, `engine/ps1/host/` |
| Window, pacing, sound, controllers, settings | `runtime/host/`, `overlay/` |
| Hooks and settings of this game | `games/nfs1/hooks.c`, `games/nfs1/main.c` |

`tools/psxdisc.py` reads files out of a disc image. The installer checks the program by the SHA-1 in `games/nfs1/game.json`.

## Recompiler

- Function starts: the entry, every `jal` target, `lui/addiu` pairs and data words that point just behind a `jr ra` with its delay slot, and the seeds in `recomp.json`. A start whose flow reaches an invalid instruction is data and is dropped.
- One C function for each start. `jal` is a C call, `jr ra` a return, `j` to another start a tail call, `jr reg` a jump table `switch` or `psx_dispatch()`.
- Branch delay slots: the condition first, then the delay slot, then the jump. Load delay slots: the next instruction sees the old value; `lwl`/`lwr` merge with the pending load.
- The trap codes of MIPS II (SPECIAL 0x30 to 0x36, written after signed divides) count as `break`.
- One cycle for each instruction. Events are looked at on backward branches.

Result for this program: 1,837 functions, 0 with problems, 34 jump tables, 5 C files at `-O1`. No function runs in the interpreter in a race. The program calls 44 BIOS functions through small stubs.

Two patterns needed work:

| Problem | Cause | Fix |
|---|---|---|
| Five functions ran in the interpreter (`0x800aac34`, `0x800aac90`, `0x800ab0e8`, `0x800ab850`, `0x800ab9b8`) | their jump tables take the base through moves (`addu D,idx,B; addu E,D,zero; lw rX,0(E)`) | `find_jump_table` follows the base through `addu` |
| `0x80010160` was not translated | a branch with `jr ra` in its delay slot whose target is `jr ra` too | the function returns at once, as in the interpreter: the caller's instruction at `ra` runs once. The R3000 would run it twice |

**Proof.** `tests/cpu_diff.c` runs every translated function and the interpreter from the same random state, and compares registers, HI/LO, RAM, scratchpad, GTE and every access to the hardware. 2 rounds: 2,771 the same, 0 different, 540 loop on both sides, 361 where one side crashed or ran out of time. The one-sided cases that were examined came from the test: random pointers run past 2 MB and wrap onto the code, so the interpreter runs overwritten instructions and the translated code does not.

## Frame rate and game timing

The race is a fixed step on a timer. It does not depend on the speed of the processor or the graphics chip.

- Root counter 2 interrupts at 200 Hz; the handler `0x800178e8` counts. At every second interrupt (100 Hz) it ticks `0x800dc254` and runs a fractional divider (`gp+4792/4796`, reload values `0x800dc520`/`0x800dc524`). When that runs out, `0x80017838` raises the **sim tick** `0x800dc1c4`.
- The divider comes from a table chosen by `0x8010d2f0` (set in `0x80017a44`/`0x80017b00`):

| `0x8010d2f0` | Divider | Rate |
|---|---|---|
| 0 | 3,4 | 30 Hz |
| **1, used by races** | 3,3 | **33.3 Hz** |
| 2, used when `0x8010d1c4 & 8` | 3,2 | 37.5 Hz |
| 3 | 2,3 | 42.9 Hz |
| 4 | 2,2 | 50 Hz |
| 5 | 2,1 | 60 Hz |

- Nothing else reads `0x8010d2f0`: the physics does not know the rate, so a faster mode only makes the game faster.
- The race loop `0x8001819c` (outer loop `0x8001838c` to `0x8001893c`) takes the target `gp[0x44]` from the sim tick, runs steps (`0x80017ff4`) until `gp[0x40]` has caught up (more than 15 behind: it starts again), then renders once (`0x80048574`). Between ticks it spins, about 7,000 times a picture.
- In 200 fields of a race the render takes 46 M cycles and the steps 2.1 M. About 40 % of the CPU is used.

So the original shows 33.3 pictures a second on a 60 Hz screen, in an uneven pattern of 2, 2, 2, 2, 1 fields. Locking it to 30 would slow the game by 10 %. The default therefore stays **Original (33 fps)**: the console's step at its exact speed.

**The game's own delay.** In the Game Mode menu a press at field 2200 shows a new picture at 2202. Changing to another screen is the game's own animation of 25 fields.

## 60 and 120 fps

The setting **Frame Rate** adds pictures between the steps. The race itself runs as at Original. Code: `games/nfs1/hooks.c`. It is active only in a race with a single view (`0x800db4e4` = 0).

### How it works

- After each step the hook keeps what the render reads, for the last three steps. For each car (`0x8010c720[i]`, count `0x8010d1d4`): position +0x00 to +0x08 (16.16), angles +0x0C to +0x14 (24 bits, they wrap), steering +0x18, matrix +0x24 to +0x44, body roll and pitch +0x368/+0x36C, bounce +0x42C/+0x430, track slice +0x48 and distance along it +0x3A0. For the camera (`*0x800f7e24`): position +0x14 to +0x1C, angles +0x44 to +0x4C, track slice +0x3C.
- The step that leaves the counter `gp[0x40]` at k runs after tick k + 1, so its time is that of tick k + 1.
- Every picture has a fixed place in time: its field, minus one step and half a field. The state at that time is blended from the two kept steps around it, written into RAM, rendered, and the true values are put back. A time outside the kept steps gives no new picture.
- Slices are not blended: they come from the nearer step.
- The camera and the car it follows blend as one group. A change of view, another followed car, a reset after a crash or a jump of more than 8 m is a cut: the newest step's own picture once, then no new one until time has passed it. No picture ever goes back in time.
- After each blended picture the hook checks the drawn camera against the two steps (0.25 m) and its distance to the car (0.5 m). A failure puts the pictures of that step on the nearer step. There were 0 failures in the runs below.
- The render swaps its buffers itself (DrawSync, PutDispEnv, DrawOTag) and never waits for a field, so each render is a new picture. While it waits, the hook calls the streaming service `0x8006282c`, as the race loop does.
- A render costs about 0.7 field of the console's time. So at 60 and 120 fps a render counts a quarter of its CPU cycles, and the emulated graphics chip draws 2 times faster at 60 and 4 times faster at 120. Steps keep their real cost.
- 120 fps draws a second picture in the middle of each field. It needs the Hardware renderer, VSync on, and a screen whose refresh is locked at two for each field. Elsewhere it acts as 60.
- When the Mac is late in 8 of the last 60 fields, the frame rate goes down one mode for 2 s, longer if it happens again soon (up to 32 s), and comes back when the fields are on time. The rule is the same in all five games (`hw_field_plan` in `runtime/hw/policy.c`, `tests/fps_plan_test.c`).

### Problems and fixes

| Problem | Cause | Fix |
|---|---|---|
| Near road and roadside things jumped | the track slice was not kept, so an old position was drawn on the new slice's road | the slice comes from the nearer step |
| The player's car blinked, most in the near chase view | the distance along the slice (+0x3A0) was not blended. The chase camera is placed from it: at a change of slice it sat inside the car or a slice away | +0x3A0 is blended too, and across a change of slice moved on by the last advance. Near chase view: pictures without the car 13 of 100 before, 0 of 400 after |
| The race left Original's line, at step 994 of an 8-car race | the render raises `GP+0x858`, and the simulation reads it. Drawn once a field instead of once a step, it counted too fast | each step renders at least once. Each extra render sees the values that the step's first render saw (the counter and each car's render words +0x344 to +0x364, +0x394, +0x398), and they are put back after it |
| Blinking lights and other counters would run too fast | the render counts them (`gp[0x1578]`, `gp[0x1608]`, `0x80105210`, `gp[0x410]`, `gp[0x928]`, wheel test `gp[0x90c]`/`[0x910]`) | saved and put back around every extra render |
| After a switch from Original to 60 or 120 in a race, one picture went back in time (step 881, then 880.05) | the game's own picture shows step `gp[0x40]`, one past the newest kept step | its time is that step's. After the fix 0 pictures back or ahead, at 60 and at 120 |
| Walls and road stretched over the view for one picture | the render splits large pieces near the camera (`0x80043414`, `0x80040554`). Each split takes a number from `GP+0x15A0`, and its new corners carry it so that neighbour triangles share them. With the number put back, a later picture took corners of the picture before | `GP+0x15A0` is never put back. Only the splitter reads it |
| A car beside the camera was missing for one picture | `0x800517d4` sorts the cars into the 35 slices ahead of the camera and does not draw one behind it. A car counts for the slice before its own while it is less than 2.6 m into it. Original has the same fault | in the added pictures a car in the camera's own slice stays in it. Original keeps the game's rule |

### Proof

**The race is the same.** RAM is written after equal steps (`NFSC_STEPDUMP`), and each car's record is compared with Original. In an 8-car race, 26 steps from 100 to 2600 at 60 and at 120: only the player's words +0x5CC and +0x5D4 differ, at 4 of the 26 steps. They are the wheel textures that the render chose last (`0x8004f370`). Compare at equal steps, never at equal fields.

**Pictures**, headless, with a change of view every 300 fields and steering pulses, fields 5300 to 9000:

| Race | Mode | Pictures | Cuts | Held | Back in time |
|---|---|---|---|---|---|
| Time trial | 60 / 120 | 4,414 / 8,807 | 26 | 31 / 83 | 0 |
| Head to head | 60 / 120 | 3,571 / 7,128 | 18 | 23 / 60 | 0 |
| Single race, 8 cars | 60 / 120 | 3,576 / 7,137 | 21 | 23 / 61 | 0 |

In the time trial (fields 5300 to 8999), 3,650 of 3,700 fields had two pictures at 120, with the same distance in time in 7,288 of 7,326 cases. At 60, 3,674 fields had one, with the same distance in 3,623 of 3,673.

**The two wrong single pictures**, headless. The value says how much one picture differs from the two beside it:

| Race | Original | 60 before | 60 after | 120 before | 120 after |
|---|---|---|---|---|---|
| One car, fields 4500 to 8000, worst picture | 454 | 2331 | 387 | 1213 | 383 |
| Eight cars, fields 5000 to 14000, worst picture | 726 | 2560 | 517 | 2248 | 517 |
| A car moved slowly past the camera (test build), pictures without it | 13 | 10 | 1 | 6 | 1 |

The one that is left is a car more than 5 m to the side, where the camera changes its slice for a single step. Original draws the same pictures as before both fixes (hash of the last picture `6709851b6420d73b`).

**On the screen:** 60.0 pictures a second at 60 fps and 119.9 at 120 fps, see [Speed](settings-audit-nfs1.md#speed).

## Widescreen

16:9 and 16:10 are on only inside the race function `0x8001819c`. Menus, loading screens and the car showroom stay 4:3. The camera's view gets wider: X is scaled by 3/4 for 16:9 and by 5/6 for 16:10 (`hw_wide_x`), and the picture is shown at that shape.

**The world.** Scaling only the GTE's projection is not enough. The game uses it for cars, gantries and signs. Track, terrain, roadside sprites and shadows are projected on the CPU (`OFX + x * recip(z) >> s`, OFX at `0x800dbec0`, table at `*0x800dbdf4`). With only the GTE scaled, 487 of 533 primitives of one field did not change: cars looked off the road and an oil derrick was cut in half. So the hooks scale X in camera space too:

| Hook | What it scales |
|---|---|
| `0x80045cc0`, batches of track and scenery | the X row of the matrix (+0x00, +0x0C, +0x18; 5th argument) and the X of the translation (4th argument), put back after the call |
| `0x800458ac`, one point (corners of the car's shadow) | the point's X, for the call |
| `0x800453fc` | the slope dx/dz that it leaves at `0x800f8658`, used to move points behind the near plane onto it |

The game's own clipping then works on the wider view: 591 primitives instead of 533 in the same field, the new ones at the sides.

**The 2D parts.** The game sends a race picture as one list for the graphics chip, in sections that each start with a drawing-environment packet (`E3`). A hook at the start of the transfer walks the list and marks packets:

| Part | How it is found | Drawn |
|---|---|---|
| 3D world | sections 1 and 2 | unchanged, the camera is wider |
| Rear-view mirror | the section with the 9-word environment packet, and the frame around it | narrowed to its 4:3 shape and place |
| Dashboard | from section 3 to the first 12-word `3C` packet | the middle keeps its shape, the outer part is stretched to the screen's edge |
| HUD, map, lap record | from that packet on | narrowed to their 4:3 shape and place |

Only the Hardware renderer uses the marks. With Software the HUD is stretched. `NFSC_TRACE_HUD=1` prints the counts, `NFSC_LIST_LOG` the packets.

**The mirror** is a view of its own. `0x8001a484` sets the centre of the projection: x 160 for the main view, 38 for the mirror. While it is not 160, the hooks do not widen the view, so the mirror's picture fits its frame. The frame is a textured quad from x 256 to 326; it is cut at x 320, where the 4:3 picture ends, so no gap opens.

**Round dials and vents.** By default the middle 60 % of each half of the dashboard keeps its shape. In the Lamborghini Diablo, the default car, the two round air vents (x about 230 to 260 of 320) lie outside of it. For that car (`0x8010d1fc` = 1) the hook keeps the ranges -96 to 64 and 88 to 176 from the middle, and the plain dash between them takes the stretch. The other seven cars keep the default: with the Diablo's ranges the Viper's tachometer and the 512TR's dash edge would lie in the stretched band.

**Proof.** The car records and the race clock (491 words) are equal at 4:3, 16:9 and 16:10 after steps 100 to 400. After steps 600, 750 and 880 the car record, the random numbers and the step counter are equal at 4:3 and 16:9; what differs are vertex records, packet buffers and the values named above. The shape of the vents was not measured in this version.

## Precise vertices

**Problem.** The console rounds every projected corner to whole pixels and keeps no depth for textures. At a high resolution shapes shake and textures bend.

**What the game hooks do.** Cars and some objects go through the GTE, which gives its exact values itself. The road and most of the world go through six functions on the CPU ([CPU projectors](RESEARCH-nfs1.md#cpu-projectors)). A hook on each repeats the projection in floats, with the reciprocal interpolated between two entries of the table. A result more than 2 pixels from the game's own is dropped. Points before the near plane are left out or put on it, as the game's function does.

**What the renderer does.** The exact place is noted under the screen word that the game puts into the primitive (`engine/ps1/gpu/precise.cpp`). Many points can share one word. All polygons with the same word get one place, that of the nearest point, so neighbours never come apart. For the depth, a polygon gets the points that were projected closest together in time.

| Problem | Cause | Fix |
|---|---|---|
| Lines of the background across the road in the mirror | the game cuts near road polygons into smaller ones, and an exact new corner missed the neighbour's edge by 0.1 pixel | such a corner is put onto that edge (`DrawList::join`). At field 4664, 4x, the line is gone |
| Guard rails bent at their posts | a rail's corner shared its pixel with a far point, and both exact places were dropped | the place and depth are chosen as described above. At field 4664, 4x, the rail is straight |

The remaining shake was not measured as a number. Very faint seams can be seen between tiles of the sky.

## Renderer

`engine/ps1/gpu/` gets every word that the game sends to the graphics chip and draws it with Metal at up to 8 times the size. The console's own graphics chip in `thirdparty/beetle-psx/` runs beside it at 1x: it keeps the timing, the interrupts and the picture memory that the game reads back. With **Renderer** on Software its picture is shown.

- **At 1x against the console's picture memory:** menu 0 of 122,880 pixels differ, movie 0, race 280 of 76,800 (0.36 %). Only texture coordinates that fall exactly on half a texel differ.
- **JINC2** drew rings in the dithered roof because filtered colors were cut to 5 bits. They are rounded now.
- **Effects** work on the finished picture (`engine/ps1/host/picture_shaders.h`). Sharpening comes before the scaling to the window: after it, rows that fall between two pixels show as fine lines.
- **Software** draws on the fast cores of the Mac. With one thread a race at 4x and 60 fps reached 65 fields a second without a window, with them 169.
- **Visible part of a line:** the console's race lines are 350 pixels long, with 14 black ones on the left and 16 stray ones on the right. The port shows the display range of GP1(06h): 320×240 in a race, 512×240 in the menus.

### Whole pictures

**Problem.** The race shows a new picture (GP1(05h)) as soon as it is done, in the middle of a field. The upper part of the screen then shows the old picture and the lower part the new one, on a console too. In a time trial there were 810 different field images for 502 pictures.

**What did not work.** Holding the switch back to the next field: the game draws into the old buffer at once, so the field showed a half-drawn picture (896 different images in 901 fields).

**Fix.** In Software, a field in which the picture changed is read again at its end from the buffer shown last (`GPU_PortRescanDisplay`). The Metal renderer takes its picture once, at the end of the field. `NFSC_TEARING=1` shows the original in Software. Proof in Software: 502 images for 502 pictures; 94 compared fields of menus and loading screens are unchanged.

## Pacing and sound

- **The clock.** A field is 566,121 CPU cycles at 33.8688 MHz, 59.826 a second. Pacing at 59.94 ran 0.19 % too fast and the sound queue overflowed (5 times in 75 s). The port paces by the end of each field.
- **A burst at the start.** The console's 1 s wait for the disc drive ends in about 58 fields at once. Paced by the CPU clock they all went out together: 10 sound packets lost behind a black screen. Paced by each field's own end: 0.
- **VSync.** With a screen of 60 or 120 Hz each field starts on a refresh. At 60.00 Hz the game then runs 0.29 % faster than the console, and the sound follows, by 2 % at most.
- **Delay.** The picture is handed over before the pacing waits. The other way round held it back by up to a field.
- **App Nap.** macOS slowed the game now and then and the sound broke. The port tells macOS that it is a latency-critical activity.

The window test of each renderer runs 85 s and allows 2 sound gaps (`tools/smoke.sh`). Both pass. The sound of a race and of the movies is, sample by sample, that of version 0.1.0.

## Loading

**Problem.** A race loads for 14 s behind a still picture. 65 % of it is a wait in `0x800142a8`, which loads one file: it starts a read and spins on the flag `0x800dbea8`, which the callback `0x8001427c` sets.

**Fix.** The drive reads twice as fast, only inside that function. A race loads in 10 s with 0 disc errors. This is **Fast Loading**, on by default.

**Why not faster.** At 3x and more a sector of the old read arrives after the game has started the next seek. The game's callback then asks `CdlGetlocL`, which fails (error 80h) while the drive has no valid header. At 2x this happens 0 times in a race load, at 3x 5 times; at 8x the game does not start. A real drive is never faster than 2x, so the game never meets this on a console. Making the drive faster everywhere is worse. A CPU 4 times faster during loads saves less than 0.5 s.

**Skip Logo Movies** presses Start in 4 of every 8 fields while a movie plays, until 20 s pass without one. The title comes at field 1140 instead of 5640. The Game Mode menu after it is the same picture (field 2820 instead of 7320).

## Controls

- The car starts in N and needs one shift up (R1) before it drives, also with an automatic gearbox. This is the game's own behaviour. It was not compared with a console.
- For scripts: Square (0x8000) accelerates, Triangle (0x1000) changes the view, R1 (0x0800) shifts up. Loading times move the race by some fields, so scripts that compare builds hold buttons by step (`NFSC_STEP_KEYS`).
- **NeGcon.** The game accelerates with button II: with one trigger held, II gives 92 km/h and I gives 0. So the port puts the right trigger on II (`host_set_negcon_gas(2)`).
- The game looks at the type of the controller only while a race loads. Plugging in a NeGcon later does nothing.
- A trigger that is put on Square also keeps its own row, R2, which shifts down: the car then stands in N with the engine at its limit. With R2 on **No button** it drives as with the X button.

## Saves

- **Problem:** saves never reached the disk. The BIOS code writes into the card's image in memory, but the card file was written only when the card device itself had counted a write. **Fix:** the BIOS code marks the card, and a marked card is always written, 2 s after the last write and when the game quits (`runtime/hw/hw.c`).
- The new file is written beside the old one and then takes its place, so a full disk leaves the last good card (`tests/card_file_test.c`).
- Round trip in Options > Memory Card, headless: Save Records on an empty card gives "RECORDS SAVED" and the entry `BASLUS-00204`; after a new start Load Records gives "RECORDS LOADED"; an empty card gives "RECORDS NOT FOUND". It was made before the file was written beside the old one, and not repeated.
- The game uses the BIOS's file calls for the card (`bu00:` open, read, write, firstfile, nextfile, format) and its events. A BIOS replacement must cover card events, not only memory and interrupts.

## Installer

The installer copies the disc image, translates the program, compiles it and makes the app ([mac/README.md](../mac/README.md)). The app's icon is made on the player's Mac from the disc's title picture (`ZTITLE.PSH`, entry `lay3`), cut to a square; the installer holds no picture of the game. Checked for this game: a fresh installation, an update from 0.1.0 with card and settings kept, Rebuild and Remove. These ran without the installer's window.

## Own versions of the console parts

`engine/ps1/` also holds own versions of the console's devices and BIOS calls. They are off in the released game. `-DNFSC_OWN_HARDWARE=ON -DNFSC_OWN_BIOS=ON` builds the game with them only.

| Compared with the default build | Result |
|---|---|
| A race with buttons by step, with steering, braking and wall hits | the car's record is equal bit for bit at 69 points over 1360 steps |
| Menus and movies, fields 500 to 3000 | every compared picture is equal, pixel by pixel |
| The same input twice, 5000 fields | the same picture and cycle count |

- With them a race loads about 1.9 s sooner.
- Their drive first sent sectors at 8 times the speed before the game had taken the last one: 2,782 disc errors in 4,500 fields. Now the next sector comes early only when the last one was read: no errors in 4,200 fields.

## Tests

With `-DNFSC_TEST_DISC=<disc.cue>` `ctest` also runs the game ([development.md](development.md#tests)):

| Test | What must hold |
|---|---|
| `determinism` | headless, 3000 fields with `games/nfs1/tests/race_pad.txt`, twice: the same last picture (hash `2ea0755af4f89a5b`) and cycle count (1698915241) |
| `smoke_hardware`, `smoke_software` | in a window for 85 s: the race start at field 4700 is not black, at most 2 sound gaps, a clean end |

Useful switches of the headless game: `NFSC_PEEK` prints RAM words, `NFSC_WATCH` names the function that changed a word, `NFSC_FLIPS=1` counts the game's pictures, `NFSC_RAMDUMP` writes the RAM at a field.

## Open

- Not tested: the points in the status line above.
- 60 and 120 fps are off in split screen, and the HUD is stretched there in widescreen.
- The dashboards of the seven other cars were not checked one by one for round parts in the stretched band.
- Medium levels of the effects, some rows of the menu and the speed at high scales with xBR are not measured: [settings-audit-nfs1.md](settings-audit-nfs1.md).
