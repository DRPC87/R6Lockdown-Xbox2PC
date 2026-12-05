// Keyboard and mouse, read into controller 1's report: keys and mouse buttons press the pad's buttons, triggers and
// d-pad, keys move the left stick, and the mouse moves the right stick. The game sees one controller, so its menus,
// prompts and options work unchanged. Bindings live in settings.toml under [keyboard], action = "KEY", two keys an
// action at most ("W, UP"); the defaults follow the PC release's (data\keys.xml) where the console has the action.
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdlib>
#include <chrono>
#include <cmath>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <toml++/toml.hpp>

#include "app/app.h"
#include "core/input.h"
#include "core/log.h"
#include "gpu/texturedumper.h"
#include "kernel/kernel.h"

bool LookLog();  // game_info.cpp: settings.toml look_log
uint32_t KeysPageFrom();  // video_options.cpp: KEY BINDINGS opened GAME CONTROLS from this page (0: not)
void EndKeysPage();

namespace {

// what a key can press on the pad
enum Target : int {
    kA, kB, kX, kY, kBlack, kWhite, kLT, kRT,  // the report's analog buttons, in its order
    kUp, kDown, kLeft, kRight, kStart, kBack, kLS, kRS,  // its digital ones, in its order
    kForward, kBackward, kStrafeLeft, kStrafeRight, kWalk,  // the left stick
    kTargets
};

struct Action {
    const char* name;     // settings.toml key
    Target target;
    const char* keys;     // default, comma separated
};

// Defaults: the console's layout (Options > Controller Options > Game Controls, first person) with the PC
// release's key for the same action where it has one (data\keys.xml).
Action g_actions[] = {
    {"move_forward", kForward, "W, UP"},
    {"move_backward", kBackward, "S, DOWN"},
    {"strafe_left", kStrafeLeft, "A, LEFT"},
    {"strafe_right", kStrafeRight, "D, RIGHT"},
    {"walk", kWalk, "LSHIFT"},
    {"fire", kRT, "MOUSE1"},                   // RT: fire, use weapon
    {"zoom", kRS, "MOUSE2"},                   // right stick click
    {"use_item", kLT, "F, MOUSE3"},            // LT
    {"stance", kLS, "X, C"},                   // left stick click
    {"action", kA, "SPACE, ENTER"},            // A: action, move-to menu
    {"reload", kX, "R"},                       // X: reload, held for the rate of fire menu
    {"switch_weapon", kB, "1, MOUSE4"},        // B
    {"switch_item", kY, "2, MOUSE5"},          // Y
    {"team", kBlack, "G, T"},                  // black: team movement, go code
    {"vision", kWhite, "V, N"},                // white: vision modes
    {"peek_left", kLeft, "Q"},                 // d-pad left
    {"peek_right", kRight, "E"},               // d-pad right
    {"door_open", kUp, "WHEELUP, PAGEUP"},     // d-pad up: fluid door open
    {"door_close", kDown, "WHEELDOWN, PAGEDOWN"},  // d-pad down: fluid door close
    {"pause", kStart, "ESCAPE"},               // start
    {"back", kBack, "TAB"},                    // back: heartbeat sensor, in missions only (Esc is Back in the menus)
};
constexpr size_t kActions = sizeof(g_actions) / sizeof(g_actions[0]);

// mouse buttons and the wheel have no virtual key of their own here: codes above the keyboard's
constexpr int kWheelUp = 0x100, kWheelDown = 0x101;

struct KeyName {
    const char* name;
    int vk;
};
const KeyName kKeyNames[] = {
    {"MOUSE1", VK_LBUTTON}, {"MOUSE2", VK_RBUTTON}, {"MOUSE3", VK_MBUTTON}, {"MOUSE4", VK_XBUTTON1},
    {"MOUSE5", VK_XBUTTON2}, {"WHEELUP", kWheelUp}, {"WHEELDOWN", kWheelDown},
    {"SPACE", VK_SPACE}, {"ENTER", VK_RETURN}, {"ESCAPE", VK_ESCAPE}, {"TAB", VK_TAB}, {"BACKSPACE", VK_BACK},
    {"LSHIFT", VK_LSHIFT}, {"RSHIFT", VK_RSHIFT}, {"LCTRL", VK_LCONTROL}, {"RCTRL", VK_RCONTROL},
    {"LALT", VK_LMENU}, {"RALT", VK_RMENU}, {"CAPSLOCK", VK_CAPITAL},
    {"UP", VK_UP}, {"DOWN", VK_DOWN}, {"LEFT", VK_LEFT}, {"RIGHT", VK_RIGHT},
    {"INSERT", VK_INSERT}, {"DELETE", VK_DELETE}, {"HOME", VK_HOME}, {"END", VK_END},
    {"PAGEUP", VK_PRIOR}, {"PAGEDOWN", VK_NEXT},
    {"NUMPAD0", VK_NUMPAD0}, {"NUMPAD1", VK_NUMPAD1}, {"NUMPAD2", VK_NUMPAD2}, {"NUMPAD3", VK_NUMPAD3},
    {"NUMPAD4", VK_NUMPAD4}, {"NUMPAD5", VK_NUMPAD5}, {"NUMPAD6", VK_NUMPAD6}, {"NUMPAD7", VK_NUMPAD7},
    {"NUMPAD8", VK_NUMPAD8}, {"NUMPAD9", VK_NUMPAD9}, {"NUMPADPLUS", VK_ADD}, {"NUMPADMINUS", VK_SUBTRACT},
    {"COMMA", VK_OEM_COMMA}, {"PERIOD", VK_OEM_PERIOD}, {"SEMICOLON", VK_OEM_1}, {"SLASH", VK_OEM_2},
    {"TILDE", VK_OEM_3}, {"LBRACKET", VK_OEM_4}, {"BACKSLASH", VK_OEM_5}, {"RBRACKET", VK_OEM_6},
    {"QUOTE", VK_OEM_7}, {"MINUS", VK_OEM_MINUS}, {"EQUALS", VK_OEM_PLUS},
};

int KeyCode(std::string name) {
    for (char& c : name) c = char(std::toupper(static_cast<unsigned char>(c)));
    if (name.size() == 1 && ((name[0] >= 'A' && name[0] <= 'Z') || (name[0] >= '0' && name[0] <= '9'))) return name[0];
    if (name.size() >= 2 && name.size() <= 3 && name[0] == 'F') {
        int n = std::atoi(name.c_str() + 1);
        if (n >= 1 && n <= 12) return VK_F1 + n - 1;
    }
    for (const KeyName& k : kKeyNames)
        if (name == k.name) return k.vk;
    return 0;
}

// an action's keys, from its comma separated list
std::vector<int> g_keys[kActions];
void SetKeys(size_t i, const std::string& list);
void SetDefaults() {
    for (size_t i = 0; i < kActions; i++) SetKeys(i, g_actions[i].keys);
}

void SetKeys(size_t i, const std::string& list) {
    g_keys[i].clear();
    size_t at = 0;
    while (at <= list.size() && g_keys[i].size() < 2) {
        size_t end = list.find(',', at);
        if (end == std::string::npos) end = list.size();
        std::string name = list.substr(at, end - at);
        name.erase(0, name.find_first_not_of(" \t"));
        name.erase(name.find_last_not_of(" \t") + 1);
        if (!name.empty()) {
            if (int vk = KeyCode(name)) g_keys[i].push_back(vk);
            else LOGW("keyboard: %s: no key named %s", g_actions[i].name, name.c_str());
        }
        at = end + 1;
    }
}

std::string KeysText(size_t i) {
    std::string s;
    for (int vk : g_keys[i]) {
        std::string name;
        if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) name = char(vk);
        else if (vk >= VK_F1 && vk <= VK_F12) name = "F" + std::to_string(vk - VK_F1 + 1);
        else
            for (const KeyName& k : kKeyNames)
                if (k.vk == vk) name = k.name;
        if (name.empty()) continue;
        if (!s.empty()) s += ", ";
        s += name;
    }
    return s;
}

