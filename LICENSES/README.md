# Licenses

One license text per dependency, named `<Project>-<License>.txt`. The installer copies this folder into the kit
(`Contents/Resources/kit/licenses/`), so a player who has the app has every text. When a dependency is added, add its text
here and a row to `THIRD_PARTY_NOTICES.md`; when one is removed, remove both.

| File | For | Used by |
|---|---|---|
| `GPL-3.0.txt` | the GNU General Public License v3 (same text as `COPYING`) | this project; SwanStation (`thirdparty/swanstation/LICENSE`, same text) |
| `MIT-imgui.txt` | Dear ImGui by Omar Cornut | the settings menu (`overlay/third_party/imgui`) |
| `Apache-2.0-Roboto.txt` | Roboto Medium, the build shipped in Dear ImGui's [`misc/fonts`](https://github.com/ocornut/imgui/tree/master/misc/fonts) (Apache License 2.0; `overlay/fonts/LICENSE-Apache-2.0.txt` is the same text) | the settings menu's font |
| `MIT-NFSU2Deadware.txt` | NFSU2Deadware by LeoDeadware | the installer model: kit builder, disc import, build and icon scripts |
| `GPL-2.0.txt` | the GNU General Public License v2 (Beetle PSX's `COPYING`); Beetle PSX / Mednafen and PCSX-ReARMed's `psxbios.c` are GPL-2.0-or-later, used here under GPL-3.0 | `thirdparty/beetle-psx`, `runtime/bios/psx_bios.c` |
| `MIT-libretro-common.txt` | libretro-common by the RetroArch team | `thirdparty/beetle-psx/libretro-common` (threads, file streams) |
| `Zlib-SDL3.txt` | SDL3 by Sam Lantinga and contributors | `libSDL3.0.dylib` in the app |
| `Apache-2.0-MoltenVK.txt` | MoltenVK by the Khronos Group | `libMoltenVK.dylib` in the app |
| `MIT-ScaleFish.txt` | `dimensional_array.h` from ScaleFish by BreadFish64 (in SwanStation) | `thirdparty/swanstation/src/common` (the hardware renderer) |
