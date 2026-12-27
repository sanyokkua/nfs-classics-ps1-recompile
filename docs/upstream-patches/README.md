# Where the code of others comes from

Parts of other projects were imported as plain files. Each has a page with the commit, what was kept and every change, marked in the files
with `nfs-classics:` or `port` comments. The recompiler, the CPU side, the Metal renderer, the settings menu, the installer and the scripts that pack it are our own code; the
files listed in `kit.lock` are the porting kit's.

| Part | Where | From |
|---|---|---|
| The console's devices | `thirdparty/beetle-psx` | [Beetle PSX](https://github.com/libretro/beetle-psx-libretro), commit `6c2c22b4c97332d1bd31b302e5cac33568cca7ed`: [beetle-psx.md](beetle-psx.md) |
| The system functions, so no BIOS file is needed | `runtime/bios/psx_bios.c` | [PCSX-ReARMed](https://github.com/notaz/pcsx_rearmed), commit `cb0b145bd7bf5bd41f35c7750ed8ac373b4868dc`: [pcsx-rearmed-bios.md](pcsx-rearmed-bios.md) |

The recompiler (`engine/ps1/recomp/psxrecomp.py`) has no relation to another project of the same name; none of its code was used.