const bool g_defaults_set = (SetDefaults(), true);

// settings.toml mouse_sensitivity (1 to 20), mouse_invert_y, keyboard_mouse (off leaves the pad alone)
uint32_t g_sensitivity = 5;
bool g_invert_y = false;
bool g_enabled = true;
std::atomic<bool> g_pad_present{false};  // a pad on port 1, as the last read of it found
// the keyboard and mouse in use: on, or off with no pad to play with instead (PadHook)
// The keyboard and mouse work alongside a pad, whichever was used last (its icons shown): settings.toml
// keyboard_mouse (off left them out while a pad was plugged in, and no menu had the switch) is no longer read here
bool Active() { return true; }

// the icon set in use: 0 the game's Xbox ones, 1 a PlayStation pad's, 2 the keyboard's (texturedumper variants)
std::atomic<uint32_t> g_icon_set{0};
uint32_t g_icon_mode = 0;   // settings.toml button_icons: 0 the last device used, 1 Xbox, 2 PlayStation, 3 keyboard
bool g_raw_look = true;     // settings.toml mouse_raw: the mouse turns the view itself (MouseLook), else the stick
bool g_walk_toggle = false; // settings.toml walk_toggle: the walk key switches walking on and off, else held
bool g_ads_hold = false;    // settings.toml ads_hold: aim down the sights while the zoom key is held (the game toggles)

