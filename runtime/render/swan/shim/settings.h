// SPDX-License-Identifier: GPL-3.0-or-later
// Stand-in for SwanStation's core/settings.h: only the fields its GPU files read. The port sets them (swan_render.cpp).
#pragma once
#include "common/log.h"
#include "common/string.h"
#include "core/types.h"
#include <array>

struct Settings
{
  uint32_t gpu_resolution_scale = 1;
  uint32_t gpu_multisamples = 1;
  bool gpu_use_software_renderer_for_readbacks = false;
  bool gpu_per_sample_shading = false;
  bool gpu_true_color = false;
  bool gpu_scaled_dithering = true;
  GPUTextureFilter gpu_texture_filter = GPUTextureFilter::Nearest;
  GPUDownsampleMode gpu_downsample_mode = GPUDownsampleMode::Disabled;
  GPUShaderPrecompileMode gpu_shader_precompile_mode = GPUShaderPrecompileMode::Lazy;
  bool gpu_disable_interlacing = true;
  bool gpu_force_ntsc_timings = false;
  bool gpu_pgxp_enable = false;
  bool gpu_pgxp_texture_correction = true;
  bool gpu_pgxp_color_correction = false;
  bool gpu_pgxp_depth_buffer = false;
  float gpu_pgxp_depth_clear_threshold = 300.0f / 4096.0f;
  DisplayCropMode display_crop_mode = DisplayCropMode::Borders;   // the game's display range, as the software path
  DisplayAspectRatio display_aspect_ratio = DisplayAspectRatio::R4_3;
  int16_t display_active_start_offset = 0;
  int16_t display_active_end_offset = 0;
  int8_t display_line_start_offset = 0;
  int8_t display_line_end_offset = 0;
  bool display_force_4_3_for_24bit = false;
  bool gpu_24bit_chroma_smoothing = false;
  uint32_t gpu_fifo_size = 4096;
  TickCount gpu_max_run_ahead = 0x7FFFFFFF;
  std::array<ControllerType, NUM_CONTROLLER_AND_CARD_PORTS> controller_types{};
  bool controller_show_crosshair = false;

  bool UsingPGXPDepthBuffer() const { return gpu_pgxp_enable && gpu_pgxp_depth_buffer; }
  float GetDisplayAspectRatioValue() const { return 4.0f / 3.0f; }
};

extern Settings g_settings;
