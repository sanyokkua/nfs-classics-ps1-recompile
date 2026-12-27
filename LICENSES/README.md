# Licenses

One license text per dependency, named `<License>-<Project>.txt`. The installer copies this folder into the kit
(`Contents/Resources/kit/licenses/`), so whoever has the installer has every text. When a dependency is added, add its text
here and a row to `THIRD_PARTY_NOTICES.md`; when one is removed, remove both.

| File | For | Used by |
|---|---|---|
| `GPL-3.0.txt` | the GNU General Public License v3 (same text as `LICENSE`) | this project |
| `MIT-imgui.txt` | Dear ImGui by Omar Cornut | the settings menu (`overlay/third_party/imgui`) |
| `MIT-stb.txt` | stb by Sean Barrett, inside Dear ImGui | the settings menu (`overlay/third_party/imgui`) |
| `MIT-proggy.txt` | the fonts ProggyClean and ProggyForever by Tristan Grimmer and Disco Hello, inside Dear ImGui | the settings menu (`overlay/third_party/imgui`) |
| `MIT.txt` | the porting kit's own code (MIT) | every file listed in `kit.lock` |
| `Apache-2.0-Roboto.txt` | Roboto Medium, the build shipped in Dear ImGui's [`misc/fonts`](https://github.com/ocornut/imgui/tree/master/misc/fonts) (Apache License 2.0; `overlay/fonts/LICENSE-Apache-2.0.txt` is the same text) | the settings menu's font |
| `GPL-2.0.txt` | the GNU General Public License v2 (Beetle PSX's `COPYING`); Beetle PSX / Mednafen and PCSX-ReARMed's `psxbios.c` are GPL-2.0-or-later, used here under GPL-3.0 | `thirdparty/beetle-psx`, `runtime/bios/psx_bios.c` |
| `MIT-libretro-common.txt` | libretro-common by the RetroArch team | `thirdparty/beetle-psx/libretro-common` (threads, file streams) |
| `Zlib-SDL3.txt` | SDL3 by Sam Lantinga and contributors | `libSDL3.0.dylib` in the app |