// the start screen (PLEASE PRESS START TO BEGIN): any key or button starts. Its page, as on top when the game
// fetched that text (SetStartScreen, video_options.cpp); the menu stack's top page is 0x0070A2BC +0x14/+0x18, a
// vector of 8 byte entries, the page +4 its name's CRC-32
std::atomic<uint32_t> g_start_page{0};
constexpr uint32_t kPlayPage = 0xC3B566BD;   // a mission being played
constexpr uint32_t kPausePage = 0x9FB586DE;  // its pause menu
uint32_t MenuTop() {
    uint32_t menus = kernel::R32(0x0070A2BC);
    if (!menus) return 0;
    uint32_t b = kernel::R32(menus + 0x14), e = kernel::R32(menus + 0x18);
    uint32_t page = b && e > b ? kernel::R32(e - 8) : 0;
    return page ? kernel::R32(page + 4) : 0;
}
std::atomic<int> g_ps_model{4};  // the PlayStation pad last used: 3 (and older), 4 or 5

// the keyboard's icons in the menus (set 3, make_button_icons.py): the triggers there are V and C (a briefing's
// scroll, the team outfitting's previous and next), not the mission's F and left click
std::atomic<bool> g_icons_menu{false};
// and on KEY BINDINGS' page (set 4): the same, and the page's picture a keyboard and mouse instead of the controller
std::atomic<bool> g_icons_keys{false};

void UseIcons(uint32_t set) {
    static uint32_t current = 0;
    if (g_icon_mode) set = std::min<uint32_t>(g_icon_mode, 3) - 1;  // chosen in the options, whatever is used
    g_icon_set = set;
    uint32_t variant = g_icons_keys ? 4 : set == 2 && g_icons_menu ? 3 : set;
    if (variant == current) return;
    bool logged = current >= 3 ? set == 2 : set == current;
    current = variant;
    gpu::texturedumper::SetVariant(variant);
    if (!logged)
        LOGI("keyboard: button icons for %s", set == 1 ? "a PlayStation pad" : set == 2 ? "the keyboard" : "an Xbox pad");
}

// the window, its focus and the mouse, kept by the window thread
HWND g_hwnd = nullptr;
std::atomic<bool> g_focused{false};
std::atomic<int32_t> g_mouse_x{0}, g_mouse_y{0};  // raw counts not yet taken, for the right stick
std::atomic<int32_t> g_view_x{0}, g_view_y{0};    // the same, for the player's view (MouseLook)
std::atomic<int64_t> g_look_seen{0};              // when the game last asked for the view's turn (ms)
// While the reload key is held the game shows its rate of fire menu (single shot up, burst left, full auto right,
// reload down), and while the action key is held at a door its squad command menu (open door, shotgun, breach,
// ram): both picked with the d-pad: the movement keys then press the d-pad instead of walking, and the mouse moves
// a pointer of its own from the centre that holds the d-pad towards the option it leans to; the view stays still.
std::atomic<bool> g_radial{false};
float g_radial_x = 0, g_radial_y = 0;
std::atomic<int32_t> g_wheel{0};                  // notches not yet taken, up positive

// the cursor stays hidden and inside the window while it has the focus. The hiding is the window thread's cursor
// count (ImGui answers WM_SETCURSOR before the game's hook sees it, so a null cursor there never took), so a change
// found on another thread is posted to the window.
constexpr UINT kCaptureMessage = WM_APP + 0x4B4D;
bool g_hidden = false;  // window thread

void ApplyCapture(bool on) {
    if (on) {
        RECT r;
        GetClientRect(g_hwnd, &r);
        MapWindowPoints(g_hwnd, nullptr, reinterpret_cast<POINT*>(&r), 2);
        ClipCursor(&r);
        if (!g_hidden) {
            while (ShowCursor(FALSE) >= 0) {}
            g_hidden = true;
        }
    } else {
        ClipCursor(nullptr);
        if (g_hidden) {
            while (ShowCursor(TRUE) < 0) {}
            g_hidden = false;
        }
    }
}

void Capture(bool on) {
    g_focused = on;
    if (g_hwnd) PostMessageW(g_hwnd, kCaptureMessage, on, 0);
}

// the focus as it is now: the window is shown and activated before the game's window hook hears of it, so its
// first WM_ACTIVATE never reaches here
bool Focused() {
    if (!g_hwnd || GetForegroundWindow() != g_hwnd || IsIconic(g_hwnd)) return false;
    return true;
}

