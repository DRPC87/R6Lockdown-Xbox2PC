#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#include "app/app.h"
#include "core/input.h"
#include "kernel/kernel.h"

void InstallShaderHooks();  // shadow_bias.cpp
void InstallDrawFilter();   // widescreen.cpp
void FrameTick();           // widescreen.cpp
// kbm.cpp: keyboard and mouse laid over controller 1
void PadHook(int port, input::Pad& pad);
void KeyboardLoad(const void* table);
void KeyboardSave(void* table);
void KeyboardWindow(void* hwnd);
bool KeyboardMessage(void* hwnd, uint32_t msg, uintptr_t wp, intptr_t lp, intptr_t* result);
uint32_t& MouseSensitivitySetting();
bool& MouseInvertSetting();
bool& KeyboardMouseSetting();
uint32_t& ButtonIconsSetting();
bool& MouseRawSetting();
bool& WalkToggleSetting();
bool& AdsHoldSetting();

// settings.toml: hud_mask = false leaves out the goggle frame drawn around the screen (widescreen.cpp)
static bool g_hud_mask = true;
// settings.toml: hud_mask_mode, the goggle masks: 0 all on, 1 the main one off (night vision and thermal keep
// theirs), 2 all off. hud_mask = false, from before, is 1; the two are kept in step
static uint32_t g_hud_mask_mode = 0;
uint32_t HudMaskMode() { return g_hud_mask_mode > 2 ? 2 : g_hud_mask_mode; }
void SetHudMaskMode(uint32_t mode) {
    g_hud_mask_mode = mode > 2 ? 2 : mode;
    g_hud_mask = g_hud_mask_mode == 0;
}
// settings.toml: hud_scale = 50 draws the mission HUD at half size, each panel shrunk toward its corner
static uint32_t g_hud_scale = 100;
// settings.toml: movie_aspect, full-screen movies: 0 original 4:3, 1 stretched 16:9, 2 cropped 16:9 (hooks.cpp)
static uint32_t g_movie_aspect = 2;
uint32_t MovieAspect() { return g_movie_aspect > 2 ? 2 : g_movie_aspect; }
uint32_t& MovieAspectSetting() { return g_movie_aspect; }
uint32_t& HudScaleSetting() { return g_hud_scale; }
uint32_t HudScale() { return g_hud_scale < 25 ? 25 : g_hud_scale > 200 ? 200 : g_hud_scale; }

// The left stick. The game reads its two axes apart (0x002523D0): each scaled to +-1000, the first 360 of it a dead
// zone, the rest (360..1000) the axis's push. A modern stick moves in a circle, so pushed fully at an angle each axis
// reads about 707: some 54% of the push the same stick gives straight ahead.
// settings.toml: stick_response 1 (CONSISTENT) reshapes the circle into the square the game expects, a full push
// full at any angle; stick_dead_zone, 0 to 640 in the game's units (360 its own), the dead zone of each axis: the
// stick is remapped so the game's own 360 falls where this one does.
// glow on the normal view: 0 original, 1 sharp (no blur), 2 off; thermal and night vision keep theirs
static uint32_t g_glow = 0;
// 0 the game's, anything else off (1 was SHARP, the blurs left out, which showed the 160x120 copy blocky: gone)
uint32_t GlowMode() { return g_glow ? 2 : 0; }
uint32_t& GlowSetting() { return g_glow; }

// settings.toml, off unless set: the Live-menu experiments and the look diagnostics, each on its own switch
static bool g_live_text_fix = false;     // a garbled gamertag shown as the profile's name (video_options.cpp)
static bool g_live_pec_unlock = false;   // P.E.C. MODE enabled without Live (hooks.cpp)
static bool g_signin_skip_label = false; // SKIP on the sign-in page's Y (hooks.cpp)
static bool g_look_log = false;          // each stick axis' handler logged once (hooks.cpp)
bool LiveTextFix() { return g_live_text_fix; }
bool LivePecUnlock() { return g_live_pec_unlock; }
bool SignInSkipLabel() { return g_signin_skip_label; }
bool LookLog() { return g_look_log; }

static uint32_t g_stick_response = 0;
static uint32_t g_stick_dead_zone = 360;
uint32_t& StickResponseSetting() { return g_stick_response; }
uint32_t& StickDeadZoneSetting() { return g_stick_dead_zone; }

void ShapeLeftStick(int port, input::Pad& pad) {
    (void)port;
    bool square = g_stick_response == 1;
    uint32_t zone = std::min(g_stick_dead_zone, 640u);
    if (!square && zone == 360) return;
    float x = std::clamp(pad.lx / 32767.0f, -1.0f, 1.0f), y = std::clamp(pad.ly / 32767.0f, -1.0f, 1.0f);
    if (square) {
        float m = std::min(std::sqrt(x * x + y * y), 1.0f);
        float k = std::max(std::fabs(x), std::fabs(y));
        if (k > 1e-6f) {
            x = x / k * m;
            y = y / k * m;
        }
    }
    if (zone != 360) {
        // an axis inside this dead zone reads 0; past it, its push from 0 to 1 is laid past the game's own 360
        float d = zone / 1000.0f;
        constexpr float kGame = 0.361f;
        auto remap = [&](float a) {
            float v = std::fabs(a);
            if (v <= d) return 0.0f;
            return std::copysign(kGame + (1.0f - kGame) * (v - d) / (1.0f - d), a);
        };
        x = remap(x);
        y = remap(y);
    }
    pad.lx = int16_t(std::lround(std::clamp(x, -1.0f, 1.0f) * 32767.0f));
    pad.ly = int16_t(std::lround(std::clamp(y, -1.0f, 1.0f) * 32767.0f));
}

