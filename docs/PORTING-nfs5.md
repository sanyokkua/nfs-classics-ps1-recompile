# Need for Speed: Porsche Unleashed (PlayStation): port log

NFS Porsche Unleashed (PS1, SLUS-01104) on the same recompiler, runtime and installer as NFS1-NFS4 (`PORTING-nfs1.md`
to `PORTING-nfs4.md`). Only what is new or different for this game is here. Every number is measured.
Status: boots through the movies, title, menus, memory card and a race with CD audio music (headless, windowed,
installed from the DMG); the race runs at the console's pace (30 pictures a second); 16:9 and 16:10 races with the HUD
in its 4:3 shape; 60 and 120 fps races (blended between the 30 Hz steps); fast loading; in the installer. No play-test by
hand.

## Sources

The same pins as NFS1. Disc: PlayStation, USA, SLUS-01104, 15 tracks (track 1 data, tracks 2-15 CD audio). The
executable `SLUS_011.04` (378,880 B) and its 17 code overlays `CDEURO/BIN/*.BIN` are checked by SHA-1 in
`games/nfs5/disc.json`; the audio tracks by count (14). Research: `RESEARCH-nfs5.md`. A different engine (Eden Studios),
so none of the earlier games' hooks apply.

## 1. Bring-up (2026-12-06)

