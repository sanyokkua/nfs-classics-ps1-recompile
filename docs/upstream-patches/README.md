# Where the vendored upstream comes from

Everything this port is built from is in this repository; nothing is cloned at build time. This page records where each
vendored part came from, so the credit and the history stay with it. Anyone reusing it: keep the credit.

This repository has no single upstream. It started on 2026-12-04 from the porting kit's template, and
the parts of other projects it uses were imported as plain files (no upstream history) into `thirdparty/` and
`runtime/bios/`. The development history was squashed into the 0.1.0 commit, so no commit ids are cited here. Each part
has its own page with the upstream commit, what was kept, what was left out and every change made to it; the changes are
marked in the vendored files with `nfs-classics:` comments or `#ifdef NFSC_SWAN`.

## The runtime (`runtime/`, `thirdparty/`)

1. **Beetle PSX** ([libretro/beetle-psx-libretro](https://github.com/libretro/beetle-psx-libretro), commit
   `6c2c22b4c97332d1bd31b302e5cac33568cca7ed`; Mednafen PSX module by the Mednafen Team, GPL-2.0-or-later; libretro-common
   headers MIT). Imported 2026-12-04 as a subset (the hardware devices, not the
   frontend, CPU core or renderers), with a few small patches, each marked `nfs-classics:` in the file and listed on the
   page below.
   Page: [beetle-psx.md](beetle-psx.md).
2. **SwanStation** ([libretro/swanstation](https://github.com/libretro/swanstation), commit
   `631f0fb31b809e0f889d7c551fe695788e39c1d3`; the libretro fork of DuckStation from before its licence change,
   GPL-3.0). Imported 2026-12-04, the GPU and its Vulkan helpers only. This port's changes sit inside
   `#ifdef NFSC_SWAN` and are listed on the page: [swanstation.md](swanstation.md).
3. **PCSX-ReARMed** ([notaz/pcsx_rearmed](https://github.com/notaz/pcsx_rearmed), file `libpcsxcore/psxbios.c`, commit
   `cb0b145bd7bf5bd41f35c7750ed8ac373b4868dc`, GPL-2.0-or-later). Adapted 2026-12-04 into
   `runtime/bios/psx_bios.c` (a high-level BIOS, no Sony BIOS image). Page: [pcsx-rearmed-bios.md](pcsx-rearmed-bios.md).
4. **This port**: the CPU side, the hardware glue (`runtime/hw/`), the host, the window, input,
   sound and the Vulkan picture (`runtime/host/`) and the games' code (`games/`) are written in this repository
   (GPL-3.0-or-later). No other port's runtime is vendored (see below for the settings menu).

## The patches (`NNNN-*.patch`, in this folder)

There are none. The vendored trees were imported as plain files and changed here; the per-upstream
pages above list every change (marked in the files with `nfs-classics:` comments or `#ifdef NFSC_SWAN`). The development
history was squashed into the 0.1.0 commit.

## The recompiler (`recomp/psxrecomp.py`)

psxrecomp is this repository's own recompiler, written here (started 2026-12-04): PS-X EXE to C, with an
R3000 interpreter (`runtime/psx_interp.c`) used to test it against the generated code. It is not vendored from anywhere
and has no relation to the PolyForm-licensed project of the same name, whose code was not used. Nothing in
`thirdparty/` is a recompiler.

## The settings menu (`overlay/`)

Extracted from the author's own earlier ports, [nfsu2-xbox-port](https://github.com/sanyokkua/nfsu2-xbox-port) and
[nfs-hp2-ps2-port](https://github.com/sanyokkua/nfs-hp2-ps2-port) (GPL-3.0-or-later; commit ids not recorded), by way of
the porting kit's template, and present from the start. Dear ImGui 1.92.9 (MIT) is in
`overlay/third_party/imgui`; the font is Roboto Medium (Apache-2.0). This port builds only the Vulkan backend
(`overlay/core-vulkan/`); `overlay/metal/overlay.mm` is the kit's Metal copy and is not compiled here.

## The installer model

`installer/`, `tools/` and `mac/` adapt the kit scripts of NFSU2Deadware by LeoDeadware
(https://github.com/LeoDeadware/NFSU2Deadware, MIT, `LICENSES/MIT-NFSU2Deadware.txt`) by way of the series' ports.
