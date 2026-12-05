// Hooks for default.xbe. A strong definition replaces the recompiled function at that address.
#include "xdk/hle.h"

// IDirectSoundBuffer_SetConeAngles(buffer, inside, outside, apply): the host has no version, and the XDK's would
// read the host's buffer as its own CDirectSoundBuffer. Sound cones only shape 3D volume, so accept and ignore.
HLE_STDCALL(IDirectSoundBuffer_SetConeAngles, 4) { return 0; }

// Bink movies: the player (0x002F6CE0) decodes and advances one frame each time the game draws, never calling
// BinkWait, so a movie runs at the frame rate: right at the console's 30 fps, twice as fast at 60. A frame is
// decoded only once the movie's own clock (BINK +0x14 FrameRate / +0x18 FrameRateDiv) says it is due; a held
// frame skips its BinkNextFrame too and the last one stays on screen.
#include <chrono>
#include <mutex>
#include <unordered_map>

namespace {

constexpr uint32_t kBinkDoFrame = 0x00516BF0, kBinkNextFrame = 0x005171B0;  // stdcall (bink)
constexpr uint32_t kBinkFrameNum = 0x0C, kBinkFrameRate = 0x14, kBinkFrameRateDiv = 0x18;
constexpr uint32_t kMaxBehind = 3;  // frames: a pause or a slow load re-anchors instead of racing to catch up

using Clock = std::chrono::steady_clock;
struct MoviePace {
    Clock::time_point anchor;
    uint32_t anchor_frame = 0;
    uint32_t last_frame = 0;
    bool held = false;
};
std::mutex g_movie_lock;
std::unordered_map<uint32_t, MoviePace> g_movies;

// whether the frame the movie is at is due yet
bool FrameDue(uint32_t bink) {
    uint32_t frame = kernel::R32(bink + kBinkFrameNum);
    uint32_t rate = kernel::R32(bink + kBinkFrameRate), div = kernel::R32(bink + kBinkFrameRateDiv);
    if (!rate || !div) return true;
    auto now = Clock::now();
    std::lock_guard<std::mutex> lock(g_movie_lock);
    MoviePace& m = g_movies[bink];
    double elapsed = std::chrono::duration<double>(now - m.anchor).count();
    uint64_t due = m.anchor_frame + uint64_t(elapsed * rate / div);
    // a new movie in the handle, a Goto, or far behind: the clock starts again at this frame
    if (!m.anchor_frame || frame < m.last_frame || frame > due + 1 || frame + kMaxBehind < due) {
        m.anchor = now;
        m.anchor_frame = frame;
        due = frame;
    }
    m.last_frame = frame;
    m.held = frame > due;
    return !m.held;
}

bool TakeHeld(uint32_t bink) {
    std::lock_guard<std::mutex> lock(g_movie_lock);
    auto it = g_movies.find(bink);
    if (it == g_movies.end() || !it->second.held) return false;
    it->second.held = false;
    return true;
}

}  // namespace

X86_EXTERN_FUNC(__imp__sub_00516BF0);
X86_FUNC(sub_00516BF0) {  // BinkDoFrame
    uint32_t bink = kernel::R32(ctx.esp + 4);
    if (bink && !FrameDue(bink)) {
        ctx.eax = 0;
        ctx.esp += 8;  // ret 4
        return;
    }
    __imp__sub_00516BF0(ctx, base);
}

X86_EXTERN_FUNC(__imp__sub_005171B0);
X86_FUNC(sub_005171B0) {  // BinkNextFrame
    uint32_t bink = kernel::R32(ctx.esp + 4);
    if (bink && TakeHeld(bink)) {
        ctx.esp += 8;  // ret 4
        return;
    }
    __imp__sub_005171B0(ctx, base);
}

