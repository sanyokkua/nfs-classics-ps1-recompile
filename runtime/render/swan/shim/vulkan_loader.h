// SPDX-License-Identifier: GPL-3.0-or-later
// Stand-in for SwanStation's dep/vulkan-loader/include/vulkan_loader.h. The port loads nothing itself: the function
// pointers come from the vkGetInstanceProcAddr of the library SDL loaded (MoltenVK or KosmicKrisp), so the renderer
// and the presenter use the same driver and device. The names are the ds_-prefixed ones of vulkan_entry_points.h.
#pragma once
#define VK_NO_PROTOTYPES
#if defined(__APPLE__)
#define VK_USE_PLATFORM_METAL_EXT
#endif
#include <vulkan/vulkan.h>
#include "vulkan_entry_points.h"

namespace Vulkan {
bool LoadVulkanLibrary();
bool LoadVulkanInstanceFunctions(VkInstance instance);
bool LoadVulkanDeviceFunctions(VkDevice device);
void UnloadVulkanLibrary();
void ResetVulkanLibraryFunctionPointers();
} // namespace Vulkan
