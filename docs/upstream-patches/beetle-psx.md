# Beetle PSX (Mednafen PSX), vendored in `thirdparty/beetle-psx/`

The PlayStation hardware other than the CPU (GPU with its software renderer, SPU, CD-ROM controller, MDEC, timers, DMA,
interrupt controller, serial ports with pads and memory cards, GTE) comes from Beetle PSX, the libretro fork of
Mednafen's PSX module.

- Upstream: Beetle PSX (libretro/beetle-psx-libretro and its forks), the tree at commit
  `6c2c22b4c97332d1bd31b302e5cac33568cca7ed`, a plain-C conversion of the core. Mednafen PSX module: Copyright
  Mednafen Team, GPL-2.0-or-later. libretro-common headers: MIT.
- Imported 2026-12-04 as plain files at their upstream paths (no history). Only the device files the hardware library
  compiles and the headers they include are kept (71 files); the frontend (`libretro.c`), the CPU core (`cpu.c`),
  the OpenGL/Vulkan renderers (`rhi/` sources), PGXP sources, Video CD, CHD/PBP/CCD image readers, the threaded CD
  reader (`cdromif.c`), save states and cheats are not.
- Build: `runtime/hw/CMakeLists.txt` (target `beetle_psx`), `-fwrapv`, `HAVE_THREADS=1`: the GPU
  thread in `gpu_thread.c` draws on band lanes (`GPU_ThreadSelect(-1)`, the performance cores). For it,
  libretro-common's `rthreads/rthreads.c`, `rthreads/retro_eventcount.c`, `include/rthreads/rthreads.h`,
  `include/rthreads/retro_eventcount.h`, `include/features/cpu_class.h` and `include/retro_assert.h` were added from the
  same upstream commit (MIT, `LICENSES/MIT-libretro-common.txt`).

## What replaces the parts left out

Our own code (GPL-3.0-or-later, `runtime/hw/`):

| Upstream part | Replaced by |
|---|---|
| `libretro.c`: event list, `PSX_EventHandler`, `ForceEventUpdates`, `RebaseTS`, `PSX_MemRead*/Write*` decode, `PSX_Power`, frame loop, memory card saving | `hw.c` (same event order and decode, rewritten for int64 CPU cycles) |
| `libretro.c` core options (`EventCycles`, `spu_samples`, CD timing, overclock, dither, ...) | `beetle_env.c`, fixed at the defaults |
| `cpu.c` (`CPU_AssertIRQ`, `CPU_SetHalt`, `CPU_LastEventCheckTS`) | `hw.c` (IRQ line flag; DMA halt runs the hardware on and advances the CPU clock) |
| `rhi/rhi_intf.c` | `beetle_env.c`: software renderer only, hardware-renderer hooks are no-ops; `rhi_common_crop_window` copied |
| `pgxp/*.c` | `beetle_env.c`: PGXP off (`gMode` 0), hooks keep no shadow |
| `vcd.c` | `beetle_env.c`: no Video CD board (`VCD_GetMode` returns off) |
| `mednafen/cdrom/cdromif.c`, `CDAccess*.c` | `cd_image.c`: .cue/.bin (raw 2352-byte MODE1/MODE2/AUDIO tracks), synchronous reads, sub-Q synthesised as `CDAccess_Image` does |
| `mednafen/cdrom/CDUtility.c` (+ `lec`, `l-ec`, `galois`, `recover-raw`, `edc_crc32`) | `beetle_env.c`: sub-Q CRC-16; `edc_lec_check_and_correct` returns true (no EDC/ECC repair) |
| `mednafen/state.c` | `beetle_env.c`: save states unsupported (`MDFNSS_StateAction` does nothing) |
| libretro-common `file_stream.c` (VFS) | `beetle_env.c`: `filestream_*` on stdio (memory card files) |

## Patches to vendored files

Each is marked in the file with a `/* nfs-classics: ... */` or `/* port ... */` comment; `diff` against the original files below shows
nothing else.

1. `mednafen/psx/gpu.c`: `#include <stdio.h>` after `#include <retro_miscellaneous.h>`. The file calls
   `fprintf(stderr, ...)` (VRAM snapshot check) and upstream gets `stdio.h` only through other build flags.
2. `mednafen/psx/gpu.c`: `GPU_ShadowWrite`, a hook that sees every GP0/GP1 word (CPU writes and DMA words with their
   RAM address), for the hardware renderer (`hw_set_gpu_shadow`). NULL by default.