| Step | Problem (evidence) | Fix |
|---|---|---|
| Overlays | 17 code files at three shared bases (game modes at 0x80010000, INGAME/OUTGAME at 0x80013000, GAMEINIT at 0x801D3800), loaded whole with their 0x30-byte Metrowerks header | psxrecomp "swapped" overlays: every overlay analysed with the executable, functions `f_<addr>_<overlay>`, a table of overlay functions checked at dispatch (two code words of the overlay and the function's first word must be in RAM) |
| Residency key | first key was the header's first two words; the game writes into the loaded mode overlay's header (at frame 3600 `0x80010004` = 0, `0x80010008` = "RACE"), so RACE's code was never "resident" and ran in the interpreter, recursing (hang after "Size IN GAME") | two code words per overlay that no other overlay has at that address |
| Missed functions | crash at 0x83400008; 136 static dispatch targets without a function | `prologue_seeds` (starts after `jr ra`/`j` that open a stack frame), base+0x40, calls from other code files into an overlay, executable functions called only from overlays; then 1 left |
| Title froze | GPU timeout, `DrawOTag(4)`: the second DrawSync callback ran nested inside the first because our GPU takes a VRAM upload at once | hook: the nested call is put off (libgpu's "callback due" flag), as the console's slower upload does (`hooks.c`) |
| Race load stuck | BIOS B0:0E/0F/10 (OpenTh, CloseTh, ChangeTh) not implemented: the race is loaded on a second thread | HLE BIOS threads as coroutines (ucontext, own 16 MB host stack each), `tests/bios_test.c` |
| Race render in the interpreter | the executable's hand-written primitive renderer (0x8005A9B4) jumps through a table of handlers (0x800AB124, 22 words; 5 handlers in INGAME, one more installed at run time) that end with `j` back into its loop; none were functions | handlers seeded (`"<addr>_ingame"` seeds for one overlay); psxrecomp: a function whose code reaches below its entry now starts at its entry (it ran the shared loop first). Same latent bug fixed in NFS II (1 function), NFS III (1), NFS4 (11) |
| Jump tables | OUTGAME 0x80028FF8 (base loaded before the loop), INGAME tables built as `lui v0` / `addiu v1,v0,lo` | `jump_tables` entry; the finder follows `addiu D,S,lo` (9 more tables in NFS5, none in NFS1-NFS4) |
| Stack overflow in the race | the run-time handler 0x800144C8 interpreted, recursing per primitive | seeded |
| Leaf functions | 4 INGAME functions without a stack frame reached through run-time pointers, 1 RACE stub | seeded (`recomp.json`) |

Result: 3,471 functions, 0 with problems, 55 jump tables; the headless race runs at 620 frames a second (M1 Pro). The
addresses still interpreted are a few dozen executable entry points reached once (logged once each).

## 2. Game timing (measured 2026-12-06)

- The race steps 1/30 s per picture: the race clock (0x800C1CE8, from the GameShark list) counts pictures and is shown
  as clock/30 seconds. The race loop does not wait for the display.
- Before: 40-43 pictures per 60 fields, so the race clock ran 1.4 times real time (on screen: 7.08 s per 300 fields).
  A faster emulated CPU (`NFSC_CPI4=1`) or GPU (`NFSC_GPU_OC=3`) gives 45, not 60: the game is not waiting on CPU time
  alone.
- Fix: `PutDispEnv` (0x8005FA8C) waits `VSync(2)` while INGAME is resident (`hooks.c`). After: exactly 30 pictures per 60
  fields, the race clock +30 a second (frames 4620-5220: 0, 38, 68, 158, 248 at 60-field steps). Menus are unchanged.
- Music: the race plays a CD audio track ("PLAYING 9 : ACTIVATOR"; continuous reads from LBA 203,475, track 9's
  pregap); menus play SPU music. A headless WAV of the race has sound (RMS 3,000-4,700 per second in the race).

## 3. Memory card (2026-12-06)

The USA disc uses `BASLUS-01104GAME` (the executable also names the European `BESLES-02700*`). Without a card the title
says "NO MEMORY CARD INSERTED IN MEMORY CARD SLOT 1!". With a new card: "NO GAME OPTIONS PRESENT ON MEMORY CARD";
Options > Memory Card > Save Options and Scores: "requires 01 block(s), 15 free", "SAVE COMPLETED"; the card file then
holds `BASLUS-01104GAME`, and the next boot shows "LOADING DATA" with no error.

## 4. Gate (2026-12-06)

`games/nfs5/tests/race_pad.txt`: Start on the title, Cross through Quick Races > Race (3 laps, medium opponents) on the
French Riviera; Cross held from frame 4400 accelerates. `gate.cmake`: determinism 5,400 frames, window shot at 5,200.
`ctest`: determinism, smoke_hardware, smoke_software, hw_smoke, cd_image_test (new: multi-track discs), bios_test: 6/6
pass (222 s).

## 5. Installer (2026-12-06)

- `mac/import_disc.py`: the 15-track image is copied whole; the audio tracks are counted (`"audio_tracks": 14`, exit 5
  otherwise), their bytes are not hashed (rips differ in offset correction; no code in them). Overlays by base name.
- Icon: `tools/disc_icon.py` reads TIM pictures (4/8/16-bit); NFS5 uses the loading picture `DEBUT.TIM`, crop 161,25
  size 170.
- DMG 0.0.7 (`tools/make_dmg.sh`), `tests/dmg_no_game_code.sh` with the NFS5 folder: PASS (950 code windows from 18
  code files). Installed from the DMG in a throwaway HOME (`NFSC_NO_UI=1`, `NFSC_IMPORT_ISO`): exit 0; the installed
  app's windowed smoke run reaches the race (capture mean 131.0, hardware renderer).

## 6. NeGcon (2026-12-06)

The default mapping (right trigger on I) is right for this game. Windowed runs with `controller=negcon` and one trigger
held from frame 4400: right trigger (I) 32 mph 0.75 s after the start; left trigger (II) puts the gearbox in R and the
car stays at 0 mph (7.45 s). The same runs give the race clock 6.70 s for 400 fields (6.67 s): real time.

## 7. Performance (2026-12-06)

Hardware renderer 4x, JINC2, MSAA 4x, 4:3, 1280x720 window, M1 Pro, 150 s (menus and race; `NFSC_TRACE_PRESENT`,
`NFSC_TRACE_LOAD`): in the race (fields 4900-8981) a new game picture every 2 fields 2,023 times, every field 28 times
(race start), every 3 fields twice; host work per field median 4.3 ms, worst 60-field window 11.3 ms (under 16.7 ms);
8,913 of 8,954 new presents shown 16.7 ms after the previous one (60 Hz); 0 audio underruns. Not measured on a 120 Hz
display.

## 8. Polish round (2026-12-06, branch feature/nfs5-polish)

### Self-modifying code (race graphics)

The owner saw wrong textures, wrong models and floating parts in races (compared with a PS1 recording). Cause: the
game rewrites 16-bit immediates in its own code at run time (`lui at,H; addiu at,at,L; ... sh a0,0(at)` into an
`addiu`/`ori`/`lui`... word), and the recompiled code kept the disc's values. Seen at race frame 5001: 0x100 to 0xF0,
0x4000 to 0x2000, 500 to 30000, 5000 to 12000/30000, 0x1e to 0xe, 0 to 0x67c, 0 to 1.

Fix (psxrecomp): find such setters (the store within 8 instructions, after a `div`/`mflo` or in a `jr` delay slot
too); the patched ALU instructions read their immediate from RAM. Exe 37 targets (0x8005af60-0x8005cac4), INGAME 74.
Every code word changed in RAM at frame 5001 is covered. NFS1, NFS II, NFS4 generate identical code; NFS III finds 1
target in data (not in a function), identical code. `cpu_diff` (with `CPU_DIFF_OVERLAY=file:base` for an overlay's
functions): exe 0 differ; INGAME 1 (0x800205c0, a hardware-timer value only). Races now match the recording.

### Thread switch inside an interrupt (windowed crash at race start)

With the race drawn right, windowed runs crashed at "Size IN GAME" (interpreter entered at 0x8442dfac). The loader
thread yields from the GPU DMA interrupt: DrawSync callback 0x800a2ab0, 0x800a1e30 copies the thread's TCB registers
(the interrupted context) aside, then ChangeTh(main) (0x800a1dfc). The main thread puts that copy back into the
loader's TCB (0x800a1d8c-0x800a1dc0) before switching to it again. On the console the switch abandons the interrupt
handler (ChangeTh is a syscall: the kernel returns from the exception into the new thread). Our coroutine threads
resumed the handler's frames with the TCB's registers. Fix (`bios_ChangeTh`): a thread that switched inside an
exception returns from the outermost exception with its TCB's registers when it runs again. `ctest` 6/6.

### Widescreen

The view matrix (camera struct +0x64) gets its X row scaled for the aspect by 0x80097658 with the factor at
0x800b6070 (about 1.318 in 4.12). The hook scales the factor by 3/4 while INGAME is resident (projection and culling
use the same matrix) and shows the race at 16:9 (`hw_set_wide_frames` in PutDispEnv). Same frames 5000 and 5200 at 4:3
and 16:9: geometry reaches both edges, the near wall at 5200 is not cut. Settings row Display > Widescreen
(`NFSC_WIDESCREEN=1`). The HUD was stretched until 2026-12-08 (section 10).

### NeGcon brake

Holding II (left trigger) through the countdown leaves the car in R at 0 mph: game logic (II held at a standstill
selects reverse; digital Square does the same). Pressing II after the start brakes, then reverses. A gamepad's left
trigger also set the L2 bit, which a real NeGcon never sends; the pad now clears L2/R2/L1 for a NeGcon. Headless test
hook `NFSC_NEGCON_SCRIPT="frame:twist/I/II/L,..."`.

### 60 fps findings (used in section 9)

Race loop 0x80069258 (exe): pad, race clock 0x8007a338, simulation (0x8004e438, 0x80038a64, 0x800903fc), 0x800394fc
(pad/pause), then the picture 0x8004d738 (INGAME; views drawn by 0x8004da20, present 0x800a42a0). Read-trace
(`-DPSX_READTRACE`, `NFSC_RT=<loop>`) at a racing loop: the picture reads about 150 words the step changed, mostly
PsyQ MATRIX structs (3x3 4.12 halfwords + translation) inside 0x74-byte scene nodes (matrix at +0x28, world position
+0x1c..+0x24) on the heap, reached through pointer arrays (for example 0x800d1a18.., 0x80106620..) and exe globals
(0x800c4bd8 camera node, 0x800c4be0-e8, 0x800c4e40, 0x800c5098, 0x800c52f0), plus flag words (0x00038fff), buffer
toggles and the clock, which must not be blended. See section 9.

## 9. 60 fps (2026-12-06, branch feature/nfs5-60fps)

Each race step (30 a second) gets a second picture: the picture function 0x8004d738 runs twice, first with the
state halfway between the previous step and this one, then with the true state, each shown one field apart. The race
still takes one step per two fields.

- **What is blended, without listing every structure.** RAM is kept at the last three pictures (2 MB each). A word
  between 0x800a8000 and 0x801f8000 (data and heap: no code, which the game rewrites; no stacks) that changed is
  blended only if it moves smoothly: its change over this step is within half (plus 16) of its change over the step
  before, as one 32-bit number (change below 0x8000), else as two 16-bit halves (change below 0x800 each). Matrices
  (4.12 halfwords) and positions pass; flags that toggle, pointers and jumps fail and keep this step's value.
  About 700-900 words a step in a race.
- **Words a picture writes are never blended** (learned per race: RAM after the pictures against before). The first
  version blended a GPU ordering-table link of the other picture buffer while the GPU was still reading it: "DMA bus
  error", the race stopped.
- **Byte fields.** 0x800d22b8 holds four packed bytes, one counting down (04010703, 04010603, 04010503); a 32-bit blend
  wrote 0x83 into the low byte and the gear digit vanished from every blended picture (found by bisecting the address
  range with `NFSC_FPS60_RANGE=lo:hi`, headless dumps, white pixels in the gear box). A change in whole multiples of 256
  (32-bit or per half) is not blended.
- After the blended picture each blended word gets its true value back, unless the picture wrote it.
- **Pace.** The race present 0x800a5740 waits until a field counter reaches twice the byte at 0x800b62f0 (2 in a race),
  and gives the waiting time to the loader thread. With 60 fps the byte is 1 and PutDispEnv waits in emulated time
  until the next field (`VSync(1)` returned at once). The emulated CPU runs 4 times and the GPU 8 times faster while
  the race picture runs (as NFS III/4), so both pictures fit. Headless, 9,000 fields: 2,320 steps, every one exactly 2
  fields. Leaving the race puts the byte and the speeds back.
- **Pictures.** Headless field dumps: the blended field lies between its neighbours (sign posts, chevrons, the
  building edge halfway), HUD complete (gear digit in all 400 fields 4900-5300). Short-lived sparks can show at a
  blended position.
- **On screen** (`NFSC_TRACE_PRESENT=1` "shown id .. at ..", the built-in display at 120 Hz, 8.333 ms; hardware
  renderer, 16:9, race fields 4950-8990; a new game picture = a present where the game's flip count rose): run 1 4,025
  game pictures, 95.5% of the gaps 2 refreshes (87 x 1, 62 x 3, 27 x 4); run 2 4,040 game pictures in 67.3 s, 98.7% 2
  refreshes (25 x 1, 26 x 3). Host work per field average 4.8 ms, worst 7.0 ms (NFSC_TRACE_LOAD). 0 audio underruns.
  The same at 30 fps (Original): 2,025 pictures, 93.2% 4 refreshes.
- **Race speed unchanged**: 4,040 pictures in 67.3 s on screen = 2,020 steps = 30.0 steps a second (the race clock
  counts steps).
- Settings row Display > Frame Rate (Original / 60 fps (interpolated)); tests `NFSC_FPS60=1`, `NFSC_TRACE_FPS60=1`,
  `NFSC_FPS60_NOBLEND=1` (the extra picture without blending), `NFSC_FPS60_RANGE`.

## 10. Remaster pass (2026-12-08)

### HUD at 16:9 and 16:10

- A race picture is one GPU list of about 3,100 packets. Listed at race frame 5200 with widescreen 0 and 1
  (`NFSC_LIST_LOG`): its first drawing-area packet (E3/E4, 2 words; area 0..319) opens the 3D view, where every packet
  differs between the two; from the second one on (area 10..309, centre 160) every packet is equal: the 2D HUD (top bar
  POSITION/TIME/LAP, tachometer and speed, messages, minimap). `hooks.c` (`hud_list`, set as the GPU list hook in
  PutDispEnv) marks those packets with the widescreen mode, so the hardware renderer narrows them around the area's
  centre: 4:3 shape and place.
- The minimap has its own drawing area (x 20..54 in one picture buffer, 340..374 in the other: the two buffers lie side
  by side in VRAM); its frame (a 40x50 sprite at x 18) is drawn just before it with the full 2D area. With the earlier renderer
  version (narrowing around the drawing area's centre) the map and its frame came apart (map 30 px left of
  the frame). A first version rewrote X of the two E3/E4 words in RAM (frame section 17..57, map area narrowed to
  25..49 at 16:9) so both narrowed around the map's centre: map inside its frame at the wide place, shots below. The
  lead's renderer change in progress (gpu_hw.cpp: a marked packet in a box narrower than the picture is narrowed around
  the picture's centre, with its scissor) does this in the renderer, and would narrow the rewritten box twice, so the
  rewrite was removed: `hooks.c` only marks packets. The first version of that renderer change crashed (16:9/16:10
  windowed, after frame 4600, SIGSEGV in `GPU_HW::LoadVertices`: it flushed the batch after the vertex space was
  mapped); fixed, and the windowed 16:9 shot at frame 5200 shows the minimap and tach in their frames.
- Trace (`NFSC_TRACE_HUD=1`, headless 16:9, fields 4358-5300): 188 pictures before the start with 3 drawing areas (no
  minimap), 284 race pictures with 5; 275-292 packets marked per picture.
- No cockpit view in this game (chase and bumper views), so no edge fill. Single view only.
- Shots of the first version (windowed, hardware renderer 4x, same game frames 4600 and 5200 at 4:3 / 16:9 / 16:10):
  `nfs5_hud_start_4x3_16x9_16x10.png`, `nfs5_hud_race_4x3_16x9_16x10.png`, `nfs5_hud_minimap_16x9.png`.
  The windowed runs at 4:3 and 16:9 show race clocks 5.72 and 5.69 at frame 5200 (one step apart; windowed runs reach
  the race a field apart); headless runs at equal steps are equal (below).

### 16:10 race state

Step dumps (lead's run, steps 100-400 = race clock 0-211): the scene nodes (camera 0x800d1da8, 0x800d2218, 0x800d2290,
0x800d22e8, words +0x1c..+0x44) are equal at 4:3, 16:9 and 16:10; in the globals 0x800a8000-0x800c7000 16:10 differs
from 4:3 in exactly the words 16:9 does (10-12: picture counters and timers); 221-430 words differ only at 16:10, 6-13 of
them outside the clusters 16:9 changes (heap words next to them, and 4 words at 0x8000857c-0x800085b4 that differ by 1-2
between 16:9 and 16:10: not identified). The repeat run differs in 0 words.

### 120 fps

- `hw_present_mid()` (runtime, 2026-12-08). With Frame Rate 120 fps, a 120 Hz display (`hw_mid_wanted()`) and the
  race clock running, each 30 Hz step draws four pictures: the state 1/4, 1/2, 3/4 of the way from the previous step,
  then the true state, two per field. After the first picture of a field the hook calls `hw_present_mid()` and draws the
  second at once: PutDispEnv skips its one-field wait (`nfs5_mid_pic`) and the present 0x800a5740 finds its field
  counter (byte 0x800b6584, [gp-0x78ac]) already at 2. The blend is the 60 fps rule with the fraction q/4 (32-bit words,
  or two 16-bit halves). Without a 120 Hz display it is 60 fps.
- **Before the race clock runs, two pictures a step.** The time before the start depends on the frame rate: headless,
  the race clock starts at race loop 189 with Original, 95 with 60 fps, 48 with four pictures a step (fields 4728, 4546,
  4454). With four pictures a step from the first loop, the race then differed from Original (the camera node at race
  clock 400: 7228 against 7920). Cause not found: no RAM word counts pictures there (words changing 1/2/4 per loop in the
  three modes, put back after each extra picture: no change), and a faster CPU alone (`NFSC_CPI4=1`, Original) starts
  the clock even earlier. Existing 60 fps has the same shorter pre-start time (3.1 s instead of 6.1 s); not changed.
- **Race speed unchanged.** Headless with `NFSC_MID_FORCE=1`, 9,000 fields: in the race 120 game flips per 60 fields in
  every window (Original 30, 60 fps 60); 2,181 steps in fields 4600-8960 = 2.00 fields a step = 30.0 steps a second; each
  step is 2 fields with 2 pictures in the first and 2 in the second (2,227 fields with two pictures, by the trace).
- **Race state.** RAM at equal race clock (100, 200, 300, 400; dumps at loops 289.. / 195.. / 195..): the Original repeat
  differs in 0 words; 60 fps in 16,617-31,214 words, 120 fps in 17,694-32,258 (picture buffers, ordering tables, timers);
  the four scene nodes are equal in all three; in 0x800c0000-0x800c7000 60 fps and 120 fps differ in the same kind of
  words (the loop counters 0x800c1ce4/0x800c1cec, and 0x800c2618-0x800c2638 and 0x800c4ba0/4df8/5050 at some clocks,
  per-car values the pictures change).
- Not measured on a 120 Hz display (the windowed audit run of 120 fps ran at 60 Hz: 60 fps); no hand play.

### Skip intro movies

- Movies (`NFSC_TRACE_MDEC=1`): the EA logo at field 949 (MDEC until about 1147, then the Porsche licence picture), and
  the INTRO movie from field 1775, over 90 s long (still playing at 7200). Start ends it.
- The runtime first ended the intro phase 600 fields after the last movie, before the INTRO movie began (628 fields
  later); it now waits 1200 fields (runtime/hw/hw.c, 2026-12-08). Row "Skip Intro Movies" (Game page, off, Start):
  headless title at field 1860; windowed with `skip_intro=1`, title shot at 1900.
- The main menu writes MDEC too (animated background), so Start is also held there until 20 s after the last movie:
  it selects nothing. The menu then idles into the same loading screen at field 3720 as after two hand presses at
  1800/2000 (same picture).

### Fast loading

- 0x80092ec8 reads one file's sectors (start the read 0x80092df0: CdControl then CdRead 0x80065b90; wait with VSync;
  start again after a disc error); called by the file loader 0x80092f8c after 0x80092c94 found the file ("loading :
  <name>"). Hooked: `hw_set_cd_speed(nfs5_fast_load)` while it runs. `NFSC_FAST_LOAD=<factor>`,
  `NFSC_TRACE_LOAD_CD=1` (read starts per file).
- Headless, the scripted run to the race (52 file reads each): 0 retried reads and no disc errors at 1x, 2x, 3x, 4x, 6x
  and 8x (one "CD timeout" at boot in every run, also at 1x). Race load (end of the INGAME.BIN read to the first race
  picture): 824 fields (13.7 s) at 1x, 665 at 2x, 610 at 3x, 580 at 4x, 559 at 6x, 546 at 8x. The race reached at field
  4361 at 1x, 3879 at 8x (menus load faster too).
- CD audio keeps playing: race WAVs (60 fps, to frame 5400) at 1x, 4x and 8x have the race's music and engine (RMS 2,300
  to 4,600 per second over the last 15 s; "PLAYING 9" in each log).
- Row Game > Fast Loading: Off, 2x, 4x, 8x (key `fast_loading`, default Off).

## 11. Not done / not verified

- 60 and 120 fps (no longer experimental since 2026-12-09, section 13): no hand play; not seen on a 120 Hz screen;
  your own car's finish and the results screen not reached headless (the scripted car stops at a wall after about
  30 s; the opponents drive the whole 3-lap race).
- Widescreen in split screen and in the other game modes not checked; not checked on screen by hand.
- No play-test by hand; game modes other than Quick Race (Evolution, Factory Driver, Chase, Capture the Flag, Time
  Battle, two players) not run.
- Overlay settings pages: see section 10 and `settings-audit.md` (NFS5 section).
- The owner's exact 120 fps death (2026-12-08, texture noise 9.6 s after switching mid-race) was not reproduced
  headless or windowed; see section 12.
- "VSync: timeout" from the game's own VSync calls at boot and in menus (about 130 per boot) remain: libetc counts
  polling loops, and the emulated loop is faster than the console's (runtime CPU timing, not changed here).

## 12. Play-test 2026-12-08: 60/120 fps rebuilt (2026-12-09)

The owner switched to 120 fps in the pause menu at race clock 44.7 s; 9.6 s later the screen turned into texture
noise and the game never drew again.

**Reproduction.** Headless, the owner's case (Original to race clock 1,282, pause, 120 fps from the pause menu,
`NFSC_FPS60_AT=1600:2`, `NFSC_MID_FORCE=1`, 15,000 fields) did not break; nor did a windowed run with the owner's
settings (fullscreen, 16:10, 4x, MSAA 2x, FXAA, JINC2, 120 via `NFSC_TEST_SET` in the pause menu): the scripted car
stops at a wall in the town, so the town-to-hills part was not reached that way. The demo races (idle at the title:
AI-driven races on three tracks, with camera cuts) did break the 2026-12-08 blend: at 60 and at 120 fps the next demo's
first race step blended 5,636 words (a normal step: about 480) between the previous race's RAM and the new race's,
and the game jumped to 0x83010002 ("interpreter stopped", exit 134). Original and `NFSC_FPS60_NOBLEND=1` ran through.
Bisecting with `NFSC_FPS60_RANGE`: any of six heap ranges alone kills it (the whole new heap is "smooth" against the old
snapshots). Cause: the three RAM snapshots were reset only when the picture hook ran outside a race, and the hook does
not run in the menus between two races. The same happens to a player who starts a second race with 60/120 on. The
owner's single-race case has another trigger; by the same mechanism (unknown words blended: step counters such as the
race clock 0x800c1ce8 and 0x800bab78/0x800c1cec that step by 2 and got odd values; a word an interrupt or the loader
thread changes during the extra picture kept a value derived from the blended one) it is plausible, not proven.