// Movies in widescreen. Bink copies each frame straight into the locked 640x480 back buffer, which the runtime
// stretches to the window, so a movie is placed by its file (BinkOpen, 0x00514FB0, stdcall(name, flags)):
// - a briefing slide (MisNNSlideN) plays behind the page, seen through a window in a band: narrowed with the page
//   to its 4:3 shape, its outermost columns drawn out across the sides, as the window reaches the page's sides;
// - a menu background (MainMenu, SecondaryMenu*, ThirdMenu*, Profile, PressStart, creator_smoke_loop) stays
//   stretched to the screen, as the menu backgrounds do;
// - any other full-screen movie (logos, intros, outros, credits) as the movie_aspect setting says: 0 original, 4:3
//   with black bars; 1 stretched to 16:9; 2 cropped to 16:9, its picture filling the screen at its own shape: a
//   letterboxed movie loses its bars (and its sides when wider than 16:9), a 4:3 one its top and bottom. The bars
//   are found from the frames: the fewest dark rows above and below, and dark columns at the sides, any frame has
//   had.
// A movie smaller than the screen is narrowed about the screen's centre, as the page around it is. Each copy goes to
// a scratch buffer first and is resampled into the back buffer.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <string>
#include <utility>

#include "app/app.h"
#include "core/log.h"
#include "kernel/kernel.h"
#include "kernel/memory.h"

namespace {
constexpr uint32_t kScreenWidth = 640, kScreenHeight = 480;
constexpr float kNarrow = (4.0f / 3.0f) / (16.0f / 9.0f);
uint32_t g_scratch = 0;  // 640x480, 32 bits a pixel
std::chrono::steady_clock::time_point g_background_seen{};  // a menu background movie's last frame copied
constexpr uint32_t kAspectOriginal = 0, kAspectStretched = 1, kAspectCropped = 2;

enum class MovieKind { Movie, Slide, Background };
std::mutex g_kinds_lock;
std::unordered_map<uint32_t, MovieKind> g_kinds;  // bink -> kind

MovieKind KindOf(std::string name) {
    for (char& c : name) c = char(std::tolower(static_cast<unsigned char>(c)));
    size_t slash = name.find_last_of("\\/");
    std::string file = slash == std::string::npos ? name : name.substr(slash + 1);
    if (file.rfind("mis", 0) == 0 && file.find("slide") != std::string::npos) return MovieKind::Slide;
    for (const char* bg : {"mainmenu", "secondarymenu", "thirdmenu", "profile", "pressstart", "creator_smoke_loop"})
        if (file.rfind(bg, 0) == 0) return MovieKind::Background;
    return MovieKind::Movie;
}

// the picture's extent seen so far in a movie's frames
struct Extent {
    int top = 480, bottom = -1, left = 640, right = -1;
};
std::unordered_map<uint32_t, Extent> g_extents;  // bink -> extent, under g_kinds_lock

// widens a movie's extent by a frame (w x 480, 32 bits a pixel); returns the extent
Extent SeeFrame(uint32_t bink, const uint8_t* px, uint32_t w, uint32_t h) {
    // a row is picture when enough of it is bright; the outermost columns are left out, as some movies carry a
    // bright line at their sides through their black bars
    constexpr uint8_t kBright = 40;
    constexpr uint32_t kMargin = 8, kMinBright = 32;
    int top = 480, bottom = -1, left = int(w), right = -1;
    for (uint32_t r = 0; r < h; r++) {
        const uint8_t* row = px + r * w * 4;
        uint32_t bright = 0;
        int first = -1, last = -1;
        for (uint32_t c = kMargin; c + kMargin < w; c++) {
            const uint8_t* p = row + c * 4;
            if (p[0] > kBright || p[1] > kBright || p[2] > kBright) {
                bright++;
                if (first < 0) first = int(c);
                last = int(c);
            }
        }
        if (bright < kMinBright) continue;
        top = std::min(top, int(r));
        bottom = std::max(bottom, int(r));
        left = std::min(left, first);
        right = std::max(right, last);
    }
    std::lock_guard<std::mutex> lock(g_kinds_lock);
    Extent& e = g_extents[bink];
    e.top = std::min(e.top, top);
    e.bottom = std::max(e.bottom, bottom);
    e.left = std::min(e.left, left);
    e.right = std::max(e.right, right);
    return e;
}

MovieKind KindOfBink(uint32_t bink) {
    std::lock_guard<std::mutex> lock(g_kinds_lock);
    auto it = g_kinds.find(bink);
    return it == g_kinds.end() ? MovieKind::Movie : it->second;
}
}  // namespace