// the capture follows the focus, checked at each read of the pad
void FollowFocus() {
    bool now = Focused();
    if (now != g_focused.load()) Capture(now);
}

void Window(void* hwnd) {
    g_hwnd = static_cast<HWND>(hwnd);
    FollowFocus();
    RAWINPUTDEVICE mouse{0x01, 0x02, 0, g_hwnd};  // generic desktop, mouse
    if (!RegisterRawInputDevices(&mouse, 1, sizeof(mouse))) LOGW("keyboard: no raw mouse input (%lu)", GetLastError());
}

bool Message(void* hwnd, uint32_t msg, uintptr_t wp, intptr_t lp, intptr_t* result) {
    if (hwnd != g_hwnd) return false;
    if (!Active()) {
        if (msg == kCaptureMessage || g_hidden) ApplyCapture(false);
        return false;
    }
    switch (msg) {
        case WM_INPUT: {
            RAWINPUT raw;
            UINT size = sizeof(raw);
            if (GetRawInputData(reinterpret_cast<HRAWINPUT>(lp), RID_INPUT, &raw, &size, sizeof(RAWINPUTHEADER)) !=
                    UINT(-1) &&
                raw.header.dwType == RIM_TYPEMOUSE && !(raw.data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE) && Focused()) {
                g_mouse_x += raw.data.mouse.lLastX;
                g_mouse_y += raw.data.mouse.lLastY;
                g_view_x += raw.data.mouse.lLastX;
                g_view_y += raw.data.mouse.lLastY;
            }
            return false;
        }
        case WM_MOUSEWHEEL:
            if (Focused()) g_wheel += GET_WHEEL_DELTA_WPARAM(wp) / WHEEL_DELTA;
            *result = 0;
            return true;
        case WM_ACTIVATE:
            Capture(LOWORD(wp) != WA_INACTIVE && !HIWORD(wp));
            return false;
        case WM_SIZE:
        case WM_MOVE:
            if (g_focused) Capture(true);
            return false;
        case kCaptureMessage:
            ApplyCapture(wp != 0 && g_focused);
            *result = 0;
            return true;
        case WM_SETCURSOR:
            if (g_focused && LOWORD(lp) == HTCLIENT) {
                SetCursor(nullptr);
                *result = TRUE;
                return true;
            }
            return false;
        case WM_SYSKEYDOWN:
            // Alt on its own opens the window menu, which takes the focus from the game
            if (wp == VK_MENU || wp == VK_LMENU || wp == VK_RMENU) {
                *result = 0;
                return true;
            }
            return false;
    }
    return false;
}

// the mouse into the right stick: its speed, in counts a second, over at least 10 ms (the game reads the pad more
// than once a frame), with the game's 360 dead zone stepped over so the smallest move turns
using Clock = std::chrono::steady_clock;
Clock::time_point g_sample_at = Clock::now();
float g_look_x = 0, g_look_y = 0;
int32_t g_pending_x = 0, g_pending_y = 0;
// a wheel notch holds its button this long, so the game sees it
Clock::time_point g_wheel_until[2];

constexpr float kGameDeadZone = 0.361f;

float LookAxis(float counts_per_second) {
    float full = 10000.0f / float(std::clamp<uint32_t>(g_sensitivity, 1, 20));  // counts a second for a full stick
    float v = std::min(std::fabs(counts_per_second) / full, 1.0f);
    if (v < 1e-4f) return 0.0f;
    return std::copysign(kGameDeadZone + (1.0f - kGameDeadZone) * v, counts_per_second);
}

bool Down(int vk, Clock::time_point now) {
    if (vk == kWheelUp) return now < g_wheel_until[0];
    if (vk == kWheelDown) return now < g_wheel_until[1];
    return (GetAsyncKeyState(vk) & 0x8000) != 0;
}

}  // namespace

void ShapeLeftStick(int port, input::Pad& pad);  // game_info.cpp

