// SPDX-License-Identifier: MIT
#include "settings.h"

#include <cctype>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <vector>

#include "core/overlay_core.h"
#include "gpu.h"
#include "input/input_map.h"
#include "overlay.h"
#include "psx_hw.h"

HostSettings host_settings;
static HostSettings &S = host_settings;

ps1::Look host_look()
{
    ps1::Look l;
    l.aspect = S.aspect, l.filter = S.filter, l.crt = S.crt, l.vsync = S.vsync, l.fxaa = S.fxaa;
    l.sharpen = S.sharpen, l.bloom = S.bloom, l.colour = S.colour, l.vignette = S.vignette, l.chroma = S.chroma, l.grain = S.grain, l.deband = S.deband, l.flare = S.flare;
    l.brightness = S.brightness - 3, l.contrast = S.contrast - 3, l.saturation = S.saturation - 3, l.gamma = S.gamma - 3, l.warmth = S.warmth - 3;
    return l;
}

const PadTarget PAD_TARGETS[10] = {{"Cross", 1u << 14}, {"Circle", 1u << 13}, {"Square", 1u << 15}, {"Triangle", 1u << 12}, {"L1", 1u << 10},
                                   {"R1", 1u << 11}, {"L2", 1u << 8}, {"R2", 1u << 9}, {"Start", 1u << 3}, {"Select", 1u << 0}};

