# Third-party notices

Need for Speed Classics PS1 for Mac (GPL-3.0-or-later, `COPYING`) is built on the work below. The installer ships each one's license text in
`Contents/Resources/kit/licenses/`. One license text per dependency is in `LICENSES/` (see `LICENSES/README.md`).

| Project | What it gives | Where | License |
|---|---|---|---|
| [Beetle PSX](https://github.com/libretro/beetle-psx-libretro) (Mednafen PSX by the Mednafen Team), commit `6c2c22b` | the PlayStation hardware: GPU (software renderer), SPU, CD-ROM, MDEC, GTE, timers, DMA, pads, memory cards | `thirdparty/beetle-psx`, the kit's `libbeetle_psx.a` | GPL-2.0-or-later (`LICENSES/GPL-2.0.txt`) |
| [SwanStation](https://github.com/libretro/swanstation) (libretro fork of DuckStation, from before its licence change; Vulkan helpers from Dolphin), commit `631f0fb` | the hardware renderer: the GPU on Vulkan at up to 8x, texture filters, anti-aliasing, precise vertices | `thirdparty/swanstation`, the kit's `libswan_render.a` | GPL-3.0 (`LICENSES/GPL-3.0.txt`); Vulkan helpers GPL-2.0-or-later (`LICENSES/GPL-2.0.txt`); `dimensional_array.h` MIT (`LICENSES/MIT-ScaleFish.txt`) |
| [libretro-common](https://github.com/libretro/libretro-common) by the RetroArch team (the copy in Beetle PSX) | threads, file streams | `thirdparty/beetle-psx/libretro-common` | MIT (`LICENSES/MIT-libretro-common.txt`) |
| [PCSX-ReARMed](https://github.com/notaz/pcsx_rearmed) `psxbios.c` (Ryan Schultz, the PCSX-df and PCSX teams, gameblabla, dmitrysmagin, senquack), commit `cb0b145` | the high-level BIOS: no Sony BIOS needed | `runtime/bios/psx_bios.c`, the kit's `libpsx_bios.a` | GPL-2.0-or-later (`LICENSES/GPL-2.0.txt`) |
| psxrecomp (this repository) | the game's program as C, made on the player's Mac | `recomp/`, the kit's `recomp/` | GPL-3.0-or-later |
| [NFSU2Deadware](https://github.com/LeoDeadware/NFSU2Deadware) by LeoDeadware | the installer model: kit builder, disc import, build and icon scripts | `installer/`, `tools/`, `mac/` | MIT (`LICENSES/MIT-NFSU2Deadware.txt`) |
| [Dear ImGui](https://github.com/ocornut/imgui) 1.92.9 by Omar Cornut | the settings menu's drawing (Metal or Vulkan backend) | `overlay/third_party/imgui` | MIT (`LICENSES/MIT-imgui.txt`) |
| [Roboto](https://fonts.google.com/specimen/Roboto) Medium, the copy shipped in Dear ImGui's [`misc/fonts`](https://github.com/ocornut/imgui/tree/master/misc/fonts) (byte-identical) | the settings menu's font, compiled in | `overlay/fonts` | Apache-2.0 (`LICENSES/Apache-2.0-Roboto.txt`) |
| [SpeedBreaker](https://github.com/SpeedBreakerProject) by project(u) | the settings menu's design (pages, rows, controller first, Quit Game) | `overlay/` (written for the series' ports) | GPL-3.0-or-later |
| [SDL3](https://github.com/libsdl-org/SDL) 3.4.20 | window, input, gamepads, sound | `libSDL3.0.dylib` in the app | Zlib (`LICENSES/Zlib-SDL3.txt`) |
| [MoltenVK](https://github.com/KhronosGroup/MoltenVK) 1.4.2 by the Khronos Group | Vulkan on Metal (the hardware renderer, the picture, post effects and the settings menu) | `libMoltenVK.dylib` in the app | Apache-2.0 (`LICENSES/Apache-2.0-MoltenVK.txt`) |
| [glslang](https://github.com/KhronosGroup/glslang) (build tool only) | the shaders compiled to SPIR-V at build time; nothing of it ships | not shipped | BSD-3-Clause and others |
