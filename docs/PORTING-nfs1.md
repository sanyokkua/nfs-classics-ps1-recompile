# Road & Track Presents: The Need for Speed (PlayStation): port log

NFS1 (PS1, SLUS-00204) as a native Mac app, step by step. Newest findings at the end of their phase; every number is
measured, every claim has the run that showed it. Status: complete for release 0.0.1 (not published yet).

## Sources (pinned)

| What | Where | Pin |
|---|---|---|
| Recompiler | own: `recomp/psxrecomp.py` (GPL-3.0-or-later) | this repo |
| Hardware (GPU, SPU, CD, MDEC, timers, DMA, IRQ, SIO, GTE) | Beetle PSX (Mednafen), github.com/libretro/beetle-psx-libretro, GPL-2.0-or-later files only | 6c2c22b4c97332d1bd31b302e5cac33568cca7ed (2026-12-04) |
| Hardware renderer | SwanStation (libretro fork of DuckStation from before its licence change), github.com/libretro/swanstation, GPL-3.0; Vulkan helpers GPL-2.0-or-later | 631f0fb (2026-12-05) |
| HLE BIOS | PCSX-ReARMed `libpcsxcore/psxbios.c`, github.com/notaz/pcsx_rearmed, GPL-2.0-or-later | cb0b145bd7bf5bd41f35c7750ed8ac373b4868dc (2026-12-01) |
| Disc | PlayStation, USA, SLUS-00204, `SLUS_002.04` 839,680 B, Redump 14125 | exe SHA-1 in the importer manifest |

## 0. Import

2026-12-04: repo made with the kit's `template/scripts/new_port.sh ... nfs-classics-ps1-recompile "Need for Speed
Classics" NFSC other` and restructured for several games: shared `recomp/`, `runtime/`; per game `games/<id>/`;
per game docs `docs/RESEARCH-<id>.md`, `docs/PORTING-<id>.md`.

## 1. The disc and a survey

See `RESEARCH-nfs1.md` §2. `tools/psxdisc.py` reads ISO9660 from raw 2352-byte sectors (ls / get / boot). The exe
extracted with it matches the expected SHA-1.

## 2. Recompile

Model (`recomp/psxrecomp.py`, Python 3.9-compatible so the Command Line Tools' python3 runs it at install time):
- Function starts: entry, every `jal` target, `lui/addiu` pairs and data words that point just after a `jr ra`
  + delay slot, plus `games/<id>/recomp.json` seeds. A start whose flow reaches an invalid instruction is data and
  is dropped (iterated until stable).
- One C function per start; flow-reachable code is copied into it (shared tails are duplicated). `jal` → C call,
  `jr ra` → return, `j` to another start → tail call, `jr reg` → jump table `switch` or `psx_dispatch()`.
- Branch delay slots: condition first, then the delay slot, then the jump. Load delay slots: when the next
  instruction reads the loaded register it gets the old value; lwl/lwr merge with the pending load.
- MIPS II trap encodings (SPECIAL 0x30-0x36, emitted after signed divides) are `break`-like.
- Cycles: +1 per instruction, flushed at block ends; `PSX_POLL()` (events/IRQs) on backward branches.

First full run on SLUS_002.04 (2026-12-04): 1,835 functions, 141,841 instructions, 33 jump tables, 0 problems,
0.8 s. Three seeds dropped as data (`80010b60`, `800c0034`) or unsupported (`80010160`: hand-written ctype routine
with a branch whose delay slot is `jr ra` and whose taken target is another `jr ra`; it runs in the interpreter if
ever called). Indirect jumps: 44 BIOS stubs (`addiu t2,zero,A0/B0/C0; jr t2`), 1 computed tail jump, the rest
jump tables. Compile: 5 files, clang -O1, 6.2 s wall on 10 cores.

### Spike: recompiled code vs interpreter (go/no-go)

`tests/cpu_diff.c` runs every recompiled function and `runtime/psx_interp.c` (pure: never calls recompiled code)
from the same random state (random RAM, exe loaded, registers mostly pointers) with deterministic hardware/GTE/BIOS
stubs, and compares registers, HI/LO, RAM, scratchpad, GTE and a hash of every hardware interaction.
Result (1 round, 2026-12-04): **1,373 identical, 0 different**, 273 loop on both sides (random data), 190 where
one side crashed or timed out. The cases examined were test artefacts: random pointers walk past 2 MB and wrap
through the RAM mirror onto code, so the interpreter runs overwritten instructions while the compiled code does
not. **Decision: go.**
Again after the hooks of 2026-12-04 (fast loading, widescreen, 60 fps; 2 rounds): 2,771 same, 0 differ, 540 loop on
both sides, 361 one-sided crash/timeout (about the same per round as before). Default rounds only: `cpu_diff <exe>`;
2,000 rounds runs for hours.

## 3. Build and boot

Runtime layout:
- `runtime/psx_rec.h`: CPU state, memory helpers (mirrors, scratchpad), unaligned access, division semantics.
- `runtime/psx_cpu.c`: COP0, interrupt entry at poll points, `psx_dispatch` (BIOS vectors, recompiled table,
  interpreter fallback), `psx_call` for BIOS → game calls, exe loading and start.
- `runtime/psx_hw.h` → `runtime/hw/` (Beetle PSX hardware), `runtime/psx_bios.h` → `runtime/bios/` (HLE BIOS).
- `runtime/host_headless.c`: no window; frame dumps, scripted pad, WAV, frame hash.

## 4. Fixes found while playing

- 2026-12-04, owner's play-test: Internal Resolution 8x in a race gave about 390 audio underruns (the game ran slow);
  back at 4x they stopped. Headless race at 8x: 34 fps (needs 59.8); at 4x: 119 fps (M1 Pro, software renderer, one
  thread). 8x is removed from the menu until a GPU renderer exists; a saved `internal_resolution=8` falls back to 2x.
- 2026-12-04, owner's recording: side strips (350-pixel lines: 14 px black left, 16 px stray VRAM right). The host
  now crops to the GP1(06h) display range (`GPU_get_display_hrange`): race 320x240, menus 512x240. FPS counter counted
  60 Hz fields (showed 59.9); it now counts GP1(05h) flips (shows 34 in a race). Idle mouse pointer hidden after 2 s.
- Loading (2026-12-04): a race load is 14 s of static loading screen at real drive speed; 65 % of it is the busy-wait
  in `0x800142a8` (one file: start a read, spin on flag `0x800dbea8` set by callback `0x8001427c`). Recompiler
  "hooks" (recomp.json) wrap it: the drive reads data at 2x its speed only inside it (Advanced → Fast Loading, on by
  default). Race load 14 → 10 s, 0 disc errors. 3x+ (even only inside the loader) makes `CdlGetlocL` find the drive
  paused (error 80h, retries; boot fails at 8x); a global CD speed-up is worse. Emulated CPU 4x faster during loads:
  under 0.5 s. Open: why GetlocL is called on a paused drive (real-drive behaviour unverified).
- Menu responsiveness (2026-12-04): the game itself answers a press in 2 fields (headless, Game Mode menu: Down at
  field 2200, new picture at 2202); screen changes are its own 25-field animation. Host latency, windowed, NFSC_LATENCY
  test (3 runs): press → frame handed to the display 50–75 ms, plus a 3-image FIFO queue. Fixes: the frame is handed
  over before pacing (pacing first held it up to a field) and the vsync swapchain has 2 images: 33–58 ms plus a
  1-image queue (about 30–35 ms less in all). 100 s race afterwards: 0 underruns.
- The same run logged `interpreting 80010160` dozens of times (the branch-with-`jr ra`-in-its-delay-slot pattern
  the recompiler leaves to the interpreter). Harmless; now logged once per address. Recompiled since (below).

### Owner's recording and play-test, second round (2026-12-04)

- **The player's car blinked** (most in the near chase view; in a recording the car was missing in some frames). Cause:
  the 60 fps blend took the car's slice from the nearer step but not its distance along that slice (car `+0x3A0`, 16.16,
  wraps to 0 at a slice change). The chase camera is placed from it, so for one picture at a slice change the camera sat
  a slice length away and the car fell outside the view. Fix: `+0x3A0` is blended too, with the last step's advance when
  the slice changes, and restored after the render (`hooks.c`). Headless near-chase race, 60 fps: pictures without the
  car 13 of 100 before, 0 of 400 after. Blend tests unchanged: alpha 1 equals Original (90 of 90 pictures), alpha 0
  differs by at most 21 px (a tail light).
