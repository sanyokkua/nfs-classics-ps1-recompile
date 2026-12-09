// SPDX-License-Identifier: GPL-3.0-or-later
// host_vk.cpp -- presents the game's frame with Vulkan on MoltenVK (host_vk.h).
//
// One frame in flight. Each refresh: wait for the last frame's fence, acquire, (new game frame: staging buffer ->
// texture), render pass (clear black, the picture on a quad in the aspect rectangle; the pass leaves the image in
// TRANSFER_DST_OPTIMAL, which is what overlay_present_vulkan expects), the overlay, a test shot if asked, present.
// Vulkan is loaded by hand from the library SDL loads (MoltenVK), so nothing links against it.
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <SDL3/SDL_vulkan.h>

#include "host_vk.h"
#include "render/swan/swan_render.h"
#include "psx_hw.h"   // host_now_ns
#include "overlay.h"
#include "overlay_internal.h"

#include "post_bloom_down.h"
#include "post_bloom_up.h"
#include "post_final.h"
#include "post_fxaa.h"
#include "post_scale.h"
#include "quad_vert.h"

namespace
{
#define VKR_FUNCS(X)                                                                                                   \
    X(vkEnumerateInstanceExtensionProperties) X(vkCreateInstance) X(vkDestroyInstance) X(vkEnumeratePhysicalDevices)    \
    X(vkGetPhysicalDeviceProperties) X(vkGetPhysicalDeviceQueueFamilyProperties) X(vkGetPhysicalDeviceMemoryProperties) \
    X(vkEnumerateDeviceExtensionProperties) X(vkCreateDevice) X(vkDestroyDevice) X(vkGetDeviceQueue)                    \
    X(vkGetPhysicalDeviceSurfaceSupportKHR) X(vkGetPhysicalDeviceSurfaceCapabilitiesKHR)                                \
    X(vkGetPhysicalDeviceSurfaceFormatsKHR) X(vkGetPhysicalDeviceSurfacePresentModesKHR) X(vkDestroySurfaceKHR)         \
    X(vkCreateSwapchainKHR) X(vkDestroySwapchainKHR) X(vkGetSwapchainImagesKHR) X(vkAcquireNextImageKHR)                \
    X(vkQueuePresentKHR) X(vkQueueSubmit) X(vkDeviceWaitIdle) X(vkCreateImage) X(vkDestroyImage)                        \
    X(vkGetImageMemoryRequirements) X(vkAllocateMemory) X(vkFreeMemory) X(vkBindImageMemory) X(vkCreateImageView)       \
    X(vkDestroyImageView) X(vkCreateBuffer) X(vkDestroyBuffer) X(vkGetBufferMemoryRequirements) X(vkBindBufferMemory)   \
    X(vkMapMemory) X(vkCreateSampler) X(vkDestroySampler) X(vkCreateRenderPass) X(vkDestroyRenderPass)                  \
    X(vkCreateFramebuffer) X(vkDestroyFramebuffer) X(vkCreateShaderModule) X(vkDestroyShaderModule)                     \
    X(vkCreateDescriptorSetLayout) X(vkDestroyDescriptorSetLayout) X(vkCreatePipelineLayout)                            \
    X(vkDestroyPipelineLayout) X(vkCreateGraphicsPipelines) X(vkDestroyPipeline) X(vkCreateDescriptorPool)              \
    X(vkDestroyDescriptorPool) X(vkAllocateDescriptorSets) X(vkUpdateDescriptorSets) X(vkCreateCommandPool)             \
    X(vkDestroyCommandPool) X(vkAllocateCommandBuffers) X(vkBeginCommandBuffer) X(vkEndCommandBuffer)                   \
    X(vkResetCommandBuffer) X(vkCmdPipelineBarrier) X(vkCmdCopyBufferToImage) X(vkCmdCopyImageToBuffer)                 \
    X(vkCmdBeginRenderPass) X(vkCmdEndRenderPass) X(vkCmdBindPipeline) X(vkCmdBindDescriptorSets)                       \
    X(vkCmdPushConstants) X(vkCmdSetViewport) X(vkCmdSetScissor) X(vkCmdDraw) X(vkCreateSemaphore)                      \
    X(vkDestroySemaphore) X(vkCreateFence) X(vkDestroyFence) X(vkWaitForFences) X(vkResetFences)                      \
    X(vkResetDescriptorPool) X(vkCmdClearAttachments)
#define VKR_DECLARE(name) PFN_##name name;
    VKR_FUNCS(VKR_DECLARE)
    PFN_vkGetInstanceProcAddr vkGetInstanceProcAddr;

    SDL_Window *g_window;
    VkInstance g_inst;
    VkSurfaceKHR g_surface;
    VkPhysicalDevice g_phys;
    VkDevice g_dev;
    uint32_t g_family;
    VkQueue g_queue;
    VkPhysicalDeviceMemoryProperties g_mem;
    bool g_shared_device;               // made by the hardware renderer (swan_render.h): submits under its lock
    // Test hook: NFSC_TRACE_PRESENT=1 logs, with VK_GOOGLE_display_timing (MoltenVK: Metal's presented time), when each
    // present really reached the screen: "vkpresent id <n> new <0|1>" at the present, "shown id <n> at <ms>" later.
    // Without the test hook it still reads the present times: pictures that reached the screen later than asked are
    // counted for the host (vkr_present_feedback), which then asks one refresh later.
    PFN_vkGetPastPresentationTimingGOOGLE g_past_timing;
    bool g_trace_present;
    bool g_trace_pictures;              // NFSC_TRACE_PICTURES (psx_hw.h): "present" and "shown" lines
    unsigned g_fb_shown, g_fb_late;     // timed presents shown, and of those late (see vkr_present_feedback)
    int64_t g_fb_base = INT64_MAX;      // the smallest (shown - asked) seen: MoltenVK shows one refresh after the time asked
    bool g_timing;                      // VK_GOOGLE_display_timing on: presents may carry a display time
    uint32_t g_present_id;

    // swapchain
    VkSwapchainKHR g_sc;
    VkFormat g_sc_format = VK_FORMAT_UNDEFINED;
    VkImageUsageFlags g_sc_usage;
    VkExtent2D g_sc_extent;
    int g_sc_vsync = -1;
    std::vector<VkImage> g_images;
    std::vector<VkImageView> g_views;
    std::vector<VkFramebuffer> g_fbs;
    std::vector<VkSemaphore> g_done;        // per image: rendering finished (the present waits for it)

    // pipeline
    VkRenderPass g_pass;
    VkFormat g_pass_format = VK_FORMAT_UNDEFINED;
    VkDescriptorSetLayout g_dsl;
    VkPipelineLayout g_pl;
    VkPipeline g_pipe;
    VkSampler g_samp[2];
    VkDescriptorPool g_dpool;

    // frame
    VkCommandPool g_cpool;
    VkCommandBuffer g_cmd;
    VkFence g_fence;
    VkSemaphore g_avail;

    // the picture
    VkImage g_tex;
    VkDeviceMemory g_tex_mem;
    VkImageView g_tex_view;
    uint32_t g_tex_w, g_tex_h;
    bool g_tex_ready;                   // the texture holds a picture (layout SHADER_READ_ONLY)
    uint32_t g_pic_w, g_pic_h;          // the picture's size in it
    VkBuffer g_stage;
    VkDeviceMemory g_stage_mem;
    void *g_stage_map;
    VkDeviceSize g_stage_size;

    // a shot of the presented frame when the overlay is closed (the overlay writes its own while it is open)
    VkBuffer g_shot;
    VkDeviceMemory g_shot_mem;
    void *g_shot_map;
    VkDeviceSize g_shot_size;
    std::string g_shot_path;
    uint32_t g_shot_w, g_shot_h;
    bool g_shot_swap;

    // Post passes: every pass has the same layout (two textures, 64 bytes of push constants; see the shaders).
    struct PC
    {
        float a[4], b[4], c[4], d[4], e[4], f[4], g[4];
    };
    struct Target
    {
        VkImage img = VK_NULL_HANDLE;
        VkDeviceMemory mem = VK_NULL_HANDLE;
        VkImageView view = VK_NULL_HANDLE;
        VkFramebuffer fb = VK_NULL_HANDLE;
        uint32_t w = 0, h = 0;
    };
    enum { kRGBA8, kRGBA16F };
    VkRenderPass g_off_pass[2];             // offscreen: UNDEFINED -> SHADER_READ_ONLY, per format
    VkPipeline g_p_scale, g_p_down, g_p_up, g_p_fxaa; // offscreen pipelines (g_pipe is the last pass, into the window)
    Target g_scaled;                        // the picture at its size in the window
    Target g_aa;                            // the same after post anti-aliasing
    Target g_bdown[6], g_bup[6];            // bloom chain
    int g_blevels;

