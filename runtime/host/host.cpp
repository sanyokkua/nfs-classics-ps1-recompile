// SPDX-License-Identifier: GPL-3.0-or-later
// host.cpp -- the windowed macOS host (host.h).
//
// Threads: the main thread owns SDL (window, events, gamepads), the pad state, the overlay and the Vulkan presenter. The game
// runs on its own thread (64 MB stack) and calls the host_* callbacks of psx_hw.h: host_video_frame paces the game
// to real time and hands the frame over in a triple buffer; host_audio_samples feeds an SDL audio stream;
// host_pad_buttons reads the pad word the main thread published.
#include <atomic>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <mutex>
#include <condition_variable>
#include <cmath>
#include <string>
#include <vector>

#include <mach/mach_time.h>
#include <CoreVideo/CoreVideo.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <pthread/qos.h>
#include <pthread.h>
#include <dirent.h>
#include <pwd.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include <SDL3/SDL.h>

#include "psx_bios.h"
#include "host.h"
#include "render/swan/swan_render.h"
#include "host_vk.h"
#include "overlay.h"
#include "psx_cpu.h"
#include "psx_hw.h"

namespace
{
    // ------------------------------------------------------------ small helpers
    uint64_t NowNs()
    {
        static mach_timebase_info_data_t tb;
        if (!tb.denom)
            mach_timebase_info(&tb);
        return mach_absolute_time() * tb.numer / tb.denom;
    }

    void SleepUntilNs(uint64_t t)
    {
        static mach_timebase_info_data_t tb;
        if (!tb.denom)
            mach_timebase_info(&tb);
        mach_wait_until(t * tb.denom / tb.numer);
    }

    void EnvSet(const char *k, const char *v, int at_start)
    {
        setenv(k, v, !at_start);        // at start a variable set by hand wins
    }

    // ------------------------------------------------------------ settings state (read by every thread)
    std::atomic<int> s_aspect{ 0 }, s_filter{ 1 }, s_crt{ 0 }, s_sharpen{ 0 }, s_bloom{ 0 }, s_color{ 0 }, s_vsync{ 1 }, s_fps{ 0 }, s_volume{ 100 };
    std::atomic<int> s_fxaa{ 0 }, s_bright{ 3 }, s_contrast{ 3 }, s_sat{ 3 }, s_gamma{ 3 }, s_vignette{ 0 };
    std::atomic<int> s_chroma{ 0 }, s_grain{ 0 }, s_deband{ 0 }, s_flare{ 0 };   // Off, Low, Medium, High   // grading: index 3 = 0

    const char *const kOffOn[] = { "Off", "On" };
    const char *const k01[] = { "0", "1" };

    const char *const kDisplay[] = { "Window", "Full Screen" };
    void ApplyDisplay(int c, int at_start)
    {
        EnvSet("NFSC_FULLSCREEN", k01[c], at_start);
        if (!at_start)
            overlay_request(c ? OVERLAY_REQ_FULLSCREEN_ON : OVERLAY_REQ_FULLSCREEN_OFF);
    }

    const char *const kAspect[] = { "4:3", "Stretch", "Integer Scale" };
    const char *const kAspectV[] = { "4:3", "stretch", "integer" };
    void ApplyAspect(int c, int at_start) { EnvSet("NFSC_ASPECT", kAspectV[c], at_start); s_aspect = c; }

    const char *const kFilter[] = { "Nearest", "Bilinear", "Sharp Bilinear" };
    const char *const kFilterV[] = { "nearest", "bilinear", "sharp" };
    void ApplyFilter(int c, int at_start) { EnvSet("NFSC_FILTER", kFilterV[c], at_start); s_filter = c; }

    const char *const kLevel[] = { "Off", "Low", "Medium", "High" };
    const char *const kLevelV[] = { "0", "1", "2", "3" };
    void ApplySharpen(int c, int at_start) { EnvSet("NFSC_SHARPEN", kLevelV[c], at_start); s_sharpen = c; }
    void ApplyBloom(int c, int at_start) { EnvSet("NFSC_BLOOM", kLevelV[c], at_start); s_bloom = c; }
    const char *const kColor[] = { "Original", "Vivid", "Warm", "Cool", "Cinematic" };
    const char *const kColorV[] = { "original", "vivid", "warm", "cool", "cinematic" };
    void ApplyFxaa(int c, int at_start) { EnvSet("NFSC_FXAA", k01[c], at_start); s_fxaa = c; }
    const char *const kStep[] = { "-3", "-2", "-1", "0 (Original)", "+1", "+2", "+3" };
    const char *const kStepV[] = { "-3", "-2", "-1", "0", "1", "2", "3" };
    void ApplyBright(int c, int at_start) { EnvSet("NFSC_BRIGHTNESS", kStepV[c], at_start); s_bright = c; }
    void ApplyContrast(int c, int at_start) { EnvSet("NFSC_CONTRAST", kStepV[c], at_start); s_contrast = c; }
    void ApplySat(int c, int at_start) { EnvSet("NFSC_SATURATION", kStepV[c], at_start); s_sat = c; }
    void ApplyGamma(int c, int at_start) { EnvSet("NFSC_GAMMA", kStepV[c], at_start); s_gamma = c; }
    void ApplyVignette(int c, int at_start) { EnvSet("NFSC_VIGNETTE", kLevelV[c], at_start); s_vignette = c; }
    void ApplyChroma(int c, int at_start) { EnvSet("NFSC_CHROMATIC", kLevelV[c], at_start); s_chroma = c; }
    void ApplyGrain(int c, int at_start) { EnvSet("NFSC_FILM_GRAIN", kLevelV[c], at_start); s_grain = c; }
    void ApplyDeband(int c, int at_start) { EnvSet("NFSC_DEBAND", kLevelV[c], at_start); s_deband = c; }
    void ApplyFlare(int c, int at_start) { EnvSet("NFSC_LENS_FLARE", kLevelV[c], at_start); s_flare = c; }
    void ApplyColor(int c, int at_start) { EnvSet("NFSC_COLOR", kColorV[c], at_start); s_color = c; }
    const char *const kCrt[] = { "Off", "Scanlines", "CRT (scanlines and mask)" };
    const char *const kCrtV[] = { "0", "1", "2" };
    void ApplyCrt(int c, int at_start) { EnvSet("NFSC_CRT", kCrtV[c], at_start); s_crt = c; }
    void ApplyVsync(int c, int at_start) { EnvSet("NFSC_VSYNC", k01[c], at_start); s_vsync = c; }
    void ApplyFps(int c, int at_start) { EnvSet("NFSC_FPS_COUNTER", k01[c], at_start); s_fps = c; }

    // ------------------------------------------------------------ PlayStation graphics (every game)
    // The hardware renderer's settings: read by the game thread at start, then changed here (the main thread) and
    // handed over with swan_configure. Its rows do nothing with the software renderer.
    SwanConfig g_swan;

    int EnvInt(const char *name, int def, int lo, int hi)
    {
        const char *v = getenv(name);
        return v && *v ? std::max(lo, std::min(hi, atoi(v))) : def;
    }

    // The software renderer manages 34 fps at 8x on an M1 Pro (4x: 119; measured 2026-12-04): 8x is hardware only.
    constexpr int kSoftwareMaxScale = 4;
    int ScaleFor(int factor) { return swan_enabled() ? factor : std::min(factor, kSoftwareMaxScale); }

    const char *const kRenderer[] = { "Hardware (Vulkan)", "Software" };
    const char *const kRendererV[] = { "hardware", "software" };
    void ApplyRenderer(int c, int at_start) { EnvSet("NFSC_RENDERER", kRendererV[c], at_start); }
    const char *const kScale[] = { "Native (1x)", "2x", "4x", "8x" };
    const char *const kScaleV[] = { "1", "2", "4", "8" };
    void ApplyScale(int c, int at_start)
    {
        EnvSet("NFSC_UPSCALE", kScaleV[c], at_start);
        if (!at_start)
            hw_set_upscale(ScaleFor(atoi(kScaleV[c])));
    }
    void ApplyDither(int c, int at_start)
    {
        EnvSet("NFSC_DITHER", k01[c], at_start);
        if (!at_start)
            hw_set_dither(c);
    }
    const char *const kTexFilter[] = { "Nearest", "Bilinear", "JINC2", "xBR" };
    const char *const kTexFilterV[] = { "nearest", "bilinear", "jinc2", "xbr" };
    void ApplyTexFilter(int c, int at_start)
    {
        EnvSet("NFSC_HW_FILTER", kLevelV[c], at_start);
        if (!at_start) {
            g_swan.filter = c;
            swan_configure(&g_swan);
        }
    }
    const char *const kMsaa[] = { "Off", "2x", "4x" };
    const char *const kMsaaV[] = { "1", "2", "4" };
    void ApplyMsaa(int c, int at_start)
    {
        EnvSet("NFSC_HW_MSAA", kMsaaV[c], at_start);
        if (!at_start) {
            g_swan.msaa = atoi(kMsaaV[c]);
            swan_configure(&g_swan);
        }
    }
    void ApplyPgxp(int c, int at_start)
    {
        EnvSet("NFSC_PGXP", k01[c], at_start);
        if (!at_start) {
            g_swan.pgxp = g_swan.pgxp_texture = c;
            swan_configure(&g_swan);
        }
    }

    const char *const kPct[] = { "0%", "10%", "20%", "30%", "40%", "50%", "60%", "70%", "80%", "90%", "100%" };
    const char *const kPctV[] = { "0", "10", "20", "30", "40", "50", "60", "70", "80", "90", "100" };
    // Controller type (psx_hw.h host_pad_analog) and the left stick's dead zone.
    std::atomic<int> s_padtype{ 0 }, s_deadzone{ 2 };
    // The Analog Pad (DualShock, id 0x73) is offered only to a game that asks for it (host_offer_analog_pad): tested
    // 2026-12-06, NFS III ignores its stick and NFS1 and NFS II take other menu paths with it; all three steer by
    // degrees with the NeGcon.
    const char *const kPadType[] = { "Digital Pad", "NeGcon (analog steering)", "Analog Pad (DualShock)" };
    const char *const kPadTypeV[] = { "digital", "negcon", "dualshock" };
    int g_pad_types = 2;
    void ApplyPadType(int c, int at_start) { EnvSet("NFSC_CONTROLLER", kPadTypeV[c], at_start); s_padtype = c; }