**New mechanism** (`hooks.c`, "60 and 120 fps"):
- Only transforms move: PsyQ MATRIX structs found per step by shape (rows orthogonal within 4 %, rows 2 and 3 of unit
  length within 4 %, row 1 0.5-2x for the aspect-scaled view matrix, translations below 2^22, valid in this step and
  the one before), not written by the true picture. 50-70 a step in a race: the four cars' body and wheel nodes (local
  +0x08 and world +0x28 matrices of the 0x74-byte nodes), the camera (0x800c1dd8, the camera struct +0x44 and its view
  matrix +0x64) and a few objects. Rotation by quaternion slerp (not above 90 degrees: spinning wheels keep this step's
  rotation, their position still moves), row lengths and translations linearly. A translation jump over 4096 keeps the
  step's value. Everything is put back unconditionally after each extra picture; nothing else in RAM is written.
- Cut: the camera 0x800c1dd8 jumps over 2048 or turns over 30 degrees: the extra pictures show the step unmoved.
  Confidence: the player's body node (pointer 0x800c1db4) moved but was not found, or the count fell below half / rose
  over twice + 16: unmoved. Trace `NFSC_TRACE_FPS60=1`. Demo loop (3,900 steps, three tracks): 3,897 moved, 3 unmoved;
  race: 2,098 of 2,100.