3. `mednafen/psx/gte.c`: `GTE_PreciseVertex`, a hook that gets each RTPS/RTPT vertex's precise screen position and
   depth (the values Beetle's own PGXP computes), without turning Beetle's PGXP on. NULL by default.
4. `mednafen/psx/gte.c`: the widescreen hack's aspect table gets entry 7, exact 16:10 (5/6 =
   (4/3)/(16/10), Q16 54613). Upstream's 16:10 entry 0 is 0.80, which does not match the camera scale the games'
   hooks use for 16:10.
5. `mednafen/psx/dma.c`: `DMA_GpuListStart`, a hook called when a GPU linked-list transfer (channel 2,
   mode 2) starts, before any word is read; the games mark their HUD packets there (`hw_set_gpu_list_hook`,
   widescreen 2D placement). NULL by default.

## Licences

Checked by reading each file's header (2026-12-04):

- 16 files say GPL-2.0-or-later ("either version 2 of the License, or (at your option) any later version").
- 15 libretro-common headers are MIT.
- 39 files carry no licence header. They are Mednafen-derived or Beetle-written parts of the same tree, whose only
  licence statement is `COPYING` (the GPL version 2 text, no "version 2 only" clause; GPL-2 section 9 then allows
  any version). No file in the vendored set, or in the upstream files it was cut from, says GPL-2.0-only or LGPL.
  Unverified with upstream authors.
- Not used: DuckStation, and the PolyForm-licensed project named psxrecomp (our recompiler only has the same name).

## Vendored files (sha256 of the original upstream file)

