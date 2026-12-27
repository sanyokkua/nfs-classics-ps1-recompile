# mac/

The scripts the installer runs on the player's Mac (`installer/install_steps.sh` calls them; `tools/kit.py` puts them into the
kit). Only Apple's Command Line Tools are there: `/usr/bin/python3` (3.9, no pip packages) and `clang`.

| Script | Called as | Does |
|---|---|---|
| `ps1_disc.py` | (module) | Says which game a disc image is, by the SHA-1 of the program in `games/<id>/game.json`, or why it cannot be used. The installer's probe (`installer/probe.py`) prints its answer. |
| `copy_disc.py` | `<.cue or lone .bin> <game folder> <game id>`, or `--check <game folder> <game id>` | Copies the `.cue` and every track file into the game folder, with the program as `game.exe` and its overlays beside it. Fills `<game folder>/.installing` first. |
| `build_game.sh` | `translate <kit> <game id> <game folder> <work>`, then `compile <kit> <game id> <work> <program>` | Runs the recompiler on `game.exe` with `games/<id>/recomp.json`, compiles the C with the game's `hooks.c` and `main.c`, links with the kit's `lib/*.a` and SDL3. |
| `assemble_app.sh` | `<game.json> <program> <libraries> <icon or -> <app> <version>` | The `.app` (program, Frameworks, Info.plist), signed ad hoc. Shared, from the porting kit. |

The icon is the game's own title picture, read from the player's disc by `tools/disc_icon.py` as `game.json`'s `icon` says. The
DMG holds none of it; if it cannot be read, the app has no icon.

A new game needs `games/<id>/game.json`, `recomp.json`, `hooks.c` and `main.c`, and its entry in `installer/installer.json`
(`tests/platform_names_test.py` compares the two).