- History: an extra picture needs the race clock to have advanced by one in this loop and the loop before, and the
  previous picture to be the previous loop's (`loops`). So none before the start, in pause, in the first two steps
  after a pause, a load, another race or a change from Original. 120 <-> 60 keeps the history.
- The row goes through `hw_field_plan(row, race clock)` (one mode down while the host is late, 120 only with a locked
  120 Hz display); `hw_picture_tag` labels every picture (step - 1 + q/4 for an extra one).
- The present's wait byte 0x800b62f0 is lowered to 1 only while the pictures run (the step reads it too).
- The time before the start: the race clock now starts at loop 189 in all three modes (it was 189 / 95 / 48).

**Start did not pause at 60/120 (found 2026-12-09 in the final check, fixed the same day).** The step that takes
Start sets the race's game state (0x800b496c 1 -> 2, its handler 0x800b4974 0x8004bd70 -> 0x80075fa4, flags 0x800bcfbc
0x800 -> 0x1810), and the race clock still advances in that step, so the history let its extra picture run. The
picture 0x8004d738 runs the pause panel itself: the extra picture opened it (writes to 0x800bfa2c-0x800bfe40,
0x800c1d68 and more) and the true picture of the same step ran it again and closed it (flags 0x1830, then 1/0x1800:
paused for one step). `NFSC_FPS60_NOBLEND=1` failed too, `NFSC_FAST_ORIGINAL=1` did not: the second picture call is
the cause, not the moved transforms. Fix: a step whose three state words differ from the previous step's draws only
its true picture and starts the history again (`NFSC_TRACE_FPS60=1` logs it; in a race they change only at the start,
at pause and at unpause). After, headless, Start at field 5800 and again at 6400, held 2, 8 and 60 fields: the race
clock stops at 534 (Original, 120) or 535 (60: the step with the press falls one field later) and stays there until the
second Start, then runs on; the same windowed. A race without Start gives the same final hash at 60 and at 120 as
before the fix; outside the picture words 43/32/35 words differ from Original at steps 400/900/1500 (before 53/32/35).