| File | sha256 (original) | Licence |
|---|---|---|
| `COPYING` | `a6996dcf0c334281f734560926e079b2dbbd5b78e81c0ca00a413ec01e1cd2fb` | GPL-2.0 licence text |
| `beetle_psx_globals.h` | `0bd8758678ec3cb3811939172045826f7a6c7c0683307a9ec30a93b98f981c95` | no header (Beetle PSX tree, COPYING GPLv2 text) |
| `libretro-common/include/boolean.h` | `9ae2871b702c3c7d89b5e0e40de28895e72bd0177e1d6da32cde6f59e46bb36e` | MIT (libretro-common) |
| `libretro-common/include/compat/intrinsics.h` | `882a6df5210a12da30664bed1f69ab39e8ee363c2934ee01b0c15ba703347158` | MIT (libretro-common) |
| `libretro-common/include/compat/msvc.h` | `1baf8f5a3ed1abcb8eeefdda72f663ce49391e12cc5fbe9ca32fbae66dbf524d` | MIT (libretro-common) |
| `libretro-common/include/compat/strl.h` | `d00bcb95c6ac4422097e585817356f05f18529bd1de1921301edbef28e2ed9cf` | MIT (libretro-common) |
| `libretro-common/include/features/features_cpu.h` | `d5064fb734ae70e68f37839862ce80a0e7c4beff356691d58e776165362c0a90` | MIT (libretro-common) |
| `libretro-common/include/libretro.h` | `7d342381e0ef084f52bb862eb54552f2f51d077a520f96142700d03f20c330e4` | MIT (libretro-common) |
| `libretro-common/include/math/float_minmax.h` | `7193c1716960416faf96c8be5452551d562d0cb73f5ed774daa0cf25204a14b1` | MIT (libretro-common) |
| `libretro-common/include/retro_atomic.h` | `a02ffd5a034ecdbefe6e4bc26e3e281e59acdba1cb8d3a63c4559a1ec0ff426a` | MIT (libretro-common) |
| `libretro-common/include/retro_common_api.h` | `e7a811f84a29193bdb6aa2a4586c072b569fe8c039bbb17b658c58927e14f37a` | MIT (libretro-common) |
| `libretro-common/include/retro_environment.h` | `f067ce7bc0b47c10498e396d3f44cf79f15a4c425c3096b9b7fb61dbd4d6e0e9` | MIT (libretro-common) |
| `libretro-common/include/retro_inline.h` | `7543242f56677091d46e3bc9a8b7d567a0df631cb8cdb1878970feaa53f77403` | MIT (libretro-common) |
| `libretro-common/include/retro_miscellaneous.h` | `21e349b79d8c9185b32e1d90744ff39ea40e02c2159e9a74b04891bf5175ab99` | MIT (libretro-common) |
| `libretro-common/include/streams/file_stream.h` | `ab4c30100911d4b90f274c6bcff47f7353fa743997aaf9a1e7ee23aa8c1b3099` | MIT (libretro-common) |
| `libretro-common/include/vfs/vfs.h` | `2ae5e9226872be47e88d03693bd05dad56cffbb9c722e0e6584987b8c3ca19c9` | MIT (libretro-common) |
| `libretro-common/include/vfs/vfs_implementation.h` | `b64bc5bbb2908df507a2fddc9f5efa201b569a6dbdae9896a25a4ae51cac2038` | MIT (libretro-common) |
| `mednafen/cdrom/CDUtility.h` | `b88b0e3ec9f0aadd79552b84c9b006aec615e28d0217a63895cc44fd3e27149a` | no header (Beetle PSX tree, COPYING GPLv2 text) |
| `mednafen/cdrom/cdromif.h` | `8d1612c4f1cae4927fa4bd631dacd114f6b3f102a284383745b94ca618cbd047` | GPL-2.0-or-later |
| `mednafen/git.h` | `5e0f83549303c286c478954c186fdb2efdc56bffd6c950424779d86b3e688d93` | no header (Beetle PSX tree, COPYING GPLv2 text) |
| `mednafen/masmem.h` | `366743e623bc5e6a248dbfc63d955fb12af401e12ca58df5ea92efcc19e0c6f1` | no header (Beetle PSX tree, COPYING GPLv2 text) |
| `mednafen/math_ops.h` | `3a999b6a08925a0b110e430f4f519fd1db06fabf375293fbcf93ff6ee5aa2a83` | no header (Beetle PSX tree, COPYING GPLv2 text) |
| `mednafen/mednafen-types.h` | `84c9829f4b7267ccc6cd1b586eb79fa4d984f212b7143c7b9e3ac72c62e4e4ce` | no header (Beetle PSX tree, COPYING GPLv2 text) |
| `mednafen/mednafen.h` | `15256bd2e46cef233273c38b13c2cec6de41a6e40bb482843aea96e9c1cbefad` | no header (Beetle PSX tree, COPYING GPLv2 text) |
| `mednafen/page_pool.h` | `3a59975b4e21c333af8565ef4e3e2522eaa10959c5b8e9986fe9a80f311806f7` | no header (Beetle PSX tree, COPYING GPLv2 text) |
| `mednafen/psx/FastFIFO.h` | `d8ec3b9d662bb03783e21273c90b48d4f5db0aa6e6af0762fa6adde8baa6a2cb` | no header (Beetle PSX tree, COPYING GPLv2 text) |
| `mednafen/psx/cdc.c` | `cd510c5f5d03d2244e9105af595db91335b65093898394d7880af5542667c9e3` | GPL-2.0-or-later |
| `mednafen/psx/cdc.h` | `0767ec5a259b11b87a4f7dc2950fb2f28356461c2b3b3d7797fa198d0adbbf52` | no header (Beetle PSX tree, COPYING GPLv2 text) |
| `mednafen/psx/cdc_fifo.h` | `bd8e772188cfebee2e97485599d4c634147faa22ea69f1037ba009b1f4ea962d` | no header (Beetle PSX tree, COPYING GPLv2 text) |
| `mednafen/psx/cpu.h` | `e4dfe0bc1c3809be38869a2c9fc67bbd33d74b189b750e42d151d43525da3f4d` | GPL-2.0-or-later |
| `mednafen/psx/dma.c` | `39d55958a86d41c0ad038d07880257f99dc4a7b788573e860c4fb818557589f9` | GPL-2.0-or-later |
| `mednafen/psx/dma.h` | `f320c9ff750393536f3c642b616bf6a90bbfb7d6ea2bef4e8d4bb75542b20751` | no header (Beetle PSX tree, COPYING GPLv2 text) |
| `mednafen/psx/frontio.c` | `8fa427a19a90a988c5cbd79dd112e3f0f11040174c705955809d823d4002be88` | GPL-2.0-or-later |
| `mednafen/psx/frontio.h` | `fe9805af758894586fca3e730b9678b9aef22a33872f451ef78d3fec1a8970e9` | no header (Beetle PSX tree, COPYING GPLv2 text) |
| `mednafen/psx/gpu.c` | `abd17d5c434f6217760dbad9172ac94d7932bd17032bd5ea4455c425daefe547` | GPL-2.0-or-later |
| `mednafen/psx/gpu.h` | `c65bdaf3d29b64761c5955102e19927b7d729b9f0d9391abe4aa7df482837ff9` | no header (Beetle PSX tree, COPYING GPLv2 text) |
| `mednafen/psx/gpu_common.h` | `0f4c8a68aff749dc33e535ef2726d65562d63c15a9fbc0a14e3d235d0744cdaa` | no header (Beetle PSX tree, COPYING GPLv2 text) |
| `mednafen/psx/gpu_line.c` | `7ad91256d3b02779fb2dd950e14299c6d7601bfa3a4980bef16943e256261b65` | no header (Beetle PSX tree, COPYING GPLv2 text) |
| `mednafen/psx/gpu_polygon.c` | `6e7eae1c30d8beeadbf50d24fd0be2f8556446b6d65acaa86aab6e9fc721dc6c` | no header (Beetle PSX tree, COPYING GPLv2 text) |
| `mednafen/psx/gpu_polygon_sub.c` | `9420114d39f7c4372987675a7cc38fb32ba94aa1c2fdb766b2ade16b0eb11c17` | no header (Beetle PSX tree, COPYING GPLv2 text) |
| `mednafen/psx/gpu_sprite.c` | `ed441b8dbee1b86ca309f6f2e99576b2e5de08d29d8ad4ec6b2ea103f90a107d` | no header (Beetle PSX tree, COPYING GPLv2 text) |
| `mednafen/psx/gpu_thread.c` | `ed0d7f6b619cdd029d9d8a603a656c74296c9648f5794939e567c0e833ffa2b6` | no header (Beetle PSX tree, COPYING GPLv2 text) |
| `mednafen/psx/gpu_uv_phase.h` | `13653f13e577a304774f252cc03e7f91da78774da5fd8d7f74216f4e5c285080` | no header (Beetle PSX tree, COPYING GPLv2 text) |
| `mednafen/psx/gte.c` | `83e45caead8cce2f10b7e1c3c396bd5d38ef98768b7cdc3b217da2f8a3ab308e` | GPL-2.0-or-later |
| `mednafen/psx/gte.h` | `974886d76780a7a17b238df8c14241e50c816611cadb3072e26de37bd489e405` | no header (Beetle PSX tree, COPYING GPLv2 text) |
| `mednafen/psx/irq.c` | `f9cd380c252d930171c8a145013a7a9cc9b64e4ac26bcefad11d341ebcf7f043` | GPL-2.0-or-later |
| `mednafen/psx/irq.h` | `aca69f5452af9f38bf172f33defe77d190888ace16c9c5111fe2f1c4f6ef3543` | no header (Beetle PSX tree, COPYING GPLv2 text) |
| `mednafen/psx/mdec.c` | `5b2dae66571c118bc577cf92ce7a7b8c5c2dac8f7ce191d4d7b1c1a82390bd5a` | GPL-2.0-or-later |
| `mednafen/psx/mdec.h` | `798b1e3304375d705a506f2b035423d7af3824934ef7fec583c17dc238160909` | no header (Beetle PSX tree, COPYING GPLv2 text) |
| `mednafen/psx/mdec_idct.h` | `6a1d7cf9b8b978082b2471ceb7183c1662ad7d2e2411ee86fbcaf51a9efb4080` | no header (Beetle PSX tree, COPYING GPLv2 text) |
| `mednafen/psx/psx.h` | `6b3fd93811913e780eb847615fd12da55cf2d12427e13a5153c6e5606ec996b2` | no header (Beetle PSX tree, COPYING GPLv2 text) |
| `mednafen/psx/psx_events.h` | `4920a5d8bd536a68b8aa3f73e667e0f761130bac0cb502ffa28f4742aae87879` | no header (Beetle PSX tree, COPYING GPLv2 text) |
| `mednafen/psx/psx_mem.h` | `8f83a28e4b024d795cd370e8823bfe2e7864e387141ceb0a3ca24823936139ff` | no header (Beetle PSX tree, COPYING GPLv2 text) |
| `mednafen/psx/sio.c` | `07d0f5a9fdcb97ef6622d9f638debdc9898eeb91e455ec8653f7dfe0fc7653e1` | GPL-2.0-or-later |
| `mednafen/psx/sio.h` | `fe3b9c1c040756f00f78ce9e6f313b1d275c6680fb0551263031184f3459ebb6` | no header (Beetle PSX tree, COPYING GPLv2 text) |
| `mednafen/psx/spu.c` | `50a7e18b278025a693532c9fcb784b5d75be96e68e8b07e9fcca08b96509d161` | GPL-2.0-or-later |
| `mednafen/psx/spu.h` | `feee6c16a8b885f2d85aa30181de9a17c3189767d06594c70c72c084d38862d7` | no header (Beetle PSX tree, COPYING GPLv2 text) |
| `mednafen/psx/timer.c` | `5eb990a0f0a3646b4b1d4f165784d4a9dd3313f25be608d806914e315d331b29` | GPL-2.0-or-later |
| `mednafen/psx/timer.h` | `f1ec34283278402e43dde64b0b160a3431b142c348426e71fe88a9d52efe817f` | no header (Beetle PSX tree, COPYING GPLv2 text) |
| `mednafen/psx/vcd.h` | `90eeeb9262d0f4c3c9c6a7dd76825ade90e4f66c3072395248afd57613c07838` | no header (Beetle PSX tree, COPYING GPLv2 text) |
| `mednafen/state.h` | `07d2e92853ff3a485c8a62dc9b36527e0fbe340684f694d9a4402cc160c199f5` | no header (Beetle PSX tree, COPYING GPLv2 text) |
| `mednafen/state_helpers.h` | `cc33b98ff8c6c8f189086da51914fcbc1ba71268ea203a797b65199142154737` | no header (Beetle PSX tree, COPYING GPLv2 text) |
| `mednafen/video/surface.h` | `fff9a9b65aee92facd268b4a37b191dc62e53cedbf406a5de544ab7cc999f719` | no header (Beetle PSX tree, COPYING GPLv2 text) |
| `osd_message.h` | `70b06252776f616db9d3ecd64baef453bd68e0e57576e58deafa2b5663ac1321` | no header (Beetle PSX tree, COPYING GPLv2 text) |
| `pgxp/pgxp_gpu.h` | `2b730591548a56873e04112f55c9bf8a164acb86b3e8018268ac277b363ef7fd` | GPL-2.0-or-later |
| `pgxp/pgxp_gte.h` | `bd07de394663ceac7a19ab0d5b0e6f9ca1c6d432f98911c92ab3bf2d52d861c0` | GPL-2.0-or-later |
| `pgxp/pgxp_main.h` | `1bee08c8f7971f6941a4d35d1bd3616bb4fb9844bb55d75f960a34d154b41678` | GPL-2.0-or-later |
| `pgxp/pgxp_mem.h` | `c9294283d0af09cf954f617d33ef62448c14d96979ab136ccba12099ddaa9ebb` | GPL-2.0-or-later |
| `pgxp/pgxp_types.h` | `ea0580e71c570b8249cf172cfabb63c441fc3d8bf7a8417be47b67e172b20486` | no header (Beetle PSX tree, COPYING GPLv2 text) |
| `rhi/rhi_intf.h` | `37c557c49eb33cee906e5f4f7027a415f62daccd705c334fde20871c9131ddd7` | no header (Beetle PSX tree, COPYING GPLv2 text) |
| `rhi/tt_trace.h` | `6c8c1d71e0c516768e0a2fadd171a61b3dd904d067ca5c724a0949c526396918` | no header (Beetle PSX tree, COPYING GPLv2 text) |

## `GPU_get_display_hrange`

`mednafen/psx/gpu.c`/`gpu.h`: a getter for the visible part of a scanline (the GP1(06h) display range, in output
pixels of the 2800-clock line). The software scanout always writes the full line including the overscan border; the
host crops to this range (`runtime/hw/hw.c` `end_frame`). NFS1 race: 350 → 320 pixels (14 px black on the left, 16 px
of stray VRAM columns on the right removed).

## `GPU_PortRescanDisplay`: whole pictures

`mednafen/psx/gpu.c`/`gpu.h`: with `gpu_whole_pictures` set (the port sets it at start; `NFSC_TEARING=1` leaves it
off), the software scanout remembers each visible line's readout geometry (Y offset, X offset from the display start,
display range, 24-bit flag) and a GP1(05h) write marks the field. At the end of the field (`runtime/hw/hw.c`
`end_frame`, after the GPU thread is drained) `GPU_PortRescanDisplay` reads every recorded line again from the display
start that is current then. A game that flips mid-field shows the new picture whole instead of a tear line. Fields
without a flip, interlaced modes, loaned surfaces and the hardware renderers are not touched. Marked
`/* port ... */`.