- **Audio underruns** (9 in a 2-minute race at 4x + 60 fps, FPS counter dropping to 41-53 in the recording): the
  software renderer was too slow. Beetle's GPU thread was compiled out (`HAVE_THREADS` unset). With it on (libretro-
  common `rthreads`, vendored, MIT) and `GPU_ThreadSelect(-1)` (band lanes on the performance cores): race at 4x +
  60 fps 65 -> 169 fps headless. Windowed 120 s race with the owner's settings at 3456x2100: 0 underruns, 0 drops,
  0 fields later than 40 ms. One run still had 1 underrun: macOS App Nap / timer coalescing. The host now holds an
  NSProcessInfo activity (user-initiated, latency-critical) and the game thread runs at user-interactive QoS.
- **10 audio drops and a black screen at a windowed start**: at boot the emulated clock jumps 1 s (the CD spin-up wait)
  and about 58 fields end in a burst; pacing by the CPU clock let them through at once. The host now paces by the end
  of each field (`hw_field_end_cycles`). Drops at start 10 -> 0.
- **Five functions ran in the interpreter** (`0x800aac34`, `0x800aac90`, `0x800ab0e8`, `0x800ab850`, `0x800ab9b8`):
  their jump tables load the base through moves (`addu D,idx,B; addu E,D,zero; lw rX,0(E)`); `find_jump_table` now
  follows the base through `addu`. **`0x80010160`**: a branch whose delay slot is `jr ra` and whose target is `jr ra`.
  The recompiler returns at once (the interpreter's semantics: the caller's instruction at `ra` runs once; on the R3000
  it would run twice). 1,837 functions, 0 with problems, 34 jump tables; 0 functions interpreted in a race; `cpu_diff`
  0 different.
- **`CdlGetlocL` on a paused drive**, explained: GetlocL fails (error 80h) while the drive has no valid header
  (HeaderBufValid false: seeking after Setloc + ReadN). At 3x+ a sector of the previous read is delivered after the game
  has started the next seek, and the game's per-sector callback asks GetlocL. At 2x this happens 0 times in a race load,
  at 3x 5 times. A real drive is never faster than the game's 2x mode, so the game never meets it on hardware; Fast
  Loading stays at 2x.
