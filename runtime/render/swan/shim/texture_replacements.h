// SPDX-License-Identifier: GPL-3.0-or-later
// Stand-in for SwanStation's core/texture_replacements.h: no texture replacements in the port.
#pragma once
#include "core/types.h"

struct TextureReplacementTexture
{
  uint32_t GetWidth() const { return 0; }
  uint32_t GetHeight() const { return 0; }
  const uint32_t* GetPixels() const { return nullptr; }
  uint32_t GetByteStride() const { return 0; }
};
class TextureReplacements
{
public:
  const TextureReplacementTexture* GetVRAMWriteReplacement(uint32_t, uint32_t, const void*) { return nullptr; }
};
extern TextureReplacements g_texture_replacements;