// game_info.cpp's pad hook: the pad's own left stick shaped, then the keyboard and mouse laid over controller 1
void PadHook(int port, input::Pad& pad) {
    ShapeLeftStick(port, pad);
    if (port != 0) return;
    // test: F9 (with the window in front) switches a pulled-out controller 1 on and off, keyboard and mouse
    // included, to see the game's CONTROLLER DISCONNECTED screen
    static bool f9_was = false, unplugged = false;
    bool f9 = g_hwnd && GetForegroundWindow() == g_hwnd && (GetAsyncKeyState(VK_F9) & 0x8000);
    if (f9 && !f9_was) {
        unplugged = !unplugged;
        LOGI("keyboard: F9, controller 1 %s for testing", unplugged ? "pulled out" : "back in");
    }
    f9_was = f9;
    if (unplugged) {
        pad = input::Pad{};
        return;
    }
    // the button icons follow the last device used (textures\replacement\buttons, tools/make_button_icons.py):
    // the pad's own presses and pushes here, before the keyboard's are laid over it
    if (pad.connected) {
        bool pushed = pad.buttons != 0 || std::abs(pad.lx) > 12000 || std::abs(pad.ly) > 12000 ||
                      std::abs(pad.rx) > 12000 || std::abs(pad.ry) > 12000;
        for (uint8_t a : pad.analog) pushed |= a > 0x40;
        if (pushed) {
            int model = input::PlayStationModel(0);
            if (model) g_ps_model = model;
            UseIcons(model ? 1 : 0);
        }
    }
    // OFF leaves the keyboard and mouse out only while a pad is there to play with: with none, they stay, so turning
    // them off with the keyboard cannot leave the game without a controller (CONTROLLER DISCONNECTED and no way out)
    g_pad_present = pad.connected;
    // the start screen: any pad button starts
    bool start_screen = g_start_page && MenuTop() == g_start_page.load();
    if (start_screen && pad.connected) {
        bool pressed = (pad.buttons & 0x00FF) != 0;
        for (uint8_t a : pad.analog) pressed |= a > 0x40;
        if (pressed) pad.buttons |= 0x0010;  // start
    }
    if (!Active()) return;
    // the keyboard and mouse are a controller in port 1 of their own: with no pad plugged in (or one that went to
    // sleep) the game still has one, instead of stopping on CONTROLLER DISCONNECTED
    pad.connected = true;
    static std::mutex lock;
    std::lock_guard guard(lock);
    FollowFocus();
    if (!g_focused) return;
    static bool logged = false;
    if (!logged) {
        logged = true;
        LOGI("keyboard: keyboard and mouse on controller 1 (%s)", pad.connected ? "with the controller" : "alone");
    }
    auto now = Clock::now();

    int32_t wheel = g_wheel.exchange(0);
    if (wheel > 0) g_wheel_until[0] = now + std::chrono::milliseconds(60);
    if (wheel < 0) g_wheel_until[1] = now + std::chrono::milliseconds(60);

    bool held[kTargets] = {};
    bool any = false;
    for (size_t i = 0; i < kActions; i++)
        for (int vk : g_keys[i])
            if (Down(vk, now)) {
                held[g_actions[i].target] = true;
                any = true;
            }

    // nothing from the keys while Alt is down: Alt+Tab is leaving the game, not pressing Tab
    if (GetAsyncKeyState(VK_MENU) & 0x8000) {
        for (bool& h : held) h = false;
        any = false;
    }
    g_pending_x += g_mouse_x.exchange(0);
    g_pending_y += g_mouse_y.exchange(0);
    bool mouse_moved = g_pending_x != 0 || g_pending_y != 0;  // before mouse look or the R menu take it
    // while the game turns the view from the mouse directly (MouseLook), the mouse leaves the right stick alone
    int64_t now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count();
    // Menus (the view not turning from the mouse for a moment): left click selects (A), right click and Esc go back
    // (B, and Back too: some pages, Video, Sounds, Xbox Live and the Options carousel, go back on Back alone; Esc keeps
    // Start too, for the screens that ask for it), the wheel moves up and down (its d-pad bindings).
    // A menu: any page on top but the mission's own (a mission's pause menu too, where the view still asks for its
    // turn); with no page known, the view not asking for a moment
    uint32_t top = MenuTop();
    bool in_menu = top ? top != kPlayPage : now_ms - g_look_seen.load() >= 250;
    bool on_pause = top == kPausePage;
    // KEY BINDINGS' page: the page that comes on top after it was asked for, until another one does
    static uint32_t keys_top = 0;
    uint32_t keys_from = KeysPageFrom();
    if (!keys_from) {
        keys_top = 0;
    } else if (!keys_top) {
        if (top && top != keys_from) keys_top = top;
    } else if (top != keys_top) {
        EndKeysPage();
        keys_from = keys_top = 0;
    }
    bool keys_shown = keys_from && keys_top && top == keys_top;
    bool icons_changed = keys_shown != g_icons_keys.exchange(keys_shown);
    if (icons_changed) LOGI("keyboard: KEY BINDINGS page %08X %s", keys_top, keys_shown ? "shown" : "left");
    // that page stays the keyboard's: no Y (the thumbsticks page, the controller's), no X (the sniper's page) and
    // no d-pad or left stick (up and down pick the controller's layouts, left and right their presets: the
    // controller presets, GUNNER, SOUTHPAW...: the keys follow the default), from the keys or a pad
    if (keys_shown) {
        held[kY] = held[kX] = false;  // nor X (R: the sniper's page)
        held[kLeft] = held[kRight] = held[kStrafeLeft] = held[kStrafeRight] = false;
        held[kUp] = held[kDown] = held[kForward] = held[kBackward] = false;  // up and down pick the other layouts
        pad.buttons &= uint16_t(~0x000Fu);  // the d-pad
        pad.ly = 0;
        pad.analog[kY - kA] = pad.analog[kX - kA] = 0;
        pad.lx = 0;
    }
    if (in_menu != g_icons_menu.exchange(in_menu) || icons_changed) UseIcons(g_icon_set);
    static uint32_t top_was = 0;
    if (top != top_was) {
        top_was = top;
        LOGI("keyboard: page %08X on top: %s", top, on_pause ? "pause menu" : in_menu ? "menu" : "mission");
    }
    int scroll = 0;  // C and V in the menus: -1 down, 1 up
    // Esc and right click, their presses followed in missions too: the press that opened the pause menu, still held
    // as it opens, is no back on it
    static bool back_was = false;
    static Clock::time_point b_until{}, check_at{}, back_until{};
    static uint32_t back_page = 0;
    bool back = Down(VK_ESCAPE, now) || Down(VK_RBUTTON, now);
    bool back_pressed = back && !back_was;
    back_was = back;
    // Esc goes back and nothing else there: as Start too, a page that takes Start first never saw the back; Enter is
    // Start as well as A instead (PRESS START, CONTROLLER DISCONNECTED). Left click is A alone, not fire too (which
    // scrolls a briefing's text).
    if (in_menu) {
        if (Down(VK_LBUTTON, now)) {
            held[kA] = true;
            held[kRT] = false;
        }
        // Back (Esc, right click): one page up a press. B first, briefly; if the page is still the same a moment later
        // (Video, Sounds, Xbox Live and the Options carousel go back on Back alone), Back, briefly. Both held at once
        // took the next page back too, on to the main menu. On the pause menu, B alone: it resumes the mission (its
        // ESC BACK), and Back there is something else.
        if (back_pressed) {
            b_until = now + std::chrono::milliseconds(80);
            if (!on_pause) {
                check_at = now + std::chrono::milliseconds(200);
                back_page = top;
            }
        }
        if (back_page && now >= check_at) {
            if (MenuTop() == back_page) back_until = now + std::chrono::milliseconds(80);
            back_page = 0;
        }
        if (back) {
            held[kStart] = false;  // Esc is no Start in the menus
            held[kRS] = false;     // nor right click zoom
        }
        held[kBack] = false;  // its key (Tab, the heartbeat sensor) is for missions: Back here only as Esc's
        if (now < b_until) held[kB] = true;
        if (now < back_until) held[kBack] = true;
        if (Down(VK_RETURN, now)) held[kStart] = true;
        // C and V scroll a text down and up (a briefing): the triggers and the right stick, whichever the page reads;
        // not crouch and vision here
        if (Down('C', now)) {
            scroll = -1;
            held[kRT] = true;
            held[kLS] = false;
        }
        if (Down('V', now)) {
            scroll = 1;
            held[kLT] = true;
            held[kWhite] = false;
        }
        // the start screen: any key starts
        bool key_down = false;
        for (int vk = 0x08; vk <= 0xFE && !key_down; vk++)
            if (vk != VK_MENU && vk != VK_LMENU && vk != VK_RMENU && (GetAsyncKeyState(vk) & 0x8000)) key_down = true;
        if (start_screen && (key_down || Down(VK_LBUTTON, now) || Down(VK_RBUTTON, now))) {
            held[kStart] = true;
            any = true;
        }
        any = any || held[kA] || held[kB] || held[kStart];
    }
    // The menus shown while a button is held, picked with the d-pad: rate of fire (X: reload), squad orders (black:
    // team), a door's actions (A: action). The movement keys and the mouse pick from them meanwhile.
    // ADS held (ads_hold): the game's zoom toggles on each press, so the key's press and release each press it
    // The game takes no second press while its view still zooms in, so the release's press waits for that: at
    // least 400 ms after the first; each press 100 ms long. Pressed again before then, nothing more is owed.
    static bool zoom_was = false, zoom_owed = false;
    static Clock::time_point zoom_until{}, zoom_pressed{};
    if (g_ads_hold && !in_menu) {
        bool zoom = held[kRS];
        if (zoom && !zoom_was) {
            if (zoom_owed) {
                zoom_owed = false;  // released and pressed again before its release press: still zoomed in
            } else {
                zoom_pressed = now;
                zoom_until = now + std::chrono::milliseconds(100);
                if (LookLog()) LOGI("keyboard: ADS hold: zoom in");
            }
        } else if (!zoom && zoom_was) {
            zoom_owed = true;
        }
        if (zoom_owed && now >= zoom_pressed + std::chrono::milliseconds(400)) {
            zoom_owed = false;
            zoom_pressed = now;
            zoom_until = now + std::chrono::milliseconds(100);
            if (LookLog()) LOGI("keyboard: ADS hold: zoom out");
        }
        zoom_was = zoom;
        held[kRS] = now < zoom_until;
        any = any || held[kRS];
    } else {
        zoom_was = held[kRS];
        zoom_owed = false;
    }
    // a tap of these (reload, a squad order, open a door) is no menu: the movement keys and the mouse go to the menu
    // only once one is held as long as the game takes to show it, so a tap while walking doesn't stop the walk
    static Clock::time_point hold_since{};
    static bool hold_was = false;
    bool hold = (held[kX] || held[kBlack] || held[kA]) && !in_menu;
    if (hold && !hold_was) hold_since = now;
    hold_was = hold;
    bool radial = hold && now - hold_since >= std::chrono::milliseconds(300);
    if (radial && !g_radial) g_radial_x = g_radial_y = 0;
    g_radial = radial;
    if (radial) {
        constexpr float kCountsForFull = 150.0f;
        g_radial_x += g_pending_x / kCountsForFull;
        g_radial_y -= g_pending_y / kCountsForFull;
        float m = std::sqrt(g_radial_x * g_radial_x + g_radial_y * g_radial_y);
        if (m > 1.0f) {
            g_radial_x /= m;
            g_radial_y /= m;
        }
        g_pending_x = g_pending_y = 0;
        bool up = held[kForward], down = held[kBackward], left = held[kStrafeLeft], right = held[kStrafeRight];
        if (std::fabs(g_radial_x) > 0.5f || std::fabs(g_radial_y) > 0.5f) {
            if (std::fabs(g_radial_x) > std::fabs(g_radial_y)) (g_radial_x > 0 ? right : left) = true;
            else (g_radial_y > 0 ? up : down) = true;
        }
        held[kUp] |= up;
        held[kDown] |= down;
        held[kLeft] |= left;
        held[kRight] |= right;
        held[kForward] = held[kBackward] = held[kStrafeLeft] = held[kStrafeRight] = false;
        g_look_x = g_look_y = 0;  // no stick look either
    } else if (g_raw_look && !in_menu) {
        g_pending_x = g_pending_y = 0;
    }
    float dt = std::chrono::duration<float>(now - g_sample_at).count();
    if (dt >= 0.010f) {
        g_look_x = LookAxis(g_pending_x / dt);
        g_look_y = LookAxis(-g_pending_y / dt) * (g_invert_y ? -1.0f : 1.0f);
        g_pending_x = g_pending_y = 0;
        g_sample_at = now;
    }
    bool looking = g_look_x != 0 || g_look_y != 0;
    // the walk key held, or switching walking on and off (walk_toggle)
    static bool walk_was = false, walk_on = false;
    if (held[kWalk] && !walk_was) walk_on = !walk_on;
    walk_was = held[kWalk];
    bool walking = g_walk_toggle ? walk_on : held[kWalk];
    if (any || mouse_moved) UseIcons(2);
    if (!any && !looking) return;

    pad.connected = true;
    for (int t = kA; t <= kRT; t++)
        if (held[t]) pad.analog[t - kA] = 0xFF;
    for (int t = kUp; t <= kRS; t++)
        if (held[t]) pad.buttons |= uint16_t(1u << (t - kUp));

    // the keys: a run by default, a walk while the walk key is held (the PC release's Shift runs; the console runs
    // on a full stick, so here Shift slows down), each axis at the same strength so diagonals stay as fast
    float x = float(held[kStrafeRight]) - float(held[kStrafeLeft]);
    float y = float(held[kForward]) - float(held[kBackward]);
    if (x != 0 || y != 0) {
        float strength = walking ? kGameDeadZone + (1.0f - kGameDeadZone) * 0.4f : 1.0f;
        pad.lx = int16_t(std::lround(x * strength * 32767.0f));
        pad.ly = int16_t(std::lround(y * strength * 32767.0f));
    }
    if (looking) {
        pad.rx = int16_t(std::lround(std::clamp(g_look_x, -1.0f, 1.0f) * 32767.0f));
        pad.ry = int16_t(std::lround(std::clamp(g_look_y, -1.0f, 1.0f) * 32767.0f));
    }
    if (scroll) pad.ry = int16_t(scroll * 32767);
}