- **Memory card saves never reached the disk**: the HLE BIOS writes the card image in place and marks it
  (`card_bios_flush`), but `FrontIO_SaveMemcardToPath(..., false)` writes only when the device's own dirty count rose,
  which BIOS writes do not raise. The save is now forced when marked, and the card is flushed when the game quits (a
  save less than 2 s before quitting was lost). Round trip (headless, Options > Memory Card): Save Records on a blank
  card -> "RECORDS SAVED", the file gains a `BASLUS-00204` entry; a second boot, Load Records -> "RECORDS LOADED"; the
  blank card -> "RECORDS NOT FOUND".
- **A saved Internal Resolution was not applied at start** (owner: "4x selected, game started not upscaled; 4x -> 2x ->
  4x works"): the host read `NFSC_UPSCALE` in `ParseArgs`, before the overlay loaded `settings.ini` and set it, so every
  start ran at 1x. Read now when the game thread starts. Same race frame, saved 4x: blocky 1x before, 4x after; log
  `[host] internal resolution 4x`. The earlier 4x measurements were made by changing the row in the menu or with
  `--upscale`, so they hold.

## Frame rate and game timing (measured 2026-12-04)

The race is a **fixed-step simulation on a timer**, not "uncapped":

- Root counter 2 interrupts at 200 Hz; the game's handler `0x800178e8` counts them. Every second IRQ (100 Hz) it
  ticks `0x800dc254` and runs a fractional divider (`gp+4792/4796`, reload values `0x800dc520`/`0x800dc524`); when it
  expires, `0x80017838` increments the **sim tick** `0x800dc1c4`.
- The divider pair comes from a rate table chosen by `0x8010d2f0` (set up in `0x80017a44`/`0x80017b00`):
  0 → 3,4 (30 Hz), **1 → 3,3 (33.3 Hz, used by races)**, 2 → 3,2 (37.5 Hz, used when `0x8010d1c4 & 8`),
  3 → 2,3 (42.9 Hz), 4 → 2,2 (50 Hz), 5 → 2,1 (60 Hz). Nothing else reads `0x8010d2f0`: physics does not know the
  rate, so a faster mode only speeds the game up.
- The race loop `0x8001819c` (outer loop `0x8001838c`–`0x8001893c`) takes the target `gp[0x44] = sim tick`, runs
  `0x80017ff4` (one sim step) until `gp[0x40]` catches up (more than 15 behind: it resets), then renders once
  (`0x80048574`). Between ticks it spins (about 7,000 times a frame), so the frame rate does not depend on CPU or GPU
  speed: measured 33–34 frames per 60 vblanks with any emulated CPU cost or GPU speed.
- Profile (200 vblanks of a race): render `0x80048574` 46 M cycles, sim step `0x80017ff4` 2.1 M; about 40 % of the
  CPU is used.

So: the original runs at exactly 33.3 game frames per second, shown on a 60 Hz TV as an uneven 2,2,2,2,1-vblank
pattern. A true 30 fps lock would slow the game by 10 %; a true 60 fps needs either rescaled physics (60 Hz sim) or
rendering interpolated states between sim steps.

**Decision (2026-12-04, with the owner):** the default is **Original (33 fps)**: the console's fixed 33.3 Hz step at
exact speed, each frame shown as soon as it is ready. No 30 fps lock (it would mean 10 % slow motion). A
**60 fps (interpolated)** option comes later: extra frames drawn from car and camera states blended between steps; it
ships only when a replay shows equal lap times and car positions against Original.

**Host pacing follows the emulated clock** (`host.cpp` `Pace`): a frame is due when its CPU cycles have passed at
33.8688 MHz. The console's progressive field is 566,121 cycles (59.826 Hz, measured headless at boot and in a race);
pacing at 59.94 Hz ran 0.19 % fast and the sound queue overflowed (5 drops in 75 s). Audio is also ignored before the
first frame (the 1 s CD spin-up runs unpaced) and a full queue is cut back to the target in one go. Result in a 120 s
windowed run into a race: 0 underruns, 0 drops after the first second (10 in the first second, black screen, not
fixed the same day: pacing by the field's end, see section 4).

Tools used (profiling build `-DPSX_PROFILE`, headless): `--profile FROM TO` prints call counts with inclusive
cycles and stack samples keyed by the last backward branch (`PSX_POLL_AT`); `NFSC_PEEK=addr,...` prints RAM words
every 60 vblanks; `NFSC_WATCH=addr` names the function that changed a word; `NFSC_FLIPS=1` counts game frames.

## 5. The settings menu (overlay)

Rows and proofs: `docs/settings-audit.md`.

## 6. The installer and the kit (2026-12-04)

One installer for every game of the repo. `mac/import_disc.py` finds the game by the boot executable's SHA-1
(`games/*/disc.json`), copies the image as `disc.cue` + tracks and the executable as `game.exe` to
`~/Library/Application Support/<title>/game`. `mac/build_game.sh` runs `recomp/psxrecomp.py` with Apple's
`/usr/bin/python3`, compiles the C and the game's `hooks.c` and `main.c` with the CLT clang (`-O1`, one job per
performance core) and links the kit's static libraries (`libpsx_cpu`, `libpsx_bios`, `libpsx_hw`, `libbeetle_psx`,
`libpsx_host`, built game-free, Release, macOS 15, `-ffile-prefix-map`, stripped) with SDL3. `mac/assemble_app.sh`
makes `<title>.app` (SDL3 and MoltenVK in Frameworks, licences, ad-hoc signature). Running it again: choose an installed
game (Play / Rebuild, no disc) or a new disc. `tools/kit.py` builds the kit, `tools/make_dmg.sh` the DMG.

