// SPDX-License-Identifier: MIT
// The settings rows every game has: complete, in order, with the defaults of version 0.1.0; and that version's settings.ini is
// taken over with every choice a player can have made in it.

#include <unistd.h>

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

#include "core/overlay_core.h"
#include "gpu.h"
#include "overlay.h"
#include "settings.h"

void gpu_settings_changed() {}
extern "C" void overlay_host_quit(void) {}
extern "C" void overlay_host_fullscreen(int) {}

static int checks, faults;
static void check(bool ok, const char *what, const char *more = "") { checks++; if (!ok) faults++, printf("FAILED: %s %s\n", what, more); }

// The rows of 0.1.0: its key, all its values, its default
static const struct { const char *key; std::initializer_list<const char *> values; const char *def; } OLD[] = {
    {"fullscreen", {"0", "1"}, "0"}, {"aspect", {"4:3", "stretch", "integer"}, "4:3"}, {"vsync", {"0", "1"}, "1"}, {"fps_counter", {"0", "1"}, "0"},
    {"renderer", {"hardware", "software"}, "hardware"}, {"internal_resolution", {"1", "2", "4", "8"}, "4"},
    {"texture_filter", {"nearest", "bilinear", "jinc2", "xbr"}, "nearest"}, {"anti_aliasing", {"1", "2", "4"}, "1"}, {"fxaa", {"0", "1"}, "0"},
    {"precise_vertices", {"0", "1"}, "1"}, {"dithering", {"0", "1"}, "1"}, {"filter", {"nearest", "bilinear", "sharp"}, "bilinear"},
    {"sharpen", {"0", "1", "2", "3"}, "0"}, {"bloom", {"0", "1", "2", "3"}, "0"}, {"color", {"original", "vivid", "warm", "cool", "cinematic"}, "original"},
    {"brightness", {"-3", "-2", "-1", "0", "1", "2", "3"}, "0"}, {"contrast", {"-3", "-2", "-1", "0", "1", "2", "3"}, "0"},
    {"saturation", {"-3", "-2", "-1", "0", "1", "2", "3"}, "0"}, {"gamma", {"-3", "-2", "-1", "0", "1", "2", "3"}, "0"},
    {"vignette", {"0", "1", "2", "3"}, "0"}, {"debanding", {"0", "1", "2", "3"}, "0"}, {"lens_flare", {"0", "1", "2", "3"}, "0"},
    {"chromatic_aberration", {"0", "1", "2", "3"}, "0"}, {"film_grain", {"0", "1", "2", "3"}, "0"}, {"crt", {"0", "1", "2"}, "0"},
    {"volume", {"0", "10", "20", "30", "40", "50", "60", "70", "80", "90", "100"}, "100"}, {"controller", {"digital", "negcon", "dualshock"}, "digital"},
    {"stick_dead_zone", {"0", "5", "10", "15", "20", "25"}, "10"},
    {"pad_cross", {"a", "b", "x", "y", "lb", "rb", "lt", "rt", "start", "back", "l3", "r3", "none"}, "a"}, {"pad_circle", {"a", "none"}, "b"},
    {"pad_square", {"a", "none"}, "x"}, {"pad_triangle", {"a", "none"}, "y"}, {"pad_l1", {"a", "none"}, "lb"}, {"pad_r1", {"a", "none"}, "rb"},
    {"pad_l2", {"a", "none"}, "lt"}, {"pad_r2", {"a", "none"}, "rt"}, {"pad_start", {"a", "none"}, "start"}, {"pad_select", {"a", "none"}, "back"},
};
static std::string now(const char *old)
{
    std::string s = "NFSC_";
    for (; *old; old++) s += (char)toupper(*old);
    return s;
}
static std::string text(const std::string &path) { std::ifstream f(path); return {std::istreambuf_iterator<char>(f), {}}; }

