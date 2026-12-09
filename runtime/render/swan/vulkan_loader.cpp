// SPDX-License-Identifier: GPL-3.0-or-later
// The renderer's Vulkan function pointers (see shim/vulkan_loader.h). The entry point list is SwanStation's
// (vulkan_entry_points.inl, GPL-2.0-or-later, from Dolphin and DuckStation).
#include "vulkan_loader.h"

#define VULKAN_MODULE_ENTRY_POINT(name, required) PFN_##name ds_##name;
#define VULKAN_INSTANCE_ENTRY_POINT(name, required) PFN_##name ds_##name;
#define VULKAN_DEVICE_ENTRY_POINT(name, required) PFN_##name ds_##name;
#include "vulkan_entry_points.inl"
#undef VULKAN_DEVICE_ENTRY_POINT
#undef VULKAN_INSTANCE_ENTRY_POINT
#undef VULKAN_MODULE_ENTRY_POINT

#include <cstdio>

namespace Vulkan {
bool LoadVulkanLibrary()
{
  // vkGetInstanceProcAddr is set by the port (swan_render.cpp) before this is called.
  if (!ds_vkGetInstanceProcAddr)
    return false;
#define VULKAN_MODULE_ENTRY_POINT(name, required)                                                                     \
  ds_##name = reinterpret_cast<PFN_##name>(ds_vkGetInstanceProcAddr(nullptr, #name));                                 \
  if (!ds_##name && required) { std::fprintf(stderr, "[swan] no Vulkan function %s\n", #name); return false; }
#include "vulkan_entry_points.inl"
#undef VULKAN_MODULE_ENTRY_POINT
  return true;
}

bool LoadVulkanInstanceFunctions(VkInstance instance)
{
  bool ok = true;
#define VULKAN_INSTANCE_ENTRY_POINT(name, required)                                                                   \
  ds_##name = reinterpret_cast<PFN_##name>(ds_vkGetInstanceProcAddr(instance, #name));                                \
  if (!ds_##name && required) { std::fprintf(stderr, "[swan] no Vulkan function %s\n", #name); ok = false; }
#include "vulkan_entry_points.inl"
#undef VULKAN_INSTANCE_ENTRY_POINT
  return ok;
}

bool LoadVulkanDeviceFunctions(VkDevice device)
{
  bool ok = true;
#define VULKAN_DEVICE_ENTRY_POINT(name, required)                                                                     \
  ds_##name = reinterpret_cast<PFN_##name>(ds_vkGetDeviceProcAddr(device, #name));                                    \
  if (!ds_##name && required) { std::fprintf(stderr, "[swan] no Vulkan function %s\n", #name); ok = false; }
#include "vulkan_entry_points.inl"
#undef VULKAN_DEVICE_ENTRY_POINT
  return ok;
}

void UnloadVulkanLibrary() {}

void ResetVulkanLibraryFunctionPointers()
{
#define VULKAN_MODULE_ENTRY_POINT(name, required) ds_##name = nullptr;
#define VULKAN_INSTANCE_ENTRY_POINT(name, required) ds_##name = nullptr;
#define VULKAN_DEVICE_ENTRY_POINT(name, required) ds_##name = nullptr;
#include "vulkan_entry_points.inl"
#undef VULKAN_DEVICE_ENTRY_POINT
#undef VULKAN_INSTANCE_ENTRY_POINT
#undef VULKAN_MODULE_ENTRY_POINT
}
} // namespace Vulkan
