# Settings audit: Road & Track Presents: The Need for Speed (nfs1)

Status: version 0.2.0. Every row of the settings menu, what it does, and the proof for it in this version. "Not measured in this version" means that the code is there, but no number or picture proves it.

The rows under Picture, Effects, Sound, Controls and Other are the same code in all five games (`runtime/host/settings.cpp`). The rows of this game are in `games/nfs1/main.c`.

**The file.** The settings are saved in `player/settings.ini`, one `KEY=value` line for each row. The tables name the keys. A key set as an environment variable wins at the start. Settings of version 0.1.0 are taken over at the first start; the old file stays as `settings-0.1.ini`.

**What the tests cover.** `tests/settings_test.cpp` checks every shared row: it is complete, its choices are in order, its key exists once. It also checks that a file of 0.1.0 is taken over with its choices, and that the FPS rows are read back from the file (1,298 checks). The tables call this the settings test. It does not look at a picture.

**How the picture numbers were made.** One scripted race in the cockpit view, in a 1280×800 window at 4x with all other rows at their default. One row was changed for a few frames, then put back. The same frame of a second run without changes is the reference. The first number is the share of the window's pixels that changed at all, the second the share that changed by more than 16 of 255. So the numbers show that a row acts, not how good it looks. One frame was compared for each value.

The game's own picture is 320×240 in a race and 512×240 in the menus.

## Settings of this game