constexpr int64_t kBindingsVersion = 4;  // 3: Tab no longer Back; 4: Tab the heartbeat sensor, in missions only

// settings.toml: [keyboard] bindings, and the mouse's settings beside the others
void KeyboardLoad(const void* table) {
    SetDefaults();
    const auto& t = *static_cast<const toml::table*>(table);
    // bindings saved before the layout followed the game's (no version) are left for the defaults
    const toml::table* k = t["keyboard"].as_table();
    if (k && (*k)["version"].value_or(int64_t(0)) >= kBindingsVersion)
        for (size_t i = 0; i < kActions; i++)
            if (auto v = (*k)[g_actions[i].name].value<std::string>()) SetKeys(i, *v);
}

void KeyboardSave(void* table) {
    auto& t = *static_cast<toml::table*>(table);
    toml::table k;
    k.insert_or_assign("version", int64_t(kBindingsVersion));
    for (size_t i = 0; i < kActions; i++) k.insert_or_assign(g_actions[i].name, KeysText(i));
    t.insert_or_assign("keyboard", std::move(k));
}

uint32_t& MouseSensitivitySetting() { return g_sensitivity; }
bool& MouseInvertSetting() { return g_invert_y; }
bool& KeyboardMouseSetting() { return g_enabled; }
void KeyboardWindow(void* hwnd) { Window(hwnd); }
bool KeyboardMessage(void* hwnd, uint32_t msg, uintptr_t wp, intptr_t lp, intptr_t* result) {
    return Message(hwnd, msg, wp, lp, result);
}