X86_EXTERN_FUNC(__imp__sub_00514FB0);
X86_FUNC(sub_00514FB0) {  // BinkOpen(name, flags), stdcall
    uint32_t name = kernel::R32(ctx.esp + 4);
    std::string path;
    if (name) path = static_cast<const char*>(kernel::HostPtr(name));
    __imp__sub_00514FB0(ctx, base);
    if (!ctx.eax) return;
    MovieKind kind = KindOf(path);
    LOG_FIRST(64, "bink: open %s (%08X) as %s", path.c_str(), ctx.eax,
              kind == MovieKind::Slide ? "slide" : kind == MovieKind::Background ? "background" : "movie");
    std::lock_guard<std::mutex> lock(g_kinds_lock);
    g_kinds[ctx.eax] = kind;
}

uint32_t MovieAspect();  // game_info.cpp: the movie_aspect setting

X86_EXTERN_FUNC(__imp__sub_00516BB0);
X86_FUNC(sub_00516BB0) {  // BinkCopyToBuffer(bink, dest, pitch, height, x, y, flags), stdcall
    uint32_t a[7];
    for (uint32_t i = 0; i < 7; i++) a[i] = kernel::R32(ctx.esp + 4 + 4 * i);
    uint32_t bink = a[0], dest = a[1], pitch = a[2], x = a[4], y = a[5], flags = a[6];
    uint32_t w = bink ? kernel::R32(bink) : 0, h = bink ? kernel::R32(bink + 4) : 0;
    uint32_t type = flags & 0xF;  // 3..6: the 32 bit surfaces
    // a[3]: the player passes the movie's own height as the destination's, so only the screen bounds the copy
    MovieKind kind = bink ? KindOfBink(bink) : MovieKind::Movie;
    bool full = w == kScreenWidth;
    bool stretched = full && kind == MovieKind::Movie && MovieAspect() == kAspectStretched;
    bool narrow = app::Widescreen() && dest && pitch == kScreenWidth * 4 && type >= 3 && type <= 6 && w > 0 &&
                  h > 0 && x + w <= kScreenWidth && y + h <= kScreenHeight &&
                  !(full && kind == MovieKind::Background) && !stretched;
    if (bink && full && kind == MovieKind::Background) g_background_seen = std::chrono::steady_clock::now();
    if (!narrow) return __imp__sub_00516BB0(ctx, base);
    if (!g_scratch) g_scratch = mem::AllocSystem(kScreenWidth * kScreenHeight * 4);
    kernel::W32(ctx.esp + 4 + 4 * 1, g_scratch);
    kernel::W32(ctx.esp + 4 + 4 * 2, w * 4);
    kernel::W32(ctx.esp + 4 + 4 * 3, h);
    kernel::W32(ctx.esp + 4 + 4 * 4, 0);
    kernel::W32(ctx.esp + 4 + 4 * 5, 0);
    __imp__sub_00516BB0(ctx, base);
    // the frame's columns x..x+w narrowed about the screen's centre, linear across
    float left = 320.0f + (float(x) - 320.0f) * kNarrow, width = float(w) * kNarrow;
    int nx = int(std::lround(left)), nw = std::max(1, int(std::lround(width)));
    const uint8_t* src = static_cast<const uint8_t*>(kernel::HostPtr(g_scratch));
    uint8_t* dst = static_cast<uint8_t*>(kernel::HostPtr(dest));
    if (full && kind == MovieKind::Movie && y == 0 && h == kScreenHeight && MovieAspect() == kAspectCropped) {
        // the picture (its letterbox bars left out when it has them) cut to 16:9 about its centre and spread over the
        // whole screen: the screen shows the 640x480 buffer at 16:9, so a 16:9 piece of the picture keeps its shape
        Extent e = SeeFrame(bink, src, w, h);
        int bar = std::min(e.top, int(h) - 1 - e.bottom);
        bool letterboxed = e.right >= 0 && e.left < 24 && e.right >= int(w) - 24 && bar >= 16;
        float px0 = 0.0f, py0 = letterboxed ? float(bar) : 0.0f, pw = float(w), ph = float(h) - 2.0f * py0;
        float sx0 = px0, sy0 = py0, sw = pw, sh = ph;
        if (pw / ph > 16.0f / 9.0f) {
            sw = ph * 16.0f / 9.0f;
            sx0 = px0 + (pw - sw) * 0.5f;
        } else {
            sh = pw * 9.0f / 16.0f;
            sy0 = py0 + (ph - sh) * 0.5f;
        }
        for (uint32_t r = 0; r < h; r++) {
            uint8_t* out = dst + r * pitch;
            float sr = sy0 + (float(r) + 0.5f) * sh / float(h) - 0.5f;
            int r0 = std::clamp(int(sr), 0, int(h) - 1), r1 = std::min(r0 + 1, int(h) - 1);
            float tr = std::clamp(sr - float(r0), 0.0f, 1.0f);
            const uint8_t* a0 = src + r0 * w * 4;
            const uint8_t* a1 = src + r1 * w * 4;
            for (uint32_t c = 0; c < w; c++) {
                float sc = sx0 + (float(c) + 0.5f) * sw / float(w) - 0.5f;
                int c0 = std::clamp(int(sc), 0, int(w) - 1), c1 = std::min(c0 + 1, int(w) - 1);
                float tc = std::clamp(sc - float(c0), 0.0f, 1.0f);
                for (int k = 0; k < 4; k++) {
                    float top = a0[c0 * 4 + k] * (1.0f - tc) + a0[c1 * 4 + k] * tc;
                    float low = a1[c0 * 4 + k] * (1.0f - tc) + a1[c1 * 4 + k] * tc;
                    out[c * 4 + k] = uint8_t(top * (1.0f - tr) + low * tr + 0.5f);
                }
            }
        }
        return;
    }
    if (full && kind == MovieKind::Slide) {
        // a slide's sides carry on its own outer columns (the panel at the page's sides), drawn out across them
        constexpr int kEdge = 16;
        int end = std::min(nx + nw, int(kScreenWidth));
        for (uint32_t r = 0; r < h; r++) {
            const uint8_t* row = src + r * w * 4;
            uint8_t* out = dst + (y + r) * pitch;
            for (int cx = 0; cx < std::max(nx, 0); cx++) {
                int sc = std::clamp(cx * kEdge / std::max(nx, 1), 0, kEdge - 1);
                std::memcpy(out + cx * 4, row + sc * 4, 4);
            }
            for (int cx = end; cx < int(kScreenWidth); cx++) {
                int span = int(kScreenWidth) - end;
                int sc = int(w) - kEdge + std::clamp((cx - end) * kEdge / std::max(span, 1), 0, kEdge - 1);
                std::memcpy(out + cx * 4, row + sc * 4, 4);
            }
        }
    } else if (full) {
        // the sides: black
        int end = std::min(nx + nw, int(kScreenWidth));
        for (uint32_t r = 0; r < h; r++) {
            const uint8_t* row = src + r * w * 4;
            uint8_t* out = dst + (y + r) * pitch;
            for (int cx = 0; cx < int(kScreenWidth); cx++) {
                if (cx == std::max(nx, 0)) cx = end;
                if (cx >= int(kScreenWidth)) break;
                for (int c = 0; c < 3; c++) out[cx * 4 + c] = 0;
                out[cx * 4 + 3] = row[cx * 4 + 3];
            }
        }
    }
    for (uint32_t r = 0; r < h; r++) {
        const uint8_t* row = src + r * w * 4;
        uint8_t* out = dst + (y + r) * pitch;
        for (int j = 0; j < nw; j++) {
            int cx = nx + j;
            if (cx < 0 || cx >= int(kScreenWidth)) continue;
            float s = (float(j) + 0.5f) * float(w) / float(nw) - 0.5f;
            s = std::clamp(s, 0.0f, float(w - 1));
            uint32_t i0 = uint32_t(s), i1 = std::min(i0 + 1, w - 1);
            float t = s - float(i0);
            for (int c = 0; c < 4; c++) {
                float v = row[i0 * 4 + c] * (1.0f - t) + row[i1 * 4 + c] * t;
                out[cx * 4 + c] = uint8_t(v + 0.5f);
            }
        }
    }
}

