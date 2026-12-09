#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The installer's build kit from a game-free release build: the runtime as static libraries, no game code.

    python3 -I tools/kit.py <release build dir> <deps dir> <kit dir>

The kit dir becomes "Need for Speed Classics PS1 Installer.app/Contents/Resources/kit":

recomp/psxrecomp.py   the recompiler (Python, standard library: runs on Apple's /usr/bin/python3)
tools/psxdisc.py      the disc reader import_disc.py uses
tools/disc_icon.py    the app icon from the player's disc (installer)
games/<id>/           per game: disc.json (the disc check), recomp.json (seeds, jump tables, hooks: addresses only),
                      hooks.c and main.c (the port's own code, compiled with the recompiled code on the player's Mac)
include/              the runtime headers the recompiled code, hooks.c and main.c include
lib/                  the runtime's static libraries (Beetle PSX hardware, HLE BIOS, CPU, host with overlay)
Frameworks/           the app's libraries (SDL3 for the minimum macOS, MoltenVK)
mac/                  import_disc.py, build_game.sh, assemble_app.sh (copied by make_dmg.sh)

The model comes from NFSU2Deadware (MIT, LICENSES/MIT-NFSU2Deadware.txt) by way of the kit's other ports.
"""
import glob
import os
import shutil
import subprocess
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..'))
LIBS = ['libpsx_cpu.a', 'runtime/bios/libpsx_bios.a', 'runtime/hw/libpsx_hw.a', 'runtime/hw/libbeetle_psx.a',
        'runtime/host/libpsx_host.a', 'runtime/render/swan/libswan_render.a']
HEADERS = ['runtime/psx_rec.h', 'runtime/psx_hw.h', 'runtime/psx_bios.h', 'runtime/psx_cpu.h', 'runtime/host/host.h',
           'overlay/overlay_options.h', 'overlay/overlay.h']


def main(argv):
    build, deps, kit = (os.path.abspath(a) for a in argv[1:4])
    shutil.rmtree(kit, ignore_errors=True)
    for d in ('recomp', 'tools', 'games', 'include/host', 'lib', 'Frameworks'):
        os.makedirs(os.path.join(kit, d))
    shutil.copy2(os.path.join(ROOT, 'recomp', 'psxrecomp.py'), os.path.join(kit, 'recomp'))
    for t in ('psxdisc.py', 'disc_icon.py'):
        shutil.copy2(os.path.join(ROOT, 'tools', t), os.path.join(kit, 'tools'))
    for g in sorted(glob.glob(os.path.join(ROOT, 'games', '*', 'disc.json'))):
        src = os.path.dirname(g)
        dst = os.path.join(kit, 'games', os.path.basename(src))
        os.makedirs(dst)
        for n in ('disc.json', 'recomp.json', 'hooks.c', 'main.c'):
            if os.path.isfile(os.path.join(src, n)):
                shutil.copy2(os.path.join(src, n), dst)
    for h in HEADERS:
        sub = 'host' if h.startswith('runtime/host/') else ''
        shutil.copy2(os.path.join(ROOT, h), os.path.join(kit, 'include', sub))
    for lib in LIBS:
        out = os.path.join(kit, 'lib', os.path.basename(lib))
        shutil.copy2(os.path.join(build, lib), out)
        subprocess.run(['strip', '-S', out], check=True)   # no debug information: no build paths
    for name in ('libSDL3.0.dylib', 'libMoltenVK.dylib'):
        out = os.path.join(kit, 'Frameworks', name)
        shutil.copy2(os.path.realpath(os.path.join(deps, 'lib', name)), out)
        os.chmod(out, 0o755)
        subprocess.run(['install_name_tool', '-id', '@rpath/' + name, out], check=True, capture_output=True)
        subprocess.run(['codesign', '--force', '--sign', '-', out], check=True, capture_output=True)
    print('kit: %s' % kit)
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