namespace
{
template <std::atomic<int> HostSettings::*value> void keep(int c, int) { S.*value = c; }
template <std::atomic<int> HostSettings::*value> void keep_gpu(int c, int start) { S.*value = c; if (!start) gpu_settings_changed(); }

void set_window(int c, int start)
{
    S.fullscreen = c;
    if (!start) overlay_request(c ? OVERLAY_REQ_FULLSCREEN_ON : OVERLAY_REQ_FULLSCREEN_OFF, nullptr);
}
const int SCALES[] = {1, 2, 3, 4, 5, 6, 8}, SAMPLES[] = {1, 2, 4};
void set_scale(int c, int start) { S.scale = SCALES[c]; if (!start) gpu_settings_changed(); }
void set_samples(int c, int start) { S.samples = SAMPLES[c]; if (!start) gpu_settings_changed(); }
void set_software(int c, int start) { if (start) S.software = !c; }
void set_volume(int c, int) { S.volume = c * 10; }
void set_dead_zone(int c, int) { S.dead_zone = c * 5; overlay_set_dead_zone((float)c * 0.05f); }
void set_trigger_zone(int c, int) { overlay_set_trigger_zone((float)c * 0.05f); }
int fps_on() { return S.fps_counter; }
int negcon_on() { return S.pad == PAD_NEGCON; }
template <int i> void set_button(int c, int) { S.button[i] = c; }

const char *const OFF_ON[] = {"Off", "On"}, *const ZERO_ONE[] = {"0", "1"};
const char *const WINDOW[] = {"Window", "Full Screen"};
const char *const ASPECT[] = {"4:3", "Stretch", "Integer Scale"}, *const ASPECT_V[] = {"4:3", "stretch", "integer"};
const char *const RENDERER[] = {"Software", "Hardware (Metal)"}, *const RENDERER_V[] = {"software", "hardware"};
const char *const SCALE[] = {"1x (Original)", "2x", "3x", "4x", "5x", "6x", "8x"}, *const SCALE_V[] = {"1", "2", "3", "4", "5", "6", "8"};
const char *const TEXTURES[] = {"Nearest (Original)", "Bilinear", "JINC2", "xBR"}, *const TEXTURES_V[] = {"nearest", "bilinear", "jinc2", "xbr"};
const char *const MSAA[] = {"Off", "2x", "4x"}, *const MSAA_V[] = {"1", "2", "4"};
const char *const FILTER[] = {"Nearest", "Bilinear", "Sharp Bilinear"}, *const FILTER_V[] = {"nearest", "bilinear", "sharp"};
const char *const LEVEL[] = {"Off", "Low", "Medium", "High"}, *const LEVEL_V[] = {"0", "1", "2", "3"};
const char *const STYLE[] = {"Original", "Vivid", "Warm", "Cool", "Cinematic"}, *const STYLE_V[] = {"original", "vivid", "warm", "cool", "cinematic"};
const char *const STEP[] = {"-3", "-2", "-1", "0 (Original)", "+1", "+2", "+3"}, *const STEP_V[] = {"-3", "-2", "-1", "0", "1", "2", "3"};
const char *const CRT[] = {"Off", "Scanlines", "Scanlines and mask"}, *const CRT_V[] = {"0", "1", "2"};
const char *const PERCENT[] = {"0%", "10%", "20%", "30%", "40%", "50%", "60%", "70%", "80%", "90%", "100%"};
const char *const PERCENT_V[] = {"0", "10", "20", "30", "40", "50", "60", "70", "80", "90", "100"};
const char *const PAD[] = {"Digital Pad", "NeGcon (analog steering)", "Analog Pad (DualShock)"}, *const PAD_V[] = {"digital", "negcon", "dualshock"};
const char *const CORNER[] = {"Top left", "Top right", "Bottom left", "Bottom right"}, *const CORNER_V[] = {"top_left", "top_right", "bottom_left", "bottom_right"};
const char *const SIZE[] = {"Small", "Medium", "Large"}, *const SIZE_V[] = {"small", "medium", "large"};
const char *const TRIGGER[] = {"Off", "5%", "10%", "15%", "20%", "25%"};
const char *const ZONE[] = {"0%", "5%", "10%", "15%", "20%", "25%"}, *const ZONE_V[] = {"0", "5", "10", "15", "20", "25"};
const char *const SOURCE[] = {"A (bottom)", "B (right)", "X (left)", "Y (top)", "LB", "RB", "LT", "RT", "Start", "Back", "L3 (left stick)", "R3 (right stick)", "No button"};
const char *const SOURCE_V[] = {"a", "b", "x", "y", "lb", "rb", "lt", "rt", "start", "back", "l3", "r3", "none"};

const char *const NONE = "None.";
const char *const HARDWARE_ONLY = "Only with Renderer: Hardware.";

struct Table
{
    std::vector<OverlayRow> rows, own;
    std::string title = "Game";
    int pads = 2;
};
Table table;

OverlayRow &add(int section, const char *group, const char *label, const char *what, const char *see, const char *risk, const char *const *choices, int n, int def,
         const char *key, const char *const *values, void (*apply)(int, int), int restart = 0)
{
    OverlayRow r = {};
    r.section = section, r.group = group, r.label = label, r.what = what, r.see = see, r.risk = risk;
    r.choices = choices, r.n = n, r.def = def, r.key = key, r.values = values, r.apply = apply, r.restart = restart;
    return table.rows.emplace_back(r);
}

// Every effect on the finished picture back to the game's own
void original_look()
{
    static const char *const ROWS[][2] = {{"NFSC_FXAA", "0"}, {"NFSC_COLOR", "original"}, {"NFSC_BRIGHTNESS", "0"}, {"NFSC_CONTRAST", "0"}, {"NFSC_SATURATION", "0"},
                                          {"NFSC_GAMMA", "0"}, {"NFSC_WARMTH", "0"}, {"NFSC_SHARPEN", "0"}, {"NFSC_BLOOM", "0"}, {"NFSC_DEBANDING", "0"}, {"NFSC_VIGNETTE", "0"},
                                          {"NFSC_LENS_FLARE", "0"}, {"NFSC_CHROMATIC_ABERRATION", "0"}, {"NFSC_FILM_GRAIN", "0"}, {"NFSC_CRT", "0"}};
    for (const auto &row : ROWS) rows_choose(row[0], row[1]);
}

void build()
{
    const int G = OV_GRAPHICS, C = OV_CONTROLS;
    add(G, "Display", "Display mode", "A window, or the whole screen. Cmd+F or Alt+Enter switches it for this run.", "The window changes at once.", NONE, WINDOW, 2, 0, "NFSC_FULLSCREEN", ZERO_ONE, set_window);
    add(G, "Display", "Aspect Ratio", "4:3 as on a television, the window's whole shape, or a whole multiple of the picture's lines.", "The picture's shape, at once.", "Stretch makes round things oval.", ASPECT, 3, 0, "NFSC_ASPECT", ASPECT_V, keep<&HostSettings::aspect>);
    add(G, "Display", "VSync", "Waits for the screen's refresh.", "Off can tear the picture.", "Off makes motion uneven.", OFF_ON, 2, 1, "NFSC_VSYNC", ZERO_ONE, keep<&HostSettings::vsync>);
    add(G, "Frame rate", "Show FPS", "Shows two numbers in a corner: the new pictures each second, and the slowest of that second in milliseconds.", "Small numbers with a dark outline. A picture shown again does not count.", NONE, OFF_ON, 2, 0, "NFSC_FPS_COUNTER", ZERO_ONE, keep<&HostSettings::fps_counter>);
    add(G, "Frame rate", "FPS Corner", "Chooses the corner for the two numbers.", "The numbers move there.", "They can cover a part of the race's display.", CORNER, 4, 0, "NFSC_FPS_CORNER", CORNER_V, keep<&HostSettings::fps_corner>).visible = fps_on;
    add(G, "Frame rate", "FPS Size", "Chooses how big the two numbers are.", "Small is the least in the way. Large is easy to read from a distance.", NONE, SIZE, 3, 1, "NFSC_FPS_SIZE", SIZE_V, keep<&HostSettings::fps_size>).visible = fps_on;
    add(G, "Drawing", "Renderer", "Hardware draws on the Mac's graphics chip: sharper, with all the options below. Software is the PlayStation's own drawing, pixel for pixel.", "The whole picture, at the next start.", "Software has no widescreen HUD and stops at 4x.", RENDERER, 2, 1, "NFSC_RENDERER", RENDERER_V, set_software, 1);
    add(G, "Drawing", "Resolution Scale", "Draws the picture at a multiple of the PlayStation's resolution.", "Edges and distant things get sharper, at once.", "High steps need a faster Mac. Software stops at 4x.", SCALE, 7, 3, "NFSC_INTERNAL_RESOLUTION", SCALE_V, set_scale);
    add(G, "Drawing", "Texture Filtering", "Smooths the game's textures: Bilinear is soft, JINC2 and xBR keep edges sharper.", "Road, walls and cars. The HUD's text softens too.", "JINC2 and xBR cost the most speed of all rows at 6x and 8x. Only with Renderer: Hardware.", TEXTURES, 4, 0, "NFSC_TEXTURE_FILTER", TEXTURES_V, keep_gpu<&HostSettings::texture_filter>);
    add(G, "Drawing", "Anti-Aliasing (MSAA)", "Smooths the jagged edges of the 3D scene.", "The edges of cars and road.", "Costs speed at high resolutions. Only with Renderer: Hardware.", MSAA, 3, 0, "NFSC_ANTI_ALIASING", MSAA_V, set_samples);
    add(G, "Drawing", "Precise Vertices", "Exact positions and depth for the corners of the 3D scene.", "No shaking polygons, no bending textures.", HARDWARE_ONLY, OFF_ON, 2, 1, "NFSC_PRECISE_VERTICES", ZERO_ONE, keep_gpu<&HostSettings::precise>);
    add(G, "Drawing", "Dithering", "The PlayStation's pattern that hides its few colors. Off gives smooth gradients.", "Sky and shadows.", NONE, OFF_ON, 2, 1, "NFSC_DITHERING", ZERO_ONE, keep_gpu<&HostSettings::dither>);
    add(G, "Drawing", "Scaling Filter", "How the picture is brought to the window's size. Sharp Bilinear keeps pixels crisp with smooth borders.", "The whole picture, most at low resolutions.", NONE, FILTER, 3, 1, "NFSC_FILTER", FILTER_V, keep<&HostSettings::filter>);
    add(G, "Drawing", "Smooth Edges (FXAA)", "Smooths edges in the finished picture, with both renderers.", "Edges everywhere.", "Softens small text a little.", OFF_ON, 2, 0, "NFSC_FXAA", ZERO_ONE, keep<&HostSettings::fxaa>);
    add(G, "Colors", "Picture Look", "Vivid lifts dull colors, Warm and Cool shift them, Cinematic adds a soft film curve.", "The picture's colors.", NONE, STYLE, 5, 0, "NFSC_COLOR", STYLE_V, keep<&HostSettings::colour>);
    add(G, "Colors", "Brightness", "Lifts or lowers the whole picture.", "Dark tunnels and night tracks.", NONE, STEP, 7, 3, "NFSC_BRIGHTNESS", STEP_V, keep<&HostSettings::brightness>);
    add(G, "Colors", "Contrast", "The difference between dark and bright.", "The whole picture.", "High steps lose detail in dark and bright parts.", STEP, 7, 3, "NFSC_CONTRAST", STEP_V, keep<&HostSettings::contrast>);
    add(G, "Colors", "Saturation", "Stronger or weaker colors.", "The picture's colors.", NONE, STEP, 7, 3, "NFSC_SATURATION", STEP_V, keep<&HostSettings::saturation>);
    add(G, "Colors", "Gamma", "Brightens or darkens the middle tones; black and white stay.", "Shadows and roads.", NONE, STEP, 7, 3, "NFSC_GAMMA", STEP_V, keep<&HostSettings::gamma>);
    add(G, "Colors", "Warmth", "Moves the colors towards orange or blue.", "Above 0 warmer, like evening light; below 0 colder.", NONE, STEP, 7, 3, "NFSC_WARMTH", STEP_V, keep<&HostSettings::warmth>);
    add(G, "Effects", "Sharpening", "Brings back detail that scaling softens.", "Textures and text.", NONE, LEVEL, 4, 0, "NFSC_SHARPEN", LEVEL_V, keep<&HostSettings::sharpen>);
    add(G, "Effects", "Bloom", "A soft glow around bright parts.", "Sky, lights, sun on the road.", NONE, LEVEL, 4, 0, "NFSC_BLOOM", LEVEL_V, keep<&HostSettings::bloom>);
    add(G, "Effects", "Debanding", "Smooths the steps in skies and dark gradients.", "Sky and fog.", "High can soften fine texture.", LEVEL, 4, 0, "NFSC_DEBANDING", LEVEL_V, keep<&HostSettings::deband>);
    add(G, "Effects", "Vignette", "Darkens the corners a little, like a camera lens.", "The picture's corners.", NONE, LEVEL, 4, 0, "NFSC_VIGNETTE", LEVEL_V, keep<&HostSettings::vignette>);
    add(G, "Effects", "Lens Flare", "Ghosts and a ring from bright lights, mirrored across the picture.", "When the sun or lights are in view.", NONE, LEVEL, 4, 0, "NFSC_LENS_FLARE", LEVEL_V, keep<&HostSettings::flare>);
    add(G, "Effects", "Chromatic Aberration", "Splits red and blue a little towards the edges, like a cheap lens.", "The picture's edges.", "Small text at the edges gets harder to read.", LEVEL, 4, 0, "NFSC_CHROMATIC_ABERRATION", LEVEL_V, keep<&HostSettings::chroma>);
    add(G, "Effects", "Film Grain", "Fine moving noise, like film.", "The whole picture, most in middle tones.", NONE, LEVEL, 4, 0, "NFSC_FILM_GRAIN", LEVEL_V, keep<&HostSettings::grain>);
    add(G, "Effects", "CRT Effect", "The lines of a tube television, or its lines and color mask.", "The whole picture gets lines.", "The picture gets darker.", CRT, 3, 0, "NFSC_CRT", CRT_V, keep<&HostSettings::crt>);

    OverlayRow look = {};
    look.section = G, look.group = "Presets", look.label = "Original Look", look.what = "Turns every effect on the finished picture off again.";
    look.see = "The game's own colors, no effects. Resolution, textures and shape stay.", look.risk = "Your own choices in Colors and Effects are replaced.";
    look.action = original_look, look.action_label = "Apply";
    table.rows.push_back(look);

    add(OV_SOUND, "Volume", "Master Volume", "The whole game's sound, before the Mac's volume.", "All sound, at once.", NONE, PERCENT, 11, 10, "NFSC_VOLUME", PERCENT_V, set_volume);
    add(OV_SOUND, "Volume", "Mute", "Silences the game; the volume stays as it is.", "All sound, at once.", NONE, OFF_ON, 2, 0, "NFSC_MUTE", ZERO_ONE, keep<&HostSettings::mute>);
    add(OV_SOUND, "Volume", "Mute in Background", "Turns the sound off while another app is in front.", "Silence when you switch away; the sound is back when you return.", "The game itself goes on: open this menu to pause it.", OFF_ON, 2, 0, "NFSC_MUTE_BACKGROUND", ZERO_ONE, keep<&HostSettings::mute_background>);

    add(C, "Controller", "Controller Type", table.pads > 2 ? "What the game sees. Digital Pad: steering is full or nothing. NeGcon: the left stick steers by degrees, the triggers are pedals. Analog Pad: the game reads both sticks."
                                                         : "What the game sees. Digital Pad: steering is full or nothing. NeGcon: the left stick steers by degrees, the triggers are pedals.",
        "Steering.", "Choose it before a race: some games look at it only while the race loads.", PAD, table.pads, 0, "NFSC_CONTROLLER", PAD_V, keep<&HostSettings::pad>);
    add(C, "Controller", "Stick Dead Zone", "How far a stick moves before the game sees it.", "Raise it if the car drifts with the stick released.", NONE, ZONE, 6, 2, "NFSC_STICK_DEAD_ZONE", ZONE_V, set_dead_zone);
    add(C, "Controller", "Trigger Dead Zone", "Ignores the first part of the way of both triggers.", "Raise it if the car brakes or speeds up with the triggers released.", "Too high: a light press does nothing.", TRIGGER, 6, 0, "NFSC_TRIGGER_DEAD_ZONE", ZONE_V, set_trigger_zone).visible = negcon_on;
    static const char *const KEYS[] = {"NFSC_PAD_CROSS", "NFSC_PAD_CIRCLE", "NFSC_PAD_SQUARE", "NFSC_PAD_TRIANGLE", "NFSC_PAD_L1", "NFSC_PAD_R1", "NFSC_PAD_L2", "NFSC_PAD_R2", "NFSC_PAD_START", "NFSC_PAD_SELECT"};
    static void (*const SET[])(int, int) = {set_button<0>, set_button<1>, set_button<2>, set_button<3>, set_button<4>, set_button<5>, set_button<6>, set_button<7>, set_button<8>, set_button<9>};
    for (int i = 0; i < 10; i++)
        add(C, "Buttons of your controller", PAD_TARGETS[i].label, "The button of your controller that presses this PlayStation button.", "In the game, at once.", "A button that is on several rows presses all of them.", SOURCE, SRC_COUNT, i, KEYS[i], SOURCE_V, SET[i]);
}

const std::vector<OverlayRow> &rows()
{
    if (table.rows.empty())
    {
        table.rows = table.own;                 // the game's first: they are what this port is about
        build();
    }
    return table.rows;
}
}   // namespace

