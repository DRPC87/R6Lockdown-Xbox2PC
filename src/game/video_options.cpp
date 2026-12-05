// Option rows of the port's own, added to the game's VIDEO OPTIONS and GAMEPLAY OPTIONS pages (P_OptionsVideo and
// P_OptionsGamePlay in Options.mgb). The Gameplay page has the same shape: setup 0x00309B40, handler 0x00359C20.
//
// The page's rows are B_OptionItem buttons (Textures_Font), each with a label (L_OptionName) and a value
// (L_OptionValue). tools/patch_options.py adds rows of ours to a copy of Options.mgb under mods\ beside the exe,
// which the runtime opens in place of the disc's. The page's setup (0x00329DF0, stdcall(state): state +0 the page,
// +4 the Brightness row, +8 the HeadUpDisplay row) finds each row by name and labels it; the page's button handler
// (0x0035F6E0, thiscall(event), event +4 the pressed element's id, the crc32 of its name) acts on a press of A.
// Here the setup also labels our rows, and A on one of ours steps its value on, wrapping round, saving the settings
// to settings.toml. A setting that only takes effect after a restart has a * after its label.
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstring>
#include <mutex>
#include <span>
#include <string>
#include <unordered_map>
#include <utility>

#include "app/app.h"
#include "core/log.h"
#include "kernel/kernel.h"
#include "kernel/memory.h"
#include "xdk/hle.h"

uint32_t HudMaskMode();           // game_info.cpp
void SetHudMaskMode(uint32_t);    // game_info.cpp
uint32_t& HudScaleSetting();      // game_info.cpp
uint32_t& MovieAspectSetting();   // game_info.cpp
uint32_t& StickResponseSetting(); // game_info.cpp
uint32_t& GlowSetting();          // game_info.cpp
uint32_t& StickDeadZoneSetting(); // game_info.cpp
uint32_t& MouseSensitivitySetting();  // kbm.cpp
bool& MouseInvertSetting();           // kbm.cpp
bool& KeyboardMouseSetting();         // kbm.cpp
uint32_t IconSet();                   // kbm.cpp: 0 Xbox, 1 PlayStation, 2 keyboard
std::string KeyFor(const char* action);  // kbm.cpp
uint32_t MenuTopPage();                  // kbm.cpp: the menu page on top (its name's CRC-32)
int PlayStationModel();                  // kbm.cpp: 3 (and older), 4, 5
uint32_t& ButtonIconsSetting();          // kbm.cpp: 0 auto, 1 Xbox, 2 PlayStation, 3 keyboard
bool& MouseRawSetting();                 // kbm.cpp
bool& WalkToggleSetting();               // kbm.cpp
void ApplyButtonIcons();                 // kbm.cpp
bool& AdsHoldSetting();                  // kbm.cpp
void SetStartScreen();                   // kbm.cpp: the page on top shows PRESS START

