// SPDX-License-Identifier: GPL-3.0-or-later
// swan_render.cpp -- SwanStation's Vulkan GPU as the port's hardware renderer (swan_render.h).
//
// The GPU object never runs the console's timing: its CRTC and command-tick events are inert (shim/timing_event.h),
// commands execute as soon as their words arrive, and VRAM-to-CPU reads are drained at once (Beetle PSX answers the
// CPU). At each field end the display is drawn into SwanStation's display texture, copied into one of three handoff
// images and submitted; the presenter (main thread) samples the newest one. Both threads use one VkQueue, so every
// submit and present holds swan_queue_lock. Pipeline barriers order the copy against the presenter's reads: they
// cover all earlier submissions to the same queue.
#include "swan_render.h"

#include "common/file_system.h"
#include "common/log.h"
#include "common/vulkan/context.h"
#include "common/vulkan/shader_cache.h"
#include "common/vulkan/texture.h"
#include "common/vulkan/util.h"
#include "core/gpu_hw_vulkan.h"
#include "core/host_display.h"
#include "core/pgxp.h"
#include "dma.h"
#include "host_interface.h"
#include "interrupt_controller.h"
#include "settings.h"
#include "system.h"
#include "texture_replacements.h"
#include "timers.h"
#include "vulkan_loader.h"

#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <memory>
#include <chrono>
#include <thread>
#include <mutex>
#include <vector>

// ---------------------------------------------------------------- what SwanStation's GPU files expect to exist
Settings g_settings;
Timers g_timers;
InterruptController g_interrupt_controller;
DMA g_dma;
TextureReplacements g_texture_replacements;
HostInterface g_host_interface_storage;
HostInterface* g_host_interface = &g_host_interface_storage;
namespace System {
TickCount g_ticks_per_second = 33868800;
std::optional<std::vector<uint8_t>> ReadBinaryFile(const char*) { return std::nullopt; }
bool WriteBinaryFile(const char*, const void*, size_t) { return false; }
} // namespace System
namespace FileSystem {   // no pipeline cache on disk
std::optional<std::vector<uint8_t>> ReadBinaryFile(const char*) { return std::nullopt; }
bool WriteBinaryFile(const char*, const void*, size_t) { return false; }
} // namespace FileSystem

void HostInterface::AddOSDMessage(std::string message, float) { std::fprintf(stderr, "[swan] %s\n", message.c_str()); }
void HostInterface::AddFormattedOSDMessage(float, const char* format, ...)
{
  va_list ap;
  va_start(ap, format);
  std::fprintf(stderr, "[swan] ");
  std::vfprintf(stderr, format, ap);
  std::fprintf(stderr, "\n");
  va_end(ap);
}
uint32_t HostInterface::GetResolutionScale() const { return g_settings.gpu_resolution_scale; }
void HostInterface::ReportError(const char* message) { std::fprintf(stderr, "[swan] error: %s\n", message); }

// ---------------------------------------------------------------- widescreen 2D marks
static int (*s_hud_marked)(uint32_t addr);
extern "C" void swan_set_hud_marks(int (*marked)(uint32_t addr)) { s_hud_marked = marked; }
static int (*s_hud_keep)(const int16_t** ranges);
extern "C" void swan_set_hud_keep(int (*keep)(const int16_t** ranges)) { s_hud_keep = keep; }
int SwanHudKeep(const int16_t** ranges) { return s_hud_keep ? s_hud_keep(ranges) : 0; }   // GPU_HW::LoadVertices

// ---------------------------------------------------------------- precise vertices
// Keyed by the vertex word itself (y << 16 | x, as the game writes it into the primitive): the game's projectors write
// screen positions into their own records and copy them into primitives elsewhere, so the word is what both ends see.
// Two different points with the same word in the same fields make the entry ambiguous (then: integer position).
namespace {
struct PreciseVertex
{
  uint32_t word;
  uint32_t field;   // s_fields when recorded
  float x, y, w;    // exact screen position (before the drawing offset) and depth; w < 0: ambiguous
};
constexpr uint32_t kPgxpSize = 1u << 16;
std::vector<PreciseVertex> s_pgxp;
uint64_t s_fields;
uint32_t s_pgxp_hits, s_pgxp_misses, s_pgxp_ambiguous;
std::atomic<bool> s_pgxp_on;   // the Precise Vertices setting (any thread reads it)

inline uint32_t PgxpSlot(uint32_t word) { return (word * 0x9E3779B1u) >> 16; }
} // namespace

