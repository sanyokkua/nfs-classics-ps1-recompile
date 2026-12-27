# Need for Speed: Porsche Unleashed (PlayStation): port log

Status: version 0.2.0. Partly tested: races were played; light strips can flicker in the far road; Evolution, Factory Driver and split
screen are not tested. 60 and 120 fps are experimental: motion can be uneven.

This log holds what is special for this game: each problem, its cause, the fix and the evidence. What all five games share is in
[Architecture](architecture.md). The engine is Eden Studios' own, so none of the hooks of the [other](PORTING-nfs1.md) [four](PORTING-nfs4.md) games
apply. Facts about the disc: [RESEARCH-nfs5.md](RESEARCH-nfs5.md). Settings: [settings-audit-nfs5.md](settings-audit-nfs5.md).

**How the numbers were made.** "Headless" is the game without a window (`nfs5-headless`), with the scripted buttons of
`games/nfs5/tests/race_pad.txt`: Start on the title, Cross through Quick Races > Race (3 laps, medium opponents) on the French Riviera, Cross held from field
4400. The scripted car stops at a wall after about 30 s; the opponents drive the whole race. A field is one picture of the television signal. A loop is one
turn of the race loop, a step one step of the race. Race state is compared at equal steps (`NFSC_STEPDUMP`), never at equal fields.

## 1. Disc and program

- The program is `SLUS_011.04` (378,880 B) with 17 code overlays, `CDEURO/BIN/*.BIN`. `games/nfs5/game.json` names them all with their SHA-1, and
  `mac/ps1_disc.py` checks them.
- The disc has 15 tracks: track 1 data, tracks 2 to 15 CD audio. The audio tracks are only counted (14 in the `.cue`). Their bytes are not hashed: rips differ in offset
  correction, and there is no code in them.
- The app icon comes from the player's disc: the loading picture `DEBUT.TIM`, a square of 170 from 161,25.
- Translated: 3,471 functions, 0 with problems, 55 jump tables. A few dozen entry points of the program are still interpreted; each is reached once and logged once.

## 2. Translating the program

| Problem | Cause | Fix |
|---|---|---|
| 17 code files share three addresses | game modes load at `0x80010000`, INGAME or OUTGAME at `0x80013000`, GAMEINIT at `0x801D3800`, each whole with its header of 0x30 bytes | "swapped" overlays in `engine/ps1/recomp/psxrecomp.py`: each is analysed with the program, its functions are `f_<addr>_<overlay>`, and a table is checked at each indirect call |
| Hang after "Size IN GAME" | the overlay's header does not show whether it is in memory: the game writes into it (at frame 3600 `0x80010004` = 0, `0x80010008` = "RACE"). RACE counted as absent and was interpreted, calling itself without end | the check uses two code words that no other overlay has at that address, and the function's first word |
| Crash at `0x83400008`; 136 call targets without a function | functions reached only through pointers built far from their use | `"prologue_seeds"` (starts after `jr ra` or `j` that open a stack frame), base+0x40, calls from other code files into an overlay, functions called only from overlays; 1 was left |
| Race drawing interpreted | the hand-written drawing loop `0x8005A9B4` jumps through a table of handlers (`0x800AB124`, 22 words; 5 of them in INGAME, one more set at run time). They end with `j` back into the loop | handlers listed in `"seeds"`. A function whose code reaches below its entry now starts at its entry; before, it ran the shared loop first. NFS II (1 function), NFS III (1) and High Stakes (11) had the same hidden fault |
| Jump tables not found | OUTGAME `0x80028FF8` loads its base before the loop; INGAME builds bases as `lui v0` / `addiu v1,v0,lo` | one entry in `"jump_tables"`; the finder follows `addiu D,S,lo` (9 more tables here, none in the other four games) |
| Stack overflow in the race | the handler `0x800144C8`, set at run time, was interpreted and called itself for each shape | listed in `"seeds"` |
| Functions without a stack frame, reached through pointers | 4 in INGAME, 1 in RACE | listed in `"seeds"` |

### Code that changes itself

**Problem.** Wrong textures, wrong models and floating parts in races.

**Cause.** The game rewrites 16-bit numbers in its own code at run time (`lui at,H; addiu at,at,L; ... sh a0,0(at)` into an `addiu`, `ori` or `lui`). The
translated code kept the disc's values. Examples at race frame 5001: 0x100 to 0xF0, 0x4000 to 0x2000, 500 to 30000, 0x1e to 0xe.

**Fix.** The translator finds such stores (within 8 instructions, also after a `div`/`mflo` or in the delay slot of a `jr`). The instructions they change read their number from
memory. There are 37 in the program (`0x8005af60` to `0x8005cac4`) and 74 in INGAME.