// The movie player (0x002F6CE0, esi = the BINK, stdcall(target, ?, ?)) copies a menu background movie's frame into
// the back buffer each frame, the menu drawn over it. While a page loads its next movie the handle is null for a frame
// or two and nothing is copied: here the cleared back buffer then showed as a black flash behind the menu (the
// console's slower frame rate hid the gap). The back buffer still holds the movie's frame from its last pass, so in
// that gap the frame is given back to the renderer: each pixel's lowest blue bit flipped, so the runtime sees the
// whole buffer written by the CPU and uploads it over the clear.
#include <chrono>

X86_EXTERN_FUNC(__imp__sub_002F6CE0);
X86_FUNC(sub_002F6CE0) {
    using namespace std::chrono;
    if (ctx.esi == 0 && g_background_seen.time_since_epoch().count() &&
        steady_clock::now() - g_background_seen < milliseconds(1500)) {
        static uint32_t locked = 0;
        if (!locked) locked = mem::AllocSystem(16);
        uint32_t target = kernel::R32(ctx.esp + 4), surface = target ? kernel::R32(target + 8) : 0;
        if (surface && locked) {
            kernel::W32(locked, 0);
            kernel::W32(locked + 4, 0);
            uint32_t esi = ctx.esi;
            kernel::CallGuest(ctx, 0x00575FD0, {surface, locked, 0, 0x40});  // D3DSurface_LockRect
            ctx.esi = esi;
            uint32_t pitch = kernel::R32(locked), bits = kernel::R32(locked + 4);
            if (bits && pitch >= kScreenWidth * 4) {
                uint8_t* p = static_cast<uint8_t*>(kernel::HostPtr(bits));
                for (uint32_t y = 0; y < kScreenHeight; y++)
                    for (uint32_t x = 0; x < kScreenWidth; x++) p[size_t(y) * pitch + x * 4] ^= 1;
                LOG_FIRST(10, "bink: no movie this frame, background frame kept");
            }
        }
    }
    __imp__sub_002F6CE0(ctx, base);
}

