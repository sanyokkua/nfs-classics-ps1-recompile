# SwanStation GPU (hardware renderer), vendored in `thirdparty/swanstation/`

The hardware renderer draws the picture with SwanStation's Vulkan GPU (`GPU_HW_Vulkan`), fed the same GP0/GP1 words as
Beetle PSX's software GPU (see `runtime/render/swan/swan_render.h`).

- Upstream: [libretro/swanstation](https://github.com/libretro/swanstation) at commit
  `631f0fb31b809e0f889d7c551fe695788e39c1d3`, the libretro fork of DuckStation from before DuckStation's licence
  change; licence GPL-3.0 (`thirdparty/swanstation/LICENSE`).
- Imported 2026-12-04 as plain files at their upstream paths (no history): the
  GPU core (`src/core/gpu*.{h,cpp}`, `host_display.*`, `types.h`, `pgxp.h`, `gte_types.h`, `cpu_types.h`), the
  Vulkan helpers (`src/common/vulkan/`, with the precompiled SPIR-V in `embedded_spirv/`, so no shader compiler at run
  time), the `src/common` utilities they include, and `dep/vulkan-loader/include/vulkan_entry_points.{h,inl}`.
  Not imported: the emulator around the GPU (CPU, system, timers, DMA, SPU, CD), the software and OpenGL/D3D renderers,
  the libretro frontend.
- Build: `runtime/render/swan/CMakeLists.txt` (target `swan_render`, `NFSC_SWAN`, `RETRO_ATOMIC_FORCE_GCC_NEW`).
  The headers in `runtime/render/swan/shim/` stand in for the emulator-wide ones the GPU files include (settings,
  timing events, interrupt controller, DMA, timers, host interface): our own code, GPL-3.0-or-later.
- Not used, by instruction: DuckStation (CC BY-NC-ND since 2024), psxrecomp.

## Licences

Checked by reading each file's header (2026-12-04): the tree is GPL-3.0 (`LICENSE`); the Vulkan helpers in
`src/common/vulkan/` say "Licensed under GPLv2+" (from Dolphin); `src/core/pgxp.h` is GPL-2.0-or-later (PGXP by
iCatButler); `src/common/dimensional_array.h` is MIT (ScaleFish by BreadFish64, `LICENSES/MIT-ScaleFish.txt`); the
rest carry no header and fall under the tree's GPL-3.0. All are compatible with this project's GPL-3.0-or-later.

## Patches to vendored files

Each is inside `#ifdef NFSC_SWAN` / `#ifndef NFSC_SWAN` (search the tree for `NFSC_SWAN` to find them all).

1. `src/core/gpu_hw_vulkan.{h,cpp}`: the libretro host display (`LibretroVulkanHostDisplay`, its texture class and the
   libretro includes) left out; the port gives the GPU its own `HostDisplay`.
2. `src/core/host_display.cpp`: the `stb_image` includes left out (screenshot code the port does not call; stb is not
   vendored).
3. `src/common/vulkan/context.cpp`: `vkQueueSubmit` and `vkDeviceWaitIdle` under `swan_queue_lock()`. The presenter
   (main thread) submits and presents on the same `VkQueue` from another thread; Vulkan requires queue access to be
   externally synchronised.
4. `src/core/gpu_hw.{h,cpp}` (2026-12-06): the VRAM read copy (what textured draws sample) is refreshed when the
   primitive's own texels (its UV bounds plus 2 texels, from the vertex words still in the FIFO) or its palette touch
   VRAM drawn since the last refresh; whole page if a texture window is set or a sprite wraps or flips. Upstream
   checked the whole page and only when the page changed: in NFS II about 20 refreshes a field (each ends the render
   pass and resolves MSAA; at 4x with MSAA 4x, GPU waits over 10 ms and pictures left out), and the rear-view mirrors
   (drawn, then used as a texture from the same page) came out stale: grey or black. Counters for
   `NFSC_TRACE_SWAN_WAIT`.
5. `data/shaders/vulkan/batch_textured_jinc2.frag.glsl` (2026-12-06, the upstream template with one change) and the 12
   `src/common/vulkan/embedded_spirv/batch_textured_jinc2_fs_*.inc` built from it with `tools/swan_spirv.py`: the
   JINC2 weight was 0/0 = NaN where a pixel centre falls exactly on a texel centre (`mix` with weight 1 keeps the NaN),
   so 1:1 copies such as NFS II's mirrors drew black with JINC2. The weight now takes the limit by selection.
6. `src/core/gpu.h`, `gpu_commands.cpp`, `gpu_hw.cpp` (2026-12-08): widescreen 2D placement. The render command keeps
   the RAM address of its first word (`m_render_addr`; `swan_render.cpp` puts the game's mark for that word in bits
   29-31). `GPU_HW::LoadVertices` draws a marked polygon, rectangle or line with X narrowed around the drawing area's
   centre (3/4 for 16:9, 5/6 for 16:10), or with edge fill (the middle 60 % of each half narrowed, the outer 40 %
   stretched to the edge), so a HUD keeps its 4:3 shape and place on a widened race picture.
   A narrowed packet inside a drawing area narrower than 90 % of the display (a minimap or dial box) is narrowed around
   the centre of the picture buffer instead, and that box's scissor is narrowed the same way (`gpu_hw.h`
   `m_hud_box_k`/`m_hud_box_c`, set in `DispatchRenderCommand` before the vertex space is mapped, applied in
   `CalcScissorRect`).
   (2026-12-09) Edge fill's kept ranges can come from the game (`SwanHudKeep`, from `hw_set_hud_keep`): pairs of x
   from the centre drawn at the 4:3 scale, the rest of each half stretched evenly; without them the old middle 60 %
   (same arithmetic order, bit-exact). With ranges, an axis-aligned, unflipped textured quad at one texel per pixel is
   cut at each range edge into strips (`EnsureVertexBufferSpaceForCurrentCommand` reserves the extra vertices), so the
   bend never falls inside a tile.

## How the port drives it (`runtime/render/swan/swan_render.cpp`)

- `Vulkan::Context::CreateFromExistingInstance` on the presenter's instance, physical device and surface makes the one
  `VkDevice`; the presenter uses its queue. Vulkan functions come from the library SDL loaded (MoltenVK).
- The GPU's timing events are inert: commands run when their words arrive, CRTC timing stays with Beetle.
- VRAM-to-CPU copies: Beetle answers the CPU; `ReadVRAM` fills SwanStation's CPU-side VRAM copy from Beetle's VRAM
  (exact, 1x), which SwanStation uploads again when the internal resolution changes.
- At each field end: `UpdateDisplay`, then the display texture is copied into one of three handoff images and
  submitted; the presenter samples the newest. Settings changes are applied here, between `ResetGraphicsAPIState` and
  `RestoreGraphicsAPIState` (applied mid-frame, with a render pass open, MoltenVK crashed on the submit).
- Precise vertices: `PGXP::GetPreciseVertex` (declared by SwanStation, implemented by the port) looks vertices up by
  their screen word in a table the game's projector hooks and the GTE fill (`hw_precise_vertex`).