void rows_set_title(const std::string &title) { table.title = title; }
void rows_offer_dualshock() { table.pads = 3; }
void rows_add(const OverlayRow &row) { table.own.push_back(row); }
const OverlayRow *rows_find(const char *key, const char *value, int *choice)
{
    for (const OverlayRow &r : rows())
        for (int i = 0; r.key && !strcmp(r.key, key) && i < r.n; i++)
            if (!strcmp(r.values[i], value)) return *choice = i, &r;
    return nullptr;
}

void rows_choose(const char *key, const char *value)
{
    int choice = 0;
    const OverlayRow *r = rows_find(key, value, &choice);
    if (r && ov::row_value(r) != choice) ov::row_choose(r, choice);
}

bool settings_translate_old(const std::string &folder)
{
    namespace fs = std::filesystem;
    const std::string path = folder + "/settings.ini", kept = folder + "/settings-0.1.ini";
    std::ifstream in(path);
    std::error_code error;
    if (!in) return false;
    std::string out, line;
    bool old = false;
    while (std::getline(in, line))
    {
        const size_t eq = line.find('=');
        if (eq != std::string::npos && eq && islower((unsigned char)line[0]) && line.find('.') > eq)      // the menu's own keys are "key.cross"
        {
            std::string name = "NFSC_";
            for (size_t i = 0; i < eq; i++) if (!isspace((unsigned char)line[i])) name += (char)toupper((unsigned char)line[i]);
            line = name + line.substr(eq), old = true;
        }
        out += line + "\n";
    }
    in.close();
    if (!old) return false;
    // The old file is safe before the new one takes its place. Stopped in between, the next start does it again: the keys say so
    const std::string next = path + ".new";
    std::ofstream f(next, std::ios::trunc);
    f << out;
    f.close();
    bool safe = (bool)f;
    if (safe && !fs::exists(kept, error))
    {
        fs::copy_file(path, kept + ".new", fs::copy_options::overwrite_existing, error);
        if (!error) fs::rename(kept + ".new", kept, error);
        safe = !error;
    }
    if (!safe) return fs::remove(next, error), false;
    fs::rename(next, path, error);
    return !error;
}

