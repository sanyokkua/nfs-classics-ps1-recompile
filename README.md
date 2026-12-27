<p align="center">
  <img src="docs/screenshots/nfs1/logo.webp" alt="The Need for Speed title screen" width="160">
  <img src="docs/screenshots/nfs2/logo.webp" alt="Need for Speed II title screen" width="160">
  <img src="docs/screenshots/nfs3/logo.webp" alt="Need for Speed III: Hot Pursuit title screen" width="160">
  <img src="docs/screenshots/nfs4/logo.webp" alt="Need for Speed: High Stakes title screen" width="160">
  <img src="docs/screenshots/nfs5/logo.webp" alt="Need for Speed: Porsche Unleashed title screen" width="160">
</p>

# Need for Speed Classics PS1 for Mac

The first five *Need for Speed* games of the PlayStation (1996 to 2000) as native apps for Apple Silicon Macs.

**[Download](https://github.com/sanyokkua/nfs-classics-ps1-recompile/releases/latest)** · [Install](#install) · [Controls and settings](#controls-and-settings) · [Player guide](docs/player-guide.md) · [Problems?](docs/troubleshooting.md)

More games ported to the Mac are on this site: **[Mac Game Ports](https://sanyokkua.github.io/porting-kit/)**

> [!IMPORTANT]
> This is an unofficial fan project, made in free time. No game files are included: you need your own copy of each game.

| Game | Year | Developer | Status | More |
|---|---|---|---|---|
| Road & Track Presents: The Need for Speed | 1996 | Pioneer Productions, EA Canada | **Partly tested**, version 0.2.0: races played, also at 60 and 120 fps; tournaments to the end and split screen are not tested | [Game notes](docs/games/nfs1.md) |
| Need for Speed II | 1997 | EA Seattle | **Partly tested**, version 0.2.0: races played; tournaments to the end and split screen are not tested | [Game notes](docs/games/nfs2.md) |
| Need for Speed III: Hot Pursuit | 1998 | EA Seattle | **Partly tested**, version 0.2.0: races played; tournaments to the end and split screen are not tested | [Game notes](docs/games/nfs3.md) |
| Need for Speed: High Stakes | 1999 | Electronic Arts | **Partly tested**, version 0.2.0: races played; tournaments to the end and split screen are not tested | [Game notes](docs/games/nfs4.md) |
| Need for Speed: Porsche Unleashed | 2000 | Eden Studios | **Partly tested**, version 0.2.0: races played; light strips can flicker in the far road; Evolution, Factory Driver and split screen are not tested | [Game notes](docs/games/nfs5.md) |

Publisher: Electronic Arts. Ported from: PlayStation (USA discs). Runs on Macs with Apple Silicon (M1 or newer) and macOS 15 or newer. Version 0.2.0.

## About

You race sports cars on roads and tracks, against the clock or against other cars.

This port turns the original PlayStation programs into Mac programs. It is not an emulator. An installer on your Mac builds the game from your own disc image. The tracks, music and movies come from your disc. No PlayStation BIOS file is needed.

What it adds:

- a sharper picture, up to 8 times the original resolution;
- a 16:9 or 16:10 picture in races, with more of the track at the sides;
- texture smoothing, smoother edges and picture effects;
- an experimental 60 or 120 fps, and faster race loading;
- a settings menu over the game;
- any controller that macOS supports, or the keyboard.

The project is worked on when there is free time, so answers and fixes can take a while.

## Screenshots

<details open><summary>The Need for Speed</summary>

| | |
|---|---|
| ![Game mode menu of The Need for Speed](docs/screenshots/nfs1/01-menu-main.webp) | ![A black car on a desert road, seen from behind, in 16:9](docs/screenshots/nfs1/02-gameplay-desert-road.webp) |
| Game mode menu | Desert road in 16:9 at 4x |
| ![The same road further on, with a guard rail and road signs](docs/screenshots/nfs1/03-gameplay-guard-rail.webp) | ![The settings menu open over The Need for Speed](docs/screenshots/nfs1/04-settings-graphics.webp) |
| Guard rails and far roads keep straight edges | Settings menu |

</details>

<details><summary>Need for Speed II</summary>

| | |
|---|---|
| ![Main menu of Need for Speed II](docs/screenshots/nfs2/01-menu-main.webp) | ![The cockpit view at night with two opponents ahead, in 16:9](docs/screenshots/nfs2/02-gameplay-cockpit.webp) |
| Main menu | Cockpit view in 16:9 at 4x |
| ![A yellow opponent right in front of the cockpit](docs/screenshots/nfs2/03-gameplay-opponent.webp) | ![The settings menu open over Need for Speed II](docs/screenshots/nfs2/04-settings-graphics.webp) |
| An opponent close ahead | Settings menu |

</details>

<details><summary>Need for Speed III: Hot Pursuit</summary>

| | |
|---|---|
| ![Game setup menu of Need for Speed III: Hot Pursuit](docs/screenshots/nfs3/01-menu-main.webp) | ![A country road with an autumn tree and a red barn, in 16:9](docs/screenshots/nfs3/02-gameplay-country-road.webp) |
| Game setup menu | Country road in 16:9 at 4x |
| ![A roadside billboard with autumn hills behind it](docs/screenshots/nfs3/03-gameplay-billboard.webp) | ![The settings menu open over Need for Speed III: Hot Pursuit](docs/screenshots/nfs3/04-settings-graphics.webp) |
| Further along the track | Settings menu |

</details>

<details><summary>Need for Speed: High Stakes</summary>

| | |
|---|---|
| ![Track menu of Need for Speed: High Stakes](docs/screenshots/nfs4/01-menu-main.webp) | ![A village street at sunset, in 16:9](docs/screenshots/nfs4/02-gameplay-village.webp) |
| Track menu | Landstrasse in 16:9 at 4x |
| ![A road through trees at sunset](docs/screenshots/nfs4/03-gameplay-sunset.webp) | ![The settings menu open over Need for Speed: High Stakes](docs/screenshots/nfs4/04-settings-graphics.webp) |
| Leaving the village | Settings menu |

</details>

<details><summary>Need for Speed: Porsche Unleashed</summary>

| | |
|---|---|
| ![Main menu of Need for Speed: Porsche Unleashed](docs/screenshots/nfs5/01-menu-main.webp) | ![A red Porsche in a town by the sea, seen from behind, in 16:9](docs/screenshots/nfs5/02-gameplay-town.webp) |
| Main menu | Town by the sea in 16:9 at 4x |
| ![The red Porsche at a square with trees](docs/screenshots/nfs5/03-gameplay-square.webp) | ![The settings menu open over Need for Speed: Porsche Unleashed](docs/screenshots/nfs5/04-settings-graphics.webp) |
| Further along the track | Settings menu |

</details>

**The macOS security warning.** It comes once, when you open the installer ([what to do](docs/troubleshooting.md#macos-blocks-the-installer)). The picture is an example: your installer has another name.

<img src="docs/screenshots/macos/2-open-anyway.webp" width="260" alt="macOS asks whether to open the installer, with the buttons Open Anyway and Done">

**Resolution Scale**, the same place:

| 1x (original) | 2x | 4x |
|---|---|---|
| ![The desert road at 1x](docs/screenshots/nfs1/compare-scale-1x.webp) | ![The desert road at 2x](docs/screenshots/nfs1/compare-scale-2x.webp) | ![The desert road at 4x](docs/screenshots/nfs1/compare-scale-4x.webp) |

**Picture shape**, the same place:

| 4:3 (original) | 16:9 | 16:10 (MacBook screen) |
|---|---|---|
| ![The desert road in 4:3](docs/screenshots/nfs1/compare-picture-4x3.webp) | ![The desert road in 16:9](docs/screenshots/nfs1/compare-picture-16x9.webp) | ![The desert road in 16:10](docs/screenshots/nfs1/compare-picture-16x10.webp) |

## Install

**You need:**

- a Mac with Apple Silicon and macOS 15 or newer;
- your own disc image of the game, in the version shown in the table: the `.cue` file with its `.bin` file;
- Apple's free Command Line Tools. The installer tells you if they are missing and how to get them.

| Game | Version that works | Free disk space |
|---|---|---|
| Road & Track Presents: The Need for Speed | PlayStation, **USA** (SLUS-00204) | 1.5 GB |
| Need for Speed II | PlayStation, **USA** (SLUS-00276) | 1.1 GB |
| Need for Speed III: Hot Pursuit | PlayStation, **USA** (SLUS-00620) | 1.3 GB |
| Need for Speed: High Stakes | PlayStation, **USA** (SLUS-00826) | 1.7 GB |
| Need for Speed: Porsche Unleashed | PlayStation, **USA** (SLUS-01104) | 1.5 GB |

**Steps:**

1. Download [`nfs-classics-ps1-recompile.dmg`](https://github.com/sanyokkua/nfs-classics-ps1-recompile/releases/latest/download/nfs-classics-ps1-recompile.dmg), always the newest version, and open it. What is new and the checksum: [Releases](https://github.com/sanyokkua/nfs-classics-ps1-recompile/releases/latest).
2. Open the installer in the window that appears. macOS blocks it the first time, because the app is not checked by Apple. Close the message, open **System Settings > Privacy & Security**, scroll down and click **Open Anyway** ([steps with pictures](docs/troubleshooting.md#macos-blocks-the-installer)).
3. Drop your `.cue` file on the window. The installer shows which game it found. Click **Continue**.
4. Check the folders, click **Install** and wait. It takes less than a minute on an M1 Pro; a busy Mac takes longer.
5. Play. The game is in your Applications folder.

To update, download the new installer, open it and choose **Rebuild**. To remove the game, open the installer and choose **Remove**. Your saves are kept unless you choose to delete them. More: [Player guide](docs/player-guide.md#update-and-remove).

## Controls and settings

| Action | Controller (Xbox / PlayStation) | Keyboard |
|---|---|---|
| Steer | D-pad or left stick | Left, Right |
| Cross | A (Cross) | Z |
| Circle | B (Circle) | X |
| Square | X (Square) | A |
| Triangle | Y (Triangle) | S |
| L1, R1 (R1 shifts up) | LB, RB (L1, R1) | Q, W |
| L2, R2 | Left, right trigger (L2, R2) | 1, 2 |
| Pause, start | Start (Options) | Return |
| Fast forward (hold) | | Tab |
| **Open the settings menu** | **Back + Start** (Share + Options) | **F1** or **Cmd+,** |

On a MacBook, press **fn+F1**.

The settings menu opens over the game, and most changes work at once. Each setting has a short explanation.

| Section | What you can change |
|---|---|
| Graphics | widescreen, frame rate, window, resolution, textures, edges, colors, effects |
| Sound | volume, mute |
| Controls | keyboard keys, controller type, dead zone, controller buttons, controller test |
| Tweaks | fast loading, skip the logo movies |
| Other | open the folders with game files, saves and logs; reset all settings |

All settings, saves and folders are described in the [Player guide](docs/player-guide.md).

## Known issues

- **60 fps** and **120 fps** are marked experimental. The Need for Speed runs well with them; in the other four games motion can be uneven. Keep **Original** if it bothers you.
- Porsche Unleashed: thin light strips can flicker in the far road. Setting **Precise Vertices** to Off removes them.
- The Need for Speed: the car does not move at the start of a race: shift up once with R1.

Full list and solutions: [Troubleshooting](docs/troubleshooting.md).

## Build the installer yourself

You need the items from [Install](#install), plus [Homebrew](https://brew.sh).

```sh
git clone https://github.com/sanyokkua/nfs-classics-ps1-recompile.git
cd nfs-classics-ps1-recompile
brew install cmake ninja
tools/build_deps.sh
tools/make_dmg.sh
```

The last command writes the installer (`.dmg`) into `build/dmg/`. Each step, tests and debugging: [Development](docs/development.md).

## What is in this repository

| Folder | What is inside |
|---|---|
| `games/` | code and settings made for each game |
| `engine/`, `runtime/`, `thirdparty/` | the replacement for the PlayStation: system, graphics, sound, controllers |
| `overlay/` | the settings menu |
| `installer/`, `mac/` | the installer and the steps it runs on your Mac |
| `tools/`, `tests/` | build tools and checks |
| `docs/` | documentation |

| Document | For |
|---|---|
| [Player guide](docs/player-guide.md) | all controls and settings, saves, folders, update, remove |
| [Troubleshooting](docs/troubleshooting.md) | known issues, solutions, how to report a problem |
| [Architecture](docs/architecture.md) | how the port works |
| [Development](docs/development.md) | build, run, test, release |
| Game notes: [1](docs/games/nfs1.md), [II](docs/games/nfs2.md), [III](docs/games/nfs3.md), [High Stakes](docs/games/nfs4.md), [Porsche](docs/games/nfs5.md) | supported discs and checksums, facts about the games, fixes |
| [All documents](docs/README.md) | the full list, with the notes about each game |
| [Changelog](CHANGELOG.md) | what changed in each version |

This port is made with the [porting kit](https://github.com/sanyokkua/porting-kit), shared by all ports in this series.

## Credits

| Project | Author | Used for | License |
|---|---|---|---|
| [Beetle PSX](https://github.com/libretro/beetle-psx-libretro) | Mednafen Team, libretro contributors | the PlayStation's hardware: sound, disc drive, video, timers, memory cards | GPL-2.0-or-later |
| [libretro-common](https://github.com/libretro/libretro-common) | RetroArch team | threads and files | MIT |
| [PCSX-ReARMed](https://github.com/notaz/pcsx_rearmed) | Ryan Schultz, PCSX-df, PCSX and PCSX-ReARMed teams | the PlayStation's system functions | GPL-2.0-or-later |
| [SDL3](https://github.com/libsdl-org/SDL) | SDL team | window, sound, controllers | Zlib |
| [Dear ImGui](https://github.com/ocornut/imgui) | Omar Cornut | drawing the settings menu | MIT |
| [Roboto](https://fonts.google.com/specimen/Roboto) | Google | font of the settings menu | Apache-2.0 |

Full list with license texts: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## License

This project is under the [GPL-3.0-or-later](LICENSE), because it holds parts of Beetle PSX and PCSX-ReARMed. Details: [NOTICE](NOTICE). The license covers this project's code only, not the game.

## Legal notice

This project is not affiliated with or endorsed by Electronic Arts, Porsche or Sony Interactive Entertainment. *Need for Speed* is a trademark of Electronic Arts Inc. *Road & Track* is a trademark of Hearst. Porsche is a trademark of Dr. Ing. h.c. F. Porsche AG. PlayStation is a trademark of Sony Interactive Entertainment. All other trademarks belong to their owners.

This repository and its downloads contain no game code and no game files. You need your own legally obtained copy of the game. Please do not ask for game files.