Measured: DMG 5.2 MB. `tests/dmg_no_game_code.sh` passes on it, and fails on a DMG holding a recompiled file under
another name (482 function names) and on one holding the executable under another name (SHA-256 and 60 of 60 code
windows). Clean install from the DMG in a throwaway HOME (`NFSC_NO_UI=1`): 10.6 s on an M1 Pro; the app boots, races,
and at 4x + 60 fps + 16:9 full screen (3456x2168) ran a 110 s race with 0 underruns and 0 drops. Rebuild without the
disc works and keeps the memory card; a non-disc file is refused (exit 3).

Not verified: the dialogs by hand (the AppleScript and JXA compile with `osacompile`), Command Line Tools missing,
a second game. The app icon (2026-12-05): `tools/disc_icon.py` reads the title picture (`ZTITLE.PSH`, entry `lay3`,
512x240, 8-bit with a BGR555 palette) from the player's disc, crops it square (`disc.json` "icon"), and the installer
makes `app.icns` with `sips` and `iconutil`; no picture ships in the DMG. Open: SDL3 built for macOS 15 (`tools/build_deps.sh` needs its source archive;
the dev DMG uses Homebrew's, which needs this Mac's macOS).

## The gate (2026-12-05)

`ctest` with `-DNFSC_TEST_DISC=<disc.cue>`: `bios_test`, `hw_smoke`, `determinism` (`tests/determinism.sh`: headless,
3000 frames with `games/nfs1/tests/race_pad.txt`, twice; equal last-frame hash `2ea0755af4f89a5b` and cycle count),
`smoke_hardware` and `smoke_software` (`tools/smoke.sh`: windowed, 85 s, the race start at frame 4700 not black, at most
2 underruns, exit code 0). All 5 pass, 179 s. Writing it found two bugs: the hardware renderer crashed on every quit
(SwanStation's context and shader cache were left to static destructors, which ran after the presenter had destroyed
the VkInstance: `swan_shutdown()` now frees them in order before it), and a fatal message box waited for a click in
timed test runs (now only logged when `NFSC_EXIT_AFTER` is set).

## 7. Release

0.0.1 built 2026-12-05 (not published): `tools/make_dmg.sh` from a committed tree, SDL3 built for macOS 15
(`build/deps`), DMG 6.0 MB, `dmg_no_game_code` PASS (51 files, 307 known hashes, 60 code windows; it also fails on any
`.icns`). Clean install from the DMG in a throwaway HOME (`NFSC_NO_UI=1`): 9 s; the app has the disc's icon, boots with
the hardware renderer at 4x with precise vertices, runs the scripted race (0 underruns, 0 drops) and quits with exit
code 0. Notes: `CHANGELOG.md`.

## Pitfalls (each cost a run)

- The game uses 44 BIOS functions including the memory-card filesystem (`bu00:` open/read/write, firstfile/nextfile,
  format) and event-driven card I/O: an HLE BIOS has to cover card events, not only heap and interrupts.

## Post effects (2026-12-04)

The presenter runs a short chain of own shaders (GPL-3.0-or-later, `runtime/host/shaders/post_*.frag`):
scale (Nearest / Bilinear / Sharp Bilinear) into a picture-sized RGBA8 target; for bloom a dual-filter chain on the
game picture (bright part with a soft knee, halved down to about 16 lines, at most 6 levels, RGBA16F, each up step adds
the same-size down level); a last pass into the window with contrast-adaptive sharpening (CAS-style), screen-blend
bloom, vibrance and contrast ("Vivid"), scanlines or scanlines plus an aperture mask, and a vignette with the CRT looks.

Proof (same game frame, `NFSC_SHOT_FRAMES`/`NFSC_SHOT_DIR`, scripted pad, 1920x1440 window, 1x internal resolution).
Two runs with the same settings gave byte-identical shots, so each difference below is the effect alone.
Mean absolute difference per channel (0-255) against all effects off:

| Effect | menu (frame 850) | loading screen (1600) | race, cockpit (4700) | seen in the shot |
|---|---|---|---|---|
| Bloom Low / Medium / High | 0.56 / 1.04 / 1.63 | 0.24 / 0.45 / 0.75 | 3.68 / 6.61 / 10.29 | sky lifts, glow round clouds, white signs, dashboard |
| Sharpening High | 0.23 | 0.40 | 0.75 | crisper texture edges, flat areas unchanged |
| Filter Sharp Bilinear | 0.30 | 1.56 | 5.07 | square pixels with soft edges between them |
| Color Vivid | 3.98 | 5.97 | 4.77 | richer sky and rock, grey road unchanged |
| CRT Scanlines / with mask | 4.30 / 6.35 | 3.61 / 5.40 | 10.31 / 14.90 | lines per source line; RGB triads; darker corners |

Cost: 0 audio underruns in 85 s runs with each effect on (four instances at once). The first bloom version
(levels not summed, threshold 0.62) changed the race frame by only 4.5 and was not visible: fixed by summing levels.

## Hardware renderer (2026-12-05)