namespace {

constexpr uint32_t kFindChild = 0x002E4C00;  // (ecx page, eax name) -> element; +8 its widget
constexpr uint32_t kSetText = 0x00394860;    // stdcall(name crc, wide text), edi the widget: a child text's string

uint32_t Crc32(const char* s) {
    uint32_t c = 0xFFFFFFFFu;
    for (; *s; ++s) {
        c ^= uint8_t(*s);
        for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    return ~c;
}

// guest copies of strings, kept for the run: the page keeps pointers to them
uint32_t GuestAscii(const std::string& s) {
    static std::unordered_map<std::string, uint32_t> cache;
    auto it = cache.find(s);
    if (it != cache.end()) return it->second;
    uint32_t va = mem::AllocSystem(uint32_t(s.size() + 1));
    std::memcpy(kernel::HostPtr(va), s.c_str(), s.size() + 1);
    return cache[s] = va;
}

uint32_t GuestWide(const std::string& s) {
    static std::unordered_map<std::string, uint32_t> cache;
    auto it = cache.find(s);
    if (it != cache.end()) return it->second;
    uint32_t va = mem::AllocSystem(uint32_t(s.size() + 1) * 2);
    auto* p = static_cast<uint16_t*>(kernel::HostPtr(va));
    for (size_t i = 0; i < s.size(); i++) p[i] = uint8_t(s[i]);
    p[s.size()] = 0;
    return cache[s] = va;
}

enum PageId { kVideo, kGameplay, kController };

struct Row {
    PageId page;
    const char* name;   // the button's name in Options.mgb
    const char* label;  // shown, a * after it when a restart is needed
    std::string (*value)();
    void (*step)();
    uint32_t widget = 0;
};

// a setting stepped through a list of values, each with its text; an unlisted value steps to the first
template <typename T, size_t N>
std::string TextOf(T v, const T (&values)[N], const char* const (&texts)[N], const char* other) {
    for (size_t i = 0; i < N; i++)
        if (values[i] == v) return texts[i];
    return other;
}

template <typename T, size_t N>
void StepIn(T& v, const T (&values)[N]) {
    size_t i = 0;
    while (i < N && values[i] != v) i++;
    v = values[i < N ? (i + 1) % N : 0];
    app::Save();
}

// HUD MASK: the goggle masks, the main one and night vision's and thermal's own
constexpr const char* kMaskText[] = {"ALL ON", "MAIN OFF", "ALL OFF"};
std::string HudMaskText() { return kMaskText[HudMaskMode()]; }
void HudMaskStep() {
    SetHudMaskMode((HudMaskMode() + 1) % 3);
    app::Save();
}

// HUD SIZE: the mission HUD's scale
constexpr uint32_t kHudSizes[] = {50, 75, 100};
std::string HudSizeText() { return std::to_string(HudScaleSetting()) + "%"; }
void HudSizeStep() { StepIn(HudScaleSetting(), kHudSizes); }

// FPS CAP: 30, 60, 120, 144, the monitor's refresh rate, unlimited
constexpr uint32_t kFpsCaps[] = {30, 60, 120, 144, app::kFpsCapRefresh, 0};
std::string FpsCapText() {
    uint32_t v = app::Get().fps_cap;
    if (v == 0) return "UNLIMITED";
    if (v == app::kFpsCapRefresh) return "MONITOR";
    return std::to_string(v);
}
void FpsCapStep() { StepIn(app::Get().fps_cap, kFpsCaps); }

// VSYNC: read at each present
std::string VsyncText() { return app::Get().vsync ? "ON" : "OFF"; }
void VsyncStep() {
    app::Get().vsync = !app::Get().vsync;
    app::Save();
}

// ANISOTROPY: the filtering the renderer gives mipmapped textures, read at each draw; 0 as the game asks
constexpr uint32_t kAniso[] = {0, 2, 4, 8, 16};
constexpr const char* kAnisoText[] = {"GAME", "2X", "4X", "8X", "16X"};
std::string AnisoText() { return TextOf(app::Get().aniso, kAniso, kAnisoText, "GAME"); }
void AnisoStep() { StepIn(app::Get().aniso, kAniso); }

// DISPLAY MODE: applied at once
constexpr app::DisplayMode kModes[] = {app::DisplayMode::Fullscreen, app::DisplayMode::Borderless,
                                       app::DisplayMode::Windowed};
constexpr const char* kModeText[] = {"FULLSCREEN", "BORDERLESS", "WINDOWED"};
std::string ModeText() { return TextOf(app::Get().display_mode, kModes, kModeText, "BORDERLESS"); }
void ModeStep() {
    StepIn(app::Get().display_mode, kModes);
    app::ApplyDisplay();
}

// RESOLUTION: the output size, 0 x 0 the desktop's: the window or display mode is applied at once, and the renderer
// resizes its swap chain to the window at the next present
struct Size {
    uint32_t w, h;
    bool operator==(const Size& o) const { return w == o.w && h == o.h; }
    bool operator!=(const Size& o) const { return !(*this == o); }
};
constexpr Size kSizes[] = {{0, 0}, {1280, 720}, {1600, 900}, {1920, 1080}, {2560, 1440}, {3840, 2160}};
std::string ResolutionText() {
    const app::Settings& s = app::Get();
    if (!s.width || !s.height) return "DESKTOP";
    return std::to_string(s.width) + "X" + std::to_string(s.height);
}
void ResolutionStep() {
    Size v{app::Get().width, app::Get().height};
    StepIn(v, kSizes);
    app::Get().width = v.w;
    app::Get().height = v.h;
    app::Save();
    app::ApplyDisplay();
}

// RENDER RES: the 3D's resolution, a share of the output's height; over 100 supersamples. The renderer compares
// the scale at each present and remakes its render targets when it changed
constexpr uint32_t kRenderPercents[] = {50, 75, 100, 125, 150, 200};
std::string RenderText() { return std::to_string(app::Get().render_percent) + "%"; }
void RenderStep() { StepIn(app::Get().render_percent, kRenderPercents); }

// MOVIE ASPECT: full-screen movies, as hooks.cpp shows them
constexpr uint32_t kAspects[] = {0, 1, 2};
constexpr const char* kAspectText[] = {"ORIGINAL 4:3", "STRETCHED", "CROPPED 16:9"};
std::string AspectText() { return TextOf(MovieAspectSetting(), kAspects, kAspectText, "CROPPED 16:9"); }
void AspectStep() { StepIn(MovieAspectSetting(), kAspects); }

// GLOW, the normal view's (night vision and thermal keep theirs): original, sharp (unblurred), off
// ORIGINAL or OFF (a 1 from SHARP, which is gone, counts as OFF)
std::string GlowText() { return GlowSetting() ? "OFF" : "ORIGINAL"; }
void GlowStep() {
    GlowSetting() = GlowSetting() ? 0 : 2;
    app::Save();
}

// STICK RESPONSE: the left stick as the game reads it, or reshaped so a full push is full at any angle
constexpr uint32_t kStickResponses[] = {0, 1};
constexpr const char* kStickResponseText[] = {"ORIGINAL", "CONSISTENT"};
std::string StickResponseText() {
    return TextOf(StickResponseSetting(), kStickResponses, kStickResponseText, "ORIGINAL");
}
void StickResponseStep() { StepIn(StickResponseSetting(), kStickResponses); }

// STICK DEAD ZONE: 0 to 640 in the game's units, 360 its own, set on the game's number chooser (the one LOOK X
// SENSITIVITY opens, 0x00330AC0): the chooser (0x00329990) steps by 1 with left and right and wraps, and calls
// back with its value on A. Its numbers are printed with the wide "%d" at 0x00642208; while ours is open that reads
// "%d0", so its 0 to 64 show as 0 to 640 (0 as 00). The callback is the sensitivity's (0x00330930), which passes
// ours on while it is open.
constexpr uint32_t kChooserNew = 0x00329990, kChooserShow = 0x00329BD0, kChooserOpen = 0x0038FCC0;
constexpr uint32_t kMenuPush = 0x003862B0, kMenus = 0x0070A2BC, kChooserCallback = 0x00330930;
constexpr uint32_t kNumberFormat = 0x00642208;
// whose chooser is open: the setting it sets, its values shown times ten or not, the highest
struct ChooserFor {
    uint32_t& (*setting)();
    bool tens;
    uint32_t low, high;
};
const ChooserFor* g_chooser = nullptr;
const ChooserFor kZoneChooser = {StickDeadZoneSetting, true, 0, 64};
const ChooserFor kMouseChooser = {MouseSensitivitySetting, false, 1, 20};

void ChooserTens(bool on) {
    auto* f = static_cast<uint16_t*>(kernel::HostPtr(kNumberFormat));
    f[2] = on ? uint16_t('0') : 0;
    f[3] = 0;
}

std::string StickDeadZoneText() {
    uint32_t v = StickDeadZoneSetting();
    return std::to_string(v) + (v == 360 ? " (DEFAULT)" : "");
}
void StickDeadZoneStep();
void CloseZoneChooser();

// MOUSE SENSITIVITY (Gameplay page): 1 to 20, the mouse's speed into the right stick (kbm.cpp)
std::string MouseSensitivityText() {
    uint32_t v = MouseSensitivitySetting();
    return std::to_string(v) + (v == 5 ? " (DEFAULT)" : "");
}
void MouseSensitivityStep();

// DISPLAY HUD, moved from the Video page: the game's own setting (0 to 3), read and set as the Video page's row did
// it. The value is at settings +4 +0x20 +4 +8 +0x10 +4, settings the object 0x00046410 returns; its texts are
// Options strings 0x30005 to 0x30007 and System's 0x1000A (the Video page's refresh, 0x0032A210). A change goes
// through the Video row's own choice callback (0x0032A160, (8, value, text)), which stores it, labels the hidden
// Video row and updates a HUD on screen.
X86Context* g_ctx = nullptr;  // the guest thread a row is shown or stepped on

constexpr uint32_t kSettings = 0x00046410, kString = 0x0023FFA0, kHudChosen = 0x0032A160;
constexpr uint32_t kOptionsTable = 0x00643244, kSystemTable = 0x00641BE8;

uint32_t HudModeAt(X86Context& ctx) {
    uint32_t p = kernel::CallGuest(ctx, kSettings, {});
    for (uint32_t off : {0x04u, 0x20u, 0x04u, 0x08u, 0x10u}) {
        if (!p) return 0;
        p = kernel::R32(p + off);
    }
    return p ? p + 4 : 0;
}

uint32_t HudModeText(X86Context& ctx, uint32_t mode) {
    if (mode >= 3) return kernel::CallGuest(ctx, kString, {kSystemTable, 0x1000A});
    return kernel::CallGuest(ctx, kString, {kOptionsTable, 0x30005 + mode});
}

std::string Narrow(uint32_t wide) {
    std::string s;
    if (!wide) return s;
    const auto* p = static_cast<const uint16_t*>(kernel::HostPtr(wide));
    for (int i = 0; i < 64 && p[i]; i++) s += p[i] < 128 ? char(p[i]) : '?';
    return s;
}

std::string HudDisplayText() {
    uint32_t at = g_ctx ? HudModeAt(*g_ctx) : 0;
    return at ? Narrow(HudModeText(*g_ctx, std::min<uint32_t>(kernel::R32(at), 3))) : std::string();
}

void HudDisplayStep() {
    uint32_t at = g_ctx ? HudModeAt(*g_ctx) : 0;
    if (!at) return;
    uint32_t mode = (std::min<uint32_t>(kernel::R32(at), 3) + 1) % 4;
    kernel::CallGuest(*g_ctx, kHudChosen, {8, mode, HudModeText(*g_ctx, mode)});
}

// in the order of their page (tools/patch_options.py's names)
Row g_rows[] = {
    {kVideo, "FpsCap", "FPS CAP", FpsCapText, FpsCapStep},
    {kVideo, "Vsync", "VSYNC", VsyncText, VsyncStep},
    {kVideo, "Anisotropy", "ANISOTROPY", AnisoText, AnisoStep},
    {kVideo, "DisplayMode", "DISPLAY MODE", ModeText, ModeStep},
    {kVideo, "Resolution", "RESOLUTION", ResolutionText, ResolutionStep},
    {kVideo, "RenderScale", "RENDER RES", RenderText, RenderStep},
    {kVideo, "MovieAspect", "MOVIE ASPECT", AspectText, AspectStep},
    {kGameplay, "HudDisplay", "DISPLAY HUD", HudDisplayText, HudDisplayStep},
    {kGameplay, "HudMask", "HUD MASK", HudMaskText, HudMaskStep},
    {kGameplay, "HudScale", "HUD SIZE", HudSizeText, HudSizeStep},
    {kController, "StickResponse", "STICK RESPONSE", StickResponseText, StickResponseStep},
    {kController, "StickDeadZone", "STICK DEAD ZONE", StickDeadZoneText, StickDeadZoneStep},
};

// KEYBOARD & MOUSE (Options carousel, a 7th entry): the Controller Options page opened in its keyboard mode, its rows
// relabelled; rows with nothing of the keyboard's on them are left empty and do nothing
bool g_kbm_page = false;
// KEY BINDINGS opened the game's GAME CONTROLS page from the keyboard & mouse page: the keyboard's version of it
// (for now its texts are logged, to learn how the page is made)
std::atomic<bool> g_keys_page{false};
std::atomic<uint32_t> g_keys_from{0};  // the page it was opened from (the keyboard & mouse page)
uint32_t g_subtitle_object = 0;       // the subtitle's text, as the wide setter took it (its ecx)

// a key's name as the page shows it
std::string KeyLabel(std::string k) {
    static const std::pair<const char*, const char*> kNames[] = {
        {"MOUSE1", "LEFT MOUSE"}, {"MOUSE2", "RIGHT MOUSE"}, {"MOUSE3", "MIDDLE MOUSE"}, {"MOUSE4", "MOUSE 4"},
        {"MOUSE5", "MOUSE 5"}, {"WHEELUP", "W.UP"}, {"WHEELDOWN", "W.DN"}, {"ESCAPE", "ESC"},
        {"PAGEUP", "PG UP"}, {"PAGEDOWN", "PG DN"}, {"LSHIFT", "SHIFT"}, {"RETURN", "ENTER"},
    };
    for (auto [from, to] : kNames)
        if (k == from) return to;
    return k;
}

// GAME CONTROLS opened as the keyboard's: each action's label with its key, "USE ITEM" as "USE ITEM (F)"; the
// label's first words name the action ("RELOAD - HOLD:" too). Empty for any other text.
std::string KeysPageText(const std::string& upper) {
    if (upper == "FIRST PERSON") return "KEYBOARD & MOUSE";  // the subtitle, FIRST PERSON - BUTTONS
    if (upper == "BUTTONS") return "KEYS";
    if (upper == "SNIPER" || upper == "THUMBSTICKS") return " ";  // the footer's R and 2: not on this page
    auto k = [](const char* action, const char* fallback = "") {
        std::string key = KeyFor(action);
        return " (" + KeyLabel(key.empty() ? std::string(fallback) : key) + ")";
    };
    // The labels in the keyboard's order, each slot (the game's label there, its marker in the picture: tools\
    // make_keys_picture.py draws a line from it to the key) given another action; three slots with room under them
    // take two or three lines.
    const std::pair<const char*, std::string> kSlots[] = {
        // left, top to bottom
        {"USE ITEM", "PAUSE" + k("pause") + "\nHEARTBEAT" + k("back", "TAB")},
        {"STANCE", "PEEK RIGHT" + k("peek_right") + "\nPEEK LEFT" + k("peek_left") + "\nMOVE (WASD)"},
        {"PAUSE", "WALK" + k("walk", "LSHIFT")},
        {"PEEK LEFT", "USE ITEM" + k("use_item")},
        {"FLUID DOOR CLOSE", "STANCE" + k("stance")},
        {"PEEK RIGHT", "VISION MODES" + k("vision")},
        {"FLUID DOOR OPEN", "DOOR CLOSE" + k("door_close")},
        // right
        {"FIRE - USE WEAPON", "RELOAD" + k("reload") + " - RATE OF FIRE MENU"},
        {"SWITCH ITEM", "SWITCH WEAPON" + k("switch_weapon")},
        {"SWITCH WEAPON", "SWITCH ITEM" + k("switch_item")},
        {"RELOAD - RATE OF FIRE MENU", "TEAM MOVEMENT" + k("team") + " - GO CODE"},
        {"ACTION - MOVE TO MENU", "ACTION" + k("action") + " - MOVE TO MENU"},
        {"TEAM MOVEMENT - GO CODE", "FIRE" + k("fire") + " - USE WEAPON"},
        {"VISION MODES", "DOOR OPEN" + k("door_open")},
        {"ZOOM", "ZOOM" + k("zoom")},
    };
    for (auto& [label, text] : kSlots)
        if (upper == label) return text;
    return "";
}
bool g_kbm_labelled = false;      // the Controller Options page's rows show the keyboard's
uint32_t g_subtitle_widget = 0;   // the Controller Options page's subtitle, as the game set it (its widget, text)
uint32_t g_subtitle_text = 0;
uint32_t g_subtitle_crc = 0;      // its child's name, whichever the game set it with

std::string OnOff(bool on) { return on ? "ON" : "OFF"; }
std::string KbmText() { return OnOff(KeyboardMouseSetting()); }
void KbmStep() {
    KeyboardMouseSetting() = !KeyboardMouseSetting();
    app::Save();
}
std::string InvertMouseText() { return OnOff(MouseInvertSetting()); }
void InvertMouseStep() {
    MouseInvertSetting() = !MouseInvertSetting();
    app::Save();
}
std::string Empty() { return ""; }
constexpr const char* kIconText[] = {"AUTO", "XBOX", "PLAYSTATION", "KEYBOARD"};
std::string IconsText() { return kIconText[std::min<uint32_t>(ButtonIconsSetting(), 3)]; }
void IconsStep() {
    ButtonIconsSetting() = (std::min<uint32_t>(ButtonIconsSetting(), 3) + 1) % 4;
    ApplyButtonIcons();
    app::Save();
}
std::string MouseLookText() { return MouseRawSetting() ? "RAW" : "AS STICK"; }
void MouseLookStep() {
    MouseRawSetting() = !MouseRawSetting();
    app::Save();
}
std::string AdsText() { return AdsHoldSetting() ? "HOLD" : "TOGGLE"; }
void AdsStep() {
    AdsHoldSetting() = !AdsHoldSetting();
    app::Save();
}
std::string WalkText() { return WalkToggleSetting() ? "TOGGLE" : "HOLD"; }
void WalkStep() {
    WalkToggleSetting() = !WalkToggleSetting();
    app::Save();
}
std::string BindingsText() { return ""; }

Row g_kbm_rows[] = {
    {kController, "InvertMouse", "BUTTON ICONS", IconsText, IconsStep},
    {kController, "ControllerVibration", "MOUSE LOOK", MouseLookText, MouseLookStep},
    {kController, "XAxisSensitivity", "MOUSE SENSITIVITY", MouseSensitivityText, MouseSensitivityStep},
    {kController, "YAxisSensitivity", "INVERT MOUSE", InvertMouseText, InvertMouseStep},
    {kController, "StickResponse", "AIM DOWN SIGHTS", AdsText, AdsStep},
    {kController, "StickDeadZone", "WALK KEY", WalkText, WalkStep},
    {kController, "ButtonSetup", "KEY BINDINGS", BindingsText, nullptr},
};

void SetText(X86Context& ctx, uint32_t widget, const char* child, const std::string& text) {
    uint32_t edi = ctx.edi;
    ctx.edi = widget;
    kernel::CallGuest(ctx, kSetText, {Crc32(child), GuestWide(text)});
    ctx.edi = edi;
}

void Show(X86Context& ctx, Row& r) {
    if (!r.widget) return;
    g_ctx = &ctx;
    SetText(ctx, r.widget, "L_OptionName", r.label);
    SetText(ctx, r.widget, "L_OptionValue", r.value());
}


// labels a page's rows of ours once the page's setup (stdcall(state), state +0 the page) found its own
void SetUpRows(X86Context& ctx, uint32_t state, PageId page_id) {
    CloseZoneChooser();
    uint32_t page = state ? kernel::R32(state) : 0;
    if (!page) return;
    uint32_t eax = ctx.eax, ecx = ctx.ecx;
    bool kbm = page_id == kController && g_kbm_page;
    if (page_id == kController) LOGI("options: controller page set up, %s", kbm ? "keyboard & mouse rows" : "its own rows");
    for (Row& r : kbm ? std::span<Row>(g_kbm_rows) : std::span<Row>(g_rows)) {
        if (r.page != page_id) continue;
        ctx.ecx = page;
        ctx.eax = GuestAscii(r.name);
        uint32_t child = kernel::CallGuest(ctx, kFindChild, {});
        r.widget = child ? kernel::R32(child + 8) : 0;
        LOG_FIRST(32, "options: row %s element %08X widget %08X", r.name, child, r.widget);
        Show(ctx, r);
    }
    ctx.eax = eax;
    ctx.ecx = ecx;
}

// a page's button handler (thiscall(event), event +4 the pressed element's id): true when one of ours took it
// a chooser of ours: opened as the game opens the sensitivity's, at the setting's value
void OpenChooser(const ChooserFor& c) {
    if (!g_ctx) return;
    X86Context& ctx = *g_ctx;
    uint32_t eax = ctx.eax, ecx = ctx.ecx, esi = ctx.esi, edi = ctx.edi;
    uint32_t chooser = kernel::CallGuest(ctx, kChooserNew, {});
    if (chooser) {
        uint32_t v = c.setting() / (c.tens ? 10 : 1);
        kernel::W32(chooser + 0x18, std::clamp(v, c.low, c.high));  // value
        kernel::W32(chooser + 0x28, 0);
        kernel::W32(chooser + 0x1C, c.high);  // highest
        kernel::W32(chooser + 0x20, c.low);   // lowest
        kernel::W32(chooser + 0x24, kChooserCallback);
        g_chooser = &c;
        ChooserTens(c.tens);
        ctx.ecx = chooser;
        kernel::CallGuest(ctx, kChooserShow, {});
        ctx.esi = kernel::R32(chooser);
        kernel::CallGuest(ctx, kChooserOpen, {});
        ctx.eax = kernel::R32(kMenus) + 0x10;
        kernel::CallGuest(ctx, kMenuPush, {kernel::R32(chooser), 0, 0});
    }
    ctx.eax = eax;
    ctx.ecx = ecx;
    ctx.esi = esi;
    ctx.edi = edi;
}

void StickDeadZoneStep() { OpenChooser(kZoneChooser); }
void MouseSensitivityStep() { OpenChooser(kMouseChooser); }

// the chooser left without a value (B): its numbers back to plain
void CloseZoneChooser() {
    if (!g_chooser) return;
    g_chooser = nullptr;
    ChooserTens(false);
}

bool PressRow(X86Context& ctx) {
    CloseZoneChooser();
    uint32_t event = kernel::R32(ctx.esp + 4);
    uint32_t id = event ? kernel::R32(event + 4) : 0;
    g_keys_page = false;
    for (Row& r : g_kbm_page ? std::span<Row>(g_kbm_rows) : std::span<Row>()) {
        if (id != Crc32(r.name)) continue;
        // KEY BINDINGS: the game's own GAME CONTROLS page, as the row it took over opens it
        if (!r.step) {
            g_keys_from = MenuTopPage();
            g_keys_page = true;
            LOGI("options: KEY BINDINGS opens the GAME CONTROLS page (from page %08X)", g_keys_from.load());
            return false;
        }
        g_ctx = &ctx;
        r.step();
        Show(ctx, r);
        ctx.eax = 1;
        ctx.esp += 8;  // ret 4
        return true;
    }
    for (Row& r : g_rows) {
        if (id != Crc32(r.name)) continue;
        g_ctx = &ctx;
        r.step();
        Show(ctx, r);
        ctx.eax = 1;
        ctx.esp += 8;  // ret 4
        return true;
    }
    return false;
}

}  // namespace

X86_EXTERN_FUNC(__imp__sub_00329DF0);
X86_FUNC(sub_00329DF0) {  // the Video Options page's setup, stdcall(state)
    uint32_t state = kernel::R32(ctx.esp + 4);
    __imp__sub_00329DF0(ctx, base);
    SetUpRows(ctx, state, kVideo);
}

X86_EXTERN_FUNC(__imp__sub_0035F6E0);
X86_FUNC(sub_0035F6E0) {  // the Video Options page's button handler
    if (!PressRow(ctx)) __imp__sub_0035F6E0(ctx, base);
}

X86_EXTERN_FUNC(__imp__sub_00309B40);
X86_FUNC(sub_00309B40) {  // the Gameplay Options page's setup, stdcall(state)
    uint32_t state = kernel::R32(ctx.esp + 4);
    __imp__sub_00309B40(ctx, base);
    SetUpRows(ctx, state, kGameplay);
}

X86_EXTERN_FUNC(__imp__sub_00359C20);
X86_FUNC(sub_00359C20) {  // the Gameplay Options page's button handler
    if (!PressRow(ctx)) __imp__sub_00359C20(ctx, base);
}

// diagnostics: who sets the page titles, and how often (the outfitting title typing itself out anew every frame)
// the Controller Options page (P_OptionsInput): the same shape, setup 0x0032FFB0, handler 0x00361520
X86_EXTERN_FUNC(__imp__sub_0032FFB0);
X86_FUNC(sub_0032FFB0) {  // the Controller Options page's setup, stdcall(state)
    uint32_t state = kernel::R32(ctx.esp + 4);
    __imp__sub_0032FFB0(ctx, base);
    SetUpRows(ctx, state, kController);
}
X86_EXTERN_FUNC(__imp__sub_00361520);
X86_FUNC(sub_00361520) {  // the Controller Options page's button handler
    if (!PressRow(ctx)) __imp__sub_00361520(ctx, base);
}

// the number chooser's callback, cdecl(int, value): ours while the dead zone's chooser is open, else the sensitivity's
X86_EXTERN_FUNC(__imp__sub_00330930);
X86_FUNC(sub_00330930) {
    if (const ChooserFor* c = g_chooser) {
        uint32_t value = kernel::R32(ctx.esp + 8);  // cdecl(int, value): the chosen value is the second argument
        CloseZoneChooser();
        c->setting() = std::clamp(value, c->low, c->high) * (c->tens ? 10 : 1);
        app::Save();
        void (*step)() = c == &kZoneChooser ? StickDeadZoneStep : MouseSensitivityStep;
        for (Row& r : g_kbm_page ? std::span<Row>(g_kbm_rows) : std::span<Row>(g_rows)) {
            if (r.step != step) continue;
            g_ctx = &ctx;
            Show(ctx, r);
        }
        ctx.esp += 4;  // ret
        return;
    }
    __imp__sub_00330930(ctx, base);
}

X86_EXTERN_FUNC(__imp__sub_00394860);
// The player's gamertag where Live has none: signed in to no account, the game reads its logon user's name from
// memory that was never filled (the HOST row of Create Match shows junk). The profile's name comes with the footer
// ("CHAVEZ - Sign-in failed"); a text of letters outside what the game's fonts draw is given that name instead.
std::u16string g_profile_name;
bool LiveTextFix();  // game_info.cpp: settings.toml live_text_fix

bool Garbled(const uint16_t* p) {
    int bad = 0, n = 0;
    for (; n < 64 && p[n]; n++)
        if (p[n] < 0x20 || (p[n] > 0x7E && p[n] != 0x2026)) bad++;  // the ellipsis is the game's own cut
    return n >= 3 && bad * 4 >= n;  // a quarter or more
}

void NoteProfileName(const uint16_t* p) {
    std::u16string s;
    for (int i = 0; i < 64 && p[i]; i++) s += char16_t(p[i]);
    size_t dash = s.find(u" - ");
    if (dash == std::u16string::npos || dash == 0 || dash > 16) return;
    std::u16string name = s.substr(0, dash);
    for (char16_t c : name)
        if (c < 0x20 || c > 0x7E) return;
    if (s.find(u"ign") == std::u16string::npos) return;  // "Sign-in failed", "Not signed in: ..."
    g_profile_name = name;
}

// Prompts written as words follow the device in use, as the button icons do: phrases naming a button (never a
// lone word, so a START MISSION stays) get the PlayStation pad's or the keyboard's name for it. And the Controller
// Options page's subtitle, opened as KEYBOARD & MOUSE.
std::string PromptFor(const std::string& in, uint32_t set) {
    std::string upper = in;
    for (char& c : upper) c = char(std::toupper(static_cast<unsigned char>(c)));
    // the start screen takes any key or button (kbm.cpp): it says so, on every device
    if (upper.find("PRESS START TO BEGIN") != std::string::npos) {
        SetStartScreen();
        return set == 2 ? "PRESS ANY KEY" : "PRESS ANY BUTTON";  // no PLEASE, no TO BEGIN
    }
    if (set == 0) return in;
    auto key = [](const char* action, const char* fallback) {
        std::string k = KeyFor(action);
        return k.empty() ? std::string(fallback) : k;
    };
    // the names on the pad: SELECT and START up to the PS3, SHARE and OPTIONS on the PS4, CREATE and OPTIONS on the PS5
    int model = PlayStationModel();
    std::string start = model >= 4 ? "OPTIONS" : "START", select = model == 5 ? "CREATE" : model == 4 ? "SHARE" : "SELECT";
    const std::pair<const char*, std::string> kPlayStation[] = {
        {"PRESS START", "PRESS " + start}, {"START BUTTON", start + " BUTTON"}, {"BACK BUTTON", select + " BUTTON"},
        {"WHITE BUTTON", "L1 BUTTON"}, {"BLACK BUTTON", "R1 BUTTON"},
        {"LEFT TRIGGER", "L2"}, {"RIGHT TRIGGER", "R2"},
    };
    const std::pair<const char*, std::string> kKeyboard[] = {
        {"PRESS START", "PRESS ENTER"}, {"START BUTTON", "ENTER KEY"}, {"BACK BUTTON", key("back", "TAB") + " KEY"},
        {"WHITE BUTTON", key("vision", "V") + " KEY"}, {"BLACK BUTTON", key("team", "G") + " KEY"},
        {"LEFT TRIGGER", key("use_item", "F") + " KEY"}, {"RIGHT TRIGGER", "LEFT MOUSE BUTTON"},
        {"THUMBSTICKS", "MOUSE"},
    };
    std::string out = in;
    bool changed = false;
    auto apply = [&](const char* from, const std::string& to) {
        size_t at = 0, n = std::strlen(from);
        while ((at = upper.find(from, at)) != std::string::npos) {
            out.replace(at, n, to);
            upper.replace(at, n, to);
            at += to.size();
            changed = true;
        }
    };
    if (set == 1)
        for (auto& [from, to] : kPlayStation) apply(from, to);
    else
        for (auto& [from, to] : kKeyboard) apply(from, to);
    return changed ? out : in;
}

X86_FUNC(sub_00394860) {  // stdcall(name crc, wide text), edi the widget: a child text's string
    uint32_t crc = kernel::R32(ctx.esp + 4), text = kernel::R32(ctx.esp + 8);
    if (text) {
        static const uint32_t kSub = Crc32("L_SubTitle");
        const auto* p = static_cast<const uint16_t*>(kernel::HostPtr(text));
        std::string ascii;
        bool plain = true;
        for (int i = 0; i < 512 && p[i]; i++) {
            if (p[i] > 0x7E) plain = false;
            ascii += char(p[i] & 0x7F);
        }
        std::string upper = ascii;
        for (char& c : upper) c = char(std::toupper(static_cast<unsigned char>(c)));
        std::string to = ascii;
        if (g_keys_page) {
            LOG_FIRST(300, "keys page: child %08X widget %08X '%s'", crc, ctx.edi, ascii.c_str());
            std::string keyed = KeysPageText(upper);
            if (!keyed.empty()) {
                text = GuestWide(keyed);
                kernel::W32(ctx.esp + 8, text);
                ascii = upper = keyed;
            }
        }
        if (upper.find("CONTROLLER OPTIONS") != std::string::npos) {
            LOG_FIRST(8, "options: CONTROLLER OPTIONS set on child %08X (L_SubTitle %08X), widget %08X", crc, kSub,
                      ctx.edi);
            g_subtitle_widget = ctx.edi;  // the Controller Options page's subtitle, to change and put back
            g_subtitle_text = text;
            g_subtitle_crc = crc;
            if (g_kbm_page) {  // opened as KEYBOARD & MOUSE: its own subtitle from the start
                text = GuestWide("KEYBOARD & MOUSE");
                kernel::W32(ctx.esp + 8, text);
                ascii = upper = "KEYBOARD & MOUSE";
            }
        }
        if (plain) to = PromptFor(ascii, IconSet());
        if (to != ascii) {
            text = GuestWide(to);
            kernel::W32(ctx.esp + 8, text);
        }
    }
    if (text && LiveTextFix()) {
        const auto* p = static_cast<const uint16_t*>(kernel::HostPtr(text));
        NoteProfileName(p);
        if (Garbled(p)) {
            std::string name;
            for (char16_t c : g_profile_name) name += char(c);
            if (name.empty()) name = "PLAYER";
            LOG_FIRST(16, "text: garbled text (child %08X) shown as %s", crc, name.c_str());
            text = GuestWide(name);
            kernel::W32(ctx.esp + 8, text);
        }
    }
    static const uint32_t kTitle = Crc32("L_Title"), kSubTitle = Crc32("L_SubTitle");
    if ((crc == kTitle || crc == kSubTitle) && text) {
        std::string s;
        const auto* p = static_cast<const uint16_t*>(kernel::HostPtr(text));
        for (int i = 0; i < 64 && p[i]; i++) s += p[i] < 128 ? char(p[i]) : '?';
        uint32_t ret = kernel::R32(ctx.esp);
        LOG_FIRST(300, "title: %s '%s' widget %08X from %08X", crc == kTitle ? "L_Title" : "L_SubTitle", s.c_str(),
                  ctx.edi, ret);
    }
    __imp__sub_00394860(ctx, base);
}

// diagnostics: the outfitting title drawn as "TE": each way a string starting "TEAM" is drawn, with its length
X86_EXTERN_FUNC(__imp__sub_001CD780);
X86_FUNC(sub_001CD780) {  // thiscall(ecx font; string, ?, ?, style, ?, length)
    uint32_t text = kernel::R32(ctx.esp + 4);
    if (text) {
        const auto* p = static_cast<const uint16_t*>(kernel::HostPtr(text));
        if (p[0] == 'T' && p[1] == 'E' && p[2] == 'A' && p[3] == 'M') {
            std::string s;
            for (int i = 0; i < 40 && p[i]; i++) s += p[i] < 128 ? char(p[i]) : '?';
            uint32_t ret = kernel::R32(ctx.esp), len = kernel::R32(ctx.esp + 24);
            static std::mutex seen_lock;
            static std::unordered_map<uint64_t, bool> seen;
            std::lock_guard<std::mutex> lock(seen_lock);
            if (seen.emplace(uint64_t(ret) << 32 | len, true).second)
                LOG_FIRST(300, "drawtext: '%s' length %u args %08X %08X %08X %08X from %08X", s.c_str(), len,
                          kernel::R32(ctx.esp + 8), kernel::R32(ctx.esp + 12), kernel::R32(ctx.esp + 16),
                          kernel::R32(ctx.esp + 20), ret);
        }
    }
    __imp__sub_001CD780(ctx, base);
}

// The Options carousel (P_Options' Lst_Mainmenu) with a 7th entry, KEYBOARD & MOUSE. The game fills it from a table
// (0x00626948: {Menus dictionary string id, index}), its 6 entries 1..6 between two copies for the wrap, 0 and 7, and
// counts 6 in the code that labels the neighbours and opens the page. Those three are taken over here: 9 items,
// 1..7 between 0 and 8. Index 7 opens the Controller Options page in its keyboard mode (g_kbm_page).
namespace {
constexpr uint32_t kCarouselTable = 0x00626948, kMenusDictionary = 0x00641D94, kDictionaryText = 0x0023FFA0;
constexpr uint32_t kListAdd = 0x003920F0;     // stdcall(list), eax the entry, ecx its text
constexpr uint32_t kListSelect = 0x00391F10;  // stdcall(index, 0, 0), eax the list
constexpr uint32_t kSetWideText = 0x002E4820; // thiscall(length), ecx a widget's text (+0x24), eax the text
constexpr uint32_t kControllerMenu = 0x0032FEF0, kControllerSetUp = 0x00330330;
constexpr uint32_t kKeyboardIndex = 7, kEntries = 9;  // 0 and 8 the wrap's copies

uint32_t CarouselTable() {
    static uint32_t table = 0;
    if (table) return table;
    table = mem::AllocSystem(kEntries * 8);
    for (uint32_t i = 0; i < kEntries; i++) {
        uint32_t id = i >= 1 && i <= 6 ? kernel::R32(kCarouselTable + i * 8) : i == 8 ? 1 : 0;  // as the game's
        kernel::W32(table + i * 8, id);
        kernel::W32(table + i * 8 + 4, i);
    }
    return table;
}

// an entry's name, wide: the dictionary's, or ours
uint32_t EntryText(X86Context& ctx, uint32_t index) {
    if (index == kKeyboardIndex) return GuestWide("KEYBOARD & MOUSE");
    return kernel::CallGuest(ctx, kDictionaryText, {kMenusDictionary, kernel::R32(CarouselTable() + index * 8)});
}

uint32_t WideLength(uint32_t text) {
    const auto* p = static_cast<const uint16_t*>(kernel::HostPtr(text));
    uint32_t n = 0;
    while (n < 256 && p[n]) n++;
    return n;
}
}  // namespace

// the carousel's fill (edi the Options menu object, +4 its list)
X86_FUNC(sub_00315FA0) {
    uint32_t list = kernel::R32(ctx.edi + 4), table = CarouselTable();
    for (uint32_t i = 0; i < kEntries; i++) {
        uint32_t text = EntryText(ctx, i), eax = ctx.eax, ecx = ctx.ecx;
        ctx.eax = table + i * 8;
        ctx.ecx = text;
        kernel::CallGuest(ctx, kListAdd, {list});
        ctx.eax = eax;
        ctx.ecx = ecx;
    }
    uint32_t eax = ctx.eax;
    ctx.eax = list;
    kernel::CallGuest(ctx, kListSelect, {1, 0, 0});
    ctx.eax = eax;
    ctx.esp += 4;  // ret
}

// the carousel's labels (eax the Options menu object): the wrap's copies sent on to the entry they copy, then the two
// names each side (+8 one before, +0x0C two before, +0x10 one after, +0x14 two after)
X86_FUNC(sub_00315FE0) {
    uint32_t menu = ctx.eax, list = kernel::R32(menu + 4);
    int16_t selected = int16_t(kernel::R16(list + 0x9C));
    if (selected != -1) {
        uint32_t item = kernel::R32(list + 0x60) + uint32_t(selected) * 0x38;
        uint32_t index = kernel::R32(kernel::R32(item + 0x1C) + 4);
        constexpr uint32_t kReal = kEntries - 2;
        if (index == 0 || index == kEntries - 1) {
            index = index == 0 ? kReal : 1;
            uint32_t eax = ctx.eax;
            ctx.eax = list;
            kernel::CallGuest(ctx, kListSelect, {index, 0, 0});
            ctx.eax = eax;
        }
        auto wrap = [&](int i) { return uint32_t(((i - 1) % int(kReal) + int(kReal)) % int(kReal) + 1); };
        const std::pair<uint32_t, int> sides[] = {{8, -1}, {0x0C, -2}, {0x10, 1}, {0x14, 2}};
        for (auto [field, step] : sides) {
            uint32_t text = EntryText(ctx, wrap(int(index) + step)), widget = kernel::R32(menu + field);
            if (!widget || !text) continue;
            uint32_t eax = ctx.eax, ecx = ctx.ecx;
            ctx.eax = text;
            ctx.ecx = widget + 0x24;
            kernel::CallGuest(ctx, kSetWideText, {WideLength(text)});
            ctx.eax = eax;
            ctx.ecx = ecx;
        }
        // as the game: a marker shown on entry 5 in some modes of the profile (0x00709B08 +0x1B5, 2 to 4)
        uint32_t profile = kernel::R32(0x00709B08);
        uint8_t mode = profile ? kernel::G<uint8_t>(profile + 0x1B5) & 0x0F : 0;
        bool on = (mode == 2 || mode == 3 || mode == 4) && index == 5;
        if (uint32_t marker = kernel::R32(menu + 0x18))
            kernel::G<uint8_t>(marker + 0x18) = uint8_t((kernel::G<uint8_t>(marker + 0x18) & ~1u) | (on ? 1u : 0u));
    }
    ctx.esp += 4;  // ret
}

// the game's labels of the Controller Options rows the keyboard mode takes over, to put back
const std::pair<const char*, const char*> kControllerLabels[] = {
    {"InvertMouse", "INVERT LOOK"}, {"ControllerVibration", "VIBRATION"}, {"XAxisSensitivity", "LOOK X SENSITIVITY"},
    {"YAxisSensitivity", "LOOK Y SENSITIVITY"}, {"ButtonSetup", "GAME CONTROLS"},
};

void SetSubtitle(X86Context& ctx, uint32_t text) {
    if (g_subtitle_object && text) {  // the way the game set it (the wide setter)
        uint32_t eax = ctx.eax, ecx = ctx.ecx;
        ctx.eax = text;
        ctx.ecx = g_subtitle_object;
        kernel::CallGuest(ctx, 0x002E4820, {WideLength(text)});
        ctx.eax = eax;
        ctx.ecx = ecx;
        return;
    }
    if (!g_subtitle_widget || !text) return;
    uint32_t edi = ctx.edi;
    ctx.edi = g_subtitle_widget;
    kernel::CallGuest(ctx, kSetText, {g_subtitle_crc ? g_subtitle_crc : Crc32("L_SubTitle"), text});
    ctx.edi = edi;
}

// the page is made once and kept, its setup not run again when opened: the rows are labelled here, on each opening
void LabelControllerPage(X86Context& ctx, uint32_t menu) {
    if (g_kbm_page) {
        SetUpRows(ctx, menu, kController);
        SetSubtitle(ctx, GuestWide("KEYBOARD & MOUSE"));
        g_kbm_labelled = true;
        return;
    }
    if (!g_kbm_labelled) return;
    g_kbm_labelled = false;
    uint32_t page = kernel::R32(menu);
    for (auto [name, label] : kControllerLabels) {
        uint32_t eax = ctx.eax, ecx = ctx.ecx;
        ctx.ecx = page;
        ctx.eax = GuestAscii(name);
        uint32_t child = kernel::CallGuest(ctx, kFindChild, {});
        ctx.eax = eax;
        ctx.ecx = ecx;
        if (uint32_t widget = child ? kernel::R32(child + 8) : 0) SetText(ctx, widget, "L_OptionName", label);
    }
    SetUpRows(ctx, menu, kController);  // the game's own rows of ours (STICK RESPONSE, STICK DEAD ZONE)
    SetSubtitle(ctx, g_subtitle_text);
}

// the carousel's A (eax the Options menu object): KEYBOARD & MOUSE opens the Controller Options page in its keyboard
// mode, as the game opens it for entry 1; any other entry the game's way
X86_EXTERN_FUNC(__imp__sub_00316170);
X86_FUNC(sub_00316170) {
    uint32_t list = kernel::R32(ctx.eax + 4);
    int16_t selected = int16_t(kernel::R16(list + 0x9C));
    uint32_t index = 0;
    if (selected != -1) {
        uint32_t item = kernel::R32(list + 0x60) + uint32_t(selected) * 0x38;
        index = kernel::R32(kernel::R32(item + 0x1C) + 4);
    }
    g_kbm_page = index == kKeyboardIndex;
    g_keys_page = false;
    LOGI("options: carousel opens entry %u (item %d)%s", index, selected, g_kbm_page ? ", keyboard & mouse" : "");
    if (!g_kbm_page) {
        __imp__sub_00316170(ctx, base);  // pops its own return
        if (index == 1) {  // CONTROLLER: the game's labels back, if the keyboard's were on
            uint32_t menu = kernel::CallGuest(ctx, kControllerMenu, {});
            if (menu) LabelControllerPage(ctx, menu);
        }
        return;
    }
    uint32_t menu = kernel::CallGuest(ctx, kControllerMenu, {});
    if (menu) {
        kernel::CallGuest(ctx, kControllerSetUp, {menu});
        uint32_t esi = ctx.esi, eax = ctx.eax;
        ctx.esi = kernel::R32(menu);
        kernel::CallGuest(ctx, kChooserOpen, {});  // 0x0038FCC0: readies the page (esi) to be shown
        ctx.eax = kernel::R32(kMenus) + 0x10;
        kernel::CallGuest(ctx, kMenuPush, {kernel::R32(menu), 1, 0});
        ctx.esi = esi;
        ctx.eax = eax;
        LabelControllerPage(ctx, menu);
    }
    ctx.esp += 4;  // ret
}

// The game's string table (0x0023FFA0, cdecl(dictionary, id) -> wide text): texts that never pass the text setter
// above, such as the title screen's PLEASE PRESS START TO BEGIN, get the same wording for the device in use.
X86_EXTERN_FUNC(__imp__sub_0023FFA0);
X86_FUNC(sub_0023FFA0) {
    __imp__sub_0023FFA0(ctx, base);
    uint32_t text = ctx.eax;
    uint32_t set = IconSet();
    if (!text) return;
    const auto* p = static_cast<const uint16_t*>(kernel::HostPtr(text));
    std::string ascii;
    for (int i = 0; i < 512 && p[i]; i++) {
        if (p[i] > 0x7E) return;
        ascii += char(p[i]);
    }
    if (g_keys_page) {
        LOG_FIRST(40, "keys page: string %u '%s'", kernel::R32(ctx.esp + 8), ascii.c_str());
        std::string upper = ascii;
        for (char& c : upper) c = char(std::toupper(static_cast<unsigned char>(c)));
        std::string keyed = KeysPageText(upper);
        if (!keyed.empty()) {
            ctx.eax = GuestWide(keyed);
            return;
        }
    }
    // the Controller Options page opened as KEYBOARD & MOUSE: its subtitle, where the page fetches it on opening
    if (ascii == "CONTROLLER OPTIONS") {
        LOG_FIRST(8, "options: CONTROLLER OPTIONS fetched from the string table%s", g_kbm_page ? ", as KEYBOARD & MOUSE" : "");
        if (g_kbm_page) {
            ctx.eax = GuestWide("KEYBOARD & MOUSE");
            return;
        }
    }
    std::string to = PromptFor(ascii, set);
    if (to != ascii) ctx.eax = GuestWide(to);
}

// KEY BINDINGS' page asked for (kbm.cpp: the keyboard's picture there while it is on top); ended when it is left
uint32_t KeysPageFrom() { return g_keys_page ? g_keys_from.load() : 0; }
void EndKeysPage() { g_keys_page = false; }

// The wide text setter (thiscall(length), ecx the text, eax the string): the GAME CONTROLS labels come this way from
// the page's package; the Controller Options subtitle too.
X86_EXTERN_FUNC(__imp__sub_002E4820);
X86_FUNC(sub_002E4820) {
    uint32_t text = ctx.eax, length = kernel::R32(ctx.esp + 4);
    if (text && length && length < 200) {
        const auto* p = static_cast<const uint16_t*>(kernel::HostPtr(text));
        std::string ascii;
        bool plain = true;
        for (uint32_t i = 0; i < length; i++) {
            if (!p[i] || p[i] > 0x7E) plain = false;
            ascii += char(p[i] & 0x7F);
        }
        std::string upper = ascii;
        for (char& c : upper) c = char(std::toupper(static_cast<unsigned char>(c)));
        if (plain && upper == "CONTROLLER OPTIONS") {
            LOG_FIRST(8, "options: CONTROLLER OPTIONS set by the wide setter (%08X)", ctx.ecx);
            g_subtitle_object = ctx.ecx;
            if (!g_subtitle_text) g_subtitle_text = GuestWide("CONTROLLER OPTIONS");
            if (g_kbm_page) upper = "KEYBOARD & MOUSE", plain = false, text = GuestWide(upper);
        }
        if (g_keys_page) {
            LOG_FIRST(120, "keys page: set '%s'", ascii.c_str());
            std::string keyed = plain ? KeysPageText(upper) : "";
            if (!keyed.empty()) text = GuestWide(keyed);
        }
        if (text != ctx.eax) {
            ctx.eax = text;
            kernel::W32(ctx.esp + 4, WideLength(text));
        }
    }
    __imp__sub_002E4820(ctx, base);
}