**Original pace.** The pace in PutDispEnv called libetc's VSync(2). Its timeout counts polling loops (2^15 per field
asked for, about 0.81 field of emulated time at one cycle per instruction), so when a picture was done early in a field
the second wait gave up: `NFSC_TRACE_PACE=1`, a headless race: of 1,830 calls most printed "VSync: timeout" and returned
within the field. The hook now does VSync(2)'s two waits on libetc's own counters (0x800ace10, 0x800abce4, 0x800abce0)
in emulated time. After: 0 "VSync: timeout" after "Size IN GAME" (before: 59 headless; 54 in the owner's log); loops
210-1800 take 2.000 fields a step (before 1.992, with stretches of 1.93 at the wall); cars equal at steps 300-1800.

**Evidence** (headless; `NFSC_STEPDUMP` now also writes `pics_<n>.bin`, the words any picture changed):
- Demo loop 20,000 fields at 60 and at 120 (three demo races, two loads): no crash, no stall (every 30-loop window 60
  fields except the two loads). The 2026-12-08 build: killed at the second demo at 60 and at 120.
- The owner's case (pause, 120 from the pause menu) and the same at 60, 15,000 fields; a switch storm
  (`NFSC_FPS60_AT=1600:1,1601:2,2200:0,2300:1,2400:2,2405:0,2406:2,2407:1,2408:2,2409:0,2412:2`): no stall, 0 unmoved.
- Present trace (`NFSC_TRACE_PICTURES=1`, fields 5000-7000): Original 1,001 new pictures, 60 fps 2,001, 120 fps 4,002
  (2,001 mid-field); 0 back, 0 ahead of both neighbours. 30 / 60 / 120 per 60 fields.
- Pictures (`NFSC_PICDUMP`, every picture shown, fields 4700-5300 of the race, `between` check of the extra pictures
  against the true ones before and after): 60 fps 282 extra pictures, 0 car vanished, 0 car out of line, 1 "not between"
  by mean difference (the wall texture at the car's side); 120 fps 843, 0 / 0, 7. Demo (TV cameras, the camera driving
  through the car): 60 fps 0 vanished, 4 out of line by the red-pixel centroid; 120 fps 12, all at camera views where
  the true pictures move as much.
- GPU lists (`NFSC_TRACE_GPU_BUSY=1`): 60 fps 2,447 of 3,000 pictures start while the GPU's DMA still reads the previous
  list, 120 fps 5,958 of 6,000; 0 of them rebuild the list in use. The double buffer is kept (hypothesis (e) of the
  findings: not seen).
- Race state at equal steps 300-1800: the four cars' transforms equal to Original at 60 and 120. Outside the words a
  picture changes, 32-44 words differ (Original repeat: 0): 0x800bab64/0x800bab78 (one count apart), four records
  0x800e86b4.. (stride 0x5e0) holding the other of two values, per-car words such as 0x800eabe0, 0x800f8ba4, 0x80104ba8,
  0x80110e80. The same set with `NFSC_FPS60_NOBLEND=1` (the extra pictures exist but move nothing); the CPU/GPU
  speed-up alone (`NFSC_FAST_ORIGINAL=1`) changes 3. So the extra picture calls themselves change them (not
  identified). Not physics; not proven harmless: the rows are marked experimental. Identified and fixed the same
  day: section 13.
- `ctest` 7/7 after the rebase on main 7541183 (determinism hash 0d18514246874adb: the Original pace changed).

## 13. 60/120 fps: the differing words identified, two leaks fixed, proof (2026-12-09)

Method (headless, race pad, throwaway HOME): RAM at equal race steps (`NFSC_STEPDUMP`, now also `from-to/every:dir`)
compared outside the words a picture changes; in a `-DPSX_READTRACE` build `NFSC_SIMRT=<loop>:<file>` gives the words
the race step reads before writing, so the step inputs that differ from Original are listed, and `NFSC_CHAN=<from>:<to>`
the words an extra picture writes and the true picture then reads. A temporary write watch in `psx_rec.h`'s `PSX_WT`
(not committed: the runtime is shared) printed the writer's return address.

**Leak 1, the field phase.** The 60/120 pace in PutDispEnv waits from the last race picture's field, but noted that
field only at 60/120: the first step after the switch did not wait, so every later step ran one field early. Words the
game takes from the field count differed by one count: libcd's command timeout 0x800bab78 (`VSync(-1) + 960`, written
by 0x8006391c) and 0x800bab64. Fix: the field is noted at every Frame Rate; the step's true picture also sets libetc's
VSync state (0x800abce4, 0x800abce0) as Original's VSync(2) does. After: the race loops start at the same fields as
Original (4777 at loop 210, was 4776); Start in a race now stops the clock at 534 at 60 as at Original (was 535).

