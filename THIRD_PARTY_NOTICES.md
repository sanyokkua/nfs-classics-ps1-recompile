# Third-party notices

Need for Speed Classics PS1 for Mac (GPL-3.0-or-later, `LICENSE`) is built on the work below. The installer ships each one's license text in
`Contents/Resources/kit/licenses/`. One license text per dependency is in `LICENSES/` (see `LICENSES/README.md`).

| Project | What it gives | Where | License |
|---|---|---|---|
| [Beetle PSX](https://github.com/libretro/beetle-psx-libretro) (Mednafen PSX by the Mednafen Team), commit `6c2c22b` | the PlayStation hardware: GPU (software renderer), SPU, CD-ROM, MDEC, GTE, timers, DMA, pads, memory cards | `thirdparty/beetle-psx`, the kit's `libbeetle_psx.a` | GPL-2.0-or-later (`LICENSES/GPL-2.0.txt`) |
| [libretro-common](https://github.com/libretro/libretro-common) by the RetroArch team (the copy in Beetle PSX) | threads, file streams | `thirdparty/beetle-psx/libretro-common` | MIT (`LICENSES/MIT-libretro-common.txt`) |
| [PCSX-ReARMed](https://github.com/notaz/pcsx_rearmed) `psxbios.c` (Ryan Schultz, the PCSX-df and PCSX teams, gameblabla, dmitrysmagin, senquack), commit `cb0b145` | the high-level BIOS: no Sony BIOS needed | `runtime/bios/psx_bios.c`, the kit's `libpsx_bios.a` | GPL-2.0-or-later (`LICENSES/GPL-2.0.txt`) |
| [Dear ImGui](https://github.com/ocornut/imgui) 1.92.9 by Omar Cornut | the settings menu's drawing (Metal backend). It holds [stb](https://github.com/nothings/stb) by Sean Barrett and the Proggy fonts by Tristan Grimmer and Disco Hello (MIT) | `overlay/third_party/imgui` | MIT (`LICENSES/MIT-imgui.txt`, `LICENSES/MIT-stb.txt`, `LICENSES/MIT-proggy.txt`) |
| [Roboto](https://fonts.google.com/specimen/Roboto) Medium, the copy shipped in Dear ImGui's [`misc/fonts`](https://github.com/ocornut/imgui/tree/master/misc/fonts) (byte-identical) | the settings menu's font, compiled in | `overlay/fonts` | Apache-2.0 (`LICENSES/Apache-2.0-Roboto.txt`) |
| [SDL3](https://github.com/libsdl-org/SDL) 3.4.16 | window, input, gamepads, sound | `tools/build_deps.sh` builds it; `libSDL3.0.dylib` in the app | Zlib (`LICENSES/Zlib-SDL3.txt`) |
