#!/usr/bin/python3 -IB
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 sanyokkua and contributors
"""Makes the kit: what the installer app carries to build a game on the player's Mac. It holds no game code.

    kit.py <release build dir> <deps dir> <kit dir>

The build dir holds the runtime built without a game, the deps dir SDL3 (tools/build_deps.sh). An old kit dir is deleted first.
tools/make_dmg.sh runs this and adds the licenses.
"""
import os
import shutil
import subprocess
import sys

PORT = os.path.dirname(os.path.dirname(os.path.realpath(__file__)))

# (folder in the kit, folder in the port, files)
FOLDERS = [
    ("", "", ["VERSION"]),
    ("bin", "installer", ["install_steps.sh"]),
    ("mac", "mac", ["ps1_disc.py", "copy_disc.py", "build_game.sh", "assemble_app.sh"]),
    ("recomp", "engine/ps1/recomp", ["psxrecomp.py"]),
    ("tools", "tools", ["psxdisc.py", "disc_icon.py"]),
    ("include", "engine/ps1/cpu", ["psx_rec.h"]),
    ("include", "runtime", ["psx_hw.h", "psx_bios.h", "psx_cpu.h"]),
    ("include", "overlay", ["overlay.h", "overlay_options.h"]),
    ("include/host", "runtime/host", ["host.h"]),
]
GAME_FILES = ["game.json", "recomp.json", "hooks.c", "main.c"]

# library: its folder in the build dir
LIBRARIES = {
    "libpsx_cpu.a": "",
    "libps1_gpu.a": "",
    "libpsx_bios.a": "runtime/bios",
    "libpsx_hw.a": "runtime/hw",
    "libbeetle_psx.a": "runtime/hw",
    "libpsx_host.a": "runtime/host",
}
# The linker reads the libraries once, in this order. The last two come again because earlier ones use them.
LINK_ORDER = ["libpsx_host.a", "libps1_gpu.a", "libpsx_cpu.a", "libpsx_bios.a", "libpsx_hw.a", "libbeetle_psx.a",
              "libpsx_bios.a", "libpsx_cpu.a"]
SDL = "libSDL3.0.dylib"


def copy(source, dest):
    """Copies a file with its mode and returns the new path."""
    if not os.path.isfile(source):
        sys.exit("kit.py: missing: " + source)
    os.makedirs(os.path.dirname(dest), exist_ok=True)
    return shutil.copy(source, dest)


def run(*command):
    if subprocess.run(command).returncode:
        sys.exit("kit.py: failed: " + " ".join(command))


def copy_games(kit):
    games = os.path.join(PORT, "games")
    for game in sorted(os.listdir(games)):
        if not os.path.isfile(os.path.join(games, game, "game.json")):
            continue
        for name in GAME_FILES:
            source = os.path.join(games, game, name)
            if os.path.isfile(source):
                copy(source, os.path.join(kit, "games", game, name))


def main(argv):
    if len(argv) != 4:
        sys.exit(__doc__)
    build, deps, kit = argv[1:]
    if os.path.exists(kit):
        shutil.rmtree(kit)

    for to, folder, names in FOLDERS:
        for name in names:
            copy(os.path.join(PORT, folder, name), os.path.join(kit, to, name))
    copy(os.path.join(PORT, "installer/probe.py"), os.path.join(kit, "bin/probe"))
    copy_games(kit)

    for name, folder in LIBRARIES.items():
        library = copy(os.path.join(build, folder, name), os.path.join(kit, "lib", name))
        run("strip", "-S", library)     # the debug information names the folders of this Mac
    with open(os.path.join(kit, "lib/order.txt"), "w") as f:
        f.writelines(name + "\n" for name in LINK_ORDER)

    sdl = copy(os.path.join(deps, "lib", SDL), os.path.join(kit, "Frameworks", SDL))
    os.chmod(sdl, 0o755)
    run("install_name_tool", "-id", "@rpath/" + SDL, sdl)
    run("codesign", "--force", "--sign", "-", sdl)      # the new name broke the signature


if __name__ == "__main__":
    main(sys.argv)