// Mouse look straight into the view (hooks.cpp, the look code's turn messages): the counts moved since the last
// call, as the turn's own units (radians, it seems: a stick's full turn a frame is a few hundredths), scaled by
// MOUSE SENSITIVITY. False while the keyboard and mouse are off or the window is not in front.
bool MouseLook(float& yaw, float& pitch) {
    auto now = Clock::now();
    int64_t now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count();
    int64_t last = g_look_seen.exchange(now_ms);
    int32_t dx = g_view_x.exchange(0), dy = g_view_y.exchange(0);
    // what the mouse did while the view wasn't asking (menus, a loading screen) is no turn of the view, nor what
    // it does picking from the rate of fire menu
    uint32_t top = MenuTop();
    if (now_ms - last > 250 || g_radial || (top && top != kPlayPage)) dx = dy = 0;
    if (!Active() || !g_focused || !g_raw_look) return false;
    constexpr float kRadiansPerCount = 0.0004f;  // at sensitivity 1; 5 is 0.002 (0.11 degrees a count)
    float k = kRadiansPerCount * float(std::clamp<uint32_t>(g_sensitivity, 1, 20));
    yaw = float(dx) * k;
    pitch = float(g_invert_y ? dy : -dy) * k;
    return dx != 0 || dy != 0;
}