namespace PGXP {
bool GetPreciseVertex(uint32_t, uint32_t value, int x, int y, int xOffs, int yOffs, float* out_x, float* out_y,
                      float* out_w)
{
  *out_x = static_cast<float>(x);
  *out_y = static_cast<float>(y);
  *out_w = 1.0f;
  if (s_pgxp.empty())
    return false;
  const uint32_t now = static_cast<uint32_t>(s_fields);
  for (uint32_t i = 0, slot = PgxpSlot(value); i < 4; i++, slot = (slot + 1) & (kPgxpSize - 1))
  {
    const PreciseVertex& v = s_pgxp[slot];
    if (v.word != value || now - v.field > 3)
      continue;
    if (v.w < 0.0f)
    {
      s_pgxp_ambiguous++;
      return false;
    }
    s_pgxp_hits++;
    *out_x = v.x + static_cast<float>(xOffs);
    *out_y = v.y + static_cast<float>(yOffs);
    *out_w = v.w;
    return true;
  }
  s_pgxp_misses++;
  return false;
}
} // namespace PGXP

extern "C" void swan_pgxp_record(uint32_t word, float x, float y, float w)
{
  if (!s_pgxp_on.load(std::memory_order_relaxed) || s_pgxp.empty() || !(w > 0.0f))
    return;
  const uint32_t now = static_cast<uint32_t>(s_fields);
  uint32_t slot = PgxpSlot(word), free_slot = ~0u;
  for (uint32_t i = 0; i < 4; i++, slot = (slot + 1) & (kPgxpSize - 1))
  {
    PreciseVertex& v = s_pgxp[slot];
    if (v.word == word && now - v.field <= 3)
    {
      // The same word again. From an earlier field: the next picture's projection of a point (the newer one wins).
      // In the same field: the same point (redrawn, or shared by two records) or another one on the same pixel.
      if (v.field != now)
        v = PreciseVertex{word, now, x, y, w};
      else if (v.w > 0.0f &&
               (std::fabs(v.x - x) > 0.05f || std::fabs(v.y - y) > 0.05f || std::fabs(v.w - w) > v.w * 0.01f))
        v.w = -1.0f;
      return;
    }
    if (free_slot == ~0u && (now - v.field > 3 || v.word == 0))
      free_slot = slot;
  }
  if (free_slot == ~0u)
    free_slot = PgxpSlot(word);   // full: replace the first
  s_pgxp[free_slot] = PreciseVertex{word, now, x, y, w};
}

// ---------------------------------------------------------------- the host display: remembers the picture
namespace {
class PortDisplay final : public HostDisplay
{
public:
  RenderAPI GetRenderAPI() const override { return RenderAPI::Vulkan; }
  void* GetRenderDevice() const override { return nullptr; }
  void* GetRenderContext() const override { return nullptr; }
  bool CreateRenderDevice(const WindowInfo&, std::string_view, bool, bool) override { return true; }
  bool InitializeRenderDevice(std::string_view, bool, bool) override { return true; }
  void DestroyRenderDevice() override {}
  bool ChangeRenderWindow(const WindowInfo&) override { return true; }
  bool CreateResources() override { return true; }
  void DestroyResources() override {}
  void ResizeRenderWindow(int32_t, int32_t) override {}
  std::unique_ptr<HostDisplayTexture> CreateTexture(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t,
                                                    HostDisplayPixelFormat, const void*, uint32_t, bool) override
  {
    return {};
  }
  bool Render() override { return true; }
  bool SupportsDisplayPixelFormat(HostDisplayPixelFormat) const override { return false; }
  bool BeginSetDisplayPixels(HostDisplayPixelFormat, uint32_t, uint32_t, void**, uint32_t*) override { return false; }
  void EndSetDisplayPixels() override {}