**Leak 2, the camera.** The camera runs inside each picture, not in the race step: the chase camera 0x80034ba8 (a0 the
view; its follow state in a controller at [[a0+0x14]+0x38]+0xe0, for the race 0x800d1aac, +0x08..+0x2c) moves the
camera struct [a0+0x18] (for the race 0x8011ec08), and 0x80033b34 (a0 the camera struct, called by each view's draw
0x8004da20) sets the camera's motion +0xbc/+0xbe/+0xc0 to the position +0x18/+0x1c/+0x20 minus the one at the
previous picture (+0xb0..+0xb8, then set to the position). The race step reads the camera (view translation
+0x78/+0x80 and the motion) in 0x8008ffb4 (called by 0x80023638 with a3 = camera + 0xbc) -> 0x8008fd1c/0x8008fa60:
the sound's per-car values (0x800d2598, 0x800eaa84.., 0x800f8ba4, 0x80104ba8, 0x80110e80, ...). An extra picture ran
the camera once more: the follow state moved on 2 or 4 times a step (the camera followed more stiffly than Original)
and the motion was half (60: 0xf instead of 0x1e) or a quarter of Original's. Step inputs that differed: only
0x8011ecc4/c8 (the motion) and 0x8011ec80/88 (the view translation). Fix: hooks on 0x80034ba8 and 0x80033b34 learn
the controller (0x30 bytes) and the camera struct (0xc4 bytes); both are saved before each extra picture and put back
after it (forgotten when the history restarts). The extra picture shows the camera run on the in-between cars; the
true picture runs it from Original's state. A mid-step restore of only +0xb0..+0xc3 left the camera's follow state
moving (inputs differed again at steps 195-221, up to 13 units in the view translation).