    // Button remapping (Controls page): which gamepad button gives each PlayStation button. Saved in the player's
    // settings.ini, so per game. The keyboard keys stay fixed.
    const char *const kPadSrc[] = { "A (bottom)", "B (right)", "X (left)", "Y (top)", "LB", "RB", "LT", "RT", "Start",
                                    "Back", "L3 (left stick)", "R3 (right stick)", "None" };
    const char *const kPadSrcV[] = { "a", "b", "x", "y", "lb", "rb", "lt", "rt", "start", "back", "l3", "r3", "none" };
    enum { kSrcN = 13, kSrcLT = 6, kSrcRT = 7, kSrcNone = 12 };
    const SDL_GamepadButton kSrcButton[] = { SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST, SDL_GAMEPAD_BUTTON_WEST,
        SDL_GAMEPAD_BUTTON_NORTH, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER,
        SDL_GAMEPAD_BUTTON_INVALID, SDL_GAMEPAD_BUTTON_INVALID, SDL_GAMEPAD_BUTTON_START, SDL_GAMEPAD_BUTTON_BACK,
        SDL_GAMEPAD_BUTTON_LEFT_STICK, SDL_GAMEPAD_BUTTON_RIGHT_STICK, SDL_GAMEPAD_BUTTON_INVALID };
    struct PadTarget { const char *label, *key, *env, *help; unsigned bit; int def; };
    // bits as psx_hw.h host_pad_buttons; defaults are the fixed map of 0.0.7
    const PadTarget kTargets[] = {
        { "Cross", "pad_cross", "NFSC_PAD_CROSS", "The PlayStation's Cross button.", 1u << 14, 0 },
        { "Circle", "pad_circle", "NFSC_PAD_CIRCLE", "The PlayStation's Circle button.", 1u << 13, 1 },
        { "Square", "pad_square", "NFSC_PAD_SQUARE", "The PlayStation's Square button.", 1u << 15, 2 },
        { "Triangle", "pad_triangle", "NFSC_PAD_TRIANGLE", "The PlayStation's Triangle button.", 1u << 12, 3 },
        { "L1", "pad_l1", "NFSC_PAD_L1", "The left shoulder button.", 1u << 10, 4 },
        { "R1", "pad_r1", "NFSC_PAD_R1", "The right shoulder button.", 1u << 11, 5 },
        { "L2", "pad_l2", "NFSC_PAD_L2", "The left trigger (as a button; the NeGcon's analog pedals stay on the triggers).", 1u << 8, 6 },
        { "R2", "pad_r2", "NFSC_PAD_R2", "The right trigger (as a button; the NeGcon's analog pedals stay on the triggers).", 1u << 9, 7 },
        { "Start", "pad_start", "NFSC_PAD_START", "Start.", 1u << 3, 8 },
        { "Select", "pad_select", "NFSC_PAD_SELECT", "Select.", 1u << 0, 9 },
    };
    enum { kTargetN = sizeof kTargets / sizeof kTargets[0] };
    std::atomic<int> s_map[kTargetN] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9 };
    template <int I> void ApplyMap(int c, int at_start) { EnvSet(kTargets[I].env, kPadSrcV[c], at_start); s_map[I] = c; }
    void (*const kApplyMap[kTargetN])(int, int) = { ApplyMap<0>, ApplyMap<1>, ApplyMap<2>, ApplyMap<3>, ApplyMap<4>,
                                                    ApplyMap<5>, ApplyMap<6>, ApplyMap<7>, ApplyMap<8>, ApplyMap<9> };
    const char *const kDead[] = { "0%", "5%", "10%", "15%", "20%", "25%" };
    const char *const kDeadV[] = { "0", "5", "10", "15", "20", "25" };
    void ApplyDead(int c, int at_start) { EnvSet("NFSC_DEADZONE", kDeadV[c], at_start); s_deadzone = c; }

    void ApplyVolume(int c, int at_start) { EnvSet("NFSC_VOLUME", kPctV[c], at_start); s_volume = c * 10; }

    int EnvChoice(const char *name, const char *const *vals, int n, int def)
    {
        const char *v = getenv(name);
        for (int i = 0; v && i < n; i++)
            if (!strcmp(v, vals[i]))
                return i;
        return def;
    }

    // After overlay_settings_load: the environment is now the truth (settings.ini value, or what was set by hand).
    void StateFromEnv()
    {
        s_aspect = EnvChoice("NFSC_ASPECT", kAspectV, 3, s_aspect);
        s_filter = EnvChoice("NFSC_FILTER", kFilterV, 3, s_filter);
        s_sharpen = EnvChoice("NFSC_SHARPEN", kLevelV, 4, s_sharpen);
        s_bloom = EnvChoice("NFSC_BLOOM", kLevelV, 4, s_bloom);
        s_color = EnvChoice("NFSC_COLOR", kColorV, 5, s_color);
        s_fxaa = EnvChoice("NFSC_FXAA", k01, 2, s_fxaa);
        s_bright = EnvChoice("NFSC_BRIGHTNESS", kStepV, 7, s_bright);
        s_contrast = EnvChoice("NFSC_CONTRAST", kStepV, 7, s_contrast);
        s_sat = EnvChoice("NFSC_SATURATION", kStepV, 7, s_sat);
        s_gamma = EnvChoice("NFSC_GAMMA", kStepV, 7, s_gamma);
        s_vignette = EnvChoice("NFSC_VIGNETTE", kLevelV, 4, s_vignette);
        s_chroma = EnvChoice("NFSC_CHROMATIC", kLevelV, 4, s_chroma);
        s_grain = EnvChoice("NFSC_FILM_GRAIN", kLevelV, 4, s_grain);
        s_deband = EnvChoice("NFSC_DEBAND", kLevelV, 4, s_deband);
        s_flare = EnvChoice("NFSC_LENS_FLARE", kLevelV, 4, s_flare);
        s_crt = EnvChoice("NFSC_CRT", kCrtV, 3, s_crt);
        s_vsync = EnvChoice("NFSC_VSYNC", k01, 2, s_vsync);
        s_fps = EnvChoice("NFSC_FPS_COUNTER", k01, 2, s_fps);
        s_padtype = EnvChoice("NFSC_CONTROLLER", kPadTypeV, g_pad_types, s_padtype);
        for (int i = 0; i < kTargetN; i++)
            s_map[i] = EnvChoice(kTargets[i].env, kPadSrcV, kSrcN, s_map[i]);
        s_deadzone = EnvChoice("NFSC_DEADZONE", kDeadV, 6, s_deadzone);
        if (const char *v = getenv("NFSC_VOLUME"))
            s_volume = std::max(0, std::min(100, atoi(v)));
    }

    // ------------------------------------------------------------ the overlay's table
    // Built-in rows, then the game's (host_add_option), then Advanced.
    std::vector<OverlayOption> g_user;
    std::vector<OverlayOption> g_table;
    std::deque<const char *> g_info_text;       // one-choice rows that show a mapping
    const char *const *g_about_extra;
    std::string g_title = "Game";
    bool g_started;

    int InfoGet() { return 0; }
    void OpenLogs() { overlay_request(OVERLAY_REQ_OPEN_LOGS); }
    void OpenSaves() { overlay_request(OVERLAY_REQ_OPEN_SAVES); }

    OverlayOption Row(const char *page, const char *label, const char *help, const char *where, const char *const *choices,
                      int n, int def, const char *key, const char *const *values, void (*apply)(int, int))
    {
        OverlayOption o = {};
        o.page = page; o.label = label; o.help = help; o.where = where; o.choices = choices; o.n = n; o.def = def;
        o.key = key; o.values = values; o.apply = apply;
        return o;
    }

    void Info(std::vector<OverlayOption> &t, const char *label, const char *keys, const char *help)
    {
        g_info_text.push_back(keys);
        OverlayOption o = {};
        o.page = "Controls"; o.label = label; o.help = help; o.where = "Fixed; the settings menu shows it.";
        o.choices = &g_info_text.back(); o.n = 1; o.get = InfoGet;
        t.push_back(o);
    }

    void BuildTable()
    {
        g_table.clear();
        auto &t = g_table;
        t.push_back(Row("Display", "Display", "A window, or the whole screen. Cmd+F or Alt+Enter switches it for this run.",
                        "The window: at once.", kDisplay, 2, 0, "fullscreen", k01, ApplyDisplay));
        t.push_back(Row("Display", "Aspect Ratio", "4:3 as on a television, the window's whole shape, or a whole-number multiple of the picture.",
                        "The picture: at once.", kAspect, 3, 0, "aspect", kAspectV, ApplyAspect));
        t.push_back(Row("Display", "VSync", "On waits for the screen's refresh (no tearing). Off shows frames as soon as they are ready.",
                        "Smoothness and delay: at once.", kOffOn, 2, 1, "vsync", k01, ApplyVsync));
        t.push_back(Row("Display", "Show FPS", "New pictures shown per second, top left of the picture: the game's own and, at 60 or 120 fps, the in-between ones. A picture shown again does not count, so it is never above the screen's refresh rate.",
                        "Top left of the picture: at once.", kOffOn, 2, 0, "fps_counter", k01, ApplyFps));
        OverlayOption renderer = Row("Graphics", "Renderer", "Hardware draws the picture on the Mac's GPU (sharper, smoother, all the options below). Software is the PlayStation's own drawing, pixel for pixel, on the processor.",
                                     "Everything: at the next start.", kRenderer, 2, 0, "renderer", kRendererV, ApplyRenderer);
        renderer.restart = 1;
        t.push_back(renderer);
        t.push_back(Row("Graphics", "Internal Resolution", "Draws the 3D scene at a multiple of the PlayStation's resolution. 8x needs the Hardware renderer (Software stops at 4x).",
                        "Everywhere: at once.", kScale, 4, 2, "internal_resolution", kScaleV, ApplyScale));
        t.push_back(Row("Graphics", "Texture Filtering", "Smooths the game's textures: Bilinear (soft), JINC2 and xBR (sharper edges); the HUD's text softens too. Nearest keeps the original pixels. Hardware renderer only.",
                        "Textures: at once.", kTexFilter, 4, 0, "texture_filter", kTexFilterV, ApplyTexFilter));
        t.push_back(Row("Graphics", "Anti-Aliasing (MSAA)", "Smooths the jagged edges of polygons (multisampling). Hardware renderer only.",
                        "Polygon edges: at once.", kMsaa, 3, 0, "anti_aliasing", kMsaaV, ApplyMsaa));
        t.push_back(Row("Graphics", "Post Anti-Aliasing (FXAA)", "Smooths edges after scaling, in the picture itself: works with both renderers and with any resolution, and costs almost nothing. Softens fine text a little.",
                        "Edges in the whole picture: at once.", kOffOn, 2, 0, "fxaa", k01, ApplyFxaa));
        t.push_back(Row("Graphics", "Precise Vertices", "Exact positions and depth for every corner of the 3D scene (PGXP): no shaking polygons, no warping textures. Hardware renderer only.",
                        "The 3D scene: at once.", kOffOn, 2, 1, "precise_vertices", k01, ApplyPgxp));
        t.push_back(Row("Graphics", "Dithering", "The PlayStation's 15-bit colour dither. Off gives smooth true-colour gradients.",
                        "Everywhere: at once.", kOffOn, 2, 1, "dithering", k01, ApplyDither));
        t.push_back(Row("Graphics", "Scaling Filter", "How the picture is scaled to the window. Nearest keeps every pixel sharp; Bilinear smooths the scaling; Sharp Bilinear keeps pixels crisp with smooth edges between them.",
                        "The picture: at once.", kFilter, 3, 1, "filter", kFilterV, ApplyFilter));
        t.push_back(Row("Effects", "Sharpening", "Brings back detail that scaling softens (contrast-adaptive, no halos on flat areas).",
                        "The picture: at once.", kLevel, 4, 0, "sharpen", kLevelV, ApplySharpen));
        t.push_back(Row("Effects", "Bloom", "A soft glow around bright parts: sky, lights, sun on the road.",
                        "Bright parts of the picture: at once.", kLevel, 4, 0, "bloom", kLevelV, ApplyBloom));
        t.push_back(Row("Effects", "Color Style", "Original as the game made it; Vivid lifts dull colours; Warm and Cool shift the colour balance; Cinematic adds a soft film curve.",
                        "The picture's colours: at once.", kColor, 5, 0, "color", kColorV, ApplyColor));
        t.push_back(Row("Effects", "Brightness", "Lifts or lowers the whole picture (dark tunnels and night tracks).",
                        "The picture: at once.", kStep, 7, 3, "brightness", kStepV, ApplyBright));
        t.push_back(Row("Effects", "Contrast", "Spreads or narrows the difference between dark and bright.",
                        "The picture: at once.", kStep, 7, 3, "contrast", kStepV, ApplyContrast));
        t.push_back(Row("Effects", "Saturation", "Stronger or weaker colours; -3 is close to black and white.",
                        "The picture's colours: at once.", kStep, 7, 3, "saturation", kStepV, ApplySat));
        t.push_back(Row("Effects", "Gamma", "Brightens (+) or darkens (-) the mid-tones and keeps black and white.",
                        "The picture: at once.", kStep, 7, 3, "gamma", kStepV, ApplyGamma));
        t.push_back(Row("Effects", "Vignette", "Darkens the corners of the picture a little, like a camera lens.",
                        "The picture's corners: at once.", kLevel, 4, 0, "vignette", kLevelV, ApplyVignette));
        t.push_back(Row("Effects", "Debanding", "Smooths the steps in skies and dark gradients (the PlayStation has 32 shades per colour).",
                        "Smooth areas of the picture: at once.", kLevel, 4, 0, "debanding", kLevelV, ApplyDeband));
        t.push_back(Row("Effects", "Lens Flare", "Ghosts and a halo from bright lights and the sun, mirrored across the picture like a camera lens.",
                        "Bright parts of the picture: at once.", kLevel, 4, 0, "lens_flare", kLevelV, ApplyFlare));
        t.push_back(Row("Effects", "Chromatic Aberration", "Splits red and blue a little towards the edges, like a cheap lens.",
                        "The picture's edges: at once.", kLevel, 4, 0, "chromatic_aberration", kLevelV, ApplyChroma));
        t.push_back(Row("Effects", "Film Grain", "Fine moving noise, like film; strongest in the mid-tones.",
                        "The picture: at once.", kLevel, 4, 0, "film_grain", kLevelV, ApplyGrain));
        t.push_back(Row("Effects", "CRT Effect", "Scanlines, or scanlines with a shadow mask and darker corners, like a tube television.",
                        "The picture: at once.", kCrt, 3, 0, "crt", kCrtV, ApplyCrt));
        t.push_back(Row("Audio", "Master Volume", "The whole game's sound, before the Mac's volume.",
                        "All the game's sound: at once.", kPct, 11, 10, "volume", kPctV, ApplyVolume));

        OverlayOption pad = Row("Controls", "Controller", g_pad_types > 2
                                ? "What the game sees in port 1. Digital Pad: steering is full or nothing, as with the first PlayStation pad. NeGcon (Namco's twist controller): the left stick steers by degrees, the right trigger accelerates, the left trigger brakes. Analog Pad (DualShock): the game reads both sticks itself. Changing it in a race pauses the game."
                                : "What the game sees in port 1. Digital Pad: steering is full or nothing, as with the first PlayStation pad. NeGcon (Namco's twist controller; these games support it): the left stick steers by degrees, the right trigger accelerates, the left trigger brakes. Changing it in a race pauses the game.",
                                "Steering: at once.", kPadType, g_pad_types, 0, "controller", kPadTypeV, ApplyPadType);
        t.push_back(pad);
        t.push_back(Row("Controls", "Stick Dead Zone", "How far the left stick moves before the game sees it. Raise it if the car drifts with the stick released.",
                        "The left stick: at once.", kDead, 6, 2, "stick_dead_zone", kDeadV, ApplyDead));
        Info(t, "D-Pad", "Arrow keys  /  D-pad, left stick", "Move. With the NeGcon the left stick steers instead.");
        Info(t, "Left Stick", "Steering (NeGcon)", "With the NeGcon the left stick steers by degrees; with the Digital Pad it acts as the D-pad.");
        for (int i = 0; i < kTargetN; i++) {
            const PadTarget &m = kTargets[i];
            t.push_back(Row("Controls", m.label, m.help, "The gamepad: at once.", kPadSrc, kSrcN, m.def, m.key, kPadSrcV,
                            kApplyMap[i]));
        }
        Info(t, "Keyboard", "Z X A S  Q W  1 2  Enter  Right Shift", "Cross, Circle, Square, Triangle, L1, R1, L2, R2, Start, Select (fixed; the rows above are for the gamepad).");
        Info(t, "Fast Forward", "Hold Tab", "Runs the game faster than real time, without its sound.");
        Info(t, "Full Screen", "Cmd+F  /  Alt+Enter", "Switches window and full screen for this run.");
        Info(t, "Settings", "F1  /  Cmd+,  /  Back + Start", "Opens and closes this menu. The game sees no input while it is open.");

        for (const OverlayOption &o : g_user)
            t.push_back(o);

        OverlayOption saves = {};
        saves.page = "Advanced"; saves.label = "Memory Cards"; saves.help = "The memory card files (saves/memcard0.mcr), in Finder: to back them up or use them in another PlayStation tool.";
        saves.where = "Opens a Finder window."; saves.action = OpenSaves; saves.action_label = "Open";
        t.push_back(saves);
        OverlayOption logs = {};
        logs.page = "Advanced"; logs.label = "Logs"; logs.help = "The game's log, in Finder (for a bug report).";
        logs.where = "Opens a Finder window."; logs.action = OpenLogs; logs.action_label = "Open";
        t.push_back(logs);
    }

    // ------------------------------------------------------------ folders and log
    std::string g_root, g_game, g_player, g_saves, g_logs, g_cache;

    std::string g_migrate_note;             // what MigrateOldFolder did or why not; logged once the log is open

    // The platform of a player folder's game/: 'P' (a PS1 disc image: disc.cue), 'C' (a PC game: an MZ .exe or .icd
    // at the top), 'M' (both: PC and PS1 Porsche Unleashed shared one folder before 2026-12-09), 0 (neither).
    char GamePlatform(const std::string &game)
    {
        bool pc = false;
        const bool ps1 = access((game + "/disc.cue").c_str(), F_OK) == 0;
        if (DIR *d = opendir(game.c_str())) {
            while (struct dirent *e = readdir(d)) {
                const char *dot = strrchr(e->d_name, '.');
                if (!dot || (strcasecmp(dot, ".exe") != 0 && strcasecmp(dot, ".icd") != 0))
                    continue;
                if (FILE *f = fopen((game + "/" + e->d_name).c_str(), "rb")) {   // game.exe of a PS1 disc: "PS-X EXE"
                    char mz[2] = {};
                    pc |= fread(mz, 1, 2, f) == 2 && mz[0] == 'M' && mz[1] == 'Z';
                    fclose(f);
                }
            }
            closedir(d);
        }
        return pc && ps1 ? 'M' : pc ? 'C' : ps1 ? 'P' : 0;
    }

    // Since 2026-12-09 a title ends in its platform ("<title> (PS1)"). On the first start under the new name (no
    // saves/ or player/ yet; the installer has already made game/), saves/ and player/ are copied, never moved, from
    // the old-name folder, but only when its game/ is this PS1 game: the PC port used the same old name for Porsche
    // Unleashed. Unsure: nothing is copied and the log says why.
    void MigrateOldFolder(const std::string &app, const std::string &title)
    {
        static const std::string suffix = " (PS1)";
        if (title.size() <= suffix.size() || title.compare(title.size() - suffix.size(), suffix.size(), suffix) != 0)
            return;
        const std::string root = app + "/" + title, old = app + "/" + title.substr(0, title.size() - suffix.size());
        struct stat st;
        if (stat(old.c_str(), &st) != 0 || !S_ISDIR(st.st_mode))
            return;
        if (stat((root + "/saves").c_str(), &st) == 0 || stat((root + "/player").c_str(), &st) == 0)
            return;                                         // not the first start under the new name
        const char p = GamePlatform(old + "/game");
        if (p != 'P') {
            g_migrate_note = "[host] saves and settings not copied from " + old + ": its game/ " +
                             (p == 'M' ? "holds both PC and PS1 files" : p == 'C' ? "is the PC game" : "holds no PS1 disc");
            return;
        }
        namespace fs = std::filesystem;
        std::error_code ec;
        fs::create_directories(root, ec);
        std::string done;
        for (const char *sub : { "saves", "player" }) {
            if (stat((old + "/" + sub).c_str(), &st) != 0 || !S_ISDIR(st.st_mode))
                continue;
            fs::copy(old + "/" + sub, root + "/" + sub, fs::copy_options::recursive | fs::copy_options::skip_existing, ec);
            done += std::string(done.empty() ? "" : ", ") + sub + (ec ? " (failed: " + ec.message() + ")" : "");
            ec.clear();
        }
        g_migrate_note = "[host] copied " + (done.empty() ? std::string("nothing (no saves/ or player/)") : done) +
                         " from " + old + " (the old name; it is left as it was)";
    }

    bool MakeDirs(const char *title)
    {
        const char *home = getenv("HOME");
        if (!home || !*home) {
            struct passwd *pw = getpwuid(getuid());
            home = pw ? pw->pw_dir : nullptr;
        }
        if (!home)
            return false;
        std::string app = std::string(home) + "/Library/Application Support";
        mkdir((std::string(home) + "/Library").c_str(), 0755);
        mkdir(app.c_str(), 0755);
        MigrateOldFolder(app, title);
        g_root = app + "/" + title;
        g_game = g_root + "/game";
        g_player = g_root + "/player";
        g_saves = g_root + "/saves";
        g_logs = g_root + "/logs";
        g_cache = g_root + "/cache";
        for (const std::string *d : { &g_root, &g_game, &g_player, &g_saves, &g_logs, &g_cache })
            if (mkdir(d->c_str(), 0755) != 0 && errno != EEXIST) {
                fprintf(stderr, "[host] cannot make %s: %s\n", d->c_str(), strerror(errno));
                return false;
            }
        return true;
    }

    // Not started from a terminal: the log goes to logs/game.log (the last run's to game.prev.log).
    void RedirectLog()
    {
        if (isatty(STDERR_FILENO) || getenv("NFSC_LOG_STDERR"))
            return;
        std::string log = g_logs + "/game.log";
        rename(log.c_str(), (g_logs + "/game.prev.log").c_str());
        if (freopen(log.c_str(), "w", stderr))
            dup2(fileno(stderr), STDOUT_FILENO);
        setvbuf(stderr, nullptr, _IOLBF, 0);
    }

    // ------------------------------------------------------------ the pad
    std::atomic<uint16_t> g_pad[2];
    std::atomic<uint32_t> g_axes[2];        // left X, left Y, right X, right Y (0..255, 0x80 centre)
    std::atomic<uint16_t> g_trig[2];        // left trigger, right trigger (0..255)
    std::atomic<int> g_ff{ 0 };

    enum { Select = 1 << 0, Start = 1 << 3, Up = 1 << 4, Right = 1 << 5, Down = 1 << 6, Left = 1 << 7, L2 = 1 << 8,
           R2 = 1 << 9, L1 = 1 << 10, R1 = 1 << 11, Triangle = 1 << 12, Circle = 1 << 13, Cross = 1 << 14, Square = 1 << 15 };

    std::vector<SDL_Gamepad *> g_pads;      // main thread only
    std::atomic<unsigned long long> g_frames{ 0 }, g_underruns{ 0 }, g_drops{ 0 };

    uint16_t KeyboardBits()
    {
        const bool *k = SDL_GetKeyboardState(nullptr);
        struct M { SDL_Scancode sc; unsigned bit; };
        static const M map[] = {
            { SDL_SCANCODE_UP, Up }, { SDL_SCANCODE_DOWN, Down }, { SDL_SCANCODE_LEFT, Left }, { SDL_SCANCODE_RIGHT, Right },
            { SDL_SCANCODE_Z, Cross }, { SDL_SCANCODE_X, Circle }, { SDL_SCANCODE_A, Square }, { SDL_SCANCODE_S, Triangle },
            { SDL_SCANCODE_Q, L1 }, { SDL_SCANCODE_W, R1 }, { SDL_SCANCODE_1, L2 }, { SDL_SCANCODE_2, R2 },
            { SDL_SCANCODE_RETURN, Start }, { SDL_SCANCODE_RSHIFT, Select },
        };
        unsigned b = 0;
        for (const M &m : map)
            if (k[m.sc])
                b |= m.bit;
        if (SDL_GetModState() & (SDL_KMOD_GUI | SDL_KMOD_ALT))     // Cmd+F, Alt+Enter: not a button press
            b &= ~(unsigned)Start;
        return (uint16_t)b;
    }

    // The PlayStation buttons the remap table gives for the pressed gamepad sources (pressed(src) -> bool).
    template <class F> unsigned MappedBits(F pressed)
    {
        unsigned b = 0;
        for (int i = 0; i < kTargetN; i++) {
            const int src = s_map[i].load();
            if (src >= 0 && src < kSrcN && src != kSrcNone && pressed(src))
                b |= kTargets[i].bit;
        }
        return b;
    }

    uint16_t GamepadBits(SDL_Gamepad *g)
    {
        struct M { SDL_GamepadButton b; unsigned bit; };
        static const M map[] = {
            { SDL_GAMEPAD_BUTTON_DPAD_UP, Up }, { SDL_GAMEPAD_BUTTON_DPAD_DOWN, Down }, { SDL_GAMEPAD_BUTTON_DPAD_LEFT, Left },
            { SDL_GAMEPAD_BUTTON_DPAD_RIGHT, Right },
        };
        unsigned b = 0;
        for (const M &m : map)
            if (SDL_GetGamepadButton(g, m.b))
                b |= m.bit;
        b |= MappedBits([g](int src) {
            if (src == kSrcLT || src == kSrcRT)
                return SDL_GetGamepadAxis(g, src == kSrcLT ? SDL_GAMEPAD_AXIS_LEFT_TRIGGER : SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > 8000;
            return kSrcButton[src] != SDL_GAMEPAD_BUTTON_INVALID && SDL_GetGamepadButton(g, kSrcButton[src]);
        });
        int lx = SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_LEFTX), ly = SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_LEFTY);
        if (s_padtype.load() == 0) {      // analog pads report the stick as axes (PublishPad), not as the D-pad
            if (lx < -16000) b |= Left;
            if (lx > 16000) b |= Right;
            if (ly < -16000) b |= Up;
            if (ly > 16000) b |= Down;
        }
        return (uint16_t)b;
    }

    // Latency test (NFSC_LATENCY="<seconds>:<hex buttons>"): the main thread presses the buttons for 0.2 s at that
    // time; logged: press -> game reads it -> game shows a changed picture -> that picture is handed to the display.
    std::atomic<uint64_t> g_lat_press_ns{ 0 }, g_lat_read_ns{ 0 }, g_lat_resp_ns{ 0 }, g_lat_resp_frame{ 0 };
    uint64_t g_lat_base_hash;
    uint64_t FrameHash(const uint32_t *px, int w, int h, int pitch)
    {
        uint64_t x = 1469598103934665603ull;
        for (int y = 0; y < h; y += 4)
            for (int i = 0; i < w; i += 4) { x ^= px[(size_t)y * pitch + i] & 0xFFFFFF; x *= 1099511628211ull; }
        return x;
    }

    // Test hook: NFSC_VPAD_SCRIPT="frame:buttons[/lt/rt],..." plugs in an SDL virtual gamepad that holds, from that game
    // frame on, the SDL gamepad buttons in the hex mask (bit n = SDL_GamepadButton n: 0 A, 1 B, 2 X, 3 Y, 4 Back,
    // 6 Start, 9 LB, 10 RB, 11 D-up, 12 D-down, 13 D-left, 14 D-right) and the triggers (decimal 0..255). It goes through
    // the same remap table as a real pad.
    SDL_JoystickID g_vpad_id;
    void VirtualPadAttach()
    {
        if (!getenv("NFSC_VPAD_SCRIPT"))
            return;
        SDL_VirtualJoystickDesc d;
        SDL_INIT_INTERFACE(&d);
        d.type = SDL_JOYSTICK_TYPE_GAMEPAD;
        d.naxes = SDL_GAMEPAD_AXIS_COUNT;
        d.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
        d.name = "NFSC test pad";
        g_vpad_id = SDL_AttachVirtualJoystick(&d);
        fprintf(stderr, "[host] test pad %s\n", g_vpad_id ? "attached" : SDL_GetError());
    }
    void VirtualPadUpdate()
    {
        static const char *script = getenv("NFSC_VPAD_SCRIPT");
        static SDL_Joystick *j;
        if (!script || !g_vpad_id)
            return;
        if (!j && !(j = SDL_GetJoystickFromID(g_vpad_id)) && !(j = SDL_OpenJoystick(g_vpad_id)))
            return;
        unsigned long mask = 0, lt = 0, rt = 0;
        const unsigned long long now = g_frames;
        for (const char *p = script; *p;) {
            char *end;
            unsigned long long f = strtoull(p, &end, 10);
            if (*end != ':' || f > now) break;
            mask = strtoul(end + 1, &end, 16);
            lt = rt = 0;
            if (*end == '/') lt = strtoul(end + 1, &end, 10) & 255;
            if (*end == '/') rt = strtoul(end + 1, &end, 10) & 255;
            p = *end == ',' ? end + 1 : end;
        }
        for (int b = 0; b < SDL_GAMEPAD_BUTTON_COUNT; b++)
            SDL_SetJoystickVirtualButton(j, b, (mask >> b) & 1);
        SDL_SetJoystickVirtualAxis(j, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, (Sint16)(lt * 32767 / 255));
        SDL_SetJoystickVirtualAxis(j, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, (Sint16)(rt * 32767 / 255));
        SDL_UpdateJoysticks();
    }

    void PublishPad()
    {
        VirtualPadUpdate();
        uint16_t p0 = KeyboardBits(), p1 = 0;
        for (size_t i = 0; i < g_pads.size(); i++)
            (i == 0 ? p0 : p1) |= GamepadBits(g_pads[i]);
        static const char *lat = getenv("NFSC_LATENCY");
        if (lat) {
            static uint64_t t0 = NowNs();
            double at = atof(lat);
            uint16_t bits = (uint16_t)strtoul(strchr(lat, ':') ? strchr(lat, ':') + 1 : "0", nullptr, 16);
            uint64_t now = NowNs(), press = (uint64_t)(at * 1e9) + t0;
            if (now >= press && now < press + 200000000ull) {
                if (!g_lat_press_ns.load()) g_lat_press_ns = now;
                p0 |= bits;
            }
        }
        g_pad[0] = p0;
        g_pad[1] = p1;
        // Sticks and triggers: a radial dead zone on each stick, the rest rescaled to the full range.
        for (int port = 0; port < 2; port++) {
            uint32_t ax = 0x80808080u;
            uint16_t tr = 0;
            if ((size_t)port < g_pads.size()) {
                SDL_Gamepad *g = g_pads[port];
                const float dz = (float)atoi(kDeadV[std::clamp(s_deadzone.load(), 0, 5)]) / 100.0f;
                auto stick = [&](SDL_GamepadAxis xa, SDL_GamepadAxis ya, int shift) {
                    float x = SDL_GetGamepadAxis(g, xa) / 32767.0f, y = SDL_GetGamepadAxis(g, ya) / 32767.0f;
                    float m = std::sqrt(x * x + y * y);
                    float k = m <= dz ? 0.0f : std::min(1.0f, (m - dz) / (1.0f - dz)) / m;
                    auto byte = [](float v) { return (uint32_t)std::clamp((int)std::lround(128.0f + v * 127.5f), 0, 255); };
                    ax &= ~(0xFFFFu << shift);
                    ax |= (byte(x * k) | byte(y * k) << 8) << shift;
                };
                stick(SDL_GAMEPAD_AXIS_LEFTX, SDL_GAMEPAD_AXIS_LEFTY, 0);
                stick(SDL_GAMEPAD_AXIS_RIGHTX, SDL_GAMEPAD_AXIS_RIGHTY, 16);
                auto trig = [&](SDL_GamepadAxis a) { return (uint16_t)std::clamp(SDL_GetGamepadAxis(g, a) * 255 / 32767, 0, 255); };
                tr = (uint16_t)(trig(SDL_GAMEPAD_AXIS_LEFT_TRIGGER) | trig(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) << 8);
            }
            g_axes[port] = ax;
            g_trig[port] = tr;
        }
        const bool *k = SDL_GetKeyboardState(nullptr);
        g_ff = k[SDL_SCANCODE_TAB] && !overlay_is_open() && !overlay_input_blocked();
    }

    // ------------------------------------------------------------ video: triple buffer and pacing
    struct Slot
    {
        std::vector<uint32_t> px;
        int w = 0, h = 0;
        uint64_t n = 0;     // game frame number (g_frames after it)
        int wide = 0;       // made widescreen: shown at 16:9 (1) or 16:10 (2)
        uint64_t refresh = 0;   // display lock: the refresh its field started on (0: not locked)
        uint64_t ho = 0;        // hand-over number (psx_hw.h hw_handover_id)
        uint64_t seq = 0;       // the hardware renderer's picture (swan_published_seq), 0: software
        int newpic = 0;         // a new picture (the game flipped since the last hand-over): counted by the FPS readout
    };
    Slot g_slot[3];
    int g_back = 0, g_ready = 1, g_front = 2;       // game writes back, main reads front
    bool g_fresh;

    std::mutex g_slot_lock;
    std::condition_variable g_fresh_cv;   // a new frame is ready (the presenter may wait for it)
    // 120 fps: the mid-field picture waiting for the presenter (host_video_mid), under g_slot_lock. The presenter shows
    // the older of it and the ready field slot first. The game thread does not wait for it (play-test 2026-12-08: holds
    // of 50-58 ms when it did); a mid picture not taken before the next one is dropped and counted.
    struct MidPic { uint64_t ho = 0, seq = 0, refresh = 0; int wide = 0; bool pending = false; } g_mid;
    std::atomic<unsigned long long> g_mid_dropped{ 0 };

    std::atomic<int> g_quit{ 0 };
    std::atomic<int> g_game_stopped{ 0 };
    std::atomic<int> g_exit_code{ 0 };

    // Real time follows the emulated clock: a frame is due when the CPU cycles it took have passed at 33.8688 MHz
    // (a progressive NTSC field is 566,121 cycles, 59.826 Hz; pacing at 59.94 Hz ran 0.19 % fast and the sound
    // queue overflowed). Deadlines are t0 + elapsed cycles: no drift; more than 3 frames behind: start over.
    uint64_t g_pace_t0;
    int64_t g_pace_c0;
    bool g_pace_started;
    uint64_t Deadline(int64_t cycles) { return g_pace_t0 + (uint64_t)(cycles - g_pace_c0) * 1000000000ull / PSX_CPU_HZ; }

    [[noreturn]] void GameExit()
    {
        hw_flush_cards();   // a save made under 2 s before quitting is not on disk yet
        g_game_stopped = 1;
        pthread_exit(nullptr);
    }

    // Display lock. With VSync on, the display's refreshes are counted (CVDisplayLink). When the
    // refresh period is a whole fraction of the console's field (60 or 120 Hz: one field per 1 or 2 refreshes, within
    // 1 %), the game thread starts each field on a refresh instead of on its own 59.83 Hz clock, so every field shows
    // for the same number of refreshes. Paced by the clock, the two drifted past each other and jitter made about one
    // field in nine show for one or three refreshes at 120 Hz instead of two (stutter, play-test round 2). The game
    // then runs 0.29 % fast at 60.00 Hz; the sound keeps up by playing a little faster (host_audio_samples).
    // Tests: NFSC_NO_DISPLAY_LOCK=1 paces by the clock only.
    std::mutex g_vs_mutex;
    std::condition_variable g_vs_cv;
    std::atomic<uint64_t> g_vs_n{ 0 }, g_vs_t{ 0 }, g_vs_period{ 0 };   // refreshes, the last one's time, period (ns)
    std::atomic<int> g_vs_locked{ 0 }, g_vs_k{ 0 };   // locked, refreshes per field
    std::atomic<uint64_t> g_vs_tick_n{ 0 }, g_vs_tick_ns{ 0 };   // the newest refresh: its count and display time
    uint64_t g_field_refresh;   // game thread: the refresh the current field started on (locked)

    // Display refreshes, counted from the display's own vsync (CVDisplayLink), not from presents, so a present the
    // GPU delays does not move the game's fields. The refresh's number is its output host time divided by the period,
    // rounded; callbacks come late or twice now and then (timing the calls made the period look 2 % short), so the
    // number, not the call, is counted. Not videoTime / videoRefreshPeriod: on a ProMotion display that number ran
    // 0-4.5 % faster than real time (123.5 a second against 120 presented), the game with it, and the sound queue
    // overflowed.
    void RefreshTick(int64_t index, uint64_t period_ns, uint64_t shown_ns)
    {
        static int64_t last = -1;
        if (index <= last)
            return;                     // the same refresh again
        const uint64_t add = last >= 0 && index - last < 16 ? (uint64_t)(index - last) : 1;
        last = index;
        static const bool trace = getenv("NFSC_TRACE_AUDIO") != nullptr;
        const uint64_t t = NowNs();
        static uint64_t rate_t0, rate_n0;
        if (trace && t - rate_t0 > 5000000000ull) {
            if (rate_t0)
                fprintf(stderr, "[host] ticks %.2f/s index %lld period %.4f ms frames %llu\n",
                        (g_vs_n.load() - rate_n0) * 1e9 / (t - rate_t0), (long long)index, period_ns / 1e6,
                        (unsigned long long)g_frames.load());
            rate_t0 = t;
            rate_n0 = g_vs_n.load();
        }
        g_vs_period = period_ns;
        {
            std::lock_guard<std::mutex> l(g_vs_mutex);
            g_vs_t = NowNs();
            g_vs_n += add;
            g_vs_tick_n = g_vs_n.load();
            g_vs_tick_ns = shown_ns;
        }
        g_vs_cv.notify_all();
    }

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"   // CVDisplayLink: deprecated in macOS 15, still works
    CVDisplayLinkRef g_link;
    uint32_t g_link_display;

    CVReturn LinkTick(CVDisplayLinkRef, const CVTimeStamp *, const CVTimeStamp *out, CVOptionFlags, CVOptionFlags *, void *)
    {
        static const bool by_present = getenv("NFSC_LOCK_BY_PRESENT") != nullptr;   // tests: ticks from presents
        if (by_present && out->videoRefreshPeriod > 0 && out->videoTimeScale > 0) {
            g_vs_period = (uint64_t)((double)out->videoRefreshPeriod * 1e9 / out->videoTimeScale);
            return kCVReturnSuccess;
        }
        static mach_timebase_info_data_t tb;
        if (!tb.denom)
            mach_timebase_info(&tb);
        if ((out->flags & kCVTimeStampVideoTimeValid) && out->videoRefreshPeriod > 0 && out->videoTimeScale > 0)
            RefreshTick(std::llround((double)(out->hostTime * tb.numer / tb.denom) * out->videoTimeScale / 1e9 /
                                     out->videoRefreshPeriod),
                        (uint64_t)((double)out->videoRefreshPeriod * 1e9 / out->videoTimeScale),
                        out->hostTime * tb.numer / tb.denom);
        return kCVReturnSuccess;
    }

    // The display the window is on (NSWindow.screen.deviceDescription["NSScreenNumber"]), 0 if unknown.
    uint32_t WindowDisplay(SDL_Window *w)
    {
        using MsgId = id (*)(id, SEL);
        using MsgObj = id (*)(id, SEL, id);
        using MsgStr = id (*)(id, SEL, const char *);
        using MsgU32 = unsigned (*)(id, SEL);
        id win = (id)SDL_GetPointerProperty(SDL_GetWindowProperties(w), SDL_PROP_WINDOW_COCOA_WINDOW_POINTER, nullptr);
        id screen = win ? ((MsgId)objc_msgSend)(win, sel_registerName("screen")) : nullptr;
        id desc = screen ? ((MsgId)objc_msgSend)(screen, sel_registerName("deviceDescription")) : nullptr;
        id key = ((MsgStr)objc_msgSend)((id)objc_getClass("NSString"), sel_registerName("stringWithUTF8String:"), "NSScreenNumber");
        id num = desc ? ((MsgObj)objc_msgSend)(desc, sel_registerName("objectForKey:"), key) : nullptr;
        return num ? ((MsgU32)objc_msgSend)(num, sel_registerName("unsignedIntValue")) : 0;
    }

    // Started once the window exists; follows the window to another display (checked about once a second).
    void FollowDisplay(SDL_Window *w)
    {
        const uint32_t d = WindowDisplay(w);
        if (!g_link) {
            if (CVDisplayLinkCreateWithActiveCGDisplays(&g_link) != kCVReturnSuccess) {
                g_link = nullptr;
                return;
            }
            CVDisplayLinkSetOutputCallback(g_link, LinkTick, nullptr);
            if (d)
                CVDisplayLinkSetCurrentCGDisplay(g_link, d);
            g_link_display = d;
            CVDisplayLinkStart(g_link);
            return;
        }
        if (d && d != g_link_display) {
            CVDisplayLinkStop(g_link);
            CVDisplayLinkSetCurrentCGDisplay(g_link, d);
            g_link_display = d;
            CVDisplayLinkStart(g_link);
        }
    }

    void StopDisplayLink()
    {
        if (g_link) {
            CVDisplayLinkStop(g_link);
            CVDisplayLinkRelease(g_link);
            g_link = nullptr;
        }
    }