// the PlayStation pad last used, for its buttons' names: 3 (PS3 and older: SELECT, START), 4 (SHARE, OPTIONS),
// 5 (CREATE, OPTIONS)
int PlayStationModel() { return g_ps_model.load(); }

// the button icons in use, for prompts written as words (video_options.cpp): 0 Xbox, 1 PlayStation, 2 keyboard
uint32_t IconSet() { return g_icon_set.load(); }

// the first key bound to a pad button, as the PC release names keys (for prompts): "" when none
std::string KeyFor(const char* action) {
    for (size_t i = 0; i < kActions; i++)
        if (std::strcmp(g_actions[i].name, action) == 0) {
            std::string names = KeysText(i);
            return names.substr(0, names.find(','));
        }
    return "";
}

uint32_t& ButtonIconsSetting() { return g_icon_mode; }
bool& MouseRawSetting() { return g_raw_look; }
bool& WalkToggleSetting() { return g_walk_toggle; }
// the icons again after BUTTON ICONS changed: the chosen set, or the keyboard's until another device is used
void ApplyButtonIcons() { UseIcons(g_icon_mode ? g_icon_mode - 1 : 2); }

bool& AdsHoldSetting() { return g_ads_hold; }
// the start screen's page: the one on top as the game fetches its PRESS START text (video_options.cpp)
void SetStartScreen() {
    uint32_t page = MenuTop();
    if (page && page != g_start_page.load()) {
        g_start_page = page;
        LOGI("keyboard: start screen is page %08X: any key or button starts", page);
    }
}

// the menu page on top, its name's CRC-32 (video_options.cpp)
uint32_t MenuTopPage() { return MenuTop(); }