**Evidence.** Every code word that had changed in memory at frame 5001 is covered. Textures and models in races then looked as in a video of the PlayStation (by eye). `cpu_diff` (translated code against the interpreter): 0 functions of
the program differ; 1 in INGAME (`0x800205c0`), only in the value of a hardware timer. The other four games get the same C code as before.

## 3. Menus, threads and crashes

**The title froze.** A menu picture is shown by two callbacks: `0x800a2a54` uploads images and draws, `0x800a2ab0` clears the picture's pointer and starts the next one. The emulated graphics
chip takes an upload at once, so the second callback ran inside the first and the game drew a list at address 4 ("GPU timeout"). On the console the upload is slower. The hook puts the
nested call off with libgpu's own "callback due" flag (`0x800a7ef8`).

**The race load hung.** The race is loaded on a second thread, with the BIOS calls OpenTh, CloseTh and ChangeTh (B0:0E, 0F, 10). They are in `runtime/bios/psx_bios.c`, as threads with their own
stack (`tests/bios_test.c`).

**Crash at the start of the race.** The loading thread switches away inside an interrupt: the callback `0x800a2ab0` calls `0x800a1e30`, which copies the thread's saved registers, then ChangeTh
(`0x800a1dfc`). The main thread puts the copy back (`0x800a1d8c` to `0x800a1dc0`) before it switches again. On the console such a switch gives up the interrupt handler. Here the handler's frames went on with the wrong
registers. Now a thread that switched inside an interrupt returns from the outermost one, with its saved registers, when it runs again.

## 4. Race speed

| What | Address |
|---|---|
| Race loop | `0x80069258` |
| Race clock: value; function | `0x800c1ce8`; `0x8007a338` |
| Simulation | `0x8004e438`, `0x80038a64`, `0x800903fc` |
| Pad and pause | `0x800394fc` |
| Picture (INGAME); each view; showing it | `0x8004d738`; `0x8004da20`; `0x800a42a0`, `0x800a5740` |
| `PutDispEnv` | `0x8005fa8c` |

**Problem.** The race ran 1.4 times too fast, with 40 to 43 pictures per 60 fields.

**Cause.** The race moves on by 1/30 s with each picture and does not wait for the screen. The console needs two fields for a picture; the port is faster.

**Fix.** While INGAME is in memory, the hook on `PutDispEnv` waits as libetc's `VSync(2)` does, on libetc's own counters (`0x800ace10`, `0x800abce4`, `0x800abce0`) but without its timeout.
That timeout counts turns of a loop, about 0.81 field here, so the wait gave up early when a picture was done early in a field.

**Evidence.** 30 pictures per 60 fields and the race clock 30 a second. Loops 210 to 1800 take 2.000 fields each. No "VSync: timeout" after "Size IN GAME". Menus are not changed. About 130 such messages per boot
remain in the boot and the menus; they come from the game's own calls.

**Music.** The race plays a CD audio track ("PLAYING 9 : ACTIVATOR", read from sector 203,475); the menus play music from the sound chip.

## 5. 60 and 120 fps

### How it works

- The race still takes one step per two fields. At 60 fps each step gets one more picture, drawn first, with the moving things halfway between the previous step and this one. At 120 fps
  there are three more (1/4, 1/2, 3/4), two pictures per field, the second after `hw_present_mid`.
- **Only positions and directions move.** They are found in each step by their shape: PsyQ matrices whose rows are at right angles within 4 %, rows 2 and 3 of unit length within 4 %, row 1 0.5 to 2 times
  as long, translations below 2^22, valid in this step and the one before, not written by the picture. In a race these are 50 to 70: body and wheels of the four cars (nodes of 0x74 bytes, matrices at +0x08 and +0x28),
  the camera (`0x800c1dd8`, the camera struct +0x44, its view matrix +0x64) and a few objects.
