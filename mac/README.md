# mac/

The scripts the installer runs on the player's Mac (`installer/install.sh` calls them; `tools/make_dmg.sh` copies them into
the kit). Only Apple's Command Line Tools are there: `/usr/bin/python3` (3.9, no pip packages), `clang`.

| Script | Called as | Does |
|---|---|---|
| `import_disc.py` | `python3 -I import_disc.py <.cue or single-track .bin> <player root> [--expect <game id>]` | finds the game by the SHA-1 of the disc's boot executable (`games/<id>/disc.json`), copies the image (the .cue and every track file) to `<player root>/<title>/game/`, extracts the boot executable next to it as `game.exe` and the code overlays `disc.json` lists, prints `game=<id>` and `title=<title>`. Exit 0 ok, 3 not a PlayStation disc image this importer reads, 4 not one of the five games, 5 one of them but an edition (region) that is not supported. Standard library only. |
| `build_game.sh` | `<kit> <game id> <game dir> <work dir> <program out> [progress file]` (the installer passes the kit folder, the game id, `<player root>/<title>/game`, a work folder for the build, the program's path and its progress file) | `recomp/psxrecomp.py` on `game.exe` with `games/<id>/recomp.json`, clang on the generated C with `games/<id>/hooks.c` and `main.c` (one job per performance core), link with the kit's `lib/*.a` and SDL3 |
| `assemble_app.sh` | `<program> <kit> <game id> <title> <app out> <version> [icon.icns or -]` (the installer passes the program, the kit folder, the game id, the title, `<destination>/<title>.app`, the version and the icon, or `-` when there is none) | the `.app` (program, Frameworks, licences, Info.plist with the bundle id `io.github.sanyokkua.nfs-classics-ps1.<id>`), signed ad hoc |

The icon is made by `tools/disc_icon.py` from the game's own title picture on the player's disc image, as `disc.json`'s
`icon` entry says (nothing of it ships in the DMG); `installer/install.sh` turns the PNG into an `.icns` with `sips` and
`iconutil`, and the app has no icon if that fails.
Adding a game: `games/<id>/disc.json` (`title`, `exe_sha1`, `icon`), `recomp.json` and the game's `hooks.c` and `main.c`.