extern "C" const OverlayRow *overlay_game_rows(int *count) { return *count = (int)rows().size(), rows().data(); }
extern "C" const OverlayGameInfo *overlay_game_info(void)
{
    static OverlayGameInfo info = {};
    info.title = table.title.c_str(), info.platform = "PlayStation", info.pad = OV_PAD_PS;
    return &info;
}
extern "C" const OverlayControl *overlay_game_controls(int *count)
{
    static const OverlayControl CONTROLS[] = {
        {ov::PS_CROSS, "Cross", "Z", nullptr}, {ov::PS_CIRCLE, "Circle", "X", nullptr}, {ov::PS_SQUARE, "Square", "A", nullptr}, {ov::PS_TRIANGLE, "Triangle", "S", nullptr},
        {ov::PS_L1, "L1", "Q", nullptr}, {ov::PS_R1, "R1", "W", nullptr}, {ov::PS_L2, "L2", "1", nullptr}, {ov::PS_R2, "R2", "2", nullptr},
        {ov::PS_L3, "Unused, free for the rows below", "", nullptr}, {ov::PS_R3, "Unused, free for the rows below", "", nullptr},
        {ov::PS_SELECT, "Select", "Right Shift", nullptr}, {ov::PS_START, "Start", "Return", nullptr},
        {ov::PS_UP, "Up", "Up", nullptr}, {ov::PS_DOWN, "Down", "Down", nullptr}, {ov::PS_LEFT, "Steer left", "Left", nullptr}, {ov::PS_RIGHT, "Steer right", "Right", nullptr},
        {ov::PS_LSTICK_X, "Steer", "", ""}, {ov::PS_LSTICK_Y, "Up and down", "", ""}, {ov::PS_RSTICK_X, "Analog Pad only", "", ""}, {ov::PS_RSTICK_Y, "Analog Pad only", "", ""},
    };
    return *count = (int)(sizeof CONTROLS / sizeof *CONTROLS), CONTROLS;
}
extern "C" const char *const *overlay_game_about(void)
{
    static const char *const LINES[] = {"Unofficial fan project, built from your own disc on your Mac.",
                                        "Free software under the GPL-3.0-or-later, with no warranty: NOTICE names the projects it is built on.",
                                        "Hold Tab: fast forward, without sound.", nullptr};
    return LINES;
}