- Directions turn as quaternions, not above 90 degrees (spinning wheels keep this step's turn). A jump of a position over 4096 keeps this step's value. Everything is put back after each extra picture.
- **Cut:** when the camera jumps over 2048 or turns over 30 degrees, the extra pictures show the step unmoved. The same when the player's car (pointer `0x800c1db4`) moved but was not
  found, or when the number of matrices changes too much. In the demo races 3,897 of 3,900 steps were moved, in a race 2,098 of 2,100.
- An extra picture needs a race clock that went up by one in this loop and the one before. So there are none before the start, in a pause, or in the first steps after a pause, a load or a change from Original.
- The game's own wait (`0x800b62f0`, 2 in a race) is lowered to 1 only while the pictures run, because the step reads it too.
- The emulated processor runs 4 times and the graphics chip 8 times as fast while the extra pictures are on.
- When the Mac is late, the shared frame-rate plan (`hw_field_plan`) steps down. 120 needs a locked 120 Hz screen; without one it is 60.

### Lessons: what broke

| Problem | Cause | Rule |
|---|---|---|
| Texture noise, crash (jump to `0x83010002`) when the next race starts | every word of memory that changed smoothly was blended, between the memory of two races; also step counters, a link of a graphics list, a packed byte field (`0x800d22b8`) | move only matrices; start again when the previous picture is not of the previous loop |
| The time before the start was shorter (race clock from loop 95 or 48 instead of 189) | extra pictures before the start | none before the clock runs; it now starts at loop 189 in all three modes |
| Start did not pause | the step that takes Start changes the race's state (`0x800b496c` 1 to 2, handler `0x800b4974`, flags `0x800bcfbc` 0x800 to 0x1810). The picture itself runs the pause panel: the extra picture opened it, the true one closed it | a step that changes these three words draws only its true picture |
| Every step one field early after a switch to 60 or 120 | the wait had no field of the last picture at Original; `0x800bab78` (libcd's timeout) and `0x800bab64` then differ by one | the field is noted at every Frame Rate |
| The camera followed more stiffly, and per-car sound values differed | the camera runs inside each picture (`0x80034ba8` the chase camera, `0x80033b34` its motion), so an extra picture ran it once more. The step reads the camera in `0x8008ffb4` | the camera's two structs (0x30 and 0xc4 bytes) are saved before each extra picture and put back after it |

### The race stays the same

Headless, Original, 60 and 120 fps to race clock about 34,000 (18.9 minutes), 169 dumps each, and 115 dumps at steps 185 to 1553:

- The world matrices of the four cars (player `0x800ea70c`, opponents `0x800f885c`, `0x80104860`, `0x80110b38`) are equal to Original at every dump.
- The opponents' lap records (`0x800fa878`, `0x800fa87c`) change at the same steps with the same values: race clock 8891, 16763 and 24634 for the 3 laps, and 32510.
- What differs is not the race:
  - four records at `0x800e86b4` (stride 0x5e0) with the shapes of the two picture buffers, in the other order;
  - the voices of the sound chip (table `0x800c5a80` and its records; at 120 fps also `0x800f8e14`). Which voice is free depends on when earlier sounds ended. The faster processor alone gives the same words and values;
  - the CD position `0x800bab60/64` and the queue position of libgpu `0x800a8018/1c`: timing.

### Other checks, headless

| Check | Result |
|---|---|
| New pictures in fields 5000 to 7000 | Original 1,001, 60 fps 2,001, 120 fps 4,002; 0 back, 0 ahead of both neighbours |
| Each extra picture against the true ones around it, fields 4700 to 5300 | no car missing or out of line in 282 (60 fps) and 843 (120 fps). By mean difference 1 and 7 are not between their neighbours; at 60 fps it is a wall texture beside the car |
| Demo races, 20,000 fields, camera cuts and two loads | no crash, no stall |
| Start in a race | the race clock stops at 534 at all three rates and goes on after the second Start |
| 120 chosen in the pause menu | 13,802 pictures in fields 8000 to 14900, 0 back, 0 ahead |
| Restart Race with 60 chosen there | starts at clock 0; 5,901 pictures, 0 back, 0 ahead |
| Graphics list in use when the next picture starts | at 60 fps 2,447 of 3,000 pictures, at 120 fps 5,958 of 6,000; none builds the list that is being read |

## 6. Widescreen

**The view.** The camera's view matrix (camera struct +0x64) gets its X row scaled for the screen's shape by `0x80097658`, with the factor at `0x800b6070` (about 1.318). The hook makes the
factor 3/4 as large for 16:9 and 5/6 for 16:10 while INGAME is in memory. Projection and culling use the same matrix.

**The race display (top bar, dials, map).** A race picture is one list of about 3,100 packets. Its first drawing area (0 to 319) opens the 3D view. From the second one on (10 to 309, centre 160) every packet is equal at 4:3 and
wide: this is the 2D part. The hook `hud_list` marks those packets, and the renderer draws them narrower, so they keep their 4:3 shape and place. The minimap has a drawing area of its own (x 20 to 54, or 340 to 374 in the other
buffer); its frame, a sprite of 40x50 at x 18, is drawn before it with the full area. The renderer narrows both around the middle of the picture, so they stay together. In a headless run at 16:9,
275 to 292 packets were marked per picture.

**Digits at the left edge.** The game parks a panel of 2D digits just left of the picture. Drawn narrower for 16:9, its last digits came into view. The renderer leaves out 2D that lies completely outside the console's
drawing area (`WideMap::hides`).

**Evidence.**

- The race pictures of this version at 16:9 show the top bar, dial and map whole and in their frames ([town](screenshots/nfs5/02-gameplay-town.webp), [square](screenshots/nfs5/03-gameplay-square.webp)).
- Steps 100 to 400: camera and car nodes are equal at 4:3, 16:9 and 16:10. In the globals (`0x800a8000` to `0x800c7000`) 16:10 differs from 4:3 in the same 10 to 12 words as 16:9: picture counters and timers. 221 to 430
  words differ only at 16:10. Of these, 6 to 13 lie away from the words that 16:9 changes; four of them, at `0x8000857c` to `0x800085b4`, are not identified.

**Not checked:** pictures at 16:10 in this version, split screen, the other game modes. The game has no cockpit view.

## 7. Precise Vertices: strips in the far road (open)

**Problem.** With Precise Vertices on, thin light strips lie across the far road and change with every picture. The rear lights of a car ahead bend. With it off both are gone (the race in the harbour town, 8x, race time 0:02
to 0:04). Until this is solved, the way around it is **Precise Vertices** Off.

**Known.**

- Many rows of the road share one console pixel there, and the exact place of a corner is looked up by that pixel.
- The game projects the road one field before the cars. The table keeps a pixel's points of the newest field only: at pixel (149, 98) of field 4932 the road's corner is 13,132 deep, but only a car's point,
  6,236 deep, is left.
- When a picture is drawn, a part of the next picture's road is already projected.

**Tried, not kept.** A place of its own for each depth: some strips stay, and new light lines come. Points of all fields of a picture: the strips stay. So the lost point is not the whole cause.

## 8. Loading and movies

**Fast Loading.** `0x80092ec8` reads the sectors of one file (start `0x80092df0`; again after a disc error). It runs with a faster drive (`hw_set_cd_speed`); CD audio keeps its speed. Headless, 52 file reads each:

| Speed | 1x | 2x | 3x | 4x | 6x | 8x |
|---|---|---|---|---|---|---|
| Race load in fields | 824 (13.7 s) | 665 | 610 | 580 | 559 | 546 |

- No read was repeated and there were no disc errors, apart from one "CD timeout" at boot, which comes at 1x too.
- At 1x, 4x and 8x the race has its music and engine sound.
- The menus load faster too: the race is reached at field 4361 at 1x and 3879 at 8x. The menu offers 2x, 4x and 8x.

**Skip Logo Movies.** The EA logo starts at field 949 and the INTRO movie at field 1775; it runs over 90 s. The runtime presses Start, 4 fields in 8, while they play, until 20 s pass without a movie. The wait must be that long:
the INTRO movie begins 628 fields after the logo. The title comes at field 1860. The main menu uses the movie chip for its background, so Start is pressed there too for a while; it selects nothing.

## 9. Memory card

- Without a card the title says "NO MEMORY CARD INSERTED IN MEMORY CARD SLOT 1!".
- Save Options and Scores needs 1 block and ends with "SAVE COMPLETED". The card file then holds `BASLUS-01104GAME`.
- After a restart the game says "load completed".

## 10. Controllers

**NeGcon.** Button I (right trigger) accelerates: 32 mph 0.75 s after the start. Button II (left trigger) brakes and then reverses. Held through the countdown it puts the gearbox in R and the car stays at 0 mph; the Square button of the
digital pad does the same. The runtime clears L1, L2 and R2 for a NeGcon, because a real one never sends them.

## 11. Checks of this version

| Check | Result |
|---|---|
| Headless race against version 0.1.0 | hash `0d18514246874adb` and 3,057,606,406 cycles in both |
| Sound of that race against 0.1.0 | equal, sample by sample |
| New game pictures a second in the last 20 s of a race; M1 Pro, full screen, 3x, 16:9 | Original 29.7 to 31.8 (mean 30.0), 60 fps 59 to 62 (mean 60.0), 120 fps 120; 0 sound gaps. Measured before the last corrections to the picture |
| The same with heavy settings: 60 fps, 8x, xBR, MSAA 2x, Bloom and Sharpening High, FXAA | about 60 pictures a second |
| Installer: install, start, Rebuild, Remove, update from 0.1.0, a wrong disc | pass; card and settings kept |
| Test numbers (`games/nfs5/tests/gate.cmake`) | 5,400 headless fields; the window test takes its picture at field 5,200 |

## 12. Not tested, open

- The strips in the far road (section 7).
- Motion at 60 and 120 fps can be uneven. The cause is not known.
- Not run by script: the player's own finish and the results screen at 60 and 120 fps.
- Not tested: Evolution, Factory Driver, Chase, Capture the Flag, Time Battle, split screen.
- With no button pressed, the demo stops on the BATUS screen after the first demo race. It does so at Original too.
