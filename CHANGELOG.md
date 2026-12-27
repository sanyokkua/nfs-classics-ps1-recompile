# Changelog

What changed in each version, newest first. Installed an earlier version? Open the new installer and choose **Rebuild**; your saves and settings stay.

## 0.2.0 (2026-12-26)

All five games have a new renderer, a new settings menu and a new installer. The update also fixes wrong graphics in The Need for Speed, Need for Speed III and High Stakes. Your saves and settings of 0.1.0 are taken over.

### All games

- **Graphics.** Changed: the games draw with Metal, with the port's own renderer. Vulkan and MoltenVK are removed.
- **Settings.** New: a new settings menu. Your settings of 0.1.0 are taken over.
- **Settings.** New: **Warmth**, **Mute**, **Mute in Background**, **Trigger Dead Zone** and **Original Look**.
- **Settings.** New: **Resolution Scale** also has 3x, 5x and 6x.
- **Settings.** Improved: **Show FPS** also shows the slowest picture of each second, in milliseconds. **FPS Corner** and **FPS Size** place the numbers.
- **Settings.** Changed: some settings have new names. **Internal Resolution** is now **Resolution Scale**, **Color Style** is **Picture Look**, **Display** is **Display mode**, **Post Anti-Aliasing (FXAA)** is **Smooth Edges (FXAA)**, **Controller** is **Controller Type**, **Skip Intro Movies** is **Skip Logo Movies**. What you chose stays.
- **Saves.** Fixed: a full disk could damage the memory card. The last good one now stays.
- **Installer.** New: a new installer. It refuses disc images that the game cannot read.
- **Installer.** Fixed: after a power cut during Rebuild, the old app comes back.
- **Technical.** Changed: the renderer, the settings menu and the installer come from the porting kit's shared code.

### The Need for Speed

- **Graphics.** Fixed: at 60 and 120 fps, walls and road could stretch over the view for one picture.
- **Graphics.** Fixed: at 60 and 120 fps, a car beside the camera could be missing for one picture.
- **Graphics.** Fixed: thin lines of the background showed between pieces of the road in the mirror.
- **Graphics.** Fixed: guard rails were bent at their posts.

### Need for Speed II

- **Graphics.** Fixed: switching **Widescreen** off during a race changed the camera.

### Need for Speed III: Hot Pursuit

- **Graphics.** Fixed: fences and walls close to the car were badly bent.

### Need for Speed: High Stakes

- **Graphics.** Fixed: fences and walls close to the car were badly bent.

### Need for Speed: Porsche Unleashed

- **Performance.** Improved: 120 fps holds better. In 0.1.0 it often dropped to about 80 pictures a second.

### Good to know

- 60 and 120 fps are still experimental.

## 0.1.0 (2026-12-09)

The first public release: the first five Need for Speed games of the PlayStation as Mac apps, each built on your Mac from your own USA disc.

- Five games: The Need for Speed, Need for Speed II, Need for Speed III: Hot Pursuit, Need for Speed: High Stakes and Need for Speed: Porsche Unleashed.
- Widescreen races in 16:9 and 16:10. The timers, maps and dials keep their shape.
- Higher resolution, texture filters, smoother edges and picture effects.
- 60 and 120 fps, experimental.
- A settings menu over the game. The game pauses while it is open.
- Controllers and keyboard, with buttons you can change. The NeGcon type steers by degrees; High Stakes also has the Analog Pad (DualShock).
- Fast Loading and Skip Intro Movies.
- Saves on the PlayStation's memory card file, which you can back up.
- Known then: small visual problems in Porsche Unleashed, and at 120 fps it often drops to about 80 pictures a second.