int main()
{
    namespace fs = std::filesystem;
    const std::string root = (fs::temp_directory_path() / ("settings-test-" + std::to_string(getpid()))).string(), folder = root + "/player";
    fs::create_directories(folder);
    rows_offer_dualshock();

    int n = 0, choice = 0;
    const OverlayRow *rows = overlay_game_rows(&n);
    for (int i = 0; i < n; i++)
    {
        const OverlayRow &r = rows[i];
        check(r.label && r.group && r.what && r.see && r.risk, "a row says what it does:", r.label);
        if (r.action) { check(r.action_label && !r.key && !r.n, "an action:", r.label); continue; }
        check(r.key && r.choices && r.values && r.apply && r.def < r.n, "a row is complete:", r.label);
        const char *wrong = ov::row_order_problem(&r);
        check(!wrong, "the order of the choices:", wrong ? r.label : "");
        for (int k = 0; k < i; k++) check(!rows[k].key || strcmp(rows[k].key, r.key) != 0, "a key is there once:", r.key);
    }
    for (const auto &o : OLD)
    {
        for (const char *v : o.values) check(rows_find(now(o.key).c_str(), v, &choice) != nullptr, "a choice of 0.1.0:", o.key);
        const OverlayRow *r = rows_find(now(o.key).c_str(), o.def, &choice);
        check(r && r->def == choice, "the default of 0.1.0:", o.key);
    }

    // A player's file of 0.1.0
    const std::string ini = folder + "/settings.ini", kept = folder + "/settings-0.1.ini";
    const std::string old = "# made by hand\ninternal_resolution=8\naspect=4:3\nvsync=0\npad_cross=rt\nbrightness=-2\nvolume=30\nstick_dead_zone=25\nwidescreen=1\n";
    std::ofstream(ini) << old;
    check(settings_translate_old(folder), "the old file is translated");
    check(text(kept) == old, "the old file is kept as it was");
    check(text(ini) == "# made by hand\nNFSC_INTERNAL_RESOLUTION=8\nNFSC_ASPECT=4:3\nNFSC_VSYNC=0\nNFSC_PAD_CROSS=rt\nNFSC_BRIGHTNESS=-2\nNFSC_VOLUME=30\nNFSC_STICK_DEAD_ZONE=25\nNFSC_WIDESCREEN=1\n", "the new file");
    check(!settings_translate_old(folder), "only once");
    ov::core_set_player_dir(root);
    overlay_settings_load();
    check(host_settings.scale == 8 && !host_settings.vsync && host_settings.button[0] == SRC_RT && host_settings.volume == 30 && host_look().brightness == -2, "the choices are in force");
    check(std::abs(overlay_input_map()->dead_zone - 0.25f) < 0.001f, "the dead zone reaches the pad");
    check(host_settings.samples == 1 && host_settings.precise && host_settings.button[1] == SRC_B, "the rest is at its default");

    // The FPS meter: off, top left and medium at first; its corner and size are shown only with it, and are kept in the file
    const OverlayRow *fps = rows_find("NFSC_FPS_COUNTER", "1", &choice), *corner = rows_find("NFSC_FPS_CORNER", "top_left", &choice), *size = rows_find("NFSC_FPS_SIZE", "medium", &choice);
    check(fps && corner && size && fps->def == 0 && corner->def == 0 && size->def == 1 && corner->n == 4 && size->n == 3, "the meter's rows");
    check(!host_settings.fps_counter && !corner->visible() && !size->visible(), "corner and size are hidden without the meter");
    rows_choose("NFSC_FPS_COUNTER", "1"), rows_choose("NFSC_FPS_CORNER", "bottom_right"), rows_choose("NFSC_FPS_SIZE", "large");
    check(host_settings.fps_counter && corner->visible() && size->visible() && host_settings.fps_corner == 3 && host_settings.fps_size == 2, "they change at once");
    host_settings.fps_counter = 0, host_settings.fps_corner = 0, host_settings.fps_size = 1;
    overlay_settings_load();
    check(host_settings.fps_counter == 1 && host_settings.fps_corner == 3 && host_settings.fps_size == 2, "read back from the file");

    // Original Look: the effects go, the rest stays
    rows_choose("NFSC_BLOOM", "3"), rows_choose("NFSC_WARMTH", "2"), rows_choose("NFSC_COLOR", "vivid");
    check(host_look().bloom == 3 && host_look().warmth == 2 && host_look().colour == 1, "effects are on");
    for (int i = 0; i < n; i++) if (rows[i].action) rows[i].action();
    const ps1::Look look = host_look();
    check(!look.bloom && !look.warmth && !look.colour && !look.brightness && host_settings.scale == 8 && host_settings.volume == 30, "Original Look");

    // Trigger Dead Zone: only where the triggers are pedals
    const OverlayRow *trigger = rows_find("NFSC_TRIGGER_DEAD_ZONE", "10", &choice);
    check(trigger && !trigger->visible(), "hidden with the digital pad");
    rows_choose("NFSC_CONTROLLER", "negcon"), rows_choose("NFSC_TRIGGER_DEAD_ZONE", "10");
    check(trigger->visible() && std::abs(overlay_input_map()->trigger_zone - 0.10f) < 0.001f, "it reaches the pad");

    // Stopped between keeping the old file and putting the new one in its place: the next start does it again
    std::ofstream(ini) << "stick_dead_zone=25\n";
    check(settings_translate_old(folder) && text(ini) == "NFSC_STICK_DEAD_ZONE=25\n" && text(kept) == old, "translated again, the kept file untouched");

    // The menu's own file is left alone, with its key bindings
    fs::remove(kept);
    const std::string own = "NFSC_VSYNC=0\nkey.cross=Z\n";
    std::ofstream(ini) << own;
    check(!settings_translate_old(folder) && text(ini) == own && !fs::exists(kept), "a file of this version is left alone");
    fs::remove_all(root);
    check(!settings_translate_old(folder), "no file");
    printf("settings: %d checks, %d failed\n", checks, faults);
    return faults != 0;
}