void PatchOptionsMenu();  // menu_patch.cpp

namespace {

// Unreal's Xbox virtual memory heap (flag preset to 1 in .data): 128 MB reserved at boot, 128 pages resident,
// the rest swapped to a file on the HDD. Pages are committed from an access violation filter (0x0023F700) that
// the host never calls, so the first touch of a new page crashes. The PC has the memory, so every allocation
// takes the engine's ordinary heap path instead, which the same checks already branch to.
constexpr uint32_t kUseVirtualMemory = 0x00676935;

// The game copies a menu package it found loose on the disc into the hard disk's cache (Z:\cache\magma) and reads
// that copy from then on. A package of ours under mods\xboxdata\magma (the Video Options rows) would then be read
// only the first time after it changed: a cached copy that differs from ours is deleted at boot, and copied anew.
void RefreshCachedMods() {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path mods = app::ExeDir() / "mods" / "xboxdata" / "magma";
    fs::path cache = app::ExeDir() / "hdd" / "Z" / "cache" / "magma";
    if (!fs::is_directory(mods, ec)) return;
    for (const auto& e : fs::directory_iterator(mods, ec)) {
        if (!e.is_regular_file(ec)) continue;
        std::string lower = e.path().filename().string();
        for (char& c : lower) c = char(std::tolower(static_cast<unsigned char>(c)));
        for (const auto& c : fs::directory_iterator(cache, ec)) {
            std::string name = c.path().filename().string();
            for (char& ch : name) ch = char(std::tolower(static_cast<unsigned char>(ch)));
            if (name != lower) continue;
            std::ifstream a(e.path(), std::ios::binary), b(c.path(), std::ios::binary);
            std::string da((std::istreambuf_iterator<char>(a)), {}), db((std::istreambuf_iterator<char>(b)), {});
            a.close();
            b.close();
            if (da != db) fs::remove(c.path(), ec);
        }
    }
}

void Init() {
    if (!g_hud_mask && g_hud_mask_mode == 0) g_hud_mask_mode = 1;
    InstallShaderHooks();
    InstallDrawFilter();
}

void Loaded() {
    // the disc image is mounted by now (Init runs before the game is found): the Options pages' extra rows, made from
    // the player's own copy of the game, then any cached copy of an older one dropped
    PatchOptionsMenu();
    RefreshCachedMods();
    *static_cast<uint8_t*>(kernel::HostPtr(kUseVirtualMemory)) = 0;
}

}  // namespace

// what the runtime asks of the game; strings must be set, hooks may stay null
const app::GameInfo app::kGame = {
    .title = L"Tom Clancy's Rainbow Six: Lockdown",               // window and splash
    .short_title = L"R6 Lockdown",              // message boxes
    .name = L"R6Lockdown",                // window classes, crash dumps, handover event
    .log = "r6lockdown",                      // log file prefix
    .settings = "settings.toml",          // settings file beside the exe
    .splash = L"splash",                  // optional splash.png or splash.bmp beside the exe
    .missing = L"Put the game in the assets folder: its disc image (.iso), or default.xbe with its folders beside it.",
    .images = {{"default.xbe", "R6Lockdown"}},  // each recompiled xbe and its exe, for title launches
    .options = {{"hud_mask", &g_hud_mask, nullptr}, {"hud_mask_mode", nullptr, &g_hud_mask_mode}, {"hud_scale", nullptr, &g_hud_scale}, {"movie_aspect", nullptr, &g_movie_aspect}, {"stick_response", nullptr, &g_stick_response}, {"glow", nullptr, &g_glow}, {"stick_dead_zone", nullptr, &g_stick_dead_zone}, {"keyboard_mouse", &KeyboardMouseSetting(), nullptr}, {"mouse_sensitivity", nullptr, &MouseSensitivitySetting()}, {"mouse_invert_y", &MouseInvertSetting(), nullptr}, {"button_icons", nullptr, &ButtonIconsSetting()}, {"mouse_raw", &MouseRawSetting(), nullptr}, {"walk_toggle", &WalkToggleSetting(), nullptr}, {"ads_hold", &AdsHoldSetting(), nullptr}, {"live_text_fix", &g_live_text_fix, nullptr}, {"live_pec_unlock", &g_live_pec_unlock, nullptr}, {"signin_skip_label", &g_signin_skip_label, nullptr}, {"look_log", &g_look_log, nullptr}},// game settings kept in the settings file
    .load = KeyboardLoad,                      // reads more from the settings file's toml::table
    .save = KeyboardSave,                      // writes more into it
    .init = Init,                         // after the settings load, before the window and boot
    .loaded = Loaded,                     // image in memory, before its entry point runs
    .window = KeyboardWindow,                    // the game window is up
    .message = KeyboardMessage,                   // window messages first; true takes one
    .ui = [](double) { FrameTick(); },    // ImGui drawing each frame: counts the frames shown
    .pad = PadHook,                // changes a polled pad: the left stick's response and dead zone
    .rumble = nullptr,                    // changes a rumble before it is set
};
