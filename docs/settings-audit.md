# Settings audit: Need for Speed (nfs1)

One row per row of the overlay menu. A row ships only if it is proven in this game: "it sets a variable" is not proof;
the change must be seen (a frame, a log line, a measurement). Status: `proven`, `partial` (say what is missing),
`broken`, `not tried`.

Method for picture rows (2026-12-04): the same game frame shot with the row on and off (`NFSC_SHOT_FRAMES`,
`NFSC_SHOT_DIR`, the scripted pad `NFSC_PAD_SCRIPT`, a throwaway HOME). Two runs with equal settings give byte-identical
shots, so a difference is the row alone. Numbers: mean absolute difference per channel (0-255); frame 850 = menu,
4700 = race start (cockpit view). Details and pictures: `docs/PORTING-nfs1.md`.

| Page | Row | settings.ini key | Applies | What it does in this game | How proven | Status |
|---|---|---|---|---|---|---|
| Display | Display | `fullscreen` | at start and at once | window or full screen | `fullscreen=1` at start: swapchain 3456x2104 then 3456x2168 (the whole screen); window: the window's size | proven |
| Display | Aspect Ratio | `aspect` | at once | 4:3, stretch, integer scale | 2000x1120 window (`NFSC_WINDOW_SIZE=1000x560`): 4:3 1493x1120, Stretch 2000x1120, Integer 1280x960 (4 x 240), widescreen race 1991x1120 | proven |
| Display | Filter | `filter` | at once | nearest, bilinear, sharp bilinear | sharp bilinear vs bilinear: 0.30 menu, 5.07 race; crisp pixels with soft edges | proven |
| Display | Sharpening | `sharpen` | at once | contrast-adaptive sharpening, 3 levels | High: 0.23 menu, 0.75 race; crisper texture edges | proven |
| Display | Bloom | `bloom` | at once | glow round bright parts, 3 levels | Low/Medium/High: 3.68/6.61/10.29 race; sky, clouds, dashboard glow | proven |
| Display | Color | `color` | at once | Vivid: vibrance 0.35, contrast +8 % | 3.98 menu, 4.77 race; richer sky and rock, grey road unchanged | proven |
| Display | CRT Effect | `crt` | at once | scanlines; scanlines + aperture mask + vignette | 10.31 / 14.90 race; lines per source line, RGB triads | proven |
| Display | VSync | `vsync` | at once | wait for the display refresh | on: FIFO swapchain, press to present 33-58 ms; off: the swapchain is made in immediate mode (log), press to present 48-59 ms (no gain: the game's own frame is the limit) | proven |
| Display | Show FPS | `fps_counter` | at once | the game's own frames per second (GP1(05h) flips) | shows 34 in a race, matching the 33.3 Hz sim | proven |
| Audio | Master Volume | `volume` | at once | the samples scaled before they go to the device | audio tap (`NFSC_AUDIO_TAP`): RMS 4826 at 100 %, 2413 at 50 %; the part before the change identical | proven |
| Graphics | Renderer | `renderer` | next start | hardware (SwanStation Vulkan, default) or software (Beetle) | hardware frames match software frame for frame at 1x (crop fixed); 100 s race user CPU: software 4x 58 s, hardware 4x 18 s, 8x 21 s, 8x + 60 fps + 16:9 25 s at 61 fps; 0 underruns in each | proven (software↔hardware through the menu's restart marker not run) |
| Graphics | Internal Resolution | `internal_resolution` | at start and at once | 1x/2x/4x/8x; software clamped to 4x | hardware 8x vs 4x: race 2.35 / 2.85 (frames 4700 / 5200), menu 0.00; software 4x vs 1x: race 7.60; live sweep 8x/4x/2x during a race: no crash, picture intact | proven |
| Graphics | Dithering | `dithering` | at once | the 15-bit colour dither on or off | off: race 1.49 (smooth gradients on the gear digit), menu 0.0 (still images) | proven |
| Graphics | Precise Vertices | `precise_vertices` | at once | PGXP: exact x/y and depth for vertices the GTE and the game's six CPU projectors make (hardware) | off vs on: race 6.50 / 5.61, menu 0.00; road and car textures no longer warp; per 60 fields about 66k vertices found, 10k not (2D HUD), 8k ambiguous | proven (shake reduction not measured; a thin seam on a guard rail) |
| Graphics | Texture Filtering | `texture_filter` | at once | nearest, bilinear, JINC2, xBR (hardware) | bilinear 2.35 / 2.48, xBR 7.09 / 1.39, menu 0.00 | proven |
| Graphics | Anti-Aliasing | `anti_aliasing` | at once | MSAA 2x/4x (hardware) | 4x: 6.63 / 0.28 (smoother polygon edges), menu 0.00 | proven |
| Graphics | Widescreen | `widescreen` | races, at once | 16:9 view in races only: GTE hack for RotTransPers objects, camera-space X 3/4 for the CPU-projected track, scenery and shadow | menu 0.0; every 3D primitive of a race field changes, HUD does not; derrick, gantry, road, cars and shadow line up; sim state equal after steps 600-880 | proven (chase and cockpit views; HUD and dashboard stretched) |
| Graphics | Frame Rate | `frame_rate` | races, at once | Original 33 fps; 60 fps renders blended car/camera state once per field | flips 60 per 60 fields (Original 33-34), counter 60.0; RAM after sim steps 300-2100 of an 8-car race identical outside render copies | proven (single view; split screen keeps 33) |
| Advanced | Fast Loading | `fast_loading` | next load | CD reads 2x faster while a file loads | race load 14 s -> 10 s, 0 disc errors | proven |
| Advanced | Logs | none | at once | opens the logs folder in Finder | overlay script: a Finder window "logs" opens on the player folder's `logs/` | proven |

Fixed during the audit (2026-12-04): Dithering Off saved in settings.ini was ignored at start (the host always started
the GPU with dither on); the row now sets `NFSC_DITHER` at start and the host reads it.

Fixed after the owner's play-test (2026-12-04): the first Widescreen version scaled only GTE-projected objects (cars,
gantries) while the CPU-projected road and scenery were stretched (cars off the road, a derrick cut in half); 60 fps
did not blend the track slice (near road and roadside jumped every few fields); the game's mid-field flip tore the
picture. Details: `docs/PORTING-nfs1.md`.

Changed after the owner's play-test (2026-12-08): Frame Rate 60/120 draw at fixed times from a three-step history and
follow the runtime's late plan; the render's own counters are kept per step, so an 8-car race is equal to Original
again (it drifted at step 994 before); 60/120 are marked experimental (windowed pacing not measured). Widescreen: the
cockpit mirror at its 4:3 place. Details: `docs/PORTING-nfs1.md`, "Play-test fixes (2026-12-09)".

Fixed after the owner's play-test (2026-12-04, second round): a saved Internal Resolution was ignored at start (read
before settings.ini was loaded: every start ran at 1x until the row was changed). Race frame with 4x saved: 1x before,
4x after. Master Volume moved from the SDL stream gain to the samples (so a tap can measure it).

