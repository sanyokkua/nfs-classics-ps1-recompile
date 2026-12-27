# Troubleshooting

## Installing

| Problem | What to do |
|---|---|
| macOS says the installer cannot be opened | Allow it once: see [macOS blocks the installer](#macos-blocks-the-installer) |
| macOS says the file is damaged | Delete it and download it again from [Releases](https://github.com/sanyokkua/nfs-classics-ps1-recompile/releases/latest) |
| Command Line Tools are missing | Open Terminal, type `xcode-select --install`, wait until it finishes, press **Try again** in the installer |
| The installer refuses your disc image | It must be a supported version: see "Supported discs" in the notes of the game ([list](README.md#for-developers-and-ai-agents)). |
| Not enough disk space | Free the amount the installer asks for. Part of it is needed only while installing |
| The installation stops with an error | Try once more. If it stops again, report it with the installer's log (below) |

### macOS blocks the installer

The installer is not checked by Apple, so macOS blocks it the first time. Do this only with a file from this project's
[Releases](https://github.com/sanyokkua/nfs-classics-ps1-recompile/releases/latest) page. The pictures are an example: your installer has another name.

1. Open the installer once and close the message with **Done**.
2. Open **System Settings > Privacy & Security** and scroll down to **Security**. Click **Open Anyway** next to the installer's name.

   <img src="screenshots/macos/1-privacy-and-security.webp" width="480" alt="The Security section of Privacy & Security, with Open Anyway next to the blocked installer">

3. macOS asks once more. Click **Open Anyway**.

   <img src="screenshots/macos/2-open-anyway.webp" width="260" alt="macOS asks whether to open the installer, with the buttons Open Anyway and Done">

4. Confirm with Touch ID or your Mac password. The installer opens, and macOS does not ask for this copy again.

   <img src="screenshots/macos/3-touch-id-or-password.webp" width="260" alt="macOS asks for Touch ID or an administrator's password">

You do not need to change **Allow applications from**.

## Playing

| Problem | What to do |
|---|---|
| Porsche Unleashed: thin light strips flicker in the far road | Set **Precise Vertices** to Off. Shapes and textures then shake a little, as on the PlayStation |
| The game runs slowly | Set **Texture Filtering** to Bilinear or Nearest, then lower **Resolution Scale** |
| The controller does nothing | Check it in the settings menu: **Controls > Test controller and keys** |
| The settings menu does not open with F1 | On a MacBook press **fn+F1**, or use **Cmd+,** |
| A setting made things worse | **Other > All settings > Reset to default** |

## Known issues

| What you see | When | What to do |
|---|---|---|
| Motion is uneven | Need for Speed II to Porsche Unleashed, **Frame Rate** 60 fps or 120 fps | Choose Original |
| The mirrors are stretched | Need for Speed II, cockpit view with **Widescreen** on | Choose Off (4:3), or another view |
| A thin wedge at the far left or right edge of the picture is not drawn (seen in 0.1.0, not looked at again since) | Need for Speed II, some places with **Widescreen** at 16:9 | Choose Off (4:3) |
| Very faint lines between parts of the sky | The Need for Speed, with **Precise Vertices** on | Set it to Off |
| The car does not move | The Need for Speed, at the start of a race | Shift up once with R1 |

**Not tested:** split screen, the link cable, every track and car, tournaments to the end, replays at 60 fps, Macs other than an M1 Pro.

## Logs and reports

1. Write down what you did, what you expected and what happened.
2. Open the logs: settings menu, **Other > Logs**. The game's log is `game.log`; `game.prev.log` is the one before it. The installer writes a file named
   `install-` with the date and time.
3. Open an [issue](https://github.com/sanyokkua/nfs-classics-ps1-recompile/issues) with the game, the port's version, your Mac, the macOS version, a
   screenshot and the log.

Read the log before you attach it: it can contain folder names of your Mac. Never attach game files.