// Xbox Live sign-in (P_SignIN): with no Live account on the machine the list holds only NEW ACCOUNT, which quits the
// game. Y there opens the Live main menu (P_LiveMain) the way a finished sign-in does (0x003C0D01: the menu's object,
// 0x002E6A70, then its Open(true), 0x002E6F50 thiscall(bool), which pushes the page), to look at the menus behind it. The sign-in page leaves Y to the menus' do-nothing handlers (0x000213B0
// stdcall(2 args), 0x00211DE0 stdcall(1 arg), both "not handled"), so those look for it: Y held, newly, with the
// sign-in page on top of the menu stack (0x0070A2BC: +0x14/+0x18 a vector of 8 byte entries, the page +4 its name's
// CRC-32).
#include "core/input.h"

bool LivePecUnlock();    // game_info.cpp: settings.toml switches
bool SignInSkipLabel();
bool LookLog();

namespace {
constexpr uint32_t kLiveMain = 0x002E6A70, kLiveMainOpen = 0x002E6F50, kMenus = 0x0070A2BC;
constexpr uint32_t kSignInMenu = 0x002E2490;  // the sign-in menu's object, +8 its page widget
constexpr uint32_t kSetText = 0x00394860;     // stdcall(name crc, wide text), edi the widget
bool g_signin_y_held = false;
bool g_signin_labelled = false;
uint32_t NameCrc(const char* s);

// the footer's Y label on the sign-in page: SKIP, set once each time the page comes up
void LabelSignInY(X86Context& ctx) {
    static uint32_t text = 0;
    if (!text) {
        const char16_t kSkip[] = u"SKIP";
        text = mem::AllocSystem(sizeof(kSkip));
        std::memcpy(kernel::HostPtr(text), kSkip, sizeof(kSkip));
    }
    uint32_t eax = ctx.eax, ecx = ctx.ecx, edx = ctx.edx, edi = ctx.edi;
    uint32_t menu = kernel::CallGuest(ctx, kSignInMenu, {});
    uint32_t widget = menu ? kernel::R32(menu + 8) : 0;
    if (widget) {
        ctx.edi = widget;
        kernel::CallGuest(ctx, kSetText, {NameCrc("Y_Text"), text});
    }
    LOG_FIRST(4, "signin: Y labelled SKIP on widget %08X", widget);
    ctx.eax = eax;
    ctx.ecx = ecx;
    ctx.edx = edx;
    ctx.edi = edi;
}

uint32_t NameCrc(const char* s) {
    uint32_t c = 0xFFFFFFFFu;
    for (; *s; ++s) {
        c ^= uint8_t(*s);
        for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    return ~c;
}

uint32_t TopPage() {
    uint32_t menus = kernel::R32(kMenus);
    if (!menus) return 0;
    uint32_t begin = kernel::R32(menus + 0x14), end = kernel::R32(menus + 0x18);
    if (!begin || end <= begin) return 0;
    uint32_t page = kernel::R32(end - 8);
    return page ? kernel::R32(page + 4) : 0;
}

void SignInY(X86Context& ctx, const char* from) {
    // these run often and anywhere: the page first (memory reads), the controllers only on the sign-in page
    static const uint32_t kSignIn = NameCrc("P_SignIN");
    if (TopPage() != kSignIn) {
        g_signin_y_held = true;  // a Y held on arriving is not a press
        g_signin_labelled = false;
        return;
    }
    if (!g_signin_labelled && SignInSkipLabel()) {
        g_signin_labelled = true;
        LabelSignInY(ctx);
    }
    bool y = (input::HeldOnAnyController() & 0x8000) != 0;
    bool pressed = y && !g_signin_y_held;
    g_signin_y_held = y;
    LOG_FIRST(4, "signin: sign-in page seen in %s", from);
    if (!pressed) return;
    uint32_t eax = ctx.eax, ecx = ctx.ecx, edx = ctx.edx;
    LOGI("signin: Y, opening the Live main menu without signing in");
    uint32_t live = kernel::CallGuest(ctx, kLiveMain, {});
    if (live) {
        ctx.ecx = live;
        kernel::CallGuest(ctx, kLiveMainOpen, {1});
    }
    ctx.eax = eax;
    ctx.ecx = ecx;
    ctx.edx = edx;
}
}  // namespace

X86_EXTERN_FUNC(__imp__sub_000213B0);
X86_FUNC(sub_000213B0) {
    SignInY(ctx, "213B0");
    __imp__sub_000213B0(ctx, base);
}

X86_EXTERN_FUNC(__imp__sub_00211DE0);
X86_FUNC(sub_00211DE0) {
    SignInY(ctx, "211DE0");
    __imp__sub_00211DE0(ctx, base);
}

// P.E.C. MODE on the Live main menu (B_CareerMode) is enabled from a flag of the player's object (0x00709B00 points
// at it, +0x24D), cleared when the object is set up (0x00027C60, stdcall(this), returns this) and otherwise only
// filled from Live, which this build never reaches. With live_pec_unlock the flag is set as the object is made, so
// the menu builds the button enabled. (Setting it as the menu refreshed the button, 0x002E72A0, flipped the button
// while the page was being built, and its animation crashed.)
namespace {
constexpr uint32_t kPecUnlocked = 0x24D;
}  // namespace

X86_EXTERN_FUNC(__imp__sub_00027C60);
X86_FUNC(sub_00027C60) {
    __imp__sub_00027C60(ctx, base);
    if (LivePecUnlock() && ctx.eax) {
        kernel::G<uint8_t>(ctx.eax + kPecUnlocked) = 1;
        LOGI("live: P.E.C. mode unlocked without Live (player %08X)", ctx.eax);
    }
}

// Diagnostics for mouse look: 0x002523D0 turns one stick axis of a pad report (dx the axis, [ebx+0x30] the last
// values) into the game's -1000..1000 past its 360 dead zone and hands it to an action's handler. stdcall(4): the
// handler object (its bindings, 20 bytes each, +0x25C the action; its virtual +0x7C takes the value), a flag, the
// binding's index, the axis' slot in the report.
// Each axis and action is logged once, with the handler, to find the look code the mouse will feed directly.
#include <set>
#include <utility>
X86_EXTERN_FUNC(__imp__sub_002523D0);
X86_FUNC(sub_002523D0) {
    if (!LookLog()) {
        __imp__sub_002523D0(ctx, base);
        return;
    }
    uint32_t handler = kernel::R32(ctx.esp + 4), flag = kernel::R32(ctx.esp + 8);
    uint32_t binding = kernel::R32(ctx.esp + 12), axis = kernel::R32(ctx.esp + 16);
    uint32_t entry = handler + binding * 20;
    uint32_t action = kernel::R32(entry + 0x25C);
    uint32_t vtable = handler ? kernel::R32(handler) : 0, fn = vtable ? kernel::R32(vtable + 0x7C) : 0;
    static std::mutex lock;
    static std::set<std::pair<uint32_t, uint32_t>> seen;
    bool fresh;
    {
        std::lock_guard<std::mutex> guard(lock);
        fresh = seen.size() < 64 && seen.emplace(axis, action ^ fn).second;
    }
    if (fresh)
        LOGI("look: axis %u binding %u action %08X handler %08X (+7C %08X) flag %08X value %d from %08X", axis,
             binding, action, handler, fn, flag, int16_t(ctx.edx), kernel::R32(ctx.esp));
    __imp__sub_002523D0(ctx, base);
}

// Mouse look into the view. The look code (0x00024420's caller around 0x000244E2) reads the right stick, shapes it
// (sensitivity, response curve, smoothing) and sends the player two messages a frame, each with its turn as a float
// set by 0x00018ED0 (thiscall(message), the float on the stack, ret 4): left/right (type 0x16) from 0x000246C4 and
// up/down (type 0x08) from 0x0002471C, both already turned the game's way round (negated, the up/down also flipped
// by INVERT LOOK). The mouse's own turn is added to those, so it goes straight into the view: no stick's top speed,
// no ramp. kbm.cpp keeps the mouse off the right stick while these come.
bool MouseLook(float& yaw, float& pitch);  // kbm.cpp

X86_EXTERN_FUNC(__imp__sub_00018ED0);
X86_FUNC(sub_00018ED0) {
    uint32_t ret = kernel::R32(ctx.esp);
    if (ret == 0x000246C9 || ret == 0x00024721) {
        static float yaw = 0, pitch = 0;
        if (ret == 0x000246C9 && !MouseLook(yaw, pitch)) yaw = pitch = 0;  // once a frame: the left/right comes first
        float add = ret == 0x000246C9 ? -yaw : -pitch;
        if (add != 0) {
            float v;
            uint32_t bits = kernel::R32(ctx.esp + 4);
            std::memcpy(&v, &bits, 4);
            LOG_FIRST(8, "look: %s from the stick %.5f, the mouse adds %.5f", ret == 0x000246C9 ? "yaw" : "pitch", v,
                      add);
            v += add;
            std::memcpy(&bits, &v, 4);
            kernel::W32(ctx.esp + 4, bits);
        }
        if (ret == 0x00024721) yaw = pitch = 0;
    }
    __imp__sub_00018ED0(ctx, base);
}