#pragma clang diagnostic pop

    // Refreshes per field when the display lock applies, else 0. Held through short gaps: a late display-link callback
    // (over 100 ms without a refresh under load) or one odd period reading dropped the lock for a single field about
    // every 10 s (play-test 2026-12-08, NFS1 at 120 fps); each drop switched 120 fps off and on and restarted the
    // present lead. Now the lock ends only after 30 fields in a row without it (VSync off, fast forward, or another
    // display rate end it at once). g_vs_steady counts the fields locked in a row (120 fps waits for 60: host_mid_wanted).
    std::atomic<int> g_vs_steady{ 0 };
    int LockRefreshes(uint64_t now)
    {
        static const bool off = getenv("NFSC_NO_DISPLAY_LOCK") != nullptr;
        static int held, misses;
        const double field = 1e9 * 566121.0 / PSX_CPU_HZ, per = (double)g_vs_period.load();
        int k = 0;
        const char *why = nullptr;
        if (off || !s_vsync.load() || g_ff.load())
            why = "off";
        else if (per <= 0 || now - g_vs_t.load() > 100000000ull)
            why = "no refreshes for 100 ms";
        else {
            k = (int)std::lround(field / per);
            if (!(k >= 1 && k <= 4 && std::fabs(k * per / field - 1.0) < 0.01)) {
                k = 0;
                why = "refresh period not a whole fraction of the field";
            }
        }
        if (k) {
            if (k != held)
                fprintf(stderr, "[host] display lock: %d refreshes per field (%.2f Hz)\n", k, 1e9 / per);
            held = k;
            misses = 0;
            return k;
        }
        if (held && strcmp(why, "off") != 0 && ++misses <= 30)
            return held;    // a gap: keep the lock
        if (held)
            fprintf(stderr, "[host] display lock: ended (%s)\n", why);
        held = 0;
        return 0;
    }

    void Pace()
    {
        uint64_t now = NowNs();
        // tests: NFSC_TRACE_PACE=1 logs the host time each field took to emulate (from the last pace's return)
        static const bool pace_tr = getenv("NFSC_TRACE_PACE") != nullptr;
        static uint64_t pace_ret, pace_n;
        if (pace_tr && pace_ret) fprintf(stderr, "pace: field %llu work %.2f ms\n", (unsigned long long)++pace_n,
                                         (now - pace_ret) / 1e6);
        struct PaceRet { ~PaceRet() { pace_ret = NowNs(); } } pace_ret_guard;
        if (g_ff.load()) {
            g_pace_started = false;     // unpaced; real time starts again when the key is let go
            return;
        }
        if (const int k = LockRefreshes(now)) {
            static uint64_t target;     // the refresh the next field starts on
            const uint64_t n = g_vs_n.load();
            if (!g_vs_locked.load() || n > target + 3 * (uint64_t)k || target > n + 2 * (uint64_t)k)
                target = n;             // (re)start on the next refresh
            // The field started on refresh `target` and is due by the refresh k later, where the next one starts. Late:
            // it ended more than 4 ms after that (a game may leave out its next picture: hw_running_late).
            const uint64_t due = target + (uint64_t)k;
            hw_host_late = g_vs_locked.load() && (n > due || (n == due && now - g_vs_t.load() > 4000000ull));
            if (pace_tr) fprintf(stderr, "pace: lock n %llu due %llu since-refresh %.2f ms late %d\n", (unsigned long long)n,
                                 (unsigned long long)due, (now - g_vs_t.load()) / 1e6, (int)hw_host_late);
            if (g_vs_k.load() != k || !g_vs_locked.load())
                g_vs_steady = 0;
            else if (g_vs_steady.load() < 1000000)
                g_vs_steady++;
            g_vs_locked = 1;
            g_vs_k = k;
            g_pace_started = false;     // the clock starts again if the lock ends
            target = due;
            g_field_refresh = target;
            std::unique_lock<std::mutex> l(g_vs_mutex);
            while (g_vs_n.load() < target) {
                if (g_quit.load()) {
                    l.unlock();
                    GameExit();
                }
                if (g_vs_cv.wait_for(l, std::chrono::milliseconds(50)) == std::cv_status::timeout &&
                    NowNs() - g_vs_t.load() > 100000000ull)
                    break;              // no refreshes (window hidden, VSync off): the clock takes over
            }
            return;
        }
        g_vs_locked = 0;
        g_vs_k = 0;
        g_vs_steady = 0;
        int64_t cycles = hw_field_end_cycles;   // the field's own time: the CPU clock can be a burst of fields ahead
        if (!g_pace_started) {
            g_pace_started = true;
            g_pace_t0 = now;
            g_pace_c0 = cycles;
        }
        uint64_t due = Deadline(cycles);
        hw_host_late = now > due + 4000000ull;   // a game may leave out its next picture (hw_running_late)
        if (now > due + 3 * 16715000ull) {      // far behind: resync instead of running to catch up
            g_pace_t0 = now;
            g_pace_c0 = cycles;
            due = now;
        }
        while (now < due) {
            if (g_quit.load())
                GameExit();
            SleepUntilNs(std::min(due, now + 20000000ull));     // in slices, so quitting is prompt
            now = NowNs();
        }
    }

    // ------------------------------------------------------------ audio
    SDL_AudioStream *g_audio;

    // The settings overlay pauses the game, as the PC ports do (play-test 2026-12-08: the race clock ran 2.8 s behind
    // the open overlay): the game thread waits at the field's end, the sound device pauses with it, and pacing starts
    // over when it closes. The presenter keeps drawing the last picture under the overlay. Tests:
    // NFSC_OVERLAY_NO_PAUSE=1 keeps the game running.
    std::atomic<unsigned long long> g_paused_fields{ 0 };   // fields held by the overlay (tests)
    void PauseForOverlay()
    {
        static const bool off = getenv("NFSC_OVERLAY_NO_PAUSE") != nullptr;
        if (off || !overlay_is_open())
            return;
        const uint64_t t0 = NowNs();
        fprintf(stderr, "[host] paused for the settings at frame %llu\n", (unsigned long long)g_frames.load());
        if (g_audio)
            SDL_PauseAudioStreamDevice(g_audio);
        g_paused_fields++;
        while (overlay_is_open()) {
            if (g_quit.load())
                GameExit();
            SleepUntilNs(NowNs() + 5000000ull);
        }
        if (g_audio)
            SDL_ResumeAudioStreamDevice(g_audio);
        g_pace_started = false;     // real time starts again
        hw_host_late = 0;
        fprintf(stderr, "[host] resumed after %.1f s\n", (NowNs() - t0) / 1e9);
    }
    bool g_audio_primed;
    constexpr int kRate = 44100;
    constexpr int kTargetFrames = kRate * 50 / 1000;     // what a refill aims at: 50 ms (+ the device's own buffer)
    constexpr int kMaxFrames = kRate * 120 / 1000;       // longer than this: the game is ahead, drop

    // ------------------------------------------------------------ the game thread
    struct GameArgs
    {
        std::string exe, disc, card;
        int upscale = 0;   // 0: the settings' Internal Resolution (NFSC_UPSCALE), read when the game starts
    } g_args;
    std::string g_fatal;
    std::mutex g_fatal_lock;
    pthread_t g_thread;

    void Fatal(const std::string &m)
    {
        fprintf(stderr, "[host] %s\n", m.c_str());
        {
            std::lock_guard<std::mutex> l(g_fatal_lock);
            g_fatal = m;
        }
        g_exit_code = 1;
        g_quit = 1;
    }

    // A game, not a background job: no App Nap, no timer coalescing (a late wake-up of the pacing sleep starved the
    // audio queue now and then). NSProcessInfo beginActivityWithOptions: user-initiated | latency-critical, held for the
    // whole run; through the Objective-C runtime, as the host is C++.
    void HoldLatencyCriticalActivity()
    {
        using MsgId = id (*)(id, SEL);
        using MsgStr = id (*)(id, SEL, const char *);
        using MsgBegin = id (*)(id, SEL, unsigned long long, id);
        id info = ((MsgId)objc_msgSend)((id)objc_getClass("NSProcessInfo"), sel_registerName("processInfo"));
        id reason = ((MsgStr)objc_msgSend)((id)objc_getClass("NSString"), sel_registerName("stringWithUTF8String:"), "Game");
        const unsigned long long kUserInitiated = 0x00FFFFFFull | (1ull << 20), kLatencyCritical = 0xFF00000000ull;
        id activity = info && reason ? ((MsgBegin)objc_msgSend)(info, sel_registerName("beginActivityWithOptions:reason:"),
                                                                 kUserInitiated | kLatencyCritical, reason) : nullptr;
        if (activity)
            ((MsgId)objc_msgSend)(activity, sel_registerName("retain"));   // held until the process ends
    }

    void *GameMain(void *)
    {
        pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);   // the emulation thread paces the game
        HwConfig cfg = {};
        cfg.disc_path = g_args.disc.c_str();
        // Read here, not in ParseArgs: the saved Internal Resolution reaches NFSC_UPSCALE only when the overlay loads
        // settings.ini (after ParseArgs). Read earlier, a saved 4x started at 1x/2x until the row was changed.
        cfg.upscale = g_args.upscale ? g_args.upscale : ScaleFor(EnvInt("NFSC_UPSCALE", 4, 1, 8));
        fprintf(stderr, "[host] internal resolution %dx\n", cfg.upscale);
        cfg.dither = getenv("NFSC_DITHER") ? atoi(getenv("NFSC_DITHER")) != 0 : 1;   // the game's row sets it at start
        if (!g_args.card.empty())
            cfg.memcard_path[0] = g_args.card.c_str();
        if (swan_enabled()) {
            // The hardware renderer draws the picture at the chosen resolution; Beetle's software GPU stays at 1x for
            // the CPU's VRAM reads and the console's timing.
            g_swan.scale = cfg.upscale;
            g_swan.msaa = EnvInt("NFSC_HW_MSAA", 1, 1, 4);
            g_swan.true_color = !cfg.dither;
            g_swan.scaled_dither = 1;
            g_swan.filter = EnvInt("NFSC_HW_FILTER", 0, 0, 3);
            g_swan.pgxp = EnvInt("NFSC_PGXP", 1, 0, 1);
            g_swan.pgxp_texture = g_swan.pgxp;
            cfg.upscale = 1;
        }
        if (hw_init(&cfg)) {
            Fatal("The hardware did not start (disc " + g_args.disc + ").");
            g_game_stopped = 1;
            return nullptr;
        }
        if (swan_enabled()) {
            swan_set_vram_source(hw_gpu_vram);
            if (swan_start(&g_swan)) {
                static HwGpuShadow shadow = {
                    swan_write, swan_field_end,
                    [](int factor) { g_swan.scale = factor; swan_configure(&g_swan); },
                    [](int on) { g_swan.true_color = !on; swan_configure(&g_swan); },
                    nullptr,
                };
                shadow.precise_vertex = swan_pgxp_record;   // the Precise Vertices row turns them on and off
                shadow.precise_wanted = swan_pgxp_wanted;
                shadow.busy = swan_busy;
                swan_set_hud_marks(hw_hud_marked);   // widescreen 2D placement (the game marks its HUD packets)
                swan_set_hud_keep(hw_hud_keep);      // and the 4:3 ranges of its edge fill
                hw_set_gpu_shadow(&shadow);
            } else {
                Fatal("The hardware renderer did not start. Choose Renderer: Software in the settings (F1).");
                g_game_stopped = 1;
                return nullptr;
            }
        }
        PsxExeInfo exe;
        if (psx_load_exe(g_args.exe.c_str(), &exe)) {
            Fatal("The game's executable could not be loaded (" + g_args.exe + ").");
            g_game_stopped = 1;
            return nullptr;
        }
        bios_init();
        psx_run_exe(&exe, 0x801FFFF0u);
        fprintf(stderr, "[host] the game returned\n");
        g_game_stopped = 1;
        g_quit = 1;
        return nullptr;
    }

    // ------------------------------------------------------------ the main thread
    SDL_Window *g_window;

    void SetFullscreen(int on)
    {
        SDL_SetWindowFullscreen(g_window, on != 0);
    }

    void ShowFatal()
    {
        std::lock_guard<std::mutex> l(g_fatal_lock);
        // a timed test run (NFSC_EXIT_AFTER) logs it only: a modal box would wait for a click that never comes
        if (!g_fatal.empty() && !getenv("NFSC_EXIT_AFTER"))
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, g_title.c_str(), g_fatal.c_str(), g_window);
    }

    void ParseArgs(int argc, char **argv)
    {
        int pos = 0;
        g_args.exe = getenv("NFSC_EXE") ? getenv("NFSC_EXE") : g_game + "/game.exe";
        g_args.disc = getenv("NFSC_DISC") ? getenv("NFSC_DISC") : g_game + "/disc.cue";
        g_args.card = g_saves + "/memcard0.mcr";   // created blank and formatted by the hardware layer if missing
        for (int i = 1; i < argc; i++) {
            const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : nullptr;
            if (!strcmp(a, "--exe") && v) { g_args.exe = v; i++; }
            else if (!strcmp(a, "--disc") && v) { g_args.disc = v; i++; }
            else if (!strcmp(a, "--card") && v) { g_args.card = v; i++; }
            else if (!strcmp(a, "--upscale") && v) { g_args.upscale = std::max(1, std::min(8, atoi(v))); i++; }
            else if (a[0] != '-' && pos == 0) { g_args.exe = a; pos++; }
            else if (a[0] != '-' && pos == 1) { g_args.disc = a; pos++; }
            else if (!strncmp(a, "-psn_", 5)) {}           // Finder's launch argument
            else fprintf(stderr, "[host] ignoring argument %s\n", a);
        }
    }
}