  Vulkan::Texture* Texture() const { return static_cast<Vulkan::Texture*>(m_display_texture_handle); }
  int ViewX() const { return m_display_texture_view_x; }
  int ViewY() const { return m_display_texture_view_y; }
  int ViewW() const { return m_display_texture_view_width; }
  int ViewH() const { return m_display_texture_view_height; }
};

const uint16_t* (*s_vram_source)(void);   // swan_set_vram_source

// GPU_HW_Vulkan with the port's needs: the display on demand, no VRAM-to-CPU stalls.
class PortGPU final : public GPU_HW_Vulkan
{
public:
  // The draws still batched go out first (as the console's GPU has drawn them by the vblank): without this, the last
  // draws before a still picture (NFS II's car showcase text) never reached VRAM, and on changing pages they came a
  // field late (text blinked).
  void Field()
  {
    FlushRender();
    UpdateDisplay();
  }
  void Write(int port, uint32_t value, uint32_t addr)
  {
    if (port)
    {
      WriteRegister(4, value);
      return;
    }
    if (addr != 0xFFFFFFFFu)
    {
      // a DMA word: the FIFO entry carries its RAM address, which the precise-vertex lookup needs; bits 29-31 carry the
      // word's widescreen 2D mark (psx_hw.h hw_hud_mark_packet: mode, edge fill), read by GPU_HW::LoadVertices
      if (s_hud_marked)
      {
        const uint32_t m = static_cast<uint32_t>(s_hud_marked(addr));
        addr |= (m & 3u) << 30 | ((m >> 2) & 1u) << 29;
      }
      DMAWrite(addr, value);
      EndDMAWrite();
    }
    else
      WriteRegister(0, value);
    m_pending_command_ticks = 0;
    // A VRAM-to-CPU copy waits for the CPU to read GPUREAD; Beetle answers the CPU, so read it out here.
    while (m_blitter_state == BlitterState::ReadingVRAM)
      ReadRegister(0);
  }

protected:
  // The CPU-side copy of VRAM (m_vram_ptr) from Beetle's VRAM, which is exact: SwanStation reads it back from its
  // upscaled VRAM only here, and uploads it again when the internal resolution changes. Readbacks the CPU makes are
  // answered by Beetle.
  void ReadVRAM(uint32_t x, uint32_t y, uint32_t width, uint32_t height) override
  {
    const uint16_t* src = s_vram_source ? s_vram_source() : nullptr;
    if (!src)
      return;
    for (uint32_t row = 0; row < height; row++)
    {
      const uint32_t yy = (y + row) % VRAM_HEIGHT;
      for (uint32_t col = 0; col < width; col++)
      {
        const uint32_t xx = (x + col) % VRAM_WIDTH;
        m_vram_ptr[yy * VRAM_WIDTH + xx] = src[yy * VRAM_WIDTH + xx];
      }
    }
  }
};

struct Handoff
{
  std::unique_ptr<Vulkan::Texture> tex;
  int w = 0, h = 0;
  uint64_t seq = 0;   // the picture's number (s_pub_seq when it was published)
};

std::mutex s_queue_mutex;
bool s_enabled_checked, s_enabled;
std::unique_ptr<PortDisplay> s_display;
std::unique_ptr<PortGPU> s_gpu;
// Four: the newest, the one before it (a mid-field picture still queued for the presenter while the field's own is
// published), the presenter's, and one to write.
constexpr int kHandoffs = 4;
Handoff s_handoff[kHandoffs];
std::deque<std::pair<uint64_t, std::unique_ptr<Vulkan::Texture>>> s_retired;   // freed some fields later

// newest published picture (main thread reads)
std::mutex s_pub_mutex;
int s_pub_index = -1, s_pub_prev = -1;   // the newest published picture, the one before
uint64_t s_pub_seq;
int s_pub_reading = -1;   // the index the presenter is using (game thread does not write it)

std::mutex s_cfg_mutex;   // swan_configure
SwanConfig s_cfg_pending;
bool s_cfg_dirty;

bool s_behind;   // swan_busy: the last field end waited for the GPU
double s_behind_ms = std::getenv("NFSC_SWAN_BEHIND_MS") ? std::atof(std::getenv("NFSC_SWAN_BEHIND_MS")) : 10.0;

void ApplyConfig(const SwanConfig* c)
{
  g_settings.gpu_resolution_scale = static_cast<uint32_t>(std::max(1, std::min(16, c->scale)));
  g_settings.gpu_multisamples = static_cast<uint32_t>(c->msaa == 2 || c->msaa == 4 ? c->msaa : 1);
  g_settings.gpu_true_color = c->true_color != 0;
  g_settings.gpu_scaled_dithering = c->scaled_dither != 0;
  static const GPUTextureFilter filters[] = {GPUTextureFilter::Nearest, GPUTextureFilter::Bilinear,
                                             GPUTextureFilter::JINC2, GPUTextureFilter::xBR};
  g_settings.gpu_texture_filter = filters[std::max(0, std::min(3, c->filter))];
  g_settings.gpu_pgxp_enable = c->pgxp != 0;
  g_settings.gpu_pgxp_texture_correction = c->pgxp_texture != 0;
  g_settings.gpu_pgxp_depth_buffer = false;
  if (c->pgxp && s_pgxp.empty())
    s_pgxp.assign(kPgxpSize, PreciseVertex{0, 0xFFFF0000u, 0, 0, 0});
  s_pgxp_on = c->pgxp != 0;
}
} // namespace