Chosen over Beetle's `rhi/` (licence of the other files unclear, no MSAA on MoltenVK): SwanStation's `GPU_HW_Vulkan`
(GPL-3.0) as a **shadow GPU**. Beetle keeps the console: timing, interrupts, DMA, VRAM at 1x for the game's readbacks.
A hook in Beetle's `GPU_Write`/`GPU_WriteDMA` (`GPU_ShadowWrite`, patch 2 in `upstream-patches/beetle-psx.md`) passes
every GP0/GP1 word to SwanStation, which draws at Nx. `runtime/render/swan/` is the glue (C API in `swan_render.h`):
one VkDevice made by SwanStation's context on the presenter's instance, one queue under a lock (SwanStation's submit
and idle wait, the presenter's submit, present and overlay), a picture handed over in three images per field.

Measured (100 s scripted race, user CPU, M1 Pro): software 4x 58 s; hardware 4x 18 s, 8x 21 s, 8x + 60 fps + 16:9
25 s at 61 fps; 0 audio underruns in each. The hardware frames match the software frames at 1x once the crop matched
(`DisplayCropMode::Borders`). FMV, logos and the overlay work over it. The FPS counter is drawn by the presenter
(`vkCmdClearAttachments` rectangles), not burnt into the game picture.

Settings changes go through `swan_configure` (any thread) and are applied at field end, after the frame's commands,
between `Reset` and `RestoreGraphicsAPIState`. First version: applied mid-frame, a live xBR change crashed MoltenVK
(render pass still open). SwanStation re-reads VRAM on a resolution change: `PortGPU::ReadVRAM` copies Beetle's exact
VRAM in, so textures survive.

KosmicKrisp (Mesa's Vulkan on Metal, macOS 26+) tried as the driver: the same picture (diff 0.00), the same CPU, about
110 fewer frames in 100 s (slower start), needs the Vulkan loader. Kept MoltenVK.

### Precise vertices (PGXP)

The texture wobble and shaking geometry are the PlayStation's integer screen coordinates. NFS1 projects most of its
world on the CPU (six functions, `docs/RESEARCH-nfs1.md` §5), not only on the GTE, so
GTE-only PGXP covers the cars but not the road. Design: a table keyed by the **screen word** (`y << 16 | x`, the value
that goes into the primitive), 65,536 entries, each valid for 3 fields; a newer field overwrites, two different values
in one field mark the entry ambiguous (not used). Sources: Beetle's GTE precise values (`GTE_PreciseVertex` hook, patch
3) and hooks on the six projectors in `games/nfs1/hooks.c` that redo the projection in floats (`x' = cx + x * r >> s`
with the reciprocal from the table at `0x800dbdf4` interpolated), dropping a result more than 2 px from the integer one.
SwanStation looks a vertex up by value when it builds a primitive.

Coverage per 60 race fields: about 66,000 vertices found, 10,000 not (the 2D HUD), 8,000 ambiguous. Seen: road and car
textures no longer warp; no cracks except a thin seam on a guard rail. Not measured: the shake reduction as a number.

## Whole pictures (no tear line) (2026-12-04)

The race render flips (GP1(05h)) whenever a picture is done and never waits for vblank, so the flip lands mid-field and
the field shows the old picture above a line and the new one below (on a real console too). Measured headless in a
time trial: 810 distinct field images for 502 game pictures. Deferring the GP1(05h) write to the next vblank does not
work here: the game starts drawing the next picture into the old buffer at once, so the rest of the field showed a
half-drawn picture (896 distinct images in 901 fields). The fix: a field in which the display start changed is read
again at its end from the buffer shown last, which is complete (the game draws into the other one). Beetle patch
`GPU_PortRescanDisplay` (see `docs/upstream-patches/beetle-psx.md`); on by default, `NFSC_TEARING=1` shows the
original. Proof: 502 distinct images for 502 pictures; menus and loading screens unchanged (94 sampled frames
identical).

## Widescreen (2026-12-04, corrected the same day)

The race is 16:9 only inside the race function 0x8001819c (recompiler hook), so menus, loading screens and the car
showroom keep 4:3. Each frame records whether it was made with widescreen on; the presenter shows those at 16:9.
Row "Widescreen" (Graphics), key `widescreen`, test env `NFSC_WIDESCREEN=1`.

The first version used only Beetle's GTE widescreen hack (RTPS/RTPT screen X = OFX + IR1·(H/SZ)·0.75). That was not
enough: NFS1 uses the GTE's perspective step only through the library's RotTransPers (cars, gantries, signs). The
track, terrain and roadside sprites are transformed with the GTE without perspective (MVMVA) and projected on the CPU
(`OFX + x·recip(z) >> s`, OFX at `0x800dbec0`, reciprocal table at `*0x800dbdf4`). So in the first version those
were only stretched while the cars and gantries were narrowed: cars looked off the road or in the air at a distance,
an oil derrick was cut in half (part drawn each way), roadside objects slid against the road when turning. Found by
logging the GPU DMA packets of one field with widescreen on and off: 487 of 533 primitives were identical.

The fix makes camera-space X 3/4 for the CPU paths, which is the same as the GTE hack's 3/4 on screen X:
- `0x80045cc0` (track and scenery batches: GTE matrix = 5th argument, stored by columns, translation = 4th argument,
  then the CPU projector `0x80045568`): the hook scales the matrix's X row (+0x00, +0x0C, +0x18) and the X
  translation by 3/4 for the call and restores them.
- `0x800458ac` (projects one camera-space point; the car shadow's corners): the hook scales the point's X for the call.
- `0x800453fc` leaves the camera-space slope dx/dz at `0x800f8658`, used to move points behind the near plane onto it:
  scaled by 3/4 after the call.
- The GTE hack stays on for the RotTransPers users.
The game's own near-plane and screen clipping then work on the wider view: 591 primitives instead of 533 in the same
field, the extra ones at the sides.

Proof (2026-12-04, headless, chase view, time trial):
- GPU packets of field 5006, widescreen on vs off: every 3D primitive differs; the identical ones are the HUD, the
  minimap and a sky sprite clamped off-screen (x = 1023).
- Same field shot: the derrick, the gantry, the road and the cacti line up; the shadow is as wide as the car.
- Opponents on the starting grid of an 8-car race sit on the road.
- Gameplay unchanged: RAM after sim steps 600, 750 and 880 with widescreen on and off: car struct, RNG, step counter
  identical; the differences are vertex records, packet buffers and pointers, the shadow's screen corners, the slope
  above and stack.
- Menu frame 850 with the row on vs off: difference 0.0 (unchanged).
- Not done: the cockpit frame, mirror frame, dashboard and HUD are 2D and are stretched to 16:9 (said in the row's
  help). Split screen and other tracks not checked.

Pad facts for scripts: Square (0x8000) accelerates, Triangle (0x1000) changes the view, R1 (0x0800) shifts up from N.

## 60 fps (interpolated) (2026-12-04)

Row "Frame Rate" (Graphics): Original (33 fps, default) / 60 fps (interpolated). Key `frame_rate`, test env
`NFSC_FPS60=1`, trace `NFSC_TRACE_FPS60=1` (field, step, alpha per render). Code: `games/nfs1/hooks.c`.

How it works:
- Hooks on the sim step 0x80017ff4 and the render 0x80048574, active only inside the race 0x8001819c with a single
  view (`0x800db4e4` = 0).
- After each step the hook snapshots the state the render reads: per car (`0x8010c720[i]`, count `0x8010d1d4`) the
  position +0x00..+0x08 (16.16), angles +0x0C..+0x14 (24-bit, wrap), steer +0x18, matrix +0x24..+0x44, body roll
  and pitch +0x368/+0x36C, bounce +0x42C/+0x430, track slice +0x48; camera (`*0x800f7e24`) position +0x14..+0x1C,
  angles +0x44..+0x4C and track slice +0x3C. The slices are not blended: each render takes them from the nearer step
  (alpha below or above 1/2).
- The render hook renders once per emulated field until the next step is due (sim tick `0x800dc1c4` ahead of
  gp[0x40]). While waiting it polls the streaming service 0x8006282c, as the race loop's own spin would.
- Each render blends the previous and current snapshot with alpha = (time since the step's tick) / step length,
  writes the blend into RAM, renders, and puts the true values back. A car or camera that changed pointer, the
  "matrix" flag +0x20, jumped more than 32 m or moved more than one track slice is not blended.
- Render-rate counters (gp[0x1578], gp[0x1608], `0x80105210`, gp[0x410], gp[0x928], wheel test gp[0x90c]/[0x910])
  are saved and restored around every render after the first one of a step.
- The render does its own buffer swap and flip (DrawSync, PutDispEnv, DrawOTag) and never waits for a vblank, so
  each render is one new picture.
- Cost: renders count a quarter of their CPU cycles, and the emulated GPU draws 2x faster while 60 fps is active
  in a race. At real GPU speed only 48-54 of 60 fields got a picture (GPU drawing about 0.7 field per picture).

Proof:
- Pictures: headless flips per 60 fields in a race: 33-34 Original, 60 every second with 60 fps (8-car Single
  Race, 50 s). The window's FPS counter shows 60.0 vs 33.4.
- Alpha per field advances by 0.51-0.60 of a step (ideal 33.3/59.94 = 0.556).
- Gameplay unchanged: RAM written right after sim steps 300, 900, 1500 and 2100 of a scripted 8-car Single Race
  (`NFSC_STEPDUMP`), Original vs 60 fps: every car's fields outside the render's own copies (+0x344..+0x39C,
  +0x674, +0x7C4), the camera +0x00..+0x98, the RNG `0x800db6bc`/`0x800db6c0`, the sim tick and step counters and
  the frame counter `0x800dc448` are identical. The same holds for a time trial at steps 400-1300 (player car: only
  +0x350..+0x364 and +0x398/+0x39C differ, the render copies).
- Not checked: split screen (not blended: the hook is off with two views), chase view, traffic and cops, replays,
  real lap times over a whole race (the per-step equality above implies them, not measured separately).
- Audio: 0 underruns in a 110 s windowed run at 2x internal resolution with 60 fps on.
- Blend test (`NFSC_FPS60_ALPHA=<0..1>` renders every picture at that alpha): at alpha 1 every 60 fps picture must be
  an Original picture, at alpha 0 the picture of the step before. Time trial, chase view, fields 4800-5400:
  alpha 1: 335 of 335 pictures equal Original ones (also with widescreen on).
  alpha 0, first version: 108 of 300 fields had the near road and roadside drawn differently: the track slice
  (+0x48 car, +0x3C camera) was not in the snapshot, so a render drew the old position on the new slice's road (the
  owner saw roadside objects "disassemble" and jump). With the slice taken from the nearer step: the remaining
  differences are the tail-light texture (a blink counter, not geometry) and HUD digits (they show the true time and
  speed, as intended).

## Test pass, 0.0.7 (2026-12-06)

Scripted exploration (no hand play): boot movies, title, game mode, records, options (audio, controls, memory card,
credit video), all five tracks, time trial, head-to-head, single race, tournament start, memory card save and load
across restarts, the software renderer: all work, every run exits 0 with 0 audio underruns.
- The car starts in N and needs one shift up (R1) before it drives, also with an automatic gearbox: kept as the game's
  own behaviour (not compared with a console).
- NeGcon: II accelerates (one trigger held: II 92 km/h, I 0), so the port puts the right trigger on II for this game
  (`host_set_negcon_gas(2)`); twist steers by degrees.
- Performance at hardware 4x, JINC2, MSAA 4x, 16:9, 60 fps (M1 Pro): a new picture on every race field in two runs
  (2,974 and 3,002 fields); race GPU waits over 10 ms only on the first run (shader compiles, not repeated).
- Installed from the 0.0.7 DMG in a throwaway HOME (12 s): 1,781 race fields at those settings, each with a new picture.

## Remaster pass (2026-12-08)

**16:10.** Widescreen row: Off, 16:9, 16:10. 16:10 scales projected X by 5/6 (Beetle's GTE widescreen table gained an
exact 16:10 entry, 54613/65536) and the camera matrices by the same factor (`hw_wide_x`). Race unchanged: RAM after
sim steps 100-400 (`NFSC_STEPDUMP`, race script), car records and race clock (`0x8010c720` list, 491 words) equal at
4:3, 16:9 and 16:10; two 4:3 runs identical.

**HUD at 16:9 and 16:10.** The game draws its race picture as GPU list sections, each started by a draw-environment
packet (`E3`). A DMA start hook (`hw_set_gpu_list_hook`) walks the list (`hw_gpu_list_walk`) and marks packets:
- 3D world: sections 1-2, untouched (widened by the camera).
- Rear-view mirror: the section whose environment packet is 9 words; marked "edge fill" so it stays aligned with its
  frame. Its own 3D stays stretched (the mirror view is drawn with the widened camera).
- Cockpit dashboard: section 3 and later, before the first 12-word `3C` packet; edge fill (centre at 4:3 shape, the
  outer 40 % of each half widened to the screen edge), so the round gauges keep their shape.
- HUD (from the first 12-word `3C` packet on): narrowed to its 4:3 place and shape.
Only in races and only when the race picture is not paused (`0x800db4e4` = 0). The marks travel with the DMA words
into SwanStation (bits 29-31 of the FIFO address) and `GPU_HW::LoadVertices` moves the X of marked vertices. The
software renderer does not apply them (HUD stretched there). `NFSC_TRACE_HUD=1` prints the counts per picture (a
cockpit picture: 95 edge-filled, 91 narrowed packets). Shots: notes `nfs1_hud_*`.

**120 fps.** Frame Rate row: Original, 60, 120. 120 renders a second picture inside each field at the alpha half a
field later; the runtime presents the picture on display in the middle of the field (`hw_present_mid`), only when the
display is locked at two refreshes per field (120 Hz, VSync on) with the hardware renderer; elsewhere 120 acts as 60.
The emulated GPU draws 4x as fast while it does. Measured: race unchanged (car records equal to Original at steps 200
and 400, headless `NFSC_MID_FORCE=1`); 113-116 game pictures per 60 fields (60 fps: 60, Original: 34); windowed at
120 Hz, 576 presents in 300 fields, 71 % of on-screen intervals one refresh, 14 % two, 7 % two pictures on one refresh
(the 60 fps mode: 77 % at two refreshes). Not verified: how it looks to a player (no hand play).

**Skip Intro Movies** (Game page, off by default). Start skips each boot movie (`hw_set_intro_skip(0x0008)`: pressed
2 fields in 8 while MDEC commands are written, until 10 s after the last movie). Headless: title at field 1140 (Cross:
1260) instead of 5640; the Game Mode menu after it is the same picture (hash) at field 2820 instead of 7320. Windowed
with `skip_intro=1` in settings.ini: title shot at 1200, Game Mode at 2900.

**Fast Loading** stays at 2x: 3x and more give disc errors (measured 2026-12-04, see "Loading (2026-12-04)" above: `CdlGetlocL` finds the drive paused). Not retried.

**Pad remapping** (Controls page, every game): each PlayStation button can take any pad button
(`pad_cross` ... `pad_select`, env `NFSC_PAD_CROSS` ...); the d-pad stays fixed. Proof: default map with A pressed and
the map Cross=X, Square=A with X pressed give the same frame (md5), and the swapped presses without the remap differ.

## Play-test fixes, 60/120 fps and the cockpit mirror (2026-12-09)

**Before (owner's play-test 2026-12-08, measured again).** Windowed, owner's settings, 120 fps: 45 new pictures a second,
12 % of intervals at 8.3 ms, 2,005 holds over 25 ms in 20 s; the 120 Hz lock held (4 changes), the host was late on
5,270 of 6,799 fields and the hook kept drawing anyway. Headless at 120 (`NFSC_MID_FORCE=1`): 199 of 3,000 fields with
one picture, 824 pictures clamped at alpha 1, steps between pictures spread from 0.1 to 0.7 (even would be 0.28).

**Pictures at fixed times.** The hook keeps the last three steps (car and camera words, tick time of each). The step
that leaves the step counter (`GP+0x40`) at k runs after tick k+1, so a step's time is tick(k+1). A picture for the
field ending at v shows the state at v - one step - half a field, blended between the two kept steps around it; no
clamp (outside the kept steps: no picture). The runtime's plan (`hw_field_plan`) says per field how many pictures
(0/1/2) and the mode; the mode holds for a whole step. Camera and the followed car blend as one group; a view change,
another followed car, a crash reset or a jump over 8 m is a cut: the newest step's own picture once, then no new picture
until time passes it (never back in time). After each blended render a check compares the drawn camera with the box
of the two steps (0.25 m) and the camera-car distance (0.5 m); a failure snaps that step's pictures to the nearer step
(0 failures in the runs below). Pictures are tagged for the present trace (`hw_picture_tag`).

**The render changes the race.** The render (`0x80048574`) also advances `GP+0x858` (a counter, reset when the view
changes: the Triangle toggle is handled inside the render) and `GP+0x15A0` (an accumulator, about +20 per render), and
the simulation reads both. Drawn once per field instead of once per step, they made the player's car leave the
Original's line at step 994 of an 8-car Single Race (injecting the Original's values before each step removed it).
Fix: every step renders at least once (when the plan has no picture for it, a repeat of the picture on screen); each
extra render of a step gets the values the step's first render saw (both globals and each car's render-only words
+0x344..+0x364, +0x394, +0x398) and they are put back after it.

**After (headless, `NFSC_MID_FORCE=1`, Triangle every 300 fields, steering pulses; fields 5300-9000):**

| Race | Mode | car records vs Original (steps 200-1800) | pictures | cuts | held | backwards |
|---|---|---|---|---|---|---|
| Time trial | 60 / 120 | equal / equal | 4,414 / 8,807 | 26 | 31 / 83 | 0 |
| Head to head | 60 / 120 | equal / equal | 3,571 / 7,128 | 18 | 23 / 60 | 0 |
| Single race, 8 cars | 60 / 120 | equal to 1200; at 1800 car 0 +0x5cc/+0x5d4 differ | 3,576 / 7,137 | 21 | 23 / 61 | 0 |

The two words at step 1800 change around view changes and also differed with the old code; the positions are equal.
Time trial, fields 5300-8999: 120 fps 3,650 of 3,700 fields with two pictures, step spacing 0.3 in 7,288 of 7,326
(the rest at cuts); 60 fps 3,674 fields with one, spacing 0.6 in 3,623 of 3,673. `NFSC_FPS60_ALPHA=1` (every picture
at the newest step): 1,139 of 1,201 pictures byte-equal to an Original picture; the other 62 are in an off-road stretch
(dust near the car; the old code also had 49 there). Determinism gate: hash `2ea0755af4f89a5b`.

**Cockpit mirror (P1-3).** The mirror is drawn as its own view: `f_8001a484` sets the projection centre (main view
x 160, mirror 38). While the centre is not 160 in a race the hook turns the GTE widescreen narrowing off
(`hw_set_widescreen(0)`), and `hw_set_wide_frames(mode)` keeps the race pictures marked wide. The mirror's 2D frame
(textured quad `2Eh`, x 256-326) and its section are marked narrow, so the renderer's box narrowing puts them at their
4:3 place; the frame is cut at x 320 so no gap opens. Shots at frame 4500 (4:3 / 16:9 / 16:10): the mirror sits in its
frame with a correct picture; 4:3 byte-identical to before.

**Open (closed below).** The dashboard's two round air vents (right side) stayed oval at 16:9/16:10. Windowed
pacing after the rework is not measured: the machine was at load 55-130 all night (other ports running), where even
Original paced unevenly; 60 and 120 are marked experimental in the row help until it is. The Original "50 ms holds"
(P1-5) did not show (1 in 20 s, load high); not settled.

## Dashboard vents and the mid-race frame-rate switch (2026-12-09)

**Vents (P1-4).** Edge fill drew the middle 60 % of each half at the 4:3 scale and stretched the outer 40 % to the
screen's edge; the Diablo's two round vents (dash tiles at x about 230-260 of 320) lie in the outer part, so they were
ovals (width/height 2.6 at 16:9). The runtime now takes the ranges kept at 4:3 scale from the game:
`hw_set_hud_keep(ranges, pairs)` (pairs of x from the picture's centre; default: the old middle 60 %, bit-exact). The
renderer (`GPU_HW::LoadVertices`, NFSC_SWAN) cuts an axis-aligned, unflipped textured quad at one texel per pixel at
each range edge, so each strip gets one scale (the texture is interpolated between corners: a per-vertex map alone
cannot bend inside a tile). NFS1 sets `{-96, 64}, {88, 176}` while the player's car word `0x8010d1fc` is 1 (Diablo, the
default car; per frame in `hud_list`): the vents and the gauge keep their 4:3 shape, the band 64-88 and the left edge
are stretched more. Dash pieces over the kept middle that are not 32-wide tiles (the steering wheel) are narrowed whole
so they do not widen with the band. The other cars keep the default (their tachometer or dash edge lies in the band).
Shots (windowed, frames 4200/4300/4450, cockpit view): vents width/height 1.55 at 16:9 (4:3: 1.5); 4:3 byte-identical
to before; the other seven cars at 16:9 byte-identical to before; NFS2-NFS5 HUD and menu shots at 16:9/16:10
byte-identical to before (they use the default).

**Mid-race switch Original -> 60/120 (one picture back).** In the Original branch of the render hook, the time of the
picture on screen (`shown_t`) was set to the newest snapshot, but the game's picture shows step `GP+0x40`, one step
past it; the first in-between picture after a switch was then older than the picture on screen (trace: step 881, then
880.05). Now `shown_t` is that step's time (and the exact snapshot time once its snapshot is taken). Proof, windowed
with the overlay's apply path (`NFSC_TEST_SET="5300:frame_rate=N"`), fields 5250-6700: before 1 back picture, after 0
back / 0 ahead at 60 and 120; step dumps at steps 50-850 equal; words written by the steps after the switch equal to
Original except the words the 60/120 runs from the start also change (GPU packet links, packet buffers, stack); the car
record equal.