| Section | Setting | Key | Choices (default in bold) | What it does | Proof |
|---|---|---|---|---|---|
| Graphics | Widescreen | `NFSC_WIDESCREEN` | **Off (4:3)**, 16:9, 16:10 | Races only, at once: a wider view. The HUD and the mirror keep their shape, the dashboard is widened at its outer edges. Menus stay 4:3 | 16:9: 94.2 % / 68.8 %, 16:10: 82.5 % / 30.7 %. The race is unchanged: the car records and the race clock (491 words) are equal at 4:3, 16:9 and 16:10 after steps 100 to 400. How it works: [Widescreen](PORTING-nfs1.md#widescreen). Split screen not tested |
| Graphics | Frame Rate | `NFSC_FRAME_RATE` | **Original (33 fps)**, 60 fps, 120 fps | Races only, at once: more pictures with cars and camera placed between the game's steps. Experimental. 120 needs a 120 Hz screen, VSync on and Renderer Hardware; elsewhere it is 60 | New pictures in 60 fields, headless: 33 to 34, 60, 113 to 116. On the screen: [Speed](#speed). The race is unchanged: 26 steps of an 8-car race compared, see [60 and 120 fps](PORTING-nfs1.md#60-and-120-fps). Off in split screen |
| Tweaks | Fast Loading | `NFSC_FAST_LOADING` | Off, **On** | Reads the disc twice as fast while the game loads a file | A race loads in 10 s instead of 14 s, with 0 disc errors. 3x and more give errors: [Loading](PORTING-nfs1.md#loading) |
| Tweaks | Skip Logo Movies | `NFSC_SKIP_INTRO` | **Off**, On | From the next start: skips the movies before the title screen | The title comes at field 1140 instead of 5640. The Game Mode menu after it is the same picture |

## Picture

All rows are in the section Graphics and work at once, except Renderer.

| Setting | Key | Choices (default in bold) | What it does | Proof |
|---|---|---|---|---|
| Display mode | `NFSC_FULLSCREEN` | **Window**, Full Screen | A window or the whole screen | Settings test. The switch itself is not measured in this version |
| Aspect Ratio | `NFSC_ASPECT` | **4:3**, Stretch, Integer Scale | The shape of the picture in the window | Stretch: 91.7 % / 54.1 %. The places and sizes of all three are checked by `engine/ps1/tests/picture_test.mm`, for example 240 lines in 1920×1080 with Integer Scale: 1280×960 |
| VSync | `NFSC_VSYNC` | Off, **On** | Waits for the screen's refresh | On: the even pictures under [Speed](#speed). Off is not measured in this version |
| Show FPS | `NFSC_FPS_COUNTER` | **Off**, On | Two numbers: the new pictures each second, and the slowest of that second in milliseconds. A picture shown again does not count | In a race: 33, and 36 to 47 ms |
| FPS Corner | `NFSC_FPS_CORNER` | **Top left**, Top right, Bottom left, Bottom right | Where the numbers are. Shown while Show FPS is On | All four corners seen in one race, each at once |
| FPS Size | `NFSC_FPS_SIZE` | Small, **Medium**, Large | How big the numbers are. Shown while Show FPS is On | All three seen in every corner |
| Renderer | `NFSC_RENDERER` | Software, **Hardware (Metal)** | From the next start. Software is the console's own drawing, pixel for pixel; it does not narrow the widescreen HUD | Both pass the window test `tools/smoke.sh`: 85 s into a race, picture not black, at most 2 sound gaps. At 1x, Hardware against the console's picture memory: menu 0 of 122,880 pixels differ, movie 0, race 280 of 76,800 (0.36 %) |
| Resolution Scale | `NFSC_INTERNAL_RESOLUTION` | 1x (Original), 2x, 3x, **4x**, 5x, 6x, 8x | Draws the picture at a multiple of its own size. Software stops at 4x | Against 4x: 1x 71.2 % / 14.4 %, 2x 65.6 % / 6.9 %, 8x 60.6 % / 4.3 %. 3x, 5x and 6x were not compared this way |
| Texture Filtering | `NFSC_TEXTURE_FILTER` | **Nearest (Original)**, Bilinear, JINC2, xBR | Smoother textures. Only with Hardware | All three change the picture. The filter code was changed after the comparison, so there are no numbers for this version |
| Anti-Aliasing (MSAA) | `NFSC_ANTI_ALIASING` | **Off**, 2x, 4x | Smoother edges of the 3D scene. Only with Hardware | 2x: 1.3 % / 0.2 %, 4x: 1.9 % / 0.2 % |
| Precise Vertices | `NFSC_PRECISE_VERTICES` | Off, **On** | Exact positions and depth for the corners of the 3D scene. Only with Hardware | Off changes the picture. The code was changed after the comparison, so there is no number for this version. How it works: [Precise vertices](PORTING-nfs1.md#precise-vertices) |
| Dithering | `NFSC_DITHERING` | Off, **On** | The console's dot pattern. Off gives smooth color steps | Off: 68.3 % / 0.0 % |
| Scaling Filter | `NFSC_FILTER` | Nearest, **Bilinear**, Sharp Bilinear | How the picture is fitted to the window | Nearest: 54.0 % / 4.2 %. Sharp Bilinear: no change in this window. It equals Bilinear while the window has fewer than twice the lines of the drawn picture (960 at 4x) |
| Smooth Edges (FXAA) | `NFSC_FXAA` | **Off**, On | Smooths edges in the finished picture, with both renderers | 8.8 % / 0.9 % |
| Picture Look | `NFSC_COLOR` | **Original**, Vivid, Warm, Cool, Cinematic | The colors of the whole picture | Vivid 80.2 % / 13.0 %, Warm 81.5 % / 13.0 %, Cool 81.2 % / 3.7 %, Cinematic 82.8 % / 10.3 % |
| Brightness | `NFSC_BRIGHTNESS` | -3 to +3, **0 (Original)** | Lighter or darker | -3: 82.7 % / 72.0 %, +3: 81.5 % / 80.8 % |
| Contrast | `NFSC_CONTRAST` | -3 to +3, **0 (Original)** | The difference between dark and bright | -3: 83.0 % / 56.5 %, +3: 80.5 % / 43.4 % |
| Saturation | `NFSC_SATURATION` | -3 to +3, **0 (Original)** | Stronger or weaker colors | -3: 46.9 % / 15.9 %, +3: 47.5 % / 15.0 % |
| Gamma | `NFSC_GAMMA` | -3 to +3, **0 (Original)** | Lighter or darker middle tones | -3: 81.2 % / 59.0 %, +3: 81.2 % / 48.8 % |
| Warmth | `NFSC_WARMTH` | -3 to +3, **0 (Original)** | Colors towards orange or blue | Settings test. The picture is not measured in this version |

## Effects

All rows are in the section Graphics and work at once, with both renderers.

| Setting | Key | Choices (default in bold) | What it does | Proof |
|---|---|---|---|---|
| Sharpening | `NFSC_SHARPEN` | **Off**, Low, Medium, High | Sharper detail. It works on the picture's own pixels, before the picture is scaled to the window | Low 67.1 % / 0.6 %, High 71.2 % / 7.0 % |
| Bloom | `NFSC_BLOOM` | **Off**, Low, Medium, High | A glow around bright parts | Low 77.6 % / 0.7 %, High 80.9 % / 28.6 % |
| Debanding | `NFSC_DEBANDING` | **Off**, Low, Medium, High | Smooths small color steps in even areas | Low 9.5 % / 0.0 %, High 32.5 % / 0.0 % |
| Vignette | `NFSC_VIGNETTE` | **Off**, Low, Medium, High | Darker corners | Low 76.2 % / 3.2 %, High 81.3 % / 23.7 % |
| Lens Flare | `NFSC_LENS_FLARE` | **Off**, Low, Medium, High | Reflections of bright parts across the picture. Works without Bloom | Seen in a picture. Its strength was lowered after the comparison, so there is no number for this version |
| Chromatic Aberration | `NFSC_CHROMATIC_ABERRATION` | **Off**, Low, Medium, High | Red and blue split a little towards the edges | Low 50.3 % / 3.3 %, High 61.8 % / 10.3 % |
| Film Grain | `NFSC_FILM_GRAIN` | **Off**, Low, Medium, High | Fine moving noise, most in the middle tones | Low 69.8 % / 0.0 %, High 81.5 % / 0.0 % |
| CRT Effect | `NFSC_CRT` | **Off**, Scanlines, Scanlines and mask | The lines of a tube television, one for each line of the console's picture | Seen in a picture. The number of lines was corrected after the comparison, so there is no number for this version |
| Original Look | none (an action) | Apply | Turns every effect on the finished picture off, from Smooth Edges and Picture Look to CRT Effect. Resolution, textures and shape stay | Settings test |

For the rows with levels, Medium was not compared.

**Not offered:** ambient occlusion, depth of field, reflections, god rays and global illumination need the depth of the whole scene. The PlayStation draws without a depth buffer, and the effects get only the finished picture. Motion blur needs the motion of every pixel; mixing in earlier pictures would smear the HUD.

## Sound

| Setting | Key | Choices (default in bold) | What it does | Proof |
|---|---|---|---|---|
| Master Volume | `NFSC_VOLUME` | 0% to **100%**, in steps of 10% | The volume of the whole game. The samples are scaled before they go to the Mac | Settings test. The loudness is not measured in this version |
| Mute | `NFSC_MUTE` | **Off**, On | Silences the game; the volume stays as it is | Settings row only. Not measured in this version |
| Mute in Background | `NFSC_MUTE_BACKGROUND` | **Off**, On | No sound while another app is in front. The game goes on | Settings row only. Not measured in this version |

## Controls

| Setting | Key | Choices (default in bold) | What it does | Proof |
|---|---|---|---|---|
| Controller Type | `NFSC_CONTROLLER` | **Digital Pad**, NeGcon (analog steering) | What the game sees. NeGcon: the left stick steers by degrees, the triggers are pedals | A scripted race with the NeGcon works. This game looks at the type only while a race loads. It accelerates with the NeGcon's button II, so the right trigger is II: 92 km/h with II held, 0 with I |
| Stick Dead Zone | `NFSC_STICK_DEAD_ZONE` | 0% to 25% in steps of 5%, **10%** | How far the stick moves before the game sees it | The value reaches the controller code (settings test). Not measured in a race |
| Trigger Dead Zone | `NFSC_TRIGGER_DEAD_ZONE` | **Off**, 5% to 25% in steps of 5% | How far a trigger moves before the game sees it. Shown with the NeGcon | The value reaches the controller code (settings test). Not measured in a race |
| Cross, Circle, Square, Triangle, L1, R1, L2, R2, Start, Select | `NFSC_PAD_CROSS` to `NFSC_PAD_SELECT` | any button of the controller, or No button; by default the button in the same place | Which button of the controller presses this PlayStation button. The D-pad is fixed. A button on two rows presses both | A scripted race with the right trigger on Square and R2 on No button drives as with the X button. With R2 left as it is, the trigger also shifts down and the car stays in N |
| Keys of the keyboard, Keyboard keys, Test controller and keys | `key.<button>` | a key for each PlayStation button | The porting kit's own rows | Not measured in this version |

## Speed

Measured on an M1 Pro at 4x and 16:9 in 25 s of a race, by the times at which the screen showed the pictures. The last corrections to the picture came after it.

| Frame Rate | Pictures on the screen each second | Even gaps between them | Longest gap | Sound gaps |
|---|---|---|---|---|
| Original (33 fps) | 60.0, repeats among them | 1496 of 1500 at 16.7 ms | 41.7 ms | 0 |
| 60 fps | 60.0 | 1500 of 1500 at 16.7 ms | 16.7 ms | 0 |
| 120 fps | 119.9 | 2993 of 2996 at 8.3 ms | 29.2 ms | 0 |

Full screen at 3x and 16:9 also gave 60, 60 and 120. What a high scale with xBR costs in this game is not measured.

Software renderer, without a window: with one thread a race ran at 34 fields a second at 8x (the game needs 59.8), which is why Software stops at 4x. With the drawing spread over the fast cores, 4x and 60 fps together reach 169 fields a second.

## Other

| Setting | What it does | Proof |
|---|---|---|
| Game files, Saves, Logs | Open the folder in Finder | Opening in Finder is not checked in this version |
| About | The port's version | none needed |
| All settings | Puts every setting back to its default | Not measured in this version |