**What still differs, and why it is not the race** (Original / 60 / 120 to loop 34,189, race clock about 34,000 = 18.9
min, 169 dumps each; and 115 dumps at steps 185-1553):
- Four records 0x800e86b4, 0x800e8c94, 0x800e9274, 0x800e9854 (stride 0x5e0): each holds two POLY_FT4 (40 bytes, one
  per picture buffer); at 60/120 the two hold the other texture (UV/CLUT/tpage words). The double-buffer index flips
  per picture, so its parity at a step differs; the extra pictures need their own buffer (the GPU still reads the
  previous list). Presentation only.
- Sound: the voice table 0x800c5a80 (24 SPU voices), voice records 0x800eab00-0x800eae60, 0x80127634, 0x8012df70..
  0x8012e304, and 0x800f8e14 (120 only: the voice given to a car sound by 0x800901e4, voice 11 at Original, voice 0 at
  120; no RAM input of that step differs). Which voice is free depends on when earlier sounds ended in emulated time.
  The CPU/GPU speed-up alone (`NFSC_FAST_ORIGINAL=1`, no extra pictures) gives the same words with the same values
  (0x800eabe0 0x800 -> 0x2000, 0x800eabe8 0x13581358 -> 0x11201120, 0x800eabf4 0xb10 -> 0x9c4).
