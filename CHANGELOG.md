# Changelog

Short and honest, for players: what changed that they can see, in plain words. "Updated runtime" when nothing visible
changed. Installed an earlier version? Say so: "open the new installer and choose Rebuild; your saves and settings stay."

## 0.1.0 — 2026-12-09

The first public release. Versions before it were development builds and were not released.

- **Five games** as native Apple Silicon Mac apps, built on your Mac from your own USA disc: Road & Track Presents: The
  Need for Speed (SLUS-00204), Need for Speed II (SLUS-00276), Need for Speed III: Hot Pursuit (SLUS-00620), Need for
  Speed: High Stakes (SLUS-00826) and Need for Speed: Porsche Unleashed (SLUS-01104). The DMG holds no game code or data.
- **What works:** all five games are playable at the Original frame rate (the owner's play-test, 2026-12-09): menus,
  races, saving on the memory card, the settings menu (display, widescreen 16:9 and 16:10, graphics, effects, audio,
  controls, button remapping).
- **60 and 120 fps are experimental** in every game: pacing can be uneven. Original is the tested default.
- **Known issues:** Porsche Unleashed has small visual problems, and at 120 fps it often drops to about 80 pictures a
  second. Not checked: split screen, link-cable 2P, every track and car. See the README.

## 0.0.7 (development build, not released)

- **Every game's name now ends in "(PS1)"** (2026-12-09), for example "Need for Speed Porsche Unleashed (PS1)": the
  app, its window and its folder in `~/Library/Application Support/`. The PC ports of the same games get their own
  apps and folders (before, PC and PS1 Porsche Unleashed replaced each other's app and mixed their files). Installed an
  earlier version? Open the new installer and install the game again: on its first start the new app copies
  saves/ (the memory card) and player/ (settings) from the old folder when that folder holds this PS1 game. The old app and folder
  stay until you delete them.
- **Porsche Unleashed, 60 and 120 fps:** the race now runs exactly as at Original. The
  camera follows your car as at Original (before, it followed more stiffly, and the engine sounds of the other cars
  were computed from that camera), and the race keeps Original's timing after you switch. Compared step by step over
  a whole 3-lap race of the opponents: same cars, lap times and positions. (0.1.0 marks 60 and 120 fps experimental again, in every game.)
- **Porsche Unleashed, 60 and 120 fps:** the game no longer freezes or crashes with them.
  Only the cars, wheels and camera are placed between the game's steps; before, other game values were changed too,
  which could break the race (a second race with 60/120 on crashed at its start). No in-between pictures before the
  start or in the pause menu; the race starts at the same moment as at Original.
- **Porsche Unleashed, 60 and 120 fps:** Start pauses the race again (the pause menu opened and closed at once).
- **Porsche Unleashed, Original:** the race keeps exactly 30 steps a second (it sometimes ran a little fast), and the
  log no longer fills with "VSync: timeout" in races.
- **Every game, the settings menu pauses the game** while it is open (picture and sound stop; the race clock too).
- **Every game, Show FPS** counts the new pictures you see each second (at 60 and 120 fps the in-between ones too),
  never more than the screen's refresh rate.
- **Every game, 60 and 120 fps when the Mac is busy:** if the in-between pictures come late too often, the game steps
  down (120 to 60, 60 to Original) for a while instead of stuttering, and tries again later. No in-between pictures
  in menus and pauses. (Each game takes this up in its own update.)
- **Every game, Sharpening** no longer draws fine horizontal lines over the picture: it now sharpens the game's own
  pixels before the picture is scaled to the window.
- **NFS II, 60 and 120 fps:** the car no longer swells and shrinks against the road between pictures. The in-between
  pictures now move the cars with the camera (before, only the camera moved between the game's steps). When the Mac
  cannot keep up, the game draws fewer pictures by itself instead of uneven ones.
- **NFS1, 60 and 120 fps (experimental):** the in-between pictures come at even steps in time (before, some fields
  had none and others jumped ahead), the camera and your car move together, and a view change shows the new view at
  once instead of a blend from the old one. The race now runs exactly as at Original in every race kind (before, in a
  race with 8 cars your car could drift off the Original's line after about 30 s). When the Mac falls behind, the game
  steps down to 60 or Original for a while.
- **NFS1, cockpit view in widescreen:** the rear-view mirror sits in its frame at its 4:3 place and shape instead of
  being stretched across the right edge.
- **NFS1, cockpit view in widescreen (Diablo):** the two round air vents on the right of the dashboard are round
  again (they were ovals); 4:3 and the other cars look as before.
- **NFS1, switching to 60 or 120 fps during a race:** no longer shows one older picture right after the switch. In
  every game a switch mid-race keeps the race going as before.
- **High Stakes, 60 fps:** police stops and camera changes no longer show a wrong view for a picture (one looked into
  the sky at the end of a stop); at a cut the game's own picture is shown. The picture is now about 40 ms behind the
  game (was 47 ms). When your Mac falls behind, the game drops to Original for a moment instead of showing pictures out
  of order.
- **High Stakes, 120 fps (experimental):** the "Game Paused" panel no longer appears over the running race, and the
  pause menu no longer blinks.
- **High Stakes, Frame Rate help:** Original shows up to 64 pictures a second, fewer in busy scenes.
- **Every game, 16:10:** Display > Widescreen has 16:10 next to 16:9. The race runs as before.
- **Every game, the HUD in widescreen:** timers, speed, maps and dials keep their 4:3 shape and place instead of being
  stretched. In NFS1 and NFS II the cockpit dashboard keeps its round gauges; the rear-view mirror is still stretched in NFS II.
- **Every game, 120 fps:** Display > Frame Rate has 120 fps for 120 Hz (ProMotion) screens with VSync on and the
  hardware renderer; elsewhere it runs as 60 fps. The race runs as before. Not played by hand yet.
- **Every game, Skip Intro Movies** (Game page, off by default): goes straight to the title screen (saves 30 s to
  2 minutes per start).
- **Fast Loading** in every game (Game page): NFS1 and NFS II 2x, NFS III and Porsche Unleashed up to 8x, High Stakes
  up to 4x; only speeds that gave no disc errors.
- **Every game, button remapping** (Controls page): any PlayStation button on any pad button.
- **High Stakes, analog pad:** Controls > Controller has "Analog Pad (DualShock)": steer by degrees with the left stick.
- **NFS III, 60 and 120 fps:** no more pictures that jump ahead and back when the Mac falls behind: such a field
  shows the picture before it again, and after repeated delays the race runs at Original for a moment. Crashes and
  view changes no longer show a mix of two moments. 120 fps is marked experimental: with heavy picture settings it
  usually runs as 60.
- **Need for Speed: Porsche Unleashed** (PlayStation, USA, SLUS-01104) joins the installer: choose the `.cue` of its disc
  image (all 15 tracks: the music is CD audio) and the installer builds it. Races run at the console's 30 pictures a
  second, with correct textures and models, and 16:9 races (Display > Widescreen, no cut walls) and 60 fps races
  (Display > Frame Rate: a picture between each two of the game's 30 steps a second; the race runs as before). Not
  played by hand yet.
- **Need for Speed: High Stakes** (PlayStation, USA, SLUS-00826) joins the installer: choose its disc image and the
  installer builds it. Widescreen and 60 fps races as in NFS III. Not played by hand yet.
- **Need for Speed III: Hot Pursuit** (PlayStation, USA, SLUS-00620) joins the installer: choose its disc image and the
  installer builds it, as for the other two. Widescreen and 60 fps races as in NFS II. Not played by hand yet.
- **Every game, the settings menu:** the same pages in all three games (Display, Graphics, Effects, Audio, Controls,
  Game, Advanced). New picture options: post anti-aliasing (FXAA), colour styles (Vivid, Warm, Cool, Cinematic),
  brightness, contrast, saturation, gamma and vignette. Your old settings stay.
- **Every game, controls:** a NeGcon controller option gives analog steering with a controller's left stick (all three
  games support Namco's NeGcon); the right trigger accelerates, the left trigger brakes. Stick dead zone setting.
- **Need for Speed II, 60 fps:** the jerk the owner still saw in 60 fps races (round 5) is gone on 120 Hz (ProMotion)
  screens with heavy picture settings. Pictures that the graphics chip finished a moment too late showed one refresh
  late, the next one on time: 8 and 25 ms instead of an even 16.7. When that happens the game now shows every picture
  one refresh (8 ms) later, so the rhythm stays even. All three games use this.
- **Every game, new effects** (Effects page): Debanding, Lens Flare, Chromatic Aberration and Film Grain, each Off, Low,
  Medium or High.
- A **Memory Cards** button (Advanced page) opens the folder with your saves.
- Installed an earlier version? Open the new installer and choose Rebuild; your saves and settings stay.

## 0.0.6 (development build, not released)

- **Need for Speed II**, after the fourth play-test: the back-and-forth jerk in 60 fps races is gone. Each picture now
  shows the whole race at one moment (before, part of it was one game step ahead about four times a second). The
  camera no longer twitches left and right when the road bends: it turns smoothly instead of in small steps (60 fps
  only; the race itself is unchanged).
- **Need for Speed II**: no more stutters from the graphics card at high settings (4x, JINC2, MSAA): in the test race
  every screen refresh got its new picture. The rear-view mirrors show the road behind with the hardware renderer
  (before, they were grey or black).
- Need for Speed: updated runtime (it shares the hardware renderer fixes; no visible change tested). Installed an
  earlier version? Open the new installer and choose Rebuild; your saves and settings stay.

## 0.0.5 (development build, not released)

- **Need for Speed II**: 60 fps races are smooth now. Before, most race pictures were not placed between the game's steps,
  and about four times a second one picture moved two steps at once (the car and the road seemed to move back, then
  sharply forward), at any graphics setting. The race itself is unchanged.
- Need for Speed: updated runtime (no visible change). Installed an earlier version? Open the new installer and choose
  Rebuild; your saves and settings stay.

## 0.0.4 (development build, not released)

- **Need for Speed II**, after the second play-test: at 16:9 the whole race scene is drawn (buildings at the sides and
  scenery in the middle distance were missing). With VSync on, each picture now stays on screen for the same time on 60
  and 120 Hz displays, so motion no longer stutters; the sound speed follows by a fraction of a percent. Changing
  graphics settings during a race (for example to 8x with xBR and MSAA) no longer freezes the game. With the heaviest
  graphics settings, crash smoke still costs pictures; 2x keeps them.
- **Need for Speed:** the same steadier picture with VSync on, and no freeze on quick settings changes.
- Installed an earlier version? Open the new installer and choose Rebuild; your saves and settings stay.

## 0.0.3 (development build, not released)

- **Need for Speed II**, after the first play-test: text in menu pop-ups (the car showcase) no longer goes missing or
  blinks with the hardware renderer. At 16:9, scenery at the screen edges is drawn and the sky no longer turns against
  the world. 60 fps is smooth: one picture per screen refresh with the cars and camera placed between the game's steps
  (before, a doubled step showed about four times a second). With expensive graphics settings the game now drops a few
  pictures in heavy scenes (crashes, smoke) instead of slowing down and breaking up the sound.
- Need for Speed: updated runtime (no visible change). Installed 0.0.2? Open the new installer and choose Rebuild; your
  saves and settings stay.

## 0.0.2 (development build, not released)

- **Need for Speed II** (PlayStation, USA, SLUS-00276): the same installer builds it from your disc. Menus, races,
  music, movies, the memory card; every settings row, plus 16:9 races and 60 fps (the race runs on a faster console and
  draws a picture for each of its 64 steps per second; the race itself is unchanged). The icon is the game's title
  picture from your disc.
- Need for Speed: updated runtime (no visible change). Installed 0.0.1? Open the new installer and choose Rebuild; your
  saves and settings stay.

## Road & Track Presents: The Need for Speed (PlayStation, USA)

### 0.0.1 (development build, not released)

The first version.

- The whole game from your own disc image: menus, races, sound, music, the memory card. No BIOS file needed.
- One installer for this repository's games: choose your disc's `.cue`, it builds the game on your Mac in about
  10 seconds and puts **Need for Speed** in Applications. Open it again to play, rebuild or add another disc.
- Graphics: a hardware renderer on the Mac's GPU (the default) with internal resolution up to 8x, precise vertices (no
  wobbling textures), texture filtering and anti-aliasing; the software renderer (the PlayStation's own drawing, up to
  4x) is one row away. Dithering off, 16:9 races, 60 fps by interpolation (the race itself runs at its original 33 steps
  per second), filters, sharpening, bloom, vivid colour, CRT effect.
- The app's icon is the game's title picture, taken from your disc.
- Fast loading: races load in 10 s instead of 14 s.
- The settings menu: Back + Start, F1 or Cmd+,.
- Saves: records and settings on the memory card (`saves/memcard0.mcr`), written to disk 2 s after the game saves and
  when you quit.