Hardware renderer rows (2026-12-05): A/B shots at frames 850 / 4700 / 5200 of the same scripted race; two base runs are
identical. A live sweep through every row during a race (resolutions, dither, precise vertices, all filters, MSAA 2/4)
ran without a crash; 15 underruns came from the rebuilds the changes cause. Fixed during it: a texture-filter change
crashed MoltenVK (the renderer's settings were applied with a render pass open; now applied at field end, in the reset
state, and the VRAM is re-read from Beetle's exact copy).

Removed rows: Internal Resolution 8x for the software renderer (too slow; 8x stays for the hardware renderer).

# Settings audit: Need for Speed II (nfs2)

Method (2026-12-05): as for NFS1. One windowed run per setting (a throwaway HOME whose `player/settings.ini` holds that
one row; all others default: hardware renderer, 4x, precise vertices on), 1280x960 window, the scripted race
`games/nfs2/tests/race_pad.txt`, shots at frames 1500 (title/loading), 4000 and 4600 (race, cockpit view). Two base
runs give identical shots. Numbers: mean absolute difference per channel (0-255) to the base run, frames 1500 / 4000 /
4600. The Display rows other than those below, Master Volume, VSync and Logs are host code shared with NFS1 and proven
there; not run again for this game.

| Page | Row | key | Applies | What it does in this game | How proven | Status |
|---|---|---|---|---|---|---|
| Display | Filter | `filter` | at once | nearest instead of bilinear | 0.04 / 2.48 / 1.46 | proven |
| Display | Sharpening | `sharpen` | at once | Medium | 0.03 / 0.54 / 0.67 | proven |
| Display | Bloom | `bloom` | at once | Medium | 0.05 / 1.03 / 1.16 | proven |
| Display | Color | `color` | at once | Vivid | 0.17 / 5.03 / 4.85 | proven |
| Display | CRT Effect | `crt` | at once | scanlines | 0.06 / 2.00 / 2.79 | proven |
| Display | Show FPS | `fps_counter` | at once | the game's pictures per second (GP1(05h) flips) | flips per 60 fields in a race (headless `NFSC_FLIPS`): Original 35-40, 60 fps 64-65 | proven |
| Graphics | Renderer | `renderer` | next start | software instead of hardware | 0.03 / 2.14 / 2.93; race picture intact | proven |
| Graphics | Internal Resolution | `internal_resolution` | at start and at once | 8x / 1x instead of 4x | 8x 0.04 / 1.62 / 2.01; 1x 0.13 / 3.13 / 3.95 | proven |
| Graphics | Dithering | `dithering` | at once | off | 0.00 / 2.11 / 2.73 | proven |
| Graphics | Precise Vertices | `precise_vertices` | at once | off (PGXP covers the GTE's vertices; the game's CPU projector `0x800a87a8` is not hooked) | 0.00 / 0.98 / 1.71 | proven (CPU-projected points, if drawn, not covered) |
| Graphics | Texture Filtering | `texture_filter` | at once | bilinear / xBR | bilinear 0.14 / 1.74 / 2.32; xBR 0.09 / 0.69 / 1.03 | proven |
| Graphics | Anti-Aliasing | `anti_aliasing` | at once | MSAA 4x | 0.00 / 0.09 / 0.13 (polygon edges only) | proven |
| Graphics | Widescreen | `widescreen` | races, at once | 16:9 by narrowing camera-space X (SetRotMatrix/SetTransMatrix hooks) | 0.00 / 39.0 / 42.2: the title is unchanged, the race fills 16:9; road, walls, cars, bridges and mirrors line up | proven (2026-12-05: the wedges at the edges came from the CPU projector `0x800a87a8`, now narrowed too; Mediterraneo start and Proving Grounds frames 4200/4600 fill the edges) |
| Graphics | Frame Rate | `frame_rate` | races, at once | the race loop runs on a 4x faster CPU and 8x faster GPU; one picture per field (two at 120 fps) drawn from step i + 1 with every car's and the camera's transform interpolated between steps i and i + 1 (cars from the game's table `0x800f7270`); a cut of the camera or its car shows the step picture; the runtime's plan leaves out late pictures and steps down 120 -> 60 -> Original | 2026-12-09 (PORTING-nfs2 section 17): player car's screen size per picture, near chase, 3.1 min headless: size changes over 15 % in 1.5 % (60) / 1.1 % (120) of pictures, Original 1.7 % (before the fix 15.6 % / 35.4 %); 0 car vanish; camera between the step cameras in 4,522 of 4,522 in-between pictures; alpha 0 = the step before (box within 1 px 97.7 %); 0 pictures out of order (present trace); step-written words at steps 200-1000 equal to Original except stack words | proven headless and windowed at light settings; at the owner's settings (8x, JINC2, MSAA) the host fell behind and the plan ran mostly at 60/Original on a loaded Mac (not re-measured idle) |

Not offered for this game: Fast Loading (NFS1's hook).

## Rows added and pages regrouped (2026-12-06, all three games)

The overlay now has the same pages in NFS1, NFS II and NFS III: Display (window, aspect, VSync, FPS, the game's
Widescreen and Frame Rate), Graphics (renderer and everything it draws: resolution, texture filtering, MSAA, FXAA,
precise vertices, dithering, scaling filter), Effects (sharpening, bloom, colour grading, vignette, CRT), Audio, Controls,
Game (NFS1's Fast Loading), Advanced. settings.ini keys are unchanged, so old settings files load as before.

Picture rows: NFS II, race frame 4300 (`games/nfs2/tests/race_pad.txt`), 640x480 window, each row set at frame 10, the
same frame against a run with nothing changed (a second unchanged run: 0.00, byte-identical). Mean absolute
difference per channel. The rows are in the presenter's last passes, shared by every game.

| Page | Row | settings.ini key | What it does | Proof | Status |
|---|---|---|---|---|---|
| Graphics | Post Anti-Aliasing (FXAA) | `fxaa` | luma edge detection and an along-edge blend on the scaled picture (own code), both renderers | 0.95; changes only edge pixels (2x: 3 % of bytes, 8,315 bytes by more than 20) | proven |
| Effects | Color Style | `color` | Original, Vivid (as before), Warm, Cool, Cinematic (film curve) | Warm 1.54, Cool 1.52, Cinematic 6.75 | proven |
| Effects | Brightness | `brightness` | -3..+3, lifts shadows more than highlights | +3: 21.14 | proven |
| Effects | Contrast | `contrast` | -3..+3 | +3: 10.56 | proven |
| Effects | Saturation | `saturation` | -3..+3 | -3: 3.17 (the night race is mostly grey-blue) | proven |
| Effects | Gamma | `gamma` | -3..+3, mid-tones only | +3: 9.60 | proven |
| Effects | Vignette | `vignette` | darker corners, 3 levels (the CRT looks keep their own) | High: 3.50, corners only | proven |
| Effects | Debanding | `debanding` | where 4 samples a few source pixels around differ by less than a step (0.02-0.05), their mean plus 1/255 noise | High: 0.78, 22.7 % of pixels (smooth areas only) | proven 2026-12-06 |
| Effects | Lens Flare | `lens_flare` | the bloom chain's bright parts mirrored through the centre as 4 tinted ghosts and a halo; runs the bloom chain even with Bloom off | High (Bloom off): 12.21, 97.9 % of pixels | proven 2026-12-06 |
| Effects | Chromatic Aberration | `chromatic_aberration` | red outwards, blue inwards, 1.5/3/5 px per 1080 lines at the edge, none in the middle | High: 2.62, 36.8 % of pixels | proven 2026-12-06 |
| Effects | Film Grain | `film_grain` | luminance noise, new every refresh, strongest in the mid-tones | High: 3.40, 60.4 % of pixels | proven 2026-12-06 |
| Controls | Controller | `controller` | Digital Pad or NeGcon (id 0x23) in port 1: through Beetle's pad port (all three games read the pad port themselves; none calls the BIOS InitPAD) | twist 200 turns the wheel in NFS1, NFS II and NFS III races; menus reach the race with the NeGcon from boot in all three. The DualShock (0x73) is offered only in NFS4 (left stick steers by degrees, 2026-12-08). The NFS1-III tests that rejected it (NFS III ignored the stick, NFS1 and NFS II took other menu paths) ran before the runtime's stick order was fixed (2026-12-08: the sticks were sent swapped); not retested | proven |
| Controls | NeGcon pedals | (per game) | the right trigger goes to the game's accelerator: II in NFS1, I in NFS II and III; the left trigger to the other button | race, NeGcon, only one trigger held: NFS1 II 92 km/h, I 0; NFS II I 154, II 0; NFS III I 75, II reverse; after the change NFS1's right trigger: 92 km/h | proven |
| Controls | Stick Dead Zone | `stick_dead_zone` | radial dead zone on the stick before it becomes the NeGcon twist | code path only (no pad attached in tests) | partial |
| Advanced | Memory Cards | | opens `saves/` in Finder | the overlay's action row, same path as Logs | partial (Finder not checked by a person) |

The four rows added 2026-12-06 (Debanding, Lens Flare, Chromatic Aberration, Film Grain) were measured the same way in
a 960x720 window, set from the start by their environment variables; the unchanged repeat run was again 0.00.

Effects asked for and not offered (2026-12-06): ambient occlusion, depth of field, screen-space reflections, god rays
and global illumination need the scene's depth (and normals or light positions); the post passes get only the finished
colour picture, and the PlayStation draws without a depth buffer. Motion blur needs per-pixel motion; blending earlier
pictures smears the HUD and the 60 fps blend. A LUT file loader is possible later (the Color Style presets cover the
same use now).


# Settings audit: Need for Speed Porsche Unleashed (nfs5)

Method (2026-12-08): one windowed run per row, 1280x720 window (2560x1440 shots), a throwaway HOME whose
`player/settings.ini` holds that one row (all others default: hardware renderer, 4x, precise vertices on, bilinear),
the scripted race `games/nfs5/tests/race_pad.txt`, shots at frame 2400 (menu) and 5200 (race, chase view). A second
unchanged run gives identical shots (0.00 / 0.00). Numbers: mean absolute difference per channel (0-255) to the base run,
menu / race / the race's HUD top bar (crop 1920x160 at the top of the 4:3 picture; the effects are drawn over the HUD).
Rows marked "race moved" reach the race earlier or drive differently, so the race shot is another moment.

| Page | Row | key | What it does in this game | Proof (menu / race / HUD bar) | Status |
|---|---|---|---|---|---|
| Display | Aspect Ratio | `aspect` | stretch / integer instead of 4:3 | stretch 33.05 / 60.38; integer 37.15 / 60.28 | proven |
| Display | VSync | `vsync` | off | swapchain "immediate" in the log (base: "vsync"); shots 0.00 / 0.00 | proven |
| Display | Show FPS | `fps_counter` | the game's pictures per second | 0.24 / 0.23; shows 29.8 in the race | proven |
| Display | Widescreen | `widescreen` | 16:9 / 16:10 races, HUD marked as 2D | 16:9 0.00 / 60.95; 16:10 0.00 / 47.60 (menus unchanged); HUD shape: `PORTING-nfs5.md` section 10 | proven (windowed 16:9 shot at frame 5200 after the renderer's box fix: minimap and tach in their frames) |
| Display | Frame Rate | `frame_rate` | 60 fps; 120 fps (falls back to 60 without a 120 Hz display); only transforms move; the camera's state and the field phase kept as at Original (`PORTING-nfs5.md` sections 12, 13) | 2026-12-08 blend killed at the next race's start (demo loop, 60 and 120); 2026-12-09: the 32-44 differing words identified: two leaks fixed (field phase: libcd timeout one count apart; camera run in each extra picture: the sound's per-car values); a race to clock 34,000 (the opponents' 3 laps and a 4th): cars equal at every 200th step, lap records changing at the same steps, the rest only picture buffers, sound voices, CD/GPU queue positions (the same with the speed-up alone); pause, pause-menu switch, Restart Race, demo loop re-checked; present trace 0 out of order | proven headless (no hand play; own finish and 120 Hz screen not checked) |
| Graphics | Renderer | `renderer` | software instead of hardware | 19.43 / 13.38 / 31.34 | proven |
| Graphics | Internal Resolution | `internal_resolution` | 8x / 1x instead of 4x | 8x 0.46 / 1.96; 1x 2.54 / 7.96 | proven |
| Graphics | Texture Filtering | `texture_filter` | bilinear / JINC2 / xBR | 0.14 / 3.32; 0.15 / 3.63; 0.07 / 1.18 | proven |
| Graphics | Anti-Aliasing | `anti_aliasing` | MSAA 4x | 0.00 / 0.14 (polygon edges, 3.1 % of pixels) | proven |
| Graphics | Post Anti-Aliasing (FXAA) | `fxaa` | on | 0.32 / 0.34 / 0.60 (edge pixels, 6.7 %) | proven |
| Graphics | Precise Vertices | `precise_vertices` | off (PGXP covers the GTE's vertices) | 0.00 / 11.39 / 22.80 (the HUD bar differs too; not explained) | proven |
| Graphics | Dithering | `dithering` | off | 0.02 / 2.57 | proven |
| Graphics | Scaling Filter | `filter` | nearest / sharp bilinear instead of bilinear | nearest 0.96 / 2.28; sharp 0.00 / 0.00 (the 4:3 picture is an integer 6x of 240 lines in this window: sharp bilinear equals bilinear) | partial (sharp at a non-integer scale not run) |
| Effects | Sharpening | `sharpen` | Medium | 0.63 / 1.47 / 1.84 | proven |
| Effects | Bloom | `bloom` | Medium | 3.05 / 5.29 / 5.43 | proven |
| Effects | Color Style | `color` | Vivid / Cinematic | 4.23 / 6.06 / 7.91; 6.15 / 9.20 / 11.21 | proven |
| Effects | Brightness | `brightness` | +3 | 19.87 / 18.90 / 26.06 | proven |
| Effects | Contrast | `contrast` | +3 | 8.20 / 9.24 / 13.63 | proven |
| Effects | Saturation | `saturation` | -3 | 3.23 / 6.86 / 6.37 | proven |
| Effects | Gamma | `gamma` | +3 | 7.99 / 11.27 / 14.03 | proven |
| Effects | Vignette | `vignette` | High | 3.51 / 9.49 / 15.69 | proven |
| Effects | Debanding | `debanding` | High | 0.67 / 0.59 / 0.61 (36 % of race pixels) | proven |
| Effects | Lens Flare | `lens_flare` | High | 38.93 / 17.63 / 14.67 | proven |
| Effects | Chromatic Aberration | `chromatic_aberration` | High | 1.04 / 2.22 / 5.75 (strongest at the edges, where the HUD bar is) | proven |
| Effects | Film Grain | `film_grain` | High | 2.72 / 3.51 / 4.18 | proven |
| Effects | CRT Effect | `crt` | scanlines | 6.06 / 10.54 / 12.90 | proven |
| Audio | Master Volume | `volume` | 50 % | audio tap (`NFSC_AUDIO_TAP`, last 10 s of 100 s): RMS 3,888 at 100 %, 1,944 at 50 % | proven |
| Controls | Controller | `controller` | NeGcon in port 1 | 0.00 / 38.05 (race moved: the scripted Cross is not the NeGcon's gas, the car stays at the start); the NeGcon itself: `PORTING-nfs5.md` section 6 | proven |
| Controls | Stick Dead Zone | `stick_dead_zone` | | no pad attached in tests | not tried |
| Game | Fast Loading | `fast_loading` | Off / 2x / 4x / 8x CD data reads in the file reader 0x80092ec8 | 4x: 0.00 / 39.68 (race moved: reached earlier); headless race load 824 / 665 / 580 / 546 fields at 1x / 2x / 4x / 8x, 0 retried reads in 52 file reads each, CD music in the race | proven |

Not run for this game: Display (window/full screen), Logs, Memory Cards (host code, proven in NFS1/NFS II). 
| Game | Skip Intro Movies | `skip_intro` | Start held 4 fields in 8 while boot movies play | headless title at field 1860 (INTRO movie runs over 90 s without); windowed `skip_intro=1`: title at 1900; menu idles into the same demo as after hand presses | proven |

# Rows added in the remaster pass (2026-12-08, all five games)

Proof per game in `PORTING-<game>.md`, section "Remaster pass (2026-12-08)". Race state is compared at equal sim steps
(`NFSC_STEPDUMP`), never at equal fields (the race timer at a given field differs between frame-rate and widescreen
modes in NFS II, NFS4 and NFS5).

| Page | Row | Key | Games | What it does | Proof | Status |
|---|---|---|---|---|---|---|
| Display | Widescreen: 16:10 | `widescreen=2` | all | camera X scaled by 5/6; HUD packets marked as 2D keep their 4:3 shape | car records equal at 4:3, 16:9, 16:10 (NFS1 491 words at steps 100-400; NFS2 8 cars at 200-1000; NFS3 2 cars at 100-900; NFS4 7 cars at 500; NFS5 scene nodes 100-400); windowed shots | proven |
| Display | Widescreen: HUD | (same row) | all | HUD narrowed to 4:3 place; NFS1/NFS2 cockpit edge-filled; mirrors edge-filled (stretched) | windowed shots 4:3/16:9/16:10 at the same frame per game | proven (mirror 3D still stretched in NFS1/NFS2) |
| Display | Frame Rate: 120 fps | `frame_rate=2` | all | a second picture in each field (`hw_present_mid`), only on a 120 Hz display with VSync and the hardware renderer | race state equal to Original at equal steps (NFS5: since 2026-12-09 all race state; only picture buffers, sound voices and CD/GPU queue positions differ, see the NFS5 section); headless flips per 60 fields: NFS1 113-116, NFS2 111-120, NFS3 120, NFS4 120, NFS5 120; NFS1 windowed at 120 Hz: 115 pictures a second | proven headless; on screen NFS1 only |
| Display | Widescreen: HUD | (same row) | all | HUD narrowed to 4:3 place; NFS1/NFS2 cockpit edge-filled; NFS1 mirror at its 4:3 place (2026-12-09), NFS2 mirror edge-filled (stretched) | windowed shots 4:3/16:9/16:10 at the same frame per game | proven (NFS2 mirror 3D still stretched; NFS1 dash vents round since 2026-12-09, Diablo only, see below) |
| Display | Frame Rate: 120 fps | `frame_rate=2` | all | a second picture in each field (`hw_present_mid`), only on a 120 Hz display with VSync and the hardware renderer | race state equal to Original at equal steps; headless flips per 60 fields: NFS1 113-116, NFS2 111-120, NFS3 120, NFS4 120, NFS5 120; NFS1 windowed at 120 Hz: 115 pictures a second | proven headless; on screen NFS1 only |
| Display | Frame Rate: 60 fps (NFS4, 2026-12-09) | `frame_rate=1` | NFS4 | blend lag 2.5 steps; cut on camera-mode / police-hold / car-list change or a camera jump over 3 m; view-turn confidence check; runtime frame-rate plan when the host is late | Hot Pursuit police stop: 0 wrong views, 0 back / 0 ahead (present trace), car states equal to Original at 8 steps; forced late: 0 back / 0 ahead (`PORTING-nfs4.md` section 10) | proven headless |
| Display | Frame Rate: 120 fps (NFS4, 2026-12-09) | `frame_rate=2` | NFS4 | as 60 fps, two pictures per field; the pause panel call is drawn once | before: the pause panel over 6,996 of 7,001 race pictures (hook bug); after: 0, and 0 back / 0 ahead over 13,702 pictures | experimental (headless only) |
| Game | Skip Intro Movies | `skip_intro` | all | Start held 4 fields in 8 while boot movies play, until 20 s pass with none | title at field: NFS1 1140 (was 5640), NFS2 950 (8250), NFS3 1020 (6920), NFS4 1340 (7300), NFS5 1860 (over 90 s movie); next menu unchanged | proven |
| Game | Fast Loading | `fast_loading` | all | faster CD only around the file loader | NFS1 2x (3x+ errors); NFS2 2x (3x+ restarts reads); NFS3 2x/4x/8x; NFS4 2x/4x; NFS5 2x/4x/8x; 0 disc errors at the offered factors | proven (one load per factor) |
| Controls | Button remapping | `pad_cross` ... `pad_select` | all | each PlayStation button to any pad button; d-pad fixed | NFS1: swapped map with swapped presses gives the same frame (md5) | proven in NFS1 |
| Controls | Controller: Analog Pad | `controller=dualshock` | NFS4 | DualShock in port 1, left stick steers | car 0 X at step 800: centre 259, half 294, full 326 | proven |

# Shared runtime fixes after the play-test (2026-12-09, all five games)

Branch `fix/ps1-shared`. Runtime only; each game takes up the frame-rate plan (`hw_field_plan`, `hw_picture_tag`) in
its own branch. Tools: `NFSC_TRACE_PICTURES=1` (one line per hand-over and per present), `tools/present_stats.py`
(new pictures a second, steps back/ahead, interval histogram; `--lag 1` for NFS1 and NFS3), `NFSC_FORCE_LATE`,
`NFSC_FRAME_RATE_SCRIPT` (headless, by field number). API in `runtime/psx_hw.h`.

| Page | Row | Key | What changed | Proof | Status |
|---|---|---|---|---|---|
| Display | Show FPS | `fps_counter` | counts new pictures presented (a hand-over shown for the first time), not GP1(05h) flips; never above the refresh rate | trace `fps t` lines: readout equals presented new pictures; NFS3 pause at Original was 448 flips per 60 fields | proven (runtime) |
| Display | Frame Rate: 60/120 | `frame_rate` | one late policy for all games: late in 8 of 60 fields -> one mode down, held 2 s (doubling up to 32 s if it drops again within 30 s), back up after 60 calm fields; no in-between picture while the game's step stands still (pause, menus) | `tests/fps_plan_test.c`; headless reference integrations: NFS1 forced late 120 -> 60 -> Original and back, last-frame hash equal to the run without late; NFS3 every 10th field late: out-of-line pictures 146/150 -> 0; NFS4 pause at 120: mid pictures 1,000 -> 0 in 1,001 fields | proven headless with reference integrations; each game adopts it |
| Display | Frame Rate: 120 fps | `frame_rate=2` | the mid-field hand-off no longer waits for the presenter; the display lock rides through up to 30 failing fields instead of dropping and resetting the present lead | before: NFS1 windowed at 120 Hz under heavy load, lock dropped 9 times in 40 s, 46 new pictures/s ; windowed under the same load, NFS1 with the reference integration: the 120 row steps down to 60 (holds 2, 4, 8, 16, 32 s), 59.8 new pictures/s, 94 % of intervals even, 2 holds over 25 ms (runtime alone: 47.0/s, 30 %, 75 holds); pause 60.3/s with 0 mid pictures | 113-120 pictures/s not verified on screen: the test machine was loaded (load 50-100) |
| Display | (overlay) | `NFSC_OVERLAY_NO_PAUSE` | the settings overlay pauses the game (fields, audio, race clock); pacing restarts on close | NFS4 windowed, test pad Back+Start at frame 900: overlay open, game frames stop at 901 for the remaining 45 s | pause proven; resume path by code only |
| Effects | Sharpening | `sharpen` | done on the game's own pixels inside the scaling pass, before the scale to the window (was: after it) | NFS2 race, owner's settings (8x, Sharp Bilinear, Sharpening High), row-profile high-pass at frame 4300 / 4700: 0.198 -> 0.162 / 0.162 (Bilinear) -> 0.099; 4x Sharp Bilinear 0.652 -> 0.259; no sharpening 0.095 / 0.075; the 2-pixel grid in a 4x zoom crop is gone | proven in NFS2 (shared shader: all games) |
| Graphics | Scaling Filter | `filter` | unchanged; the play-test's fine lines came from Sharpening after a non-whole scale (8x: 1920 lines into 2104, where Sharp Bilinear equals Bilinear), worst with Sharp Bilinear at 2-4x (rows 2 and 3 pixels tall) | see Sharpening | proven in NFS2 |

Older rows above that this section corrects: Show FPS (NFS1, NFS II, Porsche Unleashed) counted flips, it now counts
shown pictures; the 120 fps rows' "flips per 60 fields" stay valid as game-side proof.
# NFS III Frame Rate after the play-test (2026-12-09)

Proof in `PORTING-nfs3.md`, section 10. "Out-of-line": a picture's shown step ahead of both neighbours (trace
`NFSC_TRACE_FPS60=1`); `NFSC_FORCE_LATE` (runtime; `NFSC_FPS60_LATE` before 2026-12-09) / `NFSC_FPS60_LOCKLOSS` force late or unlocked
fields headless. Since 2026-12-09 the policy is the runtime's `hw_field_plan` (`PORTING-nfs3.md` section 11).

| Page | Row | Key | Games | What it does | Proof | Status |
|---|---|---|---|---|---|---|
| Display | Frame Rate: 60 fps | `frame_rate=1` | NFS3 | one blended picture per field, 3.0 steps behind; a late field repeats the last picture; late in 8 of 60 fields: Original pacing for at least 2 s (up to 32 s when it keeps dropping) | out-of-line pictures headless 141 -> 0 (10 % late), windowed at the owner's settings under heavy machine load 679 -> 0; step dumps equal to Original outside render copies; determinism hash unchanged | proven (on the owner's screen not checked) |
| Display | Frame Rate: 120 fps (experimental) | `frame_rate=2` | NFS3 | as 60 with a second picture per field, 3.6 steps behind; falls to 60, then Original, when late | out-of-line headless 142 -> 0, windowed 1,313 -> 0; windowed at the owner's settings 62 pictures per 60 fields (two renders a field do not fit under load) | experimental: not verified at 120 on an idle Mac |

# Widescreen dashboard and mid-race frame-rate switch (2026-12-09)

| Page | Row | Key | Games | What it does | Proof | Status |
|---|---|---|---|---|---|---|
| Display | Widescreen: HUD (NFS1 cockpit) | `widescreen=1/2` | NFS1 | edge fill keeps the game's ranges at 4:3 scale (`hw_set_hud_keep`): Diablo dash vents and gauge round, the band between them and the edges stretched; other cars and games keep the middle 60 % | windowed frames 4200/4300/4450: vents width/height 2.6 -> 1.55 at 16:9 (4:3: 1.5); 4:3 byte-identical; other seven cars and NFS2-NFS5 HUD/menu shots at 16:9/16:10 byte-identical to before | proven (Diablo only; the other cars' dash vents not checked one by one) |
| Display | Frame Rate: switch mid-race | `frame_rate` | all | Original -> 60/120 during a race | windowed, overlay apply path (`NFSC_TEST_SET`), runs switched at a race field vs Original and vs 60/120 from the start: 0 back / 0 ahead pictures after the switch in all five games (NFS1: 1 back before the fix in `f_80048574`); no crash or hang; race state equal: step-written words (NFS1-NFS4) and NFS5's scene nodes and globals differ only where the runs at 60/120 from the start also differ, or in picture data (NFS1 GPU packet links and buffers at 120; NFS3 picture double buffer and interrupt scratch at one step; NFS5 packets and ordering tables); NFS5 race clock equal; NFS5 re-checked after its 2026-12-09 60/120 rework (after the merge): 0 back / 0 ahead, clock and scene nodes equal, one sound voice-table word (0x800c5a80) at one step at 120 | proven windowed (load 9-35) |