- libcd's CD position 0x800bab60/64 (120: one sector apart at some steps) and libgpu's queue position
  0x800a8018/1c (the only step input that still differs; read by libgpu calls in the step): timing, not game state.
- Step inputs at 16 sampled steps (197-1505): 120 fps none differ; 60 fps only the libgpu queue position and, at one
  step (725), the sound's voice mask 0x800b230c and voice list.

**Proof:** at every dump the four cars' world matrices (player 0x800ea70c, opponents 0x800f885c, 0x80104860,
0x80110b38) are equal to Original at 60 and 120, and every other differing word is in the list above (0 unclassified at
60; at 120 only 0x800f8e14, the sound voice). The race is 3 laps (HUD "LAP 1/3"). The opponents' lap records
0x800fa878/0x800fa87c (`NFSC_TRACE_WORDS`) change at the same steps with the same values in all three modes: race clock
8891 (290/140), 16763 (590/285), 24634 (815/395 -> 430) = the 3 laps, and 32510 (1080/560 -> 575); 0x800ee5a0/a4 at
9468 and 17289/17294. The opponents are at the start line each time (0x800f885c near (40000, 60000-66000)).
Not covered: your own car's laps and finish (the scripted car stays at a wall: position 4/4, lap 1/3), the results
screen, hand play, a 120 Hz screen.

**Re-checked at 60/120 (headless):** Start pauses (clock stops at 534 from field 5857 to 6397 at 60 and 120, as at
Original); Original, pause at field 7300 (clock 1284), 120 chosen in the pause menu (loop 1500), unpause: 120 from
field 7657, fields 8000-14900 13,802 pictures, 0 back, 0 ahead; Restart Race from the pause menu with 60 chosen there:
the new race starts at clock 0 and runs at 60 (fields 9000-14900 5,901 pictures, 0 back, 0 ahead); demo loop with no
pad, 30,000 fields: the same as Original (one demo race to clock 1800, then the BATUS screen; 31 "VSync: timeout" after
the demo in all three modes). No "VSync: timeout" in any race; no stall, all runs exit 0.

Seen, not changed: with no pad the attract loop stops on the BATUS screen after the first demo at Original too (also
with the 2026-12-09 verify build); the 2026-12-09 report's 20,000-field demo run reached a second demo.