// ---------------------------------------------------------------- C API
extern "C" int swan_enabled(void)
{
  if (!s_enabled_checked)
  {
    const char* r = std::getenv("NFSC_RENDERER");
    s_enabled = r && !std::strcmp(r, "hardware");
    s_enabled_checked = true;
  }
  return s_enabled;
}

extern "C" void swan_queue_lock(void) { s_queue_mutex.lock(); }
extern "C" void swan_queue_unlock(void) { s_queue_mutex.unlock(); }

extern "C" int swan_create_device(void* instance, void* phys, void* surface, void* gipa, void** dev, void** queue,
                                  uint32_t* family)
{
  Log::SetFilterLevel(LogLevel::Warning);
  Log::RegisterCallback(
    [](void*, const char* channel, const char*, LogLevel, const char* message) {
      std::fprintf(stderr, "[swan] %s: %s\n", channel, message);
    },
    nullptr);
  vkGetInstanceProcAddr = reinterpret_cast<PFN_vkGetInstanceProcAddr>(gipa);
  if (!Vulkan::LoadVulkanLibrary() || !Vulkan::LoadVulkanInstanceFunctions(static_cast<VkInstance>(instance)))
  {
    s_enabled = false;
    return 0;
  }
  // MoltenVK lists VK_KHR_portability_subset, which must then be enabled; KosmicKrisp does not list it.
  std::vector<const char*> ext;
  uint32_t n = 0;
  vkEnumerateDeviceExtensionProperties(static_cast<VkPhysicalDevice>(phys), nullptr, &n, nullptr);
  std::vector<VkExtensionProperties> avail(n);
  vkEnumerateDeviceExtensionProperties(static_cast<VkPhysicalDevice>(phys), nullptr, &n, avail.data());
  for (const VkExtensionProperties& e : avail)
  {
    if (!std::strcmp(e.extensionName, "VK_KHR_portability_subset"))
      ext.push_back("VK_KHR_portability_subset");
    if (!std::strcmp(e.extensionName, "VK_GOOGLE_display_timing"))
      ext.push_back("VK_GOOGLE_display_timing");   // the presenter places each picture on its refresh
  }
  if (!Vulkan::Context::CreateFromExistingInstance(static_cast<VkInstance>(instance),
                                                   static_cast<VkPhysicalDevice>(phys),
                                                   static_cast<VkSurfaceKHR>(surface), false, false, false,
                                                   ext.empty() ? nullptr : ext.data(), static_cast<uint32_t>(ext.size())))
  {
    s_enabled = false;
    return 0;
  }
  Vulkan::ShaderCache::Create(std::string_view(), false);
  *dev = g_vulkan_context->GetDevice();
  *queue = g_vulkan_context->GetGraphicsQueue();
  *family = g_vulkan_context->GetGraphicsQueueFamilyIndex();
  return 1;
}

extern "C" int swan_start(const SwanConfig* cfg)
{
  if (!g_vulkan_context)
    return 0;
  ApplyConfig(cfg);
  s_display = std::make_unique<PortDisplay>();
  s_gpu = std::make_unique<PortGPU>();
  if (!s_gpu->Initialize(s_display.get()))
  {
    std::fprintf(stderr, "[swan] the hardware renderer did not start\n");
    s_gpu.reset();
    return 0;
  }
  s_gpu->Reset(true);
  std::fprintf(stderr, "[swan] hardware renderer: %ux, MSAA %u, %s, filter %d, PGXP %s\n",
               g_settings.gpu_resolution_scale, g_settings.gpu_multisamples,
               g_settings.gpu_true_color ? "true colour" : "dithered", cfg->filter, cfg->pgxp ? "on" : "off");
  return 1;
}