    bool Fail(const char *what, VkResult r = VK_SUCCESS)
    {
        fprintf(stderr, "[host] Vulkan: %s failed (%d)\n", what, (int)r);
        return false;
    }
#define VK_TRY(call)                                                                                                   \
    do {                                                                                                               \
        VkResult r_ = (call);                                                                                          \
        if (r_ != VK_SUCCESS)                                                                                          \
            return Fail(#call, r_);                                                                                    \
    } while (0)

    bool LoadLibraryAndGlobals()
    {
        const char *tries[3] = { getenv("NFSC_VULKAN_LIB"), nullptr, nullptr };
        std::string bundled;
        if (const char *base = SDL_GetBasePath()) {     // <app>/Contents/Resources/ -> ../Frameworks
            bundled = std::string(base) + "../Frameworks/libMoltenVK.dylib";
            tries[1] = bundled.c_str();
        }
        tries[2] = "/opt/homebrew/lib/libMoltenVK.dylib";
        bool ok = false;
        for (const char *t : tries)
            if (t && SDL_Vulkan_LoadLibrary(t)) {
                fprintf(stderr, "[host] Vulkan library %s\n", t);
                ok = true;
                break;
            }
        if (!ok && SDL_Vulkan_LoadLibrary(nullptr))
            ok = true;
        if (!ok) {
            fprintf(stderr, "[host] no Vulkan library (MoltenVK): %s\n", SDL_GetError());
            return false;
        }
        vkGetInstanceProcAddr = (PFN_vkGetInstanceProcAddr)SDL_Vulkan_GetVkGetInstanceProcAddr();
        vkCreateInstance = (PFN_vkCreateInstance)vkGetInstanceProcAddr(nullptr, "vkCreateInstance");
        vkEnumerateInstanceExtensionProperties =
            (PFN_vkEnumerateInstanceExtensionProperties)vkGetInstanceProcAddr(nullptr, "vkEnumerateInstanceExtensionProperties");
        return vkCreateInstance && vkEnumerateInstanceExtensionProperties;
    }

    bool LoadRest()
    {
#define VKR_LOAD(name)                                                                                                 \
    if (!name) {                                                                                                       \
        name = (PFN_##name)vkGetInstanceProcAddr(g_inst, #name);                                                       \
        if (!name) {                                                                                                   \
            fprintf(stderr, "[host] Vulkan: no %s\n", #name);                                                          \
            return false;                                                                                              \
        }                                                                                                              \
    }
        VKR_FUNCS(VKR_LOAD)
#undef VKR_LOAD
        return true;
    }

    uint32_t MemType(uint32_t bits, VkMemoryPropertyFlags want)
    {
        for (uint32_t i = 0; i < g_mem.memoryTypeCount; i++)
            if ((bits & (1u << i)) && (g_mem.memoryTypes[i].propertyFlags & want) == want)
                return i;
        return UINT32_MAX;
    }

    bool MakeBuffer(VkDeviceSize size, VkBufferUsageFlags usage, VkBuffer *buf, VkDeviceMemory *mem, void **map)
    {
        VkBufferCreateInfo bi = { VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
        bi.size = size;
        bi.usage = usage;
        VK_TRY(vkCreateBuffer(g_dev, &bi, nullptr, buf));
        VkMemoryRequirements req;
        vkGetBufferMemoryRequirements(g_dev, *buf, &req);
        VkMemoryAllocateInfo ai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
        ai.allocationSize = req.size;
        ai.memoryTypeIndex = MemType(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        if (ai.memoryTypeIndex == UINT32_MAX)
            return Fail("no host-visible memory");
        VK_TRY(vkAllocateMemory(g_dev, &ai, nullptr, mem));
        VK_TRY(vkBindBufferMemory(g_dev, *buf, *mem, 0));
        VK_TRY(vkMapMemory(g_dev, *mem, 0, VK_WHOLE_SIZE, 0, map));
        return true;
    }

    void DropBuffer(VkBuffer *buf, VkDeviceMemory *mem)
    {
        if (*buf)
            vkDestroyBuffer(g_dev, *buf, nullptr);
        if (*mem)
            vkFreeMemory(g_dev, *mem, nullptr);
        *buf = VK_NULL_HANDLE;
        *mem = VK_NULL_HANDLE;
    }

    void Barrier(VkCommandBuffer cmd, VkImage image, VkImageLayout from, VkImageLayout to, VkAccessFlags src, VkAccessFlags dst,
                 VkPipelineStageFlags src_stage, VkPipelineStageFlags dst_stage)
    {
        VkImageMemoryBarrier b = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
        b.srcAccessMask = src;
        b.dstAccessMask = dst;
        b.oldLayout = from;
        b.newLayout = to;
        b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = image;
        b.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
        vkCmdPipelineBarrier(cmd, src_stage, dst_stage, 0, 0, nullptr, 0, nullptr, 1, &b);
    }

    // vkDeviceWaitIdle uses every queue of the device: with the shared device, under the hardware renderer's lock.
    void WaitIdle()
    {
        if (g_shared_device)
            swan_queue_lock();
        vkDeviceWaitIdle(g_dev);
        if (g_shared_device)
            swan_queue_unlock();
    }

    // ------------------------------------------------------------ instance and device
    bool HasExt(const std::vector<VkExtensionProperties> &v, const char *name)
    {
        for (auto &e : v)
            if (!strcmp(e.extensionName, name))
                return true;
        return false;
    }

    bool MakeInstance()
    {
        uint32_t n = 0;
        vkEnumerateInstanceExtensionProperties(nullptr, &n, nullptr);
        std::vector<VkExtensionProperties> avail(n);
        vkEnumerateInstanceExtensionProperties(nullptr, &n, avail.data());
        uint32_t sdl_n = 0;
        const char *const *sdl_ext = SDL_Vulkan_GetInstanceExtensions(&sdl_n);
        std::vector<const char *> ext(sdl_ext, sdl_ext + sdl_n);
        VkInstanceCreateFlags flags = 0;
        for (const char *want : { "VK_KHR_portability_enumeration", "VK_KHR_get_physical_device_properties2" })
            if (HasExt(avail, want) && std::find_if(ext.begin(), ext.end(), [&](const char *e) { return !strcmp(e, want); }) == ext.end()) {
                ext.push_back(want);
                if (!strcmp(want, "VK_KHR_portability_enumeration"))
                    flags |= VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
            }
        VkApplicationInfo app = { VK_STRUCTURE_TYPE_APPLICATION_INFO };
        app.pApplicationName = "psx_host";
        app.apiVersion = VK_API_VERSION_1_1;
        VkInstanceCreateInfo ci = { VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO };
        ci.flags = flags;
        ci.pApplicationInfo = &app;
        ci.enabledExtensionCount = (uint32_t)ext.size();
        ci.ppEnabledExtensionNames = ext.data();
        VK_TRY(vkCreateInstance(&ci, nullptr, &g_inst));
        return LoadRest();
    }

    bool MakeDevice()
    {
        if (!SDL_Vulkan_CreateSurface(g_window, g_inst, nullptr, &g_surface)) {
            fprintf(stderr, "[host] Vulkan surface: %s\n", SDL_GetError());
            return false;
        }
        uint32_t n = 0;
        vkEnumeratePhysicalDevices(g_inst, &n, nullptr);
        std::vector<VkPhysicalDevice> devs(n);
        vkEnumeratePhysicalDevices(g_inst, &n, devs.data());
        for (VkPhysicalDevice d : devs) {
            uint32_t qn = 0;
            vkGetPhysicalDeviceQueueFamilyProperties(d, &qn, nullptr);
            std::vector<VkQueueFamilyProperties> q(qn);
            vkGetPhysicalDeviceQueueFamilyProperties(d, &qn, q.data());
            for (uint32_t i = 0; i < qn && !g_phys; i++) {
                VkBool32 present = VK_FALSE;
                vkGetPhysicalDeviceSurfaceSupportKHR(d, i, g_surface, &present);
                if ((q[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) && present) {
                    g_phys = d;
                    g_family = i;
                }
            }
            if (g_phys)
                break;
        }
        if (!g_phys)
            return Fail("no GPU with graphics and present");
        VkPhysicalDeviceProperties props;
        vkGetPhysicalDeviceProperties(g_phys, &props);
        fprintf(stderr, "[host] GPU: %s\n", props.deviceName);
        vkGetPhysicalDeviceMemoryProperties(g_phys, &g_mem);

        if (swan_enabled()) {
            // The hardware renderer makes the device (its features and extensions) and shares it with the presenter.
            void *dev = nullptr, *queue = nullptr;
            uint32_t family = 0;
            if (swan_create_device(g_inst, g_phys, g_surface, (void *)vkGetInstanceProcAddr, &dev, &queue, &family)) {
                g_dev = (VkDevice)dev;
                g_queue = (VkQueue)queue;
                g_family = family;
                g_shared_device = true;
                uint32_t ne = 0;
                vkEnumerateDeviceExtensionProperties(g_phys, nullptr, &ne, nullptr);
                std::vector<VkExtensionProperties> have(ne);
                vkEnumerateDeviceExtensionProperties(g_phys, nullptr, &ne, have.data());
                g_timing = HasExt(have, "VK_GOOGLE_display_timing");   // swan_create_device enables it when present
                if (g_timing)
                    g_past_timing = (PFN_vkGetPastPresentationTimingGOOGLE)vkGetInstanceProcAddr(g_inst, "vkGetPastPresentationTimingGOOGLE");
                g_trace_present = getenv("NFSC_TRACE_PRESENT") != nullptr;
        g_trace_pictures = getenv("NFSC_TRACE_PICTURES") != nullptr;
                g_trace_pictures = getenv("NFSC_TRACE_PICTURES") != nullptr;
                return true;
            }
            fprintf(stderr, "[host] the hardware renderer could not make its device: software renderer\n");
        }
        vkEnumerateDeviceExtensionProperties(g_phys, nullptr, &n, nullptr);
        std::vector<VkExtensionProperties> avail(n);
        vkEnumerateDeviceExtensionProperties(g_phys, nullptr, &n, avail.data());
        std::vector<const char *> ext = { VK_KHR_SWAPCHAIN_EXTENSION_NAME };
        if (HasExt(avail, "VK_KHR_portability_subset"))
            ext.push_back("VK_KHR_portability_subset");
        if (HasExt(avail, "VK_GOOGLE_display_timing"))
            ext.push_back("VK_GOOGLE_display_timing");
        float prio = 1.0f;
        VkDeviceQueueCreateInfo qi = { VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO };
        qi.queueFamilyIndex = g_family;
        qi.queueCount = 1;
        qi.pQueuePriorities = &prio;
        VkDeviceCreateInfo di = { VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO };
        di.queueCreateInfoCount = 1;
        di.pQueueCreateInfos = &qi;
        di.enabledExtensionCount = (uint32_t)ext.size();
        di.ppEnabledExtensionNames = ext.data();
        VK_TRY(vkCreateDevice(g_phys, &di, nullptr, &g_dev));
        vkGetDeviceQueue(g_dev, g_family, 0, &g_queue);
        g_timing = ext.back() == std::string("VK_GOOGLE_display_timing");
        if (g_timing)
            g_past_timing = (PFN_vkGetPastPresentationTimingGOOGLE)vkGetInstanceProcAddr(g_inst, "vkGetPastPresentationTimingGOOGLE");
        g_trace_present = getenv("NFSC_TRACE_PRESENT") != nullptr;
        return true;
    }

    // ------------------------------------------------------------ pipeline (once per swapchain format)
    void DropPipeline()
    {
        if (g_pipe) vkDestroyPipeline(g_dev, g_pipe, nullptr);
        if (g_pass) vkDestroyRenderPass(g_dev, g_pass, nullptr);
        g_pipe = VK_NULL_HANDLE;
        g_pass = VK_NULL_HANDLE;
        g_pass_format = VK_FORMAT_UNDEFINED;
    }

    VkShaderModule Shader(const uint32_t *code, size_t bytes)
    {
        VkShaderModuleCreateInfo si = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
        si.codeSize = bytes;
        si.pCode = code;
        VkShaderModule m = VK_NULL_HANDLE;
        vkCreateShaderModule(g_dev, &si, nullptr, &m);
        return m;
    }

    VkPipeline MakeQuadPipeline(VkRenderPass pass, const uint32_t *frag, size_t bytes)
    {
        VkShaderModule vs = Shader(quad_vert, sizeof quad_vert), fs = Shader(frag, bytes);
        VkPipeline pipe = VK_NULL_HANDLE;
        if (vs && fs) {
            VkPipelineShaderStageCreateInfo st[2] = { { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO },
                                                      { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO } };
            st[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
            st[0].module = vs;
            st[0].pName = "main";
            st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
            st[1].module = fs;
            st[1].pName = "main";
            VkPipelineVertexInputStateCreateInfo vi = { VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
            VkPipelineInputAssemblyStateCreateInfo ia = { VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO };
            ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
            VkPipelineViewportStateCreateInfo vp = { VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO };
            vp.viewportCount = vp.scissorCount = 1;
            VkPipelineRasterizationStateCreateInfo rs = { VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO };
            rs.polygonMode = VK_POLYGON_MODE_FILL;
            rs.cullMode = VK_CULL_MODE_NONE;
            rs.lineWidth = 1.0f;
            VkPipelineMultisampleStateCreateInfo ms = { VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO };
            ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
            VkPipelineColorBlendAttachmentState cb = {};
            cb.colorWriteMask = 0xF;
            VkPipelineColorBlendStateCreateInfo bs = { VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO };
            bs.attachmentCount = 1;
            bs.pAttachments = &cb;
            const VkDynamicState dyn[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
            VkPipelineDynamicStateCreateInfo ds = { VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO };
            ds.dynamicStateCount = 2;
            ds.pDynamicStates = dyn;
            VkGraphicsPipelineCreateInfo gi = { VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO };
            gi.stageCount = 2;
            gi.pStages = st;
            gi.pVertexInputState = &vi;
            gi.pInputAssemblyState = &ia;
            gi.pViewportState = &vp;
            gi.pRasterizationState = &rs;
            gi.pMultisampleState = &ms;
            gi.pColorBlendState = &bs;
            gi.pDynamicState = &ds;
            gi.layout = g_pl;
            gi.renderPass = pass;
            VkResult r = vkCreateGraphicsPipelines(g_dev, VK_NULL_HANDLE, 1, &gi, nullptr, &pipe);
            if (r != VK_SUCCESS) {
                Fail("vkCreateGraphicsPipelines", r);
                pipe = VK_NULL_HANDLE;
            }
        }
        if (vs) vkDestroyShaderModule(g_dev, vs, nullptr);
        if (fs) vkDestroyShaderModule(g_dev, fs, nullptr);
        return pipe;
    }

    // Offscreen passes: the target is all overwritten (no load), then sampled by the next pass.
    bool MakeOffscreen()
    {
        const VkFormat fmts[2] = { VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R16G16B16A16_SFLOAT };
        for (int i = 0; i < 2; i++) {
            VkAttachmentDescription a = {};
            a.format = fmts[i];
            a.samples = VK_SAMPLE_COUNT_1_BIT;
            a.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
            a.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            a.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
            a.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
            a.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            a.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            VkAttachmentReference ref = { 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
            VkSubpassDescription sub = {};
            sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
            sub.colorAttachmentCount = 1;
            sub.pColorAttachments = &ref;
            VkSubpassDependency deps[2] = {};
            deps[0].srcSubpass = VK_SUBPASS_EXTERNAL;
            deps[0].dstSubpass = 0;
            deps[0].srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
            deps[0].srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
            deps[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
            deps[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            deps[1].srcSubpass = 0;
            deps[1].dstSubpass = VK_SUBPASS_EXTERNAL;
            deps[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
            deps[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            deps[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
            deps[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
            VkRenderPassCreateInfo rp = { VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO };
            rp.attachmentCount = 1;
            rp.pAttachments = &a;
            rp.subpassCount = 1;
            rp.pSubpasses = &sub;
            rp.dependencyCount = 2;
            rp.pDependencies = deps;
            VK_TRY(vkCreateRenderPass(g_dev, &rp, nullptr, &g_off_pass[i]));
        }
        g_p_scale = MakeQuadPipeline(g_off_pass[kRGBA8], post_scale, sizeof post_scale);
        g_p_down = MakeQuadPipeline(g_off_pass[kRGBA16F], post_bloom_down, sizeof post_bloom_down);
        g_p_up = MakeQuadPipeline(g_off_pass[kRGBA16F], post_bloom_up, sizeof post_bloom_up);
        g_p_fxaa = MakeQuadPipeline(g_off_pass[kRGBA8], post_fxaa, sizeof post_fxaa);
        return g_p_scale && g_p_down && g_p_up && g_p_fxaa;
    }

    void DropTarget(Target &t)
    {
        if (t.fb) vkDestroyFramebuffer(g_dev, t.fb, nullptr);
        if (t.view) vkDestroyImageView(g_dev, t.view, nullptr);
        if (t.img) vkDestroyImage(g_dev, t.img, nullptr);
        if (t.mem) vkFreeMemory(g_dev, t.mem, nullptr);
        t = Target();
    }

    bool EnsureTarget(Target &t, uint32_t w, uint32_t h, int fmt)
    {
        w = std::max(w, 1u);
        h = std::max(h, 1u);
        if (t.img && t.w == w && t.h == h)
            return true;
        WaitIdle();
        DropTarget(t);
        VkImageCreateInfo ii = { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
        ii.imageType = VK_IMAGE_TYPE_2D;
        ii.format = fmt == kRGBA8 ? VK_FORMAT_R8G8B8A8_UNORM : VK_FORMAT_R16G16B16A16_SFLOAT;
        ii.extent = { w, h, 1 };
        ii.mipLevels = ii.arrayLayers = 1;
        ii.samples = VK_SAMPLE_COUNT_1_BIT;
        ii.tiling = VK_IMAGE_TILING_OPTIMAL;
        ii.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        VK_TRY(vkCreateImage(g_dev, &ii, nullptr, &t.img));
        VkMemoryRequirements req;
        vkGetImageMemoryRequirements(g_dev, t.img, &req);
        VkMemoryAllocateInfo ai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
        ai.allocationSize = req.size;
        ai.memoryTypeIndex = MemType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (ai.memoryTypeIndex == UINT32_MAX)
            ai.memoryTypeIndex = MemType(req.memoryTypeBits, 0);
        VK_TRY(vkAllocateMemory(g_dev, &ai, nullptr, &t.mem));
        VK_TRY(vkBindImageMemory(g_dev, t.img, t.mem, 0));
        VkImageViewCreateInfo vi = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
        vi.image = t.img;
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vi.format = ii.format;
        vi.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
        VK_TRY(vkCreateImageView(g_dev, &vi, nullptr, &t.view));
        VkFramebufferCreateInfo fi = { VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO };
        fi.renderPass = g_off_pass[fmt];
        fi.attachmentCount = 1;
        fi.pAttachments = &t.view;
        fi.width = w;
        fi.height = h;
        fi.layers = 1;
        VK_TRY(vkCreateFramebuffer(g_dev, &fi, nullptr, &t.fb));
        t.w = w;
        t.h = h;
        return true;
    }

    // ------------------------------------------------------------ text over the picture (5x7 glyphs, the FPS counter)
    const char *Glyph(char c)
    {
        switch (c) {
        case '0': return "01110100011001110101110011000101110";
        case '1': return "00100011000010000100001000010001110";
        case '2': return "01110100010000100010001000100011111";
        case '3': return "11110000010000101110000010000111110";
        case '4': return "00010001100101010010111110001000010";
        case '5': return "11111100001111000001000011000101110";
        case '6': return "00110010001000011110100011000101110";
        case '7': return "11111000010001000100010000100001000";
        case '8': return "01110100011000101110100011000101110";
        case '9': return "01110100011000101111000010001001100";
        case 'F': return "11111100001000011110100001000010000";
        case 'P': return "11110100011000111110100001000010000";
        case 'S': return "01111100001000001110000010000111110";
        case '.': return "00000000000000000000000000110001100";
        default: return nullptr;
        }
    }

    // Inside the window's render pass: each lit glyph pixel is a cleared square, one picture line (of 240) wide, with a
    // shadow; top left of the picture.
    void DrawText(VkCommandBuffer cmd, const char *text, float px, float py, float ph)
    {
        const float k = std::max(1.0f, std::floor(ph / 240.0f));
        std::vector<VkClearRect> rects[2];
        int x0 = 4;
        for (const char *c = text; *c; c++, x0 += 6) {
            const char *g = Glyph(*c);
            if (!g)
                continue;
            for (int r = 0; r < 7; r++)
                for (int q = 0; q < 5; q++)
                    if (g[r * 5 + q] == '1')
                        for (int pass = 0; pass < 2; pass++) {
                            const float d = pass ? 0.0f : k;   // shadow one pixel down-right
                            VkClearRect cr = {};
                            cr.rect.offset = { (int32_t)(px + (x0 + q) * k + d), (int32_t)(py + (4 + r) * k + d) };
                            cr.rect.extent = { (uint32_t)k, (uint32_t)k };
                            cr.layerCount = 1;
                            rects[pass].push_back(cr);
                        }
        }
        for (int pass = 0; pass < 2; pass++) {
            if (rects[pass].empty())
                continue;
            VkClearAttachment a = {};
            a.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            a.colorAttachment = 0;
            const float v = pass ? 1.0f : 0.0f;
            a.clearValue.color = { { v, v, v, 1.0f } };
            vkCmdClearAttachments(cmd, 1, &a, (uint32_t)rects[pass].size(), rects[pass].data());
        }
    }

    // A descriptor set for this frame (the pool is reset each frame; one frame is in flight).
    VkDescriptorSet FrameSet(VkImageView in0, VkImageView in1)
    {
        VkDescriptorSetAllocateInfo ai = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
        ai.descriptorPool = g_dpool;
        ai.descriptorSetCount = 1;
        ai.pSetLayouts = &g_dsl;
        VkDescriptorSet set = VK_NULL_HANDLE;
        if (vkAllocateDescriptorSets(g_dev, &ai, &set) != VK_SUCCESS)
            return VK_NULL_HANDLE;
        VkDescriptorImageInfo ii[2] = { { g_samp[1], in0, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL },
                                        { g_samp[1], in1 ? in1 : in0, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL } };
        VkWriteDescriptorSet w = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
        w.dstSet = set;
        w.descriptorCount = 2;
        w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        w.pImageInfo = ii;
        vkUpdateDescriptorSets(g_dev, 1, &w, 0, nullptr);
        return set;
    }

    void Draw(VkCommandBuffer cmd, VkPipeline pipe, VkImageView in0, VkImageView in1, const PC &pc, float x, float y,
              float w, float h)
    {
        VkDescriptorSet set = FrameSet(in0, in1);
        if (!set)
            return;
        VkViewport vp = { x, y, w, h, 0.0f, 1.0f };
        VkRect2D sc = { { (int32_t)x, (int32_t)y }, { (uint32_t)w, (uint32_t)h } };
        vkCmdSetViewport(cmd, 0, 1, &vp);
        vkCmdSetScissor(cmd, 0, 1, &sc);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g_pl, 0, 1, &set, 0, nullptr);
        vkCmdPushConstants(cmd, g_pl, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof pc, &pc);
        vkCmdDraw(cmd, 3, 1, 0, 0);
    }

    void OffscreenPass(VkCommandBuffer cmd, Target &t, int fmt, VkPipeline pipe, VkImageView in0, const PC &pc,
                       VkImageView in1 = VK_NULL_HANDLE)
    {
        VkRenderPassBeginInfo rb = { VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO };
        rb.renderPass = g_off_pass[fmt];
        rb.framebuffer = t.fb;
        rb.renderArea.extent = { t.w, t.h };
        vkCmdBeginRenderPass(cmd, &rb, VK_SUBPASS_CONTENTS_INLINE);
        Draw(cmd, pipe, in0, in1, pc, 0, 0, (float)t.w, (float)t.h);
        vkCmdEndRenderPass(cmd);
    }

    bool MakePipeline(VkFormat format)
    {
        DropPipeline();
        VkAttachmentDescription a = {};
        a.format = format;
        a.samples = VK_SAMPLE_COUNT_1_BIT;
        a.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        a.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        a.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        a.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        a.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        a.finalLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;       // what overlay_present_vulkan wants
        VkAttachmentReference ref = { 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
        VkSubpassDescription sub = {};
        sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        sub.colorAttachmentCount = 1;
        sub.pColorAttachments = &ref;
        VkSubpassDependency deps[2] = {};
        deps[0].srcSubpass = VK_SUBPASS_EXTERNAL;
        deps[0].dstSubpass = 0;
        deps[0].srcStageMask = deps[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        deps[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        deps[1].srcSubpass = 0;
        deps[1].dstSubpass = VK_SUBPASS_EXTERNAL;
        deps[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        deps[1].dstStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT;
        deps[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        deps[1].dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
        VkRenderPassCreateInfo rp = { VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO };
        rp.attachmentCount = 1;
        rp.pAttachments = &a;
        rp.subpassCount = 1;
        rp.pSubpasses = &sub;
        rp.dependencyCount = 2;
        rp.pDependencies = deps;
        VK_TRY(vkCreateRenderPass(g_dev, &rp, nullptr, &g_pass));

        g_pipe = MakeQuadPipeline(g_pass, post_final, sizeof post_final);
        if (!g_pipe)
            return false;
        g_pass_format = format;
        return true;
    }

    bool MakeStatic()
    {
        VkDescriptorSetLayoutBinding b[2] = {
            { 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr },
            { 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr } };
        VkDescriptorSetLayoutCreateInfo li = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
        li.bindingCount = 2;
        li.pBindings = b;
        VK_TRY(vkCreateDescriptorSetLayout(g_dev, &li, nullptr, &g_dsl));
        VkPushConstantRange pr = { VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(PC) };
        VkPipelineLayoutCreateInfo pi = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
        pi.setLayoutCount = 1;
        pi.pSetLayouts = &g_dsl;
        pi.pushConstantRangeCount = 1;
        pi.pPushConstantRanges = &pr;
        VK_TRY(vkCreatePipelineLayout(g_dev, &pi, nullptr, &g_pl));
        for (int i = 0; i < 2; i++) {
            VkSamplerCreateInfo si = { VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
            si.magFilter = si.minFilter = i ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
            si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
            VK_TRY(vkCreateSampler(g_dev, &si, nullptr, &g_samp[i]));
        }
        VkDescriptorPoolSize ps = { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 64 };
        VkDescriptorPoolCreateInfo dp = { VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
        dp.maxSets = 32;
        dp.poolSizeCount = 1;
        dp.pPoolSizes = &ps;
        VK_TRY(vkCreateDescriptorPool(g_dev, &dp, nullptr, &g_dpool));

        VkCommandPoolCreateInfo ci = { VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
        ci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        ci.queueFamilyIndex = g_family;
        VK_TRY(vkCreateCommandPool(g_dev, &ci, nullptr, &g_cpool));
        VkCommandBufferAllocateInfo cb = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
        cb.commandPool = g_cpool;
        cb.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        cb.commandBufferCount = 1;
        VK_TRY(vkAllocateCommandBuffers(g_dev, &cb, &g_cmd));
        VkFenceCreateInfo fi = { VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
        fi.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        VK_TRY(vkCreateFence(g_dev, &fi, nullptr, &g_fence));
        VkSemaphoreCreateInfo si = { VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
        VK_TRY(vkCreateSemaphore(g_dev, &si, nullptr, &g_avail));
        return true;
    }

    // ------------------------------------------------------------ swapchain
    void DropSwapchain()
    {
        WaitIdle();
        overlay_vulkan_swapchain_gone();
        for (VkFramebuffer f : g_fbs) vkDestroyFramebuffer(g_dev, f, nullptr);
        for (VkImageView v : g_views) vkDestroyImageView(g_dev, v, nullptr);
        for (VkSemaphore s : g_done) vkDestroySemaphore(g_dev, s, nullptr);
        g_fbs.clear();
        g_views.clear();
        g_done.clear();
        g_images.clear();
        if (g_sc) vkDestroySwapchainKHR(g_dev, g_sc, nullptr);
        g_sc = VK_NULL_HANDLE;
    }

    bool MakeSwapchain(int vsync)
    {
        VkSurfaceCapabilitiesKHR caps;
        VK_TRY(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(g_phys, g_surface, &caps));
        int pw = 0, ph = 0;
        SDL_GetWindowSizeInPixels(g_window, &pw, &ph);
        VkExtent2D ext = caps.currentExtent;
        if (ext.width == 0xFFFFFFFFu) {
            ext.width = std::clamp<uint32_t>((uint32_t)pw, caps.minImageExtent.width, caps.maxImageExtent.width);
            ext.height = std::clamp<uint32_t>((uint32_t)ph, caps.minImageExtent.height, caps.maxImageExtent.height);
        }
        if (!ext.width || !ext.height)
            return false;       // minimised
        uint32_t n = 0;
        vkGetPhysicalDeviceSurfaceFormatsKHR(g_phys, g_surface, &n, nullptr);
        std::vector<VkSurfaceFormatKHR> fmts(n);
        vkGetPhysicalDeviceSurfaceFormatsKHR(g_phys, g_surface, &n, fmts.data());
        VkSurfaceFormatKHR sf = fmts.empty() ? VkSurfaceFormatKHR{} : fmts[0];
        for (auto &f : fmts)
            if (f.format == VK_FORMAT_B8G8R8A8_UNORM) { sf = f; break; }
        vkGetPhysicalDeviceSurfacePresentModesKHR(g_phys, g_surface, &n, nullptr);
        std::vector<VkPresentModeKHR> modes(n);
        vkGetPhysicalDeviceSurfacePresentModesKHR(g_phys, g_surface, &n, modes.data());
        auto has = [&](VkPresentModeKHR m) { return std::find(modes.begin(), modes.end(), m) != modes.end(); };
        VkPresentModeKHR mode = VK_PRESENT_MODE_FIFO_KHR;
        if (!vsync)
            mode = has(VK_PRESENT_MODE_IMMEDIATE_KHR) ? VK_PRESENT_MODE_IMMEDIATE_KHR
                   : has(VK_PRESENT_MODE_MAILBOX_KHR) ? VK_PRESENT_MODE_MAILBOX_KHR : VK_PRESENT_MODE_FIFO_KHR;

        // the overlay draws into the image (COLOR_ATTACHMENT) and a test shot reads it (TRANSFER_SRC)
        VkImageUsageFlags usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        if (caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT)
            usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
        if (caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT)
            usage |= VK_IMAGE_USAGE_TRANSFER_DST_BIT;

        VkSwapchainKHR old = g_sc;
        // vsync: 2 images (each extra one queues a refresh of input latency); no vsync: 3
        uint32_t want = std::max(caps.minImageCount, vsync ? 2u : 3u);
        if (caps.maxImageCount && want > caps.maxImageCount)
            want = caps.maxImageCount;
        VkSwapchainCreateInfoKHR si = { VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR };
        si.surface = g_surface;
        si.minImageCount = want;
        si.imageFormat = sf.format;
        si.imageColorSpace = sf.colorSpace;
        si.imageExtent = ext;
        si.imageArrayLayers = 1;
        si.imageUsage = usage;
        si.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
        si.preTransform = caps.currentTransform;
        si.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
        si.presentMode = mode;
        si.clipped = VK_TRUE;
        si.oldSwapchain = old;
        if (old) {      // the views and framebuffers of the old images go first, with the device idle
            WaitIdle();
            overlay_vulkan_swapchain_gone();
            for (VkFramebuffer f : g_fbs) vkDestroyFramebuffer(g_dev, f, nullptr);
            for (VkImageView v : g_views) vkDestroyImageView(g_dev, v, nullptr);
            for (VkSemaphore s : g_done) vkDestroySemaphore(g_dev, s, nullptr);
            g_fbs.clear();
            g_views.clear();
            g_done.clear();
        }
        VkResult r = vkCreateSwapchainKHR(g_dev, &si, nullptr, &g_sc);
        if (old)
            vkDestroySwapchainKHR(g_dev, old, nullptr);
        if (r != VK_SUCCESS) {
            g_sc = VK_NULL_HANDLE;
            return Fail("vkCreateSwapchainKHR", r);
        }
        g_sc_format = sf.format;
        g_sc_usage = usage;
        g_sc_extent = ext;
        g_sc_vsync = vsync;
        vkGetSwapchainImagesKHR(g_dev, g_sc, &n, nullptr);
        g_images.resize(n);
        vkGetSwapchainImagesKHR(g_dev, g_sc, &n, g_images.data());
        if (g_pass_format != sf.format && !MakePipeline(sf.format))
            return false;
        for (VkImage img : g_images) {
            VkImageViewCreateInfo vi = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
            vi.image = img;
            vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
            vi.format = sf.format;
            vi.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
            VkImageView v;
            VK_TRY(vkCreateImageView(g_dev, &vi, nullptr, &v));
            g_views.push_back(v);
            VkFramebufferCreateInfo fi = { VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO };
            fi.renderPass = g_pass;
            fi.attachmentCount = 1;
            fi.pAttachments = &v;
            fi.width = ext.width;
            fi.height = ext.height;
            fi.layers = 1;
            VkFramebuffer fb;
            VK_TRY(vkCreateFramebuffer(g_dev, &fi, nullptr, &fb));
            g_fbs.push_back(fb);
            VkSemaphoreCreateInfo sem = { VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
            VkSemaphore s;
            VK_TRY(vkCreateSemaphore(g_dev, &sem, nullptr, &s));
            g_done.push_back(s);
        }
        fprintf(stderr, "[host] swapchain %ux%u, %u images, format %d, %s\n", ext.width, ext.height, (unsigned)g_images.size(),
                (int)sf.format, vsync ? "vsync" : (mode == VK_PRESENT_MODE_IMMEDIATE_KHR ? "immediate" : "mailbox"));
        return true;
    }

    // ------------------------------------------------------------ the picture's texture
    // The texture only grows: a smaller picture uses a part of it.
    bool EnsureTexture(uint32_t w, uint32_t h)
    {
        if (g_tex && w <= g_tex_w && h <= g_tex_h)
            return true;
        WaitIdle();
        if (g_tex_view) vkDestroyImageView(g_dev, g_tex_view, nullptr);
        if (g_tex) vkDestroyImage(g_dev, g_tex, nullptr);
        if (g_tex_mem) vkFreeMemory(g_dev, g_tex_mem, nullptr);
        g_tex_view = VK_NULL_HANDLE;
        g_tex = VK_NULL_HANDLE;
        g_tex_mem = VK_NULL_HANDLE;
        g_tex_ready = false;
        g_tex_w = std::max(w, g_tex_w);
        g_tex_h = std::max(h, g_tex_h);
        VkImageCreateInfo ii = { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
        ii.imageType = VK_IMAGE_TYPE_2D;
        ii.format = VK_FORMAT_B8G8R8A8_UNORM;       // the frame is XRGB8888 little endian: bytes B G R X
        ii.extent = { g_tex_w, g_tex_h, 1 };
        ii.mipLevels = ii.arrayLayers = 1;
        ii.samples = VK_SAMPLE_COUNT_1_BIT;
        ii.tiling = VK_IMAGE_TILING_OPTIMAL;
        ii.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        VK_TRY(vkCreateImage(g_dev, &ii, nullptr, &g_tex));
        VkMemoryRequirements req;
        vkGetImageMemoryRequirements(g_dev, g_tex, &req);
        VkMemoryAllocateInfo ai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
        ai.allocationSize = req.size;
        ai.memoryTypeIndex = MemType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (ai.memoryTypeIndex == UINT32_MAX)
            ai.memoryTypeIndex = MemType(req.memoryTypeBits, 0);
        VK_TRY(vkAllocateMemory(g_dev, &ai, nullptr, &g_tex_mem));
        VK_TRY(vkBindImageMemory(g_dev, g_tex, g_tex_mem, 0));
        VkImageViewCreateInfo vi = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
        vi.image = g_tex;
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vi.format = ii.format;
        vi.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
        VK_TRY(vkCreateImageView(g_dev, &vi, nullptr, &g_tex_view));
        DropBuffer(&g_stage, &g_stage_mem);
        g_stage_size = (VkDeviceSize)g_tex_w * g_tex_h * 4;
        return MakeBuffer(g_stage_size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, &g_stage, &g_stage_mem, &g_stage_map);
    }

    // ------------------------------------------------------------ the shot of a closed overlay
    void WriteShot()
    {
        const std::string path = g_shot_path;
        g_shot_path.clear();
        FILE *f = fopen(path.c_str(), "wb");
        if (!f) {
            fprintf(stderr, "[host] cannot write %s\n", path.c_str());
            return;
        }
        const uint32_t w = g_shot_w, h = g_shot_h, row = w * 4, img = row * h, size = 54 + img;
        uint8_t hd[54] = { 'B', 'M' };
        uint32_t off = 54, hs = 40;
        int32_t iw = (int32_t)w, ih = -(int32_t)h;      // top-down
        uint16_t planes = 1, bpp = 32;
        memcpy(hd + 2, &size, 4); memcpy(hd + 10, &off, 4); memcpy(hd + 14, &hs, 4); memcpy(hd + 18, &iw, 4);
        memcpy(hd + 22, &ih, 4); memcpy(hd + 26, &planes, 2); memcpy(hd + 28, &bpp, 2); memcpy(hd + 34, &img, 4);
        fwrite(hd, 1, 54, f);
        std::vector<uint8_t> line(row);
        for (uint32_t y = 0; y < h; y++) {
            memcpy(line.data(), (const uint8_t *)g_shot_map + (size_t)y * row, row);
            if (g_shot_swap)
                for (uint32_t x = 0; x < w; x++)
                    std::swap(line[x * 4], line[x * 4 + 2]);
            fwrite(line.data(), 1, row, f);
        }
        fclose(f);
        fprintf(stderr, "[host] shot %s\n", path.c_str());
    }

    // The picture's rectangle in the window, in pixels.
    void PictureRect(const VkrParams &p, float W, float H, float *x, float *y, float *w, float *h)
    {
        *x = *y = 0;
        *w = W;
        *h = H;
        if (p.aspect == 1)
            return;
        // the PlayStation's picture is 4:3 whatever its pixel size; a widened race picture (HW_WIDE_*) 16:9 or 16:10
        const float ar = p.wide == 2 ? 16.0f / 10.0f : p.wide ? 16.0f / 9.0f : 4.0f / 3.0f;
        float ww = H * ar, hh = H;
        if (p.aspect == 2 && g_pic_h) {
            float k = std::floor(H / (float)g_pic_h);
            while (k >= 1 && (float)g_pic_h * k * ar > W)
                k -= 1;
            if (k >= 1) {
                hh = (float)g_pic_h * k;
                ww = hh * ar;
            }
        }
        if (ww > W) {
            ww = W;
            hh = W / ar;
        }
        *w = ww;
        *h = hh;
        *x = std::floor((W - ww) * 0.5f);
        *y = std::floor((H - hh) * 0.5f);
    }
}

bool vkr_init(SDL_Window *window)
{
    g_window = window;
    return LoadLibraryAndGlobals() && MakeInstance() && MakeDevice() && MakeStatic() && MakeOffscreen() && MakeSwapchain(1);
}

void vkr_frame(const uint32_t *px, int w, int h, const VkrParams &p)
{
    if (!g_dev)
        return;
    VkResult r = vkWaitForFences(g_dev, 1, &g_fence, VK_TRUE, UINT64_MAX);
    if (r != VK_SUCCESS)
        return;
    if (!g_shot_path.empty())
        WriteShot();

    int pw = 0, ph = 0;
    SDL_GetWindowSizeInPixels(g_window, &pw, &ph);
    if (pw <= 0 || ph <= 0)
        return;     // minimised
    if (!g_sc || g_sc_vsync != p.vsync || g_sc_extent.width != (uint32_t)pw || g_sc_extent.height != (uint32_t)ph)
        if (!MakeSwapchain(p.vsync))
            return;

    // The picture: the hardware renderer's newest one, else the software frame uploaded into g_tex.
    VkImageView src_view = g_tex_view;
    uint32_t src_w = g_tex_w, src_h = g_tex_h;
    bool hw_pic = false;
    bool fresh = px != nullptr;         // a picture not shown before (NFSC_TRACE_PRESENT)
    if (g_shared_device) {
        void *img = nullptr, *view = nullptr;
        int sw = 0, sh = 0;
        uint64_t seq = 0;
        if (swan_frame_seq(p.pic_seq, &img, &view, &sw, &sh, &seq)) {
            src_view = (VkImageView)view;
            src_w = g_pic_w = (uint32_t)sw;
            src_h = g_pic_h = (uint32_t)sh;
            hw_pic = true;
            static uint64_t last_seq;
            fresh = seq != last_seq;
            last_seq = seq;
        }
        px = nullptr;   // the software frame is not shown
    }
    bool uploaded = false;
    if (px && w > 0 && h > 0 && EnsureTexture((uint32_t)w, (uint32_t)h)) {
        memcpy(g_stage_map, px, (size_t)w * h * 4);
        g_pic_w = (uint32_t)w;
        g_pic_h = (uint32_t)h;
        uploaded = true;
    }

    uint32_t idx = 0;
    r = vkAcquireNextImageKHR(g_dev, g_sc, UINT64_MAX, g_avail, VK_NULL_HANDLE, &idx);
    if (r == VK_ERROR_OUT_OF_DATE_KHR) {
        MakeSwapchain(p.vsync);
        // the frame was copied into the staging buffer but not uploaded: keep it for the next refresh
        if (uploaded)
            g_tex_ready = false;
        return;
    }
    if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR)
        return;
    vkResetFences(g_dev, 1, &g_fence);
    vkResetDescriptorPool(g_dev, g_dpool, 0);

    VkCommandBuffer cmd = g_cmd;
    vkResetCommandBuffer(cmd, 0);
    VkCommandBufferBeginInfo bi = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(cmd, &bi);

    if (uploaded) {
        Barrier(cmd, g_tex, g_tex_ready ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
                VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, g_tex_ready ? VK_ACCESS_SHADER_READ_BIT : 0, VK_ACCESS_TRANSFER_WRITE_BIT,
                g_tex_ready ? VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
        VkBufferImageCopy c = {};
        c.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
        c.imageExtent = { (uint32_t)w, (uint32_t)h, 1 };
        vkCmdCopyBufferToImage(cmd, g_stage, g_tex, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
        Barrier(cmd, g_tex, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
        g_tex_ready = true;
    }

    // Post passes, then the last pass into the window.
    float x = 0, y = 0, vw = 0, vh = 0;
    if (!hw_pic) {
        src_w = g_tex_w;
        src_h = g_tex_h;
    }
    const bool draw = (hw_pic || g_tex_ready) && g_pic_w;
    VkImageView bloom = VK_NULL_HANDLE, final_view = VK_NULL_HANDLE;
    PC fin = {};
    if (draw) {
        PictureRect(p, (float)g_sc_extent.width, (float)g_sc_extent.height, &x, &y, &vw, &vh);
        const uint32_t rw = (uint32_t)vw, rh = (uint32_t)vh;
        static const float kSharp[4] = { 0.0f, 0.35f, 0.65f, 1.0f };
        PC pc = {};
        pc.a[0] = (float)g_pic_w; pc.a[1] = (float)g_pic_h; pc.a[2] = (float)src_w; pc.a[3] = (float)src_h;
        if (EnsureTarget(g_scaled, rw, rh, kRGBA8)) {
            pc.b[0] = (float)p.filter; pc.b[1] = (float)rw; pc.b[2] = (float)rh;
            pc.c[0] = kSharp[std::min(p.sharpen, 3)];   // on the source pixels (post_scale.frag says why)
            OffscreenPass(cmd, g_scaled, kRGBA8, g_p_scale, src_view, pc);
        }
        if (p.bloom > 0 || p.flare > 0) {
            // Dual-filter chain on the game's picture: halve until about 16 lines tall (at most 6 steps).
            uint32_t bw = g_pic_w, bh = g_pic_h;
            int n = 0;
            bool ok = true;
            while (n < 6 && (n == 0 || bh > 16)) {
                bw = (bw + 1) / 2;
                bh = (bh + 1) / 2;
                ok = ok && EnsureTarget(g_bdown[n], bw, bh, kRGBA16F);
                n++;
            }
            for (int i = 0; ok && i + 1 < n; i++)
                ok = EnsureTarget(g_bup[i], g_bdown[i].w, g_bdown[i].h, kRGBA16F);
            if (ok) {
                PC d = pc;
                d.b[0] = 1.0f; d.b[1] = 0.55f; d.b[2] = 0.25f;     // bright part: threshold, knee
                OffscreenPass(cmd, g_bdown[0], kRGBA16F, g_p_down, src_view, d);
                for (int i = 1; i < n; i++) {
                    PC e = {};
                    e.a[0] = e.a[2] = (float)g_bdown[i - 1].w; e.a[1] = e.a[3] = (float)g_bdown[i - 1].h;
                    OffscreenPass(cmd, g_bdown[i], kRGBA16F, g_p_down, g_bdown[i - 1].view, e);
                }
                Target *src = &g_bdown[n - 1];
                for (int i = n - 2; i >= 0; i--) {
                    PC u = {};
                    u.a[0] = u.a[2] = (float)src->w; u.a[1] = u.a[3] = (float)src->h;
                    OffscreenPass(cmd, g_bup[i], kRGBA16F, g_p_up, src->view, u, g_bdown[i].view);
                    src = &g_bup[i];
                }
                bloom = src->view;
                fin.d[0] = fin.d[2] = (float)src->w; fin.d[1] = fin.d[3] = (float)src->h;
                static const float kBloom[4] = { 0.0f, 0.5f, 0.9f, 1.4f };
                fin.b[1] = kBloom[std::clamp(p.bloom, 0, 3)] / (float)n;  // the up chain sums n levels
                static const float kFlare[4] = { 0.0f, 0.35f, 0.7f, 1.1f };
                fin.g[3] = kFlare[std::clamp(p.flare, 0, 3)] / (float)n;
            }
        }
        if (p.fxaa && g_scaled.view && EnsureTarget(g_aa, g_scaled.w, g_scaled.h, kRGBA8)) {
            PC f = {};
            f.a[0] = f.a[2] = (float)g_scaled.w; f.a[1] = f.a[3] = (float)g_scaled.h;
            f.b[0] = 1.0f;
            OffscreenPass(cmd, g_aa, kRGBA8, g_p_fxaa, g_scaled.view, f);
            final_view = g_aa.view;
        }
        fin.a[0] = fin.a[2] = (float)g_scaled.w; fin.a[1] = fin.a[3] = (float)g_scaled.h;
        fin.b[2] = p.color == 1 ? 0.35f : 0.0f;    // vibrance
        fin.b[3] = p.color == 1 ? 0.08f : 0.0f;    // contrast
        fin.c[0] = (float)p.crt;
        fin.c[1] = (float)g_pic_h;
        static const float kVig[4] = { 0.0f, 0.18f, 0.32f, 0.5f };
        fin.c[2] = std::max(p.crt ? 0.28f : 0.0f, kVig[std::clamp(p.vignette, 0, 3)]);
        static const float kChroma[4] = { 0.0f, 1.5f, 3.0f, 5.0f };      // red/blue split at the edge, pixels per 1080 lines
        fin.g[0] = kChroma[std::clamp(p.chroma, 0, 3)] * (float)g_scaled.h / 1080.0f;
        static const float kGrain[4] = { 0.0f, 0.035f, 0.065f, 0.1f };
        fin.g[1] = kGrain[std::clamp(p.grain, 0, 3)];
        static const float kDeband[4] = { 0.0f, 0.02f, 0.035f, 0.05f };   // the largest step taken as banding
        fin.g[2] = kDeband[std::clamp(p.deband, 0, 3)];
        static uint32_t grain_seed;
        fin.c[3] = (float)(grain_seed++ & 1023);                          // the grain moves every refresh
        auto step = [](int v) { return (float)std::clamp(v, -3, 3); };
        fin.e[0] = step(p.brightness) * 0.08f;
        fin.e[1] = step(p.contrast) * 0.08f;
        fin.e[2] = step(p.saturation) * 0.15f;
        fin.e[3] = 1.0f + step(p.gamma) * 0.08f;
        fin.f[0] = fin.f[1] = fin.f[2] = 1.0f;
        if (p.color == 2) { fin.f[0] = 1.06f; fin.f[1] = 1.01f; fin.f[2] = 0.92f; }       // warm
        else if (p.color == 3) { fin.f[0] = 0.93f; fin.f[1] = 1.0f; fin.f[2] = 1.07f; }   // cool
        else if (p.color == 4) { fin.f[0] = 1.03f; fin.f[1] = 1.0f; fin.f[2] = 0.97f; fin.f[3] = 0.6f; fin.e[2] += 0.1f; }
    }
    VkClearValue clear = {};
    VkRenderPassBeginInfo rb = { VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO };
    rb.renderPass = g_pass;
    rb.framebuffer = g_fbs[idx];
    rb.renderArea.extent = g_sc_extent;
    rb.clearValueCount = 1;
    rb.pClearValues = &clear;
    vkCmdBeginRenderPass(cmd, &rb, VK_SUBPASS_CONTENTS_INLINE);
    if (draw && g_scaled.view)
        Draw(cmd, g_pipe, final_view ? final_view : g_scaled.view, bloom, fin, x, y, vw, vh);
    if (draw && p.text)
        DrawText(cmd, p.text, x, y, vh);
    vkCmdEndRenderPass(cmd);        // the image is now TRANSFER_DST_OPTIMAL

    OverlayVulkan ov = { vkGetInstanceProcAddr, g_inst, g_phys, g_dev, g_family, g_queue };
    if (g_shared_device)
        swan_queue_lock();   // the overlay may submit (font upload) on the shared queue
    overlay_present_vulkan(&ov, cmd, g_images[idx], g_sc_format, g_sc_extent.width, g_sc_extent.height, g_sc_usage);
    if (g_shared_device)
        swan_queue_unlock();

    VkImageLayout last = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    VkAccessFlags last_access = VK_ACCESS_TRANSFER_WRITE_BIT;
    VkPipelineStageFlags last_stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
    if (!overlay_is_open()) {       // the overlay did not take this frame's shot: take it here
        std::string shot = OverlayShotPath();
        if (shot.empty() && p.shot)
            shot = p.shot;
        const bool bgra = g_sc_format == VK_FORMAT_B8G8R8A8_UNORM || g_sc_format == VK_FORMAT_B8G8R8A8_SRGB;
        const bool rgba = g_sc_format == VK_FORMAT_R8G8B8A8_UNORM || g_sc_format == VK_FORMAT_R8G8B8A8_SRGB;
        if (!shot.empty() && (g_sc_usage & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) && (bgra || rgba)) {
            VkDeviceSize bytes = (VkDeviceSize)g_sc_extent.width * g_sc_extent.height * 4;
            if (!g_shot || g_shot_size < bytes) {
                DropBuffer(&g_shot, &g_shot_mem);
                if (MakeBuffer(bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, &g_shot, &g_shot_mem, &g_shot_map))
                    g_shot_size = bytes;
            }
            if (g_shot && g_shot_size >= bytes) {
                Barrier(cmd, g_images[idx], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                        VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                        VK_PIPELINE_STAGE_TRANSFER_BIT);
                VkBufferImageCopy c = {};
                c.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
                c.imageExtent = { g_sc_extent.width, g_sc_extent.height, 1 };
                vkCmdCopyImageToBuffer(cmd, g_images[idx], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, g_shot, 1, &c);
                g_shot_path = shot;
                g_shot_w = g_sc_extent.width;
                g_shot_h = g_sc_extent.height;
                g_shot_swap = rgba;
                last = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
                last_access = VK_ACCESS_TRANSFER_READ_BIT;
            }
        } else if (!shot.empty())
            fprintf(stderr, "[host] no shot: the window's images cannot be read\n");
    }
    Barrier(cmd, g_images[idx], last, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, last_access, 0, last_stage,
            VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT);
    vkEndCommandBuffer(cmd);

    VkPipelineStageFlags wait = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSubmitInfo si = { VK_STRUCTURE_TYPE_SUBMIT_INFO };
    si.waitSemaphoreCount = 1;
    si.pWaitSemaphores = &g_avail;
    si.pWaitDstStageMask = &wait;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cmd;
    si.signalSemaphoreCount = 1;
    si.pSignalSemaphores = &g_done[idx];
    if (g_shared_device)
        swan_queue_lock();
    vkQueueSubmit(g_queue, 1, &si, g_fence);
    VkPresentInfoKHR pi = { VK_STRUCTURE_TYPE_PRESENT_INFO_KHR };
    pi.waitSemaphoreCount = 1;
    pi.pWaitSemaphores = &g_done[idx];
    pi.swapchainCount = 1;
    pi.pSwapchains = &g_sc;
    pi.pImageIndices = &idx;
    VkPresentTimeGOOGLE when = { ++g_present_id, g_timing ? (uint64_t)p.present_at : 0 };
    VkPresentTimesInfoGOOGLE times = { VK_STRUCTURE_TYPE_PRESENT_TIMES_INFO_GOOGLE, nullptr, 1, &when };
    if (g_timing && (p.present_at || g_past_timing))
        pi.pNext = &times;
    if (g_trace_present)
        fprintf(stderr, "vkpresent id %u new %d\n", g_present_id, fresh ? 1 : 0);
    if (g_trace_pictures && p.trace_ho)
        fprintf(stderr, "present %llu t %.3f id %u at %.3f\n", p.trace_ho, host_now_ns() / 1e6, g_present_id,
                p.present_at / 1e6);
    r = vkQueuePresentKHR(g_queue, &pi);
    if (g_past_timing) {
        uint32_t n = 0;
        g_past_timing(g_dev, g_sc, &n, nullptr);
        std::vector<VkPastPresentationTimingGOOGLE> past(n);
        if (n && g_past_timing(g_dev, g_sc, &n, past.data()) >= 0)
            for (uint32_t k = 0; k < n; k++) {
                if (g_trace_present || g_trace_pictures)
                    fprintf(stderr, "shown id %u at %.3f asked %.3f earliest %.3f margin %.3f\n", past[k].presentID,
                            past[k].actualPresentTime / 1e6, past[k].desiredPresentTime / 1e6,
                            past[k].earliestPresentTime / 1e6, past[k].presentMargin / 1e6);
                if (past[k].desiredPresentTime) {
                    const int64_t off = (int64_t)past[k].actualPresentTime - (int64_t)past[k].desiredPresentTime;
                    g_fb_base = std::min(g_fb_base, off);
                    g_fb_shown++;
                    if (off > g_fb_base + 4000000)
                        g_fb_late++;
                }
            }
    }
    if (g_shared_device)
        swan_queue_unlock();
    if (r == VK_ERROR_OUT_OF_DATE_KHR)
        g_sc_extent = { 0, 0 };     // made again at the next refresh
}

void vkr_present_feedback(unsigned *shown, unsigned *late)
{
    *shown = g_fb_shown;
    *late = g_fb_late;
    g_fb_shown = g_fb_late = 0;
}

void vkr_shutdown(bool renderer_stopped)
{
    if (!g_dev)
        return;
    WaitIdle();
    if (!g_shot_path.empty())
        WriteShot();
    DropSwapchain();
    DropBuffer(&g_stage, &g_stage_mem);
    DropBuffer(&g_shot, &g_shot_mem);
    if (g_tex_view) vkDestroyImageView(g_dev, g_tex_view, nullptr);
    if (g_tex) vkDestroyImage(g_dev, g_tex, nullptr);
    if (g_tex_mem) vkFreeMemory(g_dev, g_tex_mem, nullptr);
    DropPipeline();
    DropTarget(g_scaled);
    DropTarget(g_aa);
    for (Target &t : g_bdown) DropTarget(t);
    for (Target &t : g_bup) DropTarget(t);
    for (VkPipeline pp : { g_p_scale, g_p_down, g_p_up, g_p_fxaa }) if (pp) vkDestroyPipeline(g_dev, pp, nullptr);
    for (VkRenderPass rp : g_off_pass) if (rp) vkDestroyRenderPass(g_dev, rp, nullptr);
    for (VkSampler s : g_samp) if (s) vkDestroySampler(g_dev, s, nullptr);
    if (g_dpool) vkDestroyDescriptorPool(g_dev, g_dpool, nullptr);
    if (g_dsl) vkDestroyDescriptorSetLayout(g_dev, g_dsl, nullptr);
    if (g_pl) vkDestroyPipelineLayout(g_dev, g_pl, nullptr);
    if (g_avail) vkDestroySemaphore(g_dev, g_avail, nullptr);
    if (g_fence) vkDestroyFence(g_dev, g_fence, nullptr);
    if (g_cpool) vkDestroyCommandPool(g_dev, g_cpool, nullptr);
    if (g_shared_device && renderer_stopped)
        swan_shutdown();   // its objects go before the device
    if (!g_shared_device || renderer_stopped)   // a game thread still running may still draw: then it stays (_exit next)
        vkDestroyDevice(g_dev, nullptr);
    g_dev = VK_NULL_HANDLE;
    if (g_surface) vkDestroySurfaceKHR(g_inst, g_surface, nullptr);
    if (g_inst) vkDestroyInstance(g_inst, nullptr);
    SDL_Vulkan_UnloadLibrary();
}