// ================================================================ the C API

extern "C" {

int host_add_option(const OverlayOption *opt)
{
    if (g_started || !opt)
        return -1;
    g_user.push_back(*opt);
    return 0;
}

void host_set_about(const char *const *lines) { g_about_extra = lines; }

const char *host_dir(const char *which)
{
    if (!which) return nullptr;
    if (!strcmp(which, "root")) return g_root.c_str();
    if (!strcmp(which, "game")) return g_game.c_str();
    if (!strcmp(which, "player")) return g_player.c_str();
    if (!strcmp(which, "saves")) return g_saves.c_str();
    if (!strcmp(which, "logs")) return g_logs.c_str();
    if (!strcmp(which, "cache")) return g_cache.c_str();
    return nullptr;
}

int host_fast_forward(void) { return g_ff.load(); }
uint64_t host_now_ns(void) { return NowNs(); }
void host_request_quit(void) { g_quit = 1; }

static std::atomic<uint64_t> g_fps_bits;
void host_get_stats(HostStats *out)
{
    out->game_frames = g_frames;
    out->audio_underruns = g_underruns;
    out->audio_drops = g_drops;
    uint64_t b = g_fps_bits;
    memcpy(&out->fps, &b, sizeof b);
}

// ---- the overlay's host part (main thread)
void overlay_host_fullscreen(int on) { SetFullscreen(on); }
void overlay_host_quit(void) { g_quit = 1; }

// ---- the overlay's tables
const OverlayOption *overlay_game_options(int *count)
{
    *count = (int)g_table.size();
    return g_table.data();
}

const char *overlay_game_title(void) { return g_title.c_str(); }

const char *const *overlay_game_about(void)
{
    static std::vector<const char *> lines;
    if (lines.empty()) {
        static const char *const own[] = {
            "Free software under the GPL-3.0-or-later, with no warranty. See NOTICE for the projects it is built on.",
            "Unofficial fan project. Your own disc, built on your Mac.",
        };
        static std::string head = g_title + " for Mac v" NFSC_PORT_VERSION " (" NFSC_PORT_COMMIT "), built " __DATE__ ", macOS arm64";
        lines.push_back(head.c_str());
        for (const char *l : own)
            lines.push_back(l);
        for (const char *const *e = g_about_extra; e && *e; e++)
            lines.push_back(*e);
        lines.push_back(nullptr);
    }
    return lines.data();
}

// ---- the callbacks of psx_hw.h (game thread)
void host_video_frame(const uint32_t *pixels, int w, int h, int pitch_px)
{
    if (g_quit.load())
        GameExit();
    {   // tests: NFSC_TRACE_AUDIO also logs fields that came more than 40 ms after the last one
        static uint64_t last;
        const uint64_t t = NowNs();
        if (last && t - last > 40000000ull && getenv("NFSC_TRACE_AUDIO"))
            fprintf(stderr, "[host] slow field %llu: %.1f ms after the last (emulated %lld cycles)\n",
                    (unsigned long long)g_frames.load(), (t - last) / 1e6, (long long)hw_field_end_cycles);
        last = t;
    }
    Slot &s = g_slot[g_back];
    s.px.resize((size_t)w * h);
    for (int y = 0; y < h; y++)
        memcpy(&s.px[(size_t)y * w], pixels + (size_t)y * pitch_px, (size_t)w * 4);
    s.w = w;
    s.h = h;
    s.wide = hw_widescreen();
    s.n = g_frames.load() + 1;
    s.refresh = g_vs_locked.load() ? g_field_refresh : 0;
    s.ho = hw_handover_id();
    s.seq = swan_enabled() ? swan_published_seq() : 0;
    s.newpic = hw_handover_fresh;
    if (getenv("NFSC_LATENCY") && !g_lat_resp_ns.load()) {
        uint64_t hsh = FrameHash(pixels, w, h, pitch_px);
        if (!g_lat_read_ns.load())
            g_lat_base_hash = hsh;      // the picture before the game saw the press
        else if (hsh != g_lat_base_hash) {
            g_lat_resp_frame = g_frames.load() + 1;
            g_lat_resp_ns = NowNs();
        }
    }
    {
        std::lock_guard<std::mutex> l(g_slot_lock);
        std::swap(g_back, g_ready);
        g_fresh = true;
    }
    g_fresh_cv.notify_all();
    g_frames++;
    // Tests: NFSC_FIELD_DUMP=<file> appends every field's picture (software renderer) as 160x120 grey bytes, the game's
    // exact output per field with no presentation or screen capture in between (motion checks).
    static FILE *field_dump = getenv("NFSC_FIELD_DUMP") ? fopen(getenv("NFSC_FIELD_DUMP"), "wb") : nullptr;
    if (field_dump && pixels && w > 0 && h > 0) {
        uint8_t g[160 * 120];
        for (int y = 0; y < 120; y++)
            for (int x = 0; x < 160; x++) {
                const uint32_t c = pixels[(size_t)(y * h / 120) * pitch_px + (size_t)(x * w / 160)];
                g[y * 160 + x] = (uint8_t)(((c & 0xff) + (c >> 8 & 0xff) * 2 + (c >> 16 & 0xff)) / 4);
            }
        fwrite(g, 1, sizeof g, field_dump);
    }
    static const bool trace_fields = getenv("NFSC_TRACE_PRESENT") != nullptr;
    if (trace_fields)
        fprintf(stderr, "field %llu flips %llu hash %016llx\n", (unsigned long long)g_frames.load(),
                (unsigned long long)hw_display_flips, pixels ? (unsigned long long)FrameHash(pixels, w, h, pitch_px) : 0ull);
    // Pace after handing the frame over: the pad was read at the start of this field, so the picture goes out as soon
    // as it exists (pacing first held it up to a field, about 14 ms of input latency).
    // NFSC_TRACE_LOAD=1: every 60 fields, the host time spent per field outside the pacing wait (emulation plus
    // rendering; above 16.7 ms the game falls behind the display) and the game's display flips so far.
    static uint64_t work_t0, work_max, work_sum, work_n;
    static const bool trace_load = getenv("NFSC_TRACE_LOAD") != nullptr;
    if (trace_load) {
        const uint64_t t = NowNs();
        if (work_t0) { const uint64_t w = t - work_t0; work_sum += w; work_max = std::max(work_max, w); }
        if (++work_n == 60) {
            fprintf(stderr, "[load] frame %llu: work avg %.1f ms max %.1f ms flips %llu\n", (unsigned long long)g_frames.load(),
                    work_sum / 60e6, work_max / 1e6, (unsigned long long)hw_display_flips);
            work_n = work_sum = work_max = 0;
        }
    }
    PauseForOverlay();
    Pace();
    if (trace_load) work_t0 = NowNs();
}

// 120 fps (psx_hw.h hw_present_mid): only when each field shows for two refreshes (a 120 Hz display, locked for 1 s).
int host_mid_wanted(void)
{
    return s_vsync.load() && !g_ff.load() && g_vs_locked.load() && g_vs_k.load() == 2 && g_vs_steady.load() >= 60;
}

// The hardware renderer has just published the picture on display in the middle of a field: shown one refresh before
// the field's own picture (refresh - 1 + lead). Not waited for: the presenter takes it before the field's own slot.
void host_video_mid(void)
{
    if (!swan_enabled())
        return;
    {
        std::lock_guard<std::mutex> l(g_slot_lock);
        if (g_mid.pending)
            g_mid_dropped++;
        g_mid.ho = hw_handover_id();
        g_mid.seq = swan_published_seq();
        g_mid.wide = hw_widescreen();
        g_mid.refresh = g_vs_locked.load() && g_field_refresh ? g_field_refresh - 1 : 0;
        g_mid.pending = true;
    }
    g_fresh_cv.notify_all();
}

void host_audio_samples(const int16_t *stereo, int frames)
{
    if (g_quit.load())
        GameExit();
    if (!g_audio || frames <= 0)
        return;
    if (g_ff.load())
        return;                                 // fast forward has no sound
    if (g_frames.load() == 0)
        return;     // before the first frame: the CD spin-up second runs unpaced and would fill the queue at once
    int queued = SDL_GetAudioStreamQueued(g_audio) / 4;
    if (!g_audio_primed || queued == 0) {       // the first push, or the queue ran dry: rebuild the cushion with silence
        if (g_audio_primed) {
            g_underruns++;
            if (getenv("NFSC_TRACE_AUDIO"))
                fprintf(stderr, "[host] audio underrun at frame %llu t=%.3f s\n", (unsigned long long)g_frames.load(), NowNs() / 1e9);
        }
        g_audio_primed = true;
        std::vector<int16_t> silence((size_t)(kTargetFrames - std::min(frames, kTargetFrames)) * 2, 0);
        if (!silence.empty())
            SDL_PutAudioStreamData(g_audio, silence.data(), (int)(silence.size() * 2));
        queued = (int)silence.size() / 2;
    }
    if (queued + frames > kMaxFrames) {         // the game is ahead of the speakers: drop, no pitch change
        // Back to the target in one cut: dropping single packets would keep the queue at the cap and drop again on
        // every bit of jitter.
        SDL_ClearAudioStream(g_audio);
        g_audio_primed = false;
        g_drops++;
        if (getenv("NFSC_TRACE_AUDIO"))
            fprintf(stderr, "[host] audio drop at frame %llu (queued %d + %d) t=%.3f s\n", (unsigned long long)g_frames.load(), queued, frames, NowNs() / 1e9);
        return;
    }
    // Playback speed follows the queue (averaged over about a second): 5 % of the queue's distance from its target, at
    // most 2 %; above the target the stream plays faster, below it slower. Locked to a 60.00 Hz display the game makes 0.29 % more sound than real time; this
    // takes it up without drops (a pitch change of 0.05 semitones).
    static double avg_queued = kTargetFrames;
    avg_queued += (queued - avg_queued) / 60.0;
    const double ratio = std::max(0.98, std::min(1.02, 1.0 + 0.05 * (avg_queued - kTargetFrames) / kTargetFrames));
    SDL_SetAudioStreamFrequencyRatio(g_audio, (float)ratio);
    static const bool trace_audio = getenv("NFSC_TRACE_AUDIO") != nullptr;
    static int trace_n;
    if (trace_audio && ++trace_n % 60 == 0)
        fprintf(stderr, "[host] audio queue %d avg %.0f ratio %.4f frames %d at frame %llu\n", queued, avg_queued, ratio, frames,
                (unsigned long long)g_frames.load());
    // Master Volume, applied here (not as the stream's gain) so the samples that go to the device are the ones the
    // test tap records. tests: NFSC_AUDIO_TAP=<path> appends them as raw 16-bit stereo at 44.1 kHz.
    static std::vector<int16_t> out;
    out.resize((size_t)frames * 2);
    const int vol = s_volume.load();
    for (size_t k = 0; k < out.size(); k++)
        out[k] = (int16_t)((int32_t)stereo[k] * vol / 100);
    static FILE *tap = getenv("NFSC_AUDIO_TAP") ? fopen(getenv("NFSC_AUDIO_TAP"), "wb") : nullptr;
    if (tap)
        fwrite(out.data(), 4, (size_t)frames, tap);
    SDL_PutAudioStreamData(g_audio, out.data(), frames * 4);
}

uint16_t host_pad_buttons(int port)
{
    if (port < 0 || port > 1 || overlay_input_blocked())
        return 0;
    // Test hook: NFSC_PAD_SCRIPT="frame:hexbuttons,..." holds those buttons on port 0 from that game frame on
    // (same format as the headless host's --pad). Merged with the real pad.
    static const char *script = getenv("NFSC_PAD_SCRIPT");
    uint16_t scripted = 0;
    if (script && port == 0) {
        unsigned long long now = g_frames;
        for (const char *p = script; *p;) {
            char *end;
            unsigned long long f = strtoull(p, &end, 10);
            if (*end != ':' || f > now) break;
            scripted = (uint16_t)strtoul(end + 1, &end, 16);
            p = *end == ',' ? end + 1 : end;
        }
    }
    uint16_t v = (uint16_t)(g_pad[port].load() | scripted);
    if (port == 0 && v && g_lat_press_ns.load() && !g_lat_read_ns.load())
        g_lat_read_ns = NowNs();
    return v;
}

static int g_negcon_gas = 1;
void host_set_negcon_gas(int button) { g_negcon_gas = button == 2 ? 2 : 1; }
void host_offer_analog_pad(void) { g_pad_types = 3; }

int host_pad_analog(int port, uint8_t a[4])
{
    const int type = s_padtype.load() == 1 ? 2 : s_padtype.load() == 2 ? 1 : 0;   // kPadType order -> psx_hw.h type
    if (port < 0 || port > 1 || !type)
        return 0;
    uint32_t ax = g_axes[port].load();
    uint16_t tr = g_trig[port].load();
    const uint16_t b = host_pad_buttons(port);
    if (overlay_input_blocked()) {
        ax = 0x80808080u;
        tr = 0;
    }
    // Test hook: NFSC_AXIS_SCRIPT="frame:lx/ly/lt/rt[/rx/ry],..." (decimal 0..255) sets port 0's sticks and triggers from
    // that game frame on.
    static const char *script = getenv("NFSC_AXIS_SCRIPT");
    if (script && port == 0) {
        const unsigned long long now = g_frames;
        for (const char *p = script; *p;) {
            char *end;
            unsigned long long f = strtoull(p, &end, 10);
            if (*end != ':' || f > now) break;
            unsigned v[6] = { 128, 128, 0, 0, 128, 128 };
            for (int i = 0; i < 6 && (*end == ':' || *end == '/'); i++)
                v[i] = (unsigned)strtoul(end + 1, &end, 10) & 255;
            ax = v[0] | v[1] << 8 | v[4] << 16 | v[5] << 24;
            tr = (uint16_t)(v[2] | v[3] << 8);
            p = *end == ',' ? end + 1 : end;
        }
    }
    const uint8_t lx = (uint8_t)ax, ly = (uint8_t)(ax >> 8), rx = (uint8_t)(ax >> 16), ry = (uint8_t)(ax >> 24);
    if (type == 1) {
        a[0] = rx; a[1] = ry; a[2] = lx; a[3] = ly;
        return 1;
    }
    // NeGcon: twist from the left stick (or full twist from Left/Right); the game's accelerator (I or II,
    // host_set_negcon_gas) from the right trigger, the other from the left trigger; Cross is I and Square II as on the
    // keyboard; L from L1.
    int twist = lx;
    if (b & Left) twist = 0;
    if (b & Right) twist = 255;
    const uint8_t rt = (uint8_t)(tr >> 8), lt = (uint8_t)tr;
    const bool gas_is_ii = g_negcon_gas == 2;
    a[0] = (uint8_t)twist;
    a[1] = (b & Cross) ? 255 : (gas_is_ii ? lt : rt);
    a[2] = (b & Square) ? 255 : (gas_is_ii ? rt : lt);
    a[3] = (b & L1) ? 255 : 0;
    return 2;
}

// ================================================================ host_main

int host_main(int argc, char **argv, const char *game_title)
{
    g_title = game_title ? game_title : "Game";
    if (!MakeDirs(g_title.c_str())) {
        fprintf(stderr, "[host] cannot make the player folder\n");
        return 1;
    }
    RedirectLog();
    if (chdir(g_player.c_str()) != 0)
        fprintf(stderr, "[host] cannot enter %s\n", g_player.c_str());
    fprintf(stderr, "[host] %s, player folder %s\n", g_title.c_str(), g_root.c_str());
    if (!g_migrate_note.empty())
        fprintf(stderr, "%s\n", g_migrate_note.c_str());
    ParseArgs(argc, argv);

    g_started = true;
    BuildTable();
    overlay_settings_load();
    StateFromEnv();

    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    SDL_SetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES, "512");
    SDL_SetHint(SDL_HINT_APP_NAME, g_title.c_str());
    HoldLatencyCriticalActivity();
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD | SDL_INIT_EVENTS)) {
        fprintf(stderr, "[host] SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    VirtualPadAttach();
    SDL_WindowFlags flags = SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;
    if (EnvChoice("NFSC_FULLSCREEN", k01, 2, 0))
        flags |= SDL_WINDOW_FULLSCREEN;
    int win_w = 960, win_h = 720;   // tests: NFSC_WINDOW_SIZE=WxH (points)
    if (const char *ws = getenv("NFSC_WINDOW_SIZE"))
        if (sscanf(ws, "%dx%d", &win_w, &win_h) != 2 || win_w < 320 || win_h < 240)
            win_w = 960, win_h = 720;
    g_window = SDL_CreateWindow(g_title.c_str(), win_w, win_h, flags);
    if (!g_window) {
        fprintf(stderr, "[host] window: %s\n", SDL_GetError());
        return 1;
    }
    if (!vkr_init(g_window)) {
        g_fatal = "Vulkan (MoltenVK) did not start. See the log.";
        ShowFatal();
        return 1;
    }
    overlay_init(g_window);

    SDL_AudioSpec spec = { SDL_AUDIO_S16, 2, kRate };
    g_audio = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
    if (g_audio) {
        SDL_ResumeAudioStreamDevice(g_audio);
    } else
        fprintf(stderr, "[host] no audio: %s\n", SDL_GetError());

    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 64u << 20);
    if (pthread_create(&g_thread, &attr, GameMain, nullptr) != 0) {
        fprintf(stderr, "[host] cannot start the game thread\n");
        return 1;
    }

    const double exit_after = getenv("NFSC_EXIT_AFTER") ? atof(getenv("NFSC_EXIT_AFTER")) : 0;
    const uint64_t t_start = NowNs();
    uint64_t fps_t = t_start, fps_n = 0, log_t = t_start, mouse_t = t_start;
    bool cursor_shown = true;
    while (!g_quit.load()) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_EVENT_MOUSE_MOTION || e.type == SDL_EVENT_MOUSE_BUTTON_DOWN)
                mouse_t = NowNs();
            if (e.type == SDL_EVENT_QUIT || e.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) {
                g_quit = 1;
                continue;
            }
            if (e.type == SDL_EVENT_GAMEPAD_ADDED) {
                if (SDL_Gamepad *g = SDL_OpenGamepad(e.gdevice.which)) {
                    g_pads.push_back(g);
                    fprintf(stderr, "[host] controller: %s\n", SDL_GetGamepadName(g));
                }
                continue;
            }
            if (e.type == SDL_EVENT_GAMEPAD_REMOVED) {
                SDL_Gamepad *g = SDL_GetGamepadFromID(e.gdevice.which);
                for (size_t i = 0; i < g_pads.size(); i++)
                    if (g_pads[i] == g)
                        g_pads.erase(g_pads.begin() + (long)i--);
                if (g) {
                    fprintf(stderr, "[host] controller removed\n");
                    SDL_CloseGamepad(g);
                }
                continue;
            }
            if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat &&
                ((e.key.scancode == SDL_SCANCODE_F && (e.key.mod & SDL_KMOD_GUI)) ||
                 ((e.key.scancode == SDL_SCANCODE_RETURN || e.key.scancode == SDL_SCANCODE_KP_ENTER) && (e.key.mod & SDL_KMOD_ALT)))) {
                SetFullscreen(!(SDL_GetWindowFlags(g_window) & SDL_WINDOW_FULLSCREEN));
                continue;
            }
            if (overlay_event(&e))
                continue;
        }
        overlay_main_tick();
        // The mouse pointer shows while it moves or the menu is open; 2 s still: hidden.
        bool want_cursor = overlay_is_open() || NowNs() - mouse_t < 2000000000ull;
        if (want_cursor != cursor_shown) {
            want_cursor ? SDL_ShowCursor() : SDL_HideCursor();
            cursor_shown = want_cursor;
        }
        PublishPad();

        static int last_wide;
        // the next picture, if the game made one since the last refresh: the mid-field one (120 fps) or the field's
        // slot, the older first
        const uint32_t *px = nullptr;
        int w = 0, h = 0;
        uint64_t cur_refresh = 0, cur_ho = 0, cur_seq = 0, cur_n = 0;
        int cur_wide = 0, cur_new = 0;
        {
            static const uint32_t mid_px = 0;   // a mid picture has no pixels: the presenter shows the hardware one
            std::lock_guard<std::mutex> l(g_slot_lock);
            if (g_mid.pending && (!g_fresh || g_mid.ho < g_slot[g_ready].ho)) {
                g_mid.pending = false;
                px = &mid_px;
                w = h = 1;
                cur_refresh = g_mid.refresh; cur_ho = g_mid.ho; cur_seq = g_mid.seq; cur_wide = g_mid.wide; cur_new = 1;
            } else if (g_fresh) {
                std::swap(g_front, g_ready);
                g_fresh = false;
                const Slot &f = g_slot[g_front];
                px = f.px.data();
                w = f.w;
                h = f.h;
                cur_refresh = f.refresh; cur_ho = f.ho; cur_seq = f.seq; cur_wide = f.wide; cur_new = f.newpic; cur_n = f.n;
            }
        }
        // The FPS readout, twice a second: new pictures presented (real and in-between, the game's flips and the
        // mid-field ones), at most one per hand-over, so never more than the display shows. Until 2026-12-08 it counted
        // the game's display-start writes: a pause menu that flips many times a field read 436-1546.
        static unsigned long long pics_shown;
        if (px && cur_new)
            pics_shown++;
        uint64_t now = NowNs();
        if (now - fps_t >= 500000000ull) {
            unsigned long long n = pics_shown;
            double fps = (double)(n - fps_n) * 1e9 / (double)(now - fps_t);
            uint64_t b;
            memcpy(&b, &fps, sizeof b);
            g_fps_bits = b;
            static const bool trace = getenv("NFSC_TRACE_PICTURES") != nullptr;
            static unsigned long long flips_n;
            if (trace)      // the readout, and what the readout before 2026-12-08 showed (display-start writes)
                fprintf(stderr, "fps t %.3f readout %.1f flips/s %.1f mid-dropped %llu\n", now / 1e6, fps,
                        (double)(hw_display_flips - flips_n) * 1e9 / (double)(now - fps_t), g_mid_dropped.load());
            flips_n = hw_display_flips;
            fps_n = n;
            fps_t = now;
        }
        // Test hook: NFSC_TEST_SET="frame:key=value,key=value;+ms:...;..." changes settings rows (settings.ini keys and
        // values) at those game frames, or "+ms" after the previous entry by the clock, as the overlay does (not saved;
        // under the queue lock, as overlay_present_vulkan).
        static const char *test_set = getenv("NFSC_TEST_SET");
        static int test_next;
        static uint64_t test_last_ns;
        int test_i = 0;
        for (const char *p = test_set; p && *p; test_i++) {
            const bool rel = *p == '+';
            const uint64_t at = strtoull(rel ? p + 1 : p, nullptr, 10);
            const char *colon = strchr(p, ':'), *end = strchr(p, ';');
            if (!end) end = p + strlen(p);
            if (test_i == test_next && colon && colon < end &&
                (rel ? NowNs() - test_last_ns >= at * 1000000ull : g_frames >= at)) {
                test_next++;
                test_last_ns = NowNs();
                std::string kvs(colon + 1, end);
                for (size_t s = 0; s < kvs.size();) {
                    size_t c = kvs.find(',', s);
                    if (c == std::string::npos) c = kvs.size();
                    std::string kv = kvs.substr(s, c - s), k = kv.substr(0, kv.find('=')), v = kv.substr(kv.find('=') + 1);
                    for (const OverlayOption &o : g_table)
                        for (int i = 0; o.key && o.apply && i < o.n; i++)
                            if (k == o.key && v == o.values[i]) {
                                fprintf(stderr, "[host] test: frame %llu %s=%s\n", (unsigned long long)g_frames.load(), o.key, o.values[i]);
                                if (swan_enabled()) swan_queue_lock();
                                o.apply(i, 0);
                                if (swan_enabled()) swan_queue_unlock();
                            }
                    s = c + 1;
                }
                break;
            }
            p = *end ? end + 1 : end;
        }
        char fps_text[32] = "";
        if (s_fps.load()) {
            double fps;
            uint64_t b = g_fps_bits;
            memcpy(&fps, &b, sizeof b);
            snprintf(fps_text, sizeof fps_text, "%.1f FPS", fps);
        }
        // Test hook: NFSC_SHOT_FRAMES="n,n,..." writes the window at those game frames to NFSC_SHOT_DIR/frame_<n>.bmp
        // (same frames with different settings give A/B pairs).
        static const char *shot_frames = getenv("NFSC_SHOT_FRAMES"), *shot_dir = getenv("NFSC_SHOT_DIR");
        char shot[1024];
        const char *shot_path = nullptr;
        if (px && cur_n && shot_frames && shot_dir) {
            char key[32];
            snprintf(key, sizeof key, ",%llu,", (unsigned long long)cur_n);
            std::string list = std::string(",") + shot_frames + ",";
            if (list.find(key) != std::string::npos) {
                snprintf(shot, sizeof shot, "%s/frame_%llu.bmp", shot_dir, (unsigned long long)cur_n);
                shot_path = shot;
            }
        }
        VkrParams p = { s_aspect, s_filter, s_crt, s_vsync, s_sharpen, s_bloom, s_color, shot_path,
                        px ? cur_wide : last_wide, fps_text[0] ? fps_text : nullptr };
        p.pic_seq = cur_seq;
        p.trace_ho = px ? cur_ho : 0;
        p.fxaa = s_fxaa; p.vignette = s_vignette;
        p.chroma = s_chroma; p.grain = s_grain; p.deband = s_deband; p.flare = s_flare;
        p.brightness = s_bright - 3; p.contrast = s_contrast - 3; p.saturation = s_sat - 3; p.gamma = s_gamma - 3;
        if (px) last_wide = cur_wide;
        // Locked: a new picture is shown on a fixed refresh after the one its field started on (NFSC_PRESENT_LEAD,
        // default: refreshes per field), through VK_GOOGLE_display_timing, so the time it took to make does not move
        // it. Without that, a picture finished near a refresh showed one refresh early or late now and then (about one
        // in seven at 120 Hz, measured with the display's own present times).
        // When pictures still reach the screen late (more than 5 % of 120 timed presents a refresh later than the others,
        // from the display's own present times: vkr_present_feedback), the lead grows by one refresh: the picture is made
        // in time but the GPU work behind it does not finish by then. Measured 2026-12-06, NFS II at 60 fps with the
        // hardware renderer at 4x + xBR + MSAA 2x, 120 Hz: the present call came 22 ms early, yet 37 % of pictures showed
        // a refresh late, so the next one followed one refresh after it (8 and 25 ms instead of 16.7: a jerk many times a
        // second); 3.5 % at a lead of 3. xBR was most of the cost (13 % without it, 0.3 % without xBR and MSAA); the post
        // passes and the window size made no difference. NFSC_PRESENT_LEAD=<n> fixes the lead (tests).
        static int lead_extra, lead_k;
        static unsigned fb_shown, fb_late;
        if (g_vs_k.load() != lead_k) { lead_k = g_vs_k.load(); lead_extra = 0; fb_shown = fb_late = 0; }
        static const int lead_env = getenv("NFSC_PRESENT_LEAD") ? atoi(getenv("NFSC_PRESENT_LEAD")) : -1;
        if (px && cur_refresh && g_vs_k.load() && g_vs_tick_ns.load()) {
            const int64_t lead = lead_env >= 0 ? lead_env : g_vs_k.load() + lead_extra;
            const int64_t ahead = (int64_t)(cur_refresh + lead) - (int64_t)g_vs_tick_n.load();
            p.present_at = (unsigned long long)((int64_t)g_vs_tick_ns.load() + ahead * (int64_t)g_vs_period.load());
        }
        // Locked at two or more refreshes per field (120 Hz), only new pictures are presented: the in-between presents
        // repeated the same picture and its post-processing and queued behind the hardware renderer's work, so with heavy
        // settings the presenter missed refreshes (94 of 120 a second, measured). Between pictures it waits for the next
        // one. The overlay, while open, is presented every refresh.
        static const bool present_all = getenv("NFSC_PRESENT_ALL") != nullptr;   // tests: present every refresh
        const bool skip = !present_all && !px && g_vs_locked.load() && g_vs_k.load() >= 2 && s_vsync.load() && !overlay_is_open();
        if (skip) {
            std::unique_lock<std::mutex> l(g_slot_lock);
            g_fresh_cv.wait_for(l, std::chrono::milliseconds(4), [] { return g_fresh || g_mid.pending; });
        } else {
            vkr_frame(px, w, h, p);
            unsigned shown, late;
            vkr_present_feedback(&shown, &late);
            fb_shown += shown;
            fb_late += late;
            if (fb_shown >= 120) {
                if (fb_late * 20 > fb_shown && lead_extra < 1 && lead_env < 0) {
                    lead_extra = 1;
                    fprintf(stderr, "[host] %u of %u pictures reached the screen late: shown one refresh later\n", fb_late, fb_shown);
                }
                fb_shown = fb_late = 0;
            }
        }
        static const bool by_present = getenv("NFSC_LOCK_BY_PRESENT") != nullptr;
        if (by_present && !skip && s_vsync.load()) {
            static int64_t presents;
            const uint64_t keep = g_vs_period.load();
            RefreshTick(++presents, keep, 0);
        }
        static uint64_t follow_t;
        if (now - follow_t > 1000000000ull) {
            follow_t = now;
            FollowDisplay(g_window);
        }
        // Test hook: NFSC_TRACE_PRESENT=1 prints, per refresh, the time after the present, the game frame and the game's
        // picture count (display start writes) then, so held and skipped pictures can be counted.
        static const bool trace_present = getenv("NFSC_TRACE_PRESENT") != nullptr;
        if (trace_present && !skip)
            fprintf(stderr, "present %.3f frame %llu flips %llu hash %016llx lock %d period %.3f refresh %llu\n", NowNs() / 1e6,
                    (unsigned long long)g_frames.load(), (unsigned long long)hw_display_flips,
                    px ? (unsigned long long)FrameHash(px, w, h, w) : 0ull, g_vs_k.load(), g_vs_period.load() / 1e6,
                    (unsigned long long)g_vs_n.load());
        if (px && cur_n && g_lat_resp_ns.load() && cur_n >= g_lat_resp_frame.load()) {
            uint64_t t = NowNs(), p0 = g_lat_press_ns, r = g_lat_read_ns, q = g_lat_resp_ns;
            fprintf(stderr, "[host] latency: press -> game reads %.1f ms -> changed picture %.1f ms -> presented %.1f ms "
                    "(total %.1f ms, plus the display queue)\n", (r - p0) / 1e6, (q - r) / 1e6, (t - q) / 1e6, (t - p0) / 1e6);
            g_lat_resp_ns = 0;
            g_lat_resp_frame = UINT64_MAX;
        }
        if (!s_vsync.load())
            SDL_Delay(1);       // no vsync: do not spin
        if (now - log_t > 10000000000ull && (g_underruns || g_drops)) {
            log_t = now;
            fprintf(stderr, "[host] audio: %llu underruns, %llu dropped packets\n", (unsigned long long)g_underruns,
                    (unsigned long long)g_drops);
        }
        if (exit_after > 0 && (double)(now - t_start) * 1e-9 >= exit_after) {
            fprintf(stderr, "[host] NFSC_EXIT_AFTER reached\n");
            g_quit = 1;
        }
    }

    StopDisplayLink();
    ShowFatal();
    // the game thread leaves at its next callback; if it is busy, it is not waited for for long
    for (int i = 0; i < 100 && !g_game_stopped.load(); i++)
        SDL_Delay(10);
    const bool stopped = g_game_stopped.load() != 0;
    fprintf(stderr, "[host] leaving: %llu game frames, %llu audio underruns, %llu dropped packets\n",
            (unsigned long long)g_frames, (unsigned long long)g_underruns, (unsigned long long)g_drops);
    fflush(stderr);
    if (stopped)
        pthread_join(g_thread, nullptr);
    vkr_shutdown(stopped);
    if (g_audio)
        SDL_DestroyAudioStream(g_audio);
    for (SDL_Gamepad *g : g_pads)
        SDL_CloseGamepad(g);
    SDL_DestroyWindow(g_window);
    SDL_Quit();
    if (!stopped) {
        fflush(stdout);
        _exit(g_exit_code);
    }
    return g_exit_code;
}

}   // extern "C"