// Any thread: applied by the game thread at the next field end (the GPU object is the game thread's).
extern "C" void swan_configure(const SwanConfig* cfg)
{
  std::lock_guard<std::mutex> l(s_cfg_mutex);
  s_cfg_pending = *cfg;
  s_cfg_dirty = true;
}

extern "C" void swan_set_vram_source(const uint16_t* (*get)(void)) { s_vram_source = get; }

extern "C" int swan_pgxp_wanted(void) { return s_pgxp_on.load(std::memory_order_relaxed); }

extern "C" void swan_write(int port, uint32_t value, uint32_t addr)
{
  if (s_gpu)
    s_gpu->Write(port, value, addr);
}

extern "C" void swan_shutdown(void)
{
  if (!g_vulkan_context)
    return;
  g_vulkan_context->WaitForGPUIdle();
  s_gpu.reset();
  {
    std::lock_guard<std::mutex> l(s_pub_mutex);
    s_pub_index = s_pub_prev = s_pub_reading = -1;
  }
  for (Handoff& h : s_handoff)
    h.tex.reset();
  s_retired.clear();
  s_display.reset();
  g_vulkan_shader_cache.reset();   // its pipeline cache needs the context
  g_vulkan_context.reset();   // does not own the device (CreateFromExistingInstance, no ownership)
}

extern "C" int swan_busy(void)
{
  return s_behind;
}

extern "C" void swan_field_end(void)
{
  if (!s_gpu)
    return;
  s_fields++;
  s_gpu->Field();
  s_gpu->ResetGraphicsAPIState();   // ends the render pass

  Vulkan::Texture* src = s_display->Texture();
  const int w = s_display->ViewW(), h = s_display->ViewH();
  static int logged_w, logged_h;
  if (w != logged_w || h != logged_h)
  {
    std::fprintf(stderr, "[swan] picture %dx%d at field %llu\n", w, h, (unsigned long long)s_fields);
    logged_w = w;
    logged_h = h;
  }
  int target = -1;
  if (src && w > 0 && h > 0)
  {
    {
      std::lock_guard<std::mutex> l(s_pub_mutex);
      for (int i = 0; i < kHandoffs; i++)
        if (i != s_pub_index && i != s_pub_prev && i != s_pub_reading)
        {
          target = i;
          break;
        }
    }
    Handoff& ho = s_handoff[target];
    VkCommandBuffer cmd = g_vulkan_context->GetCurrentCommandBuffer();
    if (!ho.tex || ho.w != w || ho.h != h)
    {
      if (ho.tex)
        s_retired.emplace_back(s_fields, std::move(ho.tex));
      ho.tex = std::make_unique<Vulkan::Texture>();
      if (!ho.tex->Create(static_cast<uint32_t>(w), static_cast<uint32_t>(h), 1, 1, VK_FORMAT_R8G8B8A8_UNORM,
                          VK_SAMPLE_COUNT_1_BIT, VK_IMAGE_VIEW_TYPE_2D, VK_IMAGE_TILING_OPTIMAL,
                          VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT))
      {
        ho.tex.reset();
        target = -1;
      }
      ho.w = w;
      ho.h = h;
    }
    if (target >= 0)
    {
      // the presenter's earlier reads of this image (any earlier submission) finish before the copy writes it
      ho.tex->TransitionToLayout(cmd, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
      const VkImageLayout old_layout = src->GetLayout();
      src->TransitionToLayout(cmd, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
      VkImageCopy region = {};
      region.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
      region.srcOffset = {s_display->ViewX(), s_display->ViewY(), 0};
      region.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
      region.extent = {static_cast<uint32_t>(w), static_cast<uint32_t>(h), 1};
      vkCmdCopyImage(cmd, src->GetImage(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, ho.tex->GetImage(),
                     VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
      src->TransitionToLayout(cmd, old_layout);
      ho.tex->TransitionToLayout(cmd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    }
  }
  // The submit below waits until the command buffer of two fields ago is done (SwanStation's context: 3 buffers here).
  // Waiting more than 10 ms (NFSC_SWAN_BEHIND_MS) means the GPU is behind the display and the emulation loses time
  // (swan_busy). At 2x a wait of 2-8 ms is normal pipelining (measured: 3% of fields above 8 ms); asking the fence
  // instead read "busy" for one picture in seven there. NFSC_TRACE_SWAN_WAIT=1 prints every wait.
  const auto t0 = std::chrono::steady_clock::now();
  g_vulkan_context->ExecuteCommandBuffer(false);
  const double waited = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  s_behind = waited > s_behind_ms;
  static const bool trace_wait = std::getenv("NFSC_TRACE_SWAN_WAIT") != nullptr;
  if (trace_wait)
  {
    // tests: host wait for the GPU, and how often the VRAM read copy was refreshed (each ends the render pass)
    extern unsigned g_swan_read_updates, g_swan_read_pixels;
    std::fprintf(stderr, "[swan] wait %.2f ms read-updates %u pixels %u\n", waited, g_swan_read_updates, g_swan_read_pixels);
    g_swan_read_updates = g_swan_read_pixels = 0;
  }   // context.cpp takes swan_queue_lock around the submit
  // New settings: SwanStation applies them with no render pass open (between Reset and Restore). The pending copy is
  // taken under s_cfg_mutex and applied after it is released: UpdateSettings submits and waits under swan_queue_lock,
  // and the overlay changes rows (swan_configure) inside overlay_present_vulkan, which holds swan_queue_lock. Applying
  // under s_cfg_mutex made the two locks cross: a row change while the last one was being applied (8x takes 100+ ms)
  // hung both threads (play-test round 2). NFSC_TEST_CFG_SLOW_MS=<ms> sleeps before applying (tests: widens the window).
  SwanConfig cfg;
  bool dirty;
  {
    std::lock_guard<std::mutex> l(s_cfg_mutex);
    dirty = s_cfg_dirty;
    cfg = s_cfg_pending;
    s_cfg_dirty = false;
  }
  if (dirty)
  {
    static const char* slow = std::getenv("NFSC_TEST_CFG_SLOW_MS");
    if (slow)
      std::this_thread::sleep_for(std::chrono::milliseconds(std::atoi(slow)));
    const auto a0 = std::chrono::steady_clock::now();
    ApplyConfig(&cfg);
    s_gpu->UpdateSettings();
    std::fprintf(stderr, "[swan] settings: %ux, MSAA %u, %s, filter %d, PGXP %s (%.0f ms)\n", g_settings.gpu_resolution_scale,
                 g_settings.gpu_multisamples, g_settings.gpu_true_color ? "true colour" : "dithered", cfg.filter,
                 cfg.pgxp ? "on" : "off",
                 std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a0).count());
  }
  s_gpu->RestoreGraphicsAPIState();
  if (target >= 0)
  {
    std::lock_guard<std::mutex> l(s_pub_mutex);
    s_pub_prev = s_pub_index;
    s_pub_index = target;
    s_handoff[target].seq = ++s_pub_seq;
  }
  while (!s_retired.empty() && s_retired.front().first + 8 < s_fields)
  {
    s_retired.front().second->Destroy(true);
    s_retired.pop_front();
  }
  if (std::getenv("NFSC_TRACE_PGXP") && s_fields % 60 == 0)
  {
    std::fprintf(stderr, "[swan] precise vertices: %u found, %u not, %u ambiguous\n", s_pgxp_hits, s_pgxp_misses,
                 s_pgxp_ambiguous);
    s_pgxp_hits = s_pgxp_misses = s_pgxp_ambiguous = 0;
  }
}

extern "C" int swan_frame(void** image, void** view, int* w, int* h, uint64_t* seq)
{
  return swan_frame_seq(0, image, view, w, h, seq);
}

extern "C" int swan_frame_seq(uint64_t want, void** image, void** view, int* w, int* h, uint64_t* seq)
{
  std::lock_guard<std::mutex> l(s_pub_mutex);
  if (s_pub_index < 0)
    return 0;
  int i = s_pub_index;
  if (want && s_pub_prev >= 0 && s_handoff[s_pub_prev].seq == want)
    i = s_pub_prev;   // an older picture still queued (the mid-field one before the field's own)
  s_pub_reading = i;
  const Handoff& ho = s_handoff[i];
  *image = ho.tex->GetImage();
  *view = ho.tex->GetView();
  *w = ho.w;
  *h = ho.h;
  *seq = ho.seq;
  return 1;
}

extern "C" uint64_t swan_published_seq(void)
{
  std::lock_guard<std::mutex> l(s_pub_mutex);
  return s_pub_seq;
}
