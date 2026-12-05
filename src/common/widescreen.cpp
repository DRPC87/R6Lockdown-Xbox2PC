// Widescreen, step 1: the 3D view, Hor+.
//
// The game draws a 640x480 frame for a 4:3 TV; on a widescreen output the runtime shows it 16:9. The camera's field
// of view (+0xB0, 45 degrees) is horizontal: its frustum builder (0x00241511) takes t = tan(fov / 2) as the
// horizontal half extent and t / aspect (+0xB4, 4:3) as the vertical one. For 16:9 the vertical extent stays and the
// horizontal one widens by 16:9 over 4:3: fov becomes 2 atan(k t) and aspect k * aspect. The camera keeps them, so
// everything reading it after the builder (the lights' screen rectangles among them) sees the same widened view;
// what was written is remembered per camera so a frame does not widen it again, and a new angle the game sets (a
// scope, a zoom, a cutscene camera) is widened once in turn.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <atomic>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "app/app.h"
#include "cpu/x86_context.h"
#include "kernel/kernel.h"
#include "kernel/memory.h"

void LocalSetSimpleState(uint32_t method, uint32_t value);  // d3d8.cpp (local patch)
uint32_t LocalGetSimpleState(uint32_t method);              // d3d8.cpp (local patch)

namespace {
constexpr uint32_t kCameraFov = 0xB0, kCameraAspect = 0xB4;
constexpr float kWiden = (16.0f / 9.0f) / (4.0f / 3.0f);

float F(uint32_t va) {
    float v;
    std::memcpy(&v, kernel::HostPtr(va), 4);
    return v;
}
void SetF(uint32_t va, float v) { std::memcpy(kernel::HostPtr(va), &v, 4); }

struct Widened {
    float fov = 0, aspect = 0;  // the values written, bit for bit
};
std::mutex g_cameras_lock;
std::unordered_map<uint32_t, Widened> g_cameras;
}  // namespace

// [[hook]] at 0x00241511, before the frustum builder reads the fov (ebx: the camera)
void WidescreenFovBegin(X86Context& ctx, uint8_t* base) {
    (void)base;
    if (!app::Widescreen()) return;
    uint32_t cam = ctx.ebx;
    float fov = F(cam + kCameraFov), aspect = F(cam + kCameraAspect);
    std::lock_guard<std::mutex> lock(g_cameras_lock);
    Widened& w = g_cameras[cam];
    if (fov != w.fov && fov > 0.0f && fov < 3.1f) {
        w.fov = 2.0f * std::atan(kWiden * std::tan(fov * 0.5f));
        SetF(cam + kCameraFov, w.fov);
    }
    if (aspect != w.aspect && aspect > 0.0f) {
        w.aspect = aspect * kWiden;
        SetF(cam + kCameraAspect, w.aspect);
    }
}

// The hud_scale setting (percent) scales the mission HUD.
//
// Magma draws in a 640x480 space the runtime stretches to the window, so at 16:9 every 2D element is kWiden too
// wide. Widescreen lays it out again: an element is narrowed about the centre line, which keeps menus 4:3 in the
// middle, and in a mission an element in the left or right third then moves out by the room that freed, so the HUD
// keeps its 4:3 distance from the edges. Out of a mission the page is 4:3, bands across the screen and images
// touching its sides too, as panels drawn into them line up with the page's text, and the bars beside the page carry
// them on as the game drew them; backgrounds (pictures from the top to the bottom) stay stretched to the screen. In a
// mission, elements nearly as wide as the screen (fades, overlays) stay as drawn, as do the
// goggle mask and the markers the game projects from the 3D view stay as drawn.
//
// Lone textured quads go through 0x001CC600: four XYZRHW | DIFFUSE | TEX1 vertices (28 bytes: x, y, z, rhw, colour,
// u, v) in 0x0070E7D0, drawn as a fan, with the D3D texture the drawer bound in 0x007091D0. Text goes through
// 0x001CE440(font, quads): the font's quad list at [font + 0x480], four vertices of the same layout a quad.

#include <chrono>

#include "core/log.h"

uint32_t HudMaskMode();  // game_info.cpp: 0 all masks, 1 the main one off, 2 all off
uint32_t HudScale();  // game_info.cpp: the hud_scale setting, percent

const char* HudTextureName(uint32_t tex);  // below: a P_HUD_RSE texture's name, or empty

namespace {
constexpr uint32_t kQuad = 0x0070E7D0, kStride = 28;
constexpr float kWidth = 640.0f, kHeight = 480.0f, kCentreX = 320.0f, kCentreY = 240.0f;
constexpr float kMessageTop = 130.0f;  // a mission's centred messages start above this (their first line's top)
constexpr float kLineGap = 10.0f;  // a message's next line starts within this of the one above's bottom
constexpr float kFullWidth = 560.0f;
constexpr float kFillWidth = 320.0f;  // pieces at least this wide carry on into the bars beside the page  // elements at least this wide stay as drawn
constexpr float kRoom = kCentreX - kCentreX / kWiden;  // 80: how far a side element moves out

bool StartsWith(std::string_view name, std::string_view prefix) {
    if (name.size() < prefix.size()) return false;
    for (size_t i = 0; i < prefix.size(); ++i)
        if (std::tolower(static_cast<unsigned char>(name[i])) != prefix[i]) return false;
    return true;
}

// the goggle mask: HUD_nose_* along the bottom, HUD_top_* along the top
bool MaskPiece(std::string_view name) { return StartsWith(name, "hud_nose_") || StartsWith(name, "hud_top_"); }

// night vision's and thermal's own mask: HBSMaskScanlineTOP and HBSMaskScanlineBOTTOM
bool VisionMaskPiece(std::string_view name) { return StartsWith(name, "hbsmaskscanline"); }

// drawn where the game projects a point of the 3D view, which is already widened
bool Projected(std::string_view name) {
    return StartsWith(name, "hud_objective_pointer") || StartsWith(name, "hud_reticule_teampointer") ||
           StartsWith(name, "hud_reticule_friend") || StartsWith(name, "hud_braquet");
}

// the mission HUD's own frames: a mission is on while they are drawn
bool MissionPiece(std::string_view name) { return StartsWith(name, "hud_frame_") || StartsWith(name, "hud_life"); }

std::atomic<int64_t> g_mission_ms{-1000000};

int64_t NowMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

// frames shown (FrameTick, once a frame from the runtime), and the frame a mission HUD piece was last drawn in
std::atomic<uint64_t> g_frame{0}, g_mission_frame{0};
bool g_panel_pending = false;  // diagnostics: the outfitting Mask placed, its draw next
std::atomic<int64_t> g_frame_ms{-1000000};

// A mission is on while its HUD frames are drawn: in this frame or the last, so a menu opening over it (the pause
// menu) is laid out as a menu from its first frame; by time alone if frames are not being counted.
bool InMission() {
    int64_t now = NowMs();
    if (now - g_mission_ms.load(std::memory_order_relaxed) >= 250) return false;
    if (now - g_frame_ms.load(std::memory_order_relaxed) >= 500) return true;
    return g_frame.load(std::memory_order_relaxed) - g_mission_frame.load(std::memory_order_relaxed) <= 1;
}

void SawMissionPiece() {
    g_mission_ms.store(NowMs(), std::memory_order_relaxed);
    g_mission_frame.store(g_frame.load(std::memory_order_relaxed), std::memory_order_relaxed);
}

enum class Side { Left, Centre, Right };

Side SideOf(float x0, float x1) {
    float centre = (x0 + x1) * 0.5f;
    if (centre < kWidth / 3.0f) return Side::Left;
    if (centre > kWidth * 2.0f / 3.0f) return Side::Right;
    return Side::Centre;
}

float Narrow(float x) { return kCentreX + (x - kCentreX) / kWiden; }

// a menu background or a tile of one: a picture from the top of the screen to the bottom
// A layer running past the top and bottom (zoomed) is a background while nothing else of the page has been drawn this
// frame (the menus' animated backdrop layers); drawn after page content, it is part of the page (the Special Features
// artwork) and is narrowed with it.
uint64_t g_content_frame = ~0ull;  // the frame in which a page element was last placed
bool Background(float y0, float y1) {
    if (!(y0 <= 1.0f && y1 >= kHeight - 1.0f)) return false;
    return y0 >= -1.0f || g_content_frame != g_frame.load(std::memory_order_relaxed);
}

// a menu element reaching the screen's sides that is not a background: a band across the screen, or an image
// touching a side
bool ReachesSides(float x0, float x1, float y0, float y1) {
    return !Background(y0, y1) && (x1 - x0 >= kFullWidth || x0 <= 1.0f || x1 >= kWidth - 1.0f);
}


// an axis aligned quad (vertices first..first+3 at v) cut to the 640 pixel screen across, its u following
void ClipToScreen(uint32_t v, uint32_t first) {
    constexpr uint32_t kU = 20;
    float x[4], u[4];
    for (uint32_t i = 0; i < 4; i++) {
        x[i] = F(v + (first + i) * kStride);
        u[i] = F(v + (first + i) * kStride + kU);
    }
    float x0 = *std::min_element(x, x + 4), x1 = *std::max_element(x, x + 4);
    if (x1 - x0 < 1.0f || (x0 >= 0.0f && x1 <= kWidth)) return;
    float u0 = 0.0f, u1 = 0.0f;
    for (uint32_t i = 0; i < 4; i++) {
        if (std::fabs(x[i] - x0) < 0.01f) u0 = u[i];
        else if (std::fabs(x[i] - x1) < 0.01f) u1 = u[i];
        else return;  // not a rectangle
    }
    float a = std::max(x0, 0.0f), b = std::min(x1, kWidth);
    if (b <= a) b = a;
    for (uint32_t i = 0; i < 4; i++) {
        bool left = std::fabs(x[i] - x0) < 0.01f;
        float nx = left ? a : b;
        SetF(v + (first + i) * kStride, nx);
        SetF(v + (first + i) * kStride + kU, u0 + (u1 - u0) * (nx - x0) / (x1 - x0));
    }
}

// vertices first..first+count-1 of the list at v, one element. In widescreen it is narrowed and, in a mission, a
// side element moves out; in a mission the hud_scale setting then scales it about its corner of the screen (its
// third across, top, middle or bottom down), so the pieces of one panel stay together.
// the menu page on top of the game's menu stack (0x0070A2BC: +0x14/+0x18 a vector of 8 byte entries, the page +4 its
// name's CRC-32), 0 for none
uint32_t TopPage() {
    uint32_t menus = kernel::R32(0x0070A2BC);
    if (!menus) return 0;
    uint32_t b = kernel::R32(menus + 0x14), e = kernel::R32(menus + 0x18);
    uint32_t page = b && e > b ? kernel::R32(e - 8) : 0;
    return page ? kernel::R32(page + 4) : 0;
}

// a dialog drawn over a mission with its HUD still showing (dimmed): CONTROLLER DISCONNECTED. It is a menu page, laid
// out as one, not as HUD pieces pulled to the screen's sides. (In play the top page is C3B566BD, paused 9FB586DE.)
constexpr uint32_t kDisconnectedDialog = 0x81792E2E;

void Place(uint32_t v, uint32_t first, uint32_t count, const char* what) {
    float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
    for (uint32_t i = first; i < first + count; i++) {
        float x = F(v + i * kStride), y = F(v + i * kStride + 4);
        x0 = std::min(x0, x);
        x1 = std::max(x1, x);
        y0 = std::min(y0, y);
        y1 = std::max(y1, y);
    }
    bool wide = app::Widescreen(), mission = InMission();
    if (mission && TopPage() == kDisconnectedDialog) mission = false;
    if (!mission) {
        // diagnostics: each menu element once, as the game drew it
        static std::mutex seen_lock;
        static std::unordered_map<uint64_t, bool> seen;
        uint64_t key = (uint64_t(kernel::R32(0x007091D0)) << 32) ^ (what[0] == 'q' ? uint64_t(int(x1 - x0)) : 0);
        std::lock_guard<std::mutex> lock(seen_lock);
        if (seen.emplace(key, true).second)
            LOG_FIRST(1500, "menu: %s tex %08X x %.1f..%.1f y %.1f..%.1f (%u vertices)", what, kernel::R32(0x007091D0), x0,
                      x1, y0, y1, count);
    }
    if (!mission && (y0 < 60.0f || Background(y0, y1))) {
        // diagnostics: depth of the menu's top elements and backgrounds (the outfitting title losing letters)
        static std::mutex zseen_lock;
        static std::unordered_map<uint64_t, bool> zseen;
        uint64_t key = uint64_t(kernel::R32(0x007091D0)) << 32 ^ uint32_t(int(x0)) << 12 ^ uint32_t(int(x1));
        std::lock_guard<std::mutex> lock(zseen_lock);
        if (zseen.emplace(key, true).second)
            LOG_FIRST(400, "depth: %s tex %08X x %.1f..%.1f y %.1f..%.1f z %.6g rhw %.6g", what, kernel::R32(0x007091D0),
                      x0, x1, y0, y1, F(v + first * kStride + 8), F(v + first * kStride + 12));
    }
    if (!mission && x1 - x0 > 300.0f && x1 - x0 < 360.0f && y1 - y0 > 120.0f && y1 - y0 < 150.0f) {
        // diagnostics: the character screen's 327x136 panel drawn over the outfitting title: where it goes over time
        static float last_x = -1e9f, last_y = -1e9f;
        if (true) {
            last_x = x0;
            last_y = y0;
            g_panel_pending = true;
            uint32_t magma = kernel::R32(0x0070A2CC), slot = magma ? kernel::R32(magma + 0x12C) & 0xFF : 0;
            LOG_FIRST(120, "panel: frame %u %s tex %08X x %.1f..%.1f y %.1f..%.1f colour %08X u %.3f..%.3f v %.3f..%.3f "
                      "mask slot %u modes %u %u %u %u dirty %u colour cache %08X device colour %08X zwrite %u alphatest %u", unsigned(g_frame.load()), what,
                      kernel::R32(0x007091D0), x0, x1, y0, y1, kernel::R32(v + first * kStride + 16),
                      F(v + first * kStride + 20), F(v + (first + 2) * kStride + 20), F(v + first * kStride + 24),
                      F(v + (first + 2) * kStride + 24), slot, magma ? kernel::R32(magma + 0x130) : 0,
                      magma ? kernel::R32(magma + 0x134) : 0, magma ? kernel::R32(magma + 0x138) : 0,
                      magma ? kernel::R32(magma + 0x13C) : 0, magma ? kernel::R32(magma + 0x1B4) & 0xFF : 0,
                      kernel::R32(0x007094F4), LocalGetSimpleState(0x358), LocalGetSimpleState(0x35C),
                      LocalGetSimpleState(0x300));
        }
    }
    if (wide && !mission && Background(y0, y1)) return;  // stretched to the screen, as drawn
    if (!mission) g_content_frame = g_frame.load(std::memory_order_relaxed);
    if (wide && !mission && what[0] == 'q' && x0 <= 1.0f && x1 < kWidth - 1.0f && x1 - x0 >= 200.0f &&
        !(x1 - x0 >= kFullWidth)) {
        // a band from the left edge into the page (Custom Mission's carousel band, the character list's band):
        // stretched as drawn, like the background it was painted to meet (its end on the backdrop's lighter stripe)
        return;
    }
    if (wide && !mission && ReachesSides(x0, x1, y0, y1)) {
        // drawn at the page's scale, so the panels drawn into it stay under their text; the bars beside the page
        // get a copy as the game drew it (HudQuad). What lay off the 4:3 screen (a stat bar's track running past its
        // side) is cut off first: narrowed, it would show in the bar
        if (count % 4 == 0)
            for (uint32_t q = first; q < first + count; q += 4) ClipToScreen(v, q);
        for (uint32_t i = first; i < first + count; i++) SetF(v + i * kStride, Narrow(F(v + i * kStride)));
        return;
    }
    if (mission) {
        // diagnostics: the menu page on top while a mission's HUD is up (gameplay, the pause menu, a dialog such as
        // CONTROLLER DISCONNECTED), each change logged, to lay out a dialog over a mission as a menu
        static uint32_t last_top = ~0u;
        uint32_t top = TopPage();
        if (top != last_top) {
            last_top = top;
            LOG_FIRST(40, "mission: top page %08X (%s at y %.1f)", top, what, y0);
        }
    }
    if (wide && mission && what[0] == 'q' && x1 - x0 < kFullWidth &&
        (x0 <= 1.0f || x1 >= kWidth - 1.0f || y0 <= 1.0f || y1 >= kHeight - 1.0f)) {
        // A piece of a full-screen overlay drawn in tiles (the security camera view's frame): it reaches an edge of
        // the 4:3 screen and is no HUD element of P_HUD_RSE (those are named, hud_textures.inc). Moved aside by side
        // like the HUD, its tiles came apart; stretched as drawn, like the 3D view under it, they meet again.
        uint32_t tex = kernel::R32(0x007091D0);
        const char* name = HudTextureName(tex);
        LOG_FIRST(64, "overlay: tex %08X '%s' x %.1f..%.1f y %.1f..%.1f %s", tex, name, x0, x1, y0, y1,
                  *name ? "placed as HUD" : "stretched");
        if (!*name) return;
    }
    if (x1 - x0 >= kFullWidth) return;
    float scale = mission ? HudScale() / 100.0f : 1.0f;
    if (!wide && scale == 1.0f) return;
    // text in the upper part of the screen in a mission is a centred message (tutorial, objective), drawn word by
    // word from several glyph pages, a batch each: it stays centred whole, and every batch scales from the top, so
    // a batch holding only a long message's last line stays under the rest
    // A batch that is only a long message's last lines sits lower: it counts when it starts right under the
    // message's batches (this frame's or the last's: the pages come in any order). The prompts under a message
    // (QUIT, USE PDA) are further down and keep their own place.
    static float bottom[2] = {0, 0};
    static uint64_t bottom_frame = 0;
    uint64_t frame = g_frame.load(std::memory_order_relaxed);
    if (frame != bottom_frame) {
        bottom[1] = frame == bottom_frame + 1 ? bottom[0] : 0.0f;
        bottom[0] = 0.0f;
        bottom_frame = frame;
    }
    bool message = false;
    if (mission && what[0] == 't') {
        float reach = std::max(bottom[0], bottom[1]);
        message = y0 < kMessageTop ||
                  (reach > 0 && y0 <= reach + kLineGap && SideOf(x0, x1) == Side::Centre);
        if (message) bottom[0] = std::max(bottom[0], y1);
    }
    Side side = message ? Side::Centre : SideOf(x0, x1);
    float shift = wide && mission ? (side == Side::Left ? -kRoom : side == Side::Right ? kRoom : 0.0f) : 0.0f;
    float ax = side == Side::Left ? 0.0f : side == Side::Right ? kWidth : kCentreX;
    float cy = (y0 + y1) * 0.5f, ay = message || cy < 160.0f ? 0.0f : cy > 320.0f ? kHeight : kCentreY;
    for (uint32_t i = first; i < first + count; i++) {
        uint32_t px = v + i * kStride, py = px + 4;
        float x = F(px);
        if (wide) x = Narrow(x) + shift;
        if (scale != 1.0f) {
            x = ax + (x - ax) * scale;
            SetF(py, ay + (F(py) - ay) * scale);
        }
        SetF(px, x);
    }
}
}  // namespace

struct HudTexture {
    uint32_t width, height;
    uint64_t fingerprint;
    const char* name;
};
constexpr HudTexture kHudTextures[] = {
#include "hud_textures.inc"
};

// A D3D texture header: +0x04 data (physical), +0x0C format (colour format bits 8..15, log2 width 20..23, log2
// height 24..27). Magma's HUD images are the DXT .dds files of P_HUD_RSE uploaded as they are, so a texture is
// named by the fingerprint of its size and first level 0 bytes, as hud_textures.inc lists them; a texture header
// is fingerprinted once per data address.
const char* HudTextureName(uint32_t tex) {
    if (!tex) return "";
    uint32_t fmt = kernel::R32(tex + 0x0C), data = kernel::R32(tex + 0x04);
    uint32_t width = 1u << ((fmt >> 20) & 15), height = 1u << ((fmt >> 24) & 15), color = (fmt >> 8) & 0xFF;
    uint64_t id = (uint64_t(tex) << 32) | data;
    static std::mutex lock;
    static std::unordered_map<uint64_t, const char*> known;
    std::lock_guard<std::mutex> guard(lock);
    auto it = known.find(id);
    if (it != known.end()) return it->second;
    const char* name = "";
    // DXT1 0x0C, DXT3 0x0E, DXT5 0x0F
    if (data && (color == 0x0C || color == 0x0E || color == 0x0F)) {
        uint32_t block = color == 0x0C ? 8 : 16, level0 = std::max(1u, width / 4) * std::max(1u, height / 4) * block;
        uint32_t n = std::min(level0, 256u), wh[2] = {width, height};
        uint64_t h = 0xCBF29CE484222325ULL;
        auto mix = [&h](const uint8_t* p, uint32_t len) {
            for (uint32_t i = 0; i < len; ++i) h = (h ^ p[i]) * 0x100000001B3ULL;
        };
        mix(reinterpret_cast<const uint8_t*>(wh), 8);
        mix(static_cast<const uint8_t*>(kernel::HostPtr(mem::VirtualFromPhysical(data))), n);
        for (const HudTexture& t : kHudTextures)
            if (t.width == width && t.height == height && t.fingerprint == h) name = t.name;
        LOG_FIRST(300, "hud: texture %08X %ux%u format %02X fingerprint %016llX '%s'", tex, width, height, color,
                  static_cast<unsigned long long>(h), name);
    } else {
        LOG_FIRST(300, "hud: texture %08X %ux%u format %02X", tex, width, height, color);
    }
    known.emplace(id, name);
    return name;
}

// [[hook]] at 0x001CCFAA, the quad built, before its DrawVerticesUP; true skips the draw (on_true 0x001CCFBA)
// Fills the bars beside the 4:3 page with the quad in kQuad as the game drew it (stretched to the screen), cut to each bar and drawn through the
// game's DrawVerticesUP (0x00574780, stdcall(primitive, count, vertices, stride)) with the render states the quad
// is about to be drawn with. Only an axis aligned rectangle is filled.
void FillBars(X86Context& ctx) {
    constexpr uint32_t kDrawVerticesUP = 0x00574780, kQuads = 7;
    constexpr uint32_t kU = 20;
    uint8_t saved[4 * kStride];
    std::memcpy(saved, kernel::HostPtr(kQuad), sizeof saved);
    float x[4], u[4];
    for (uint32_t i = 0; i < 4; i++) {
        x[i] = F(kQuad + i * kStride);
        u[i] = F(kQuad + i * kStride + kU);
    }
    float x0 = *std::min_element(x, x + 4), x1 = *std::max_element(x, x + 4);
    if (x1 - x0 < 1.0f) return;
    float u0 = 0.0f, u1 = 0.0f;
    for (uint32_t i = 0; i < 4; i++) {
        if (std::fabs(x[i] - x0) < 0.01f) u0 = u[i];
        else if (std::fabs(x[i] - x1) < 0.01f) u1 = u[i];
        else return;  // not a rectangle
    }
    const float left = Narrow(0.0f), right = Narrow(kWidth);
    // a unit into the page each side, so no seam shows where the copy meets the narrowed band
    const float bars[2][2] = {{0.0f, left + 1.0f}, {right - 1.0f, kWidth}};
    for (const auto& bar : bars) {
        float a = std::max(bar[0], x0), b = std::min(bar[1], x1);
        if (b - a < 0.01f) continue;
        float ua = u0 + (u1 - u0) * (a - x0) / (x1 - x0), ub = u0 + (u1 - u0) * (b - x0) / (x1 - x0);
        std::memcpy(kernel::HostPtr(kQuad), saved, sizeof saved);
        for (uint32_t i = 0; i < 4; i++) {
            uint32_t vert = kQuad + i * kStride;
            bool at_left = std::fabs(x[i] - x0) < 0.01f;
            SetF(vert, at_left ? a : b);
            SetF(vert + kU, at_left ? ua : ub);
        }
        kernel::CallGuest(ctx, kDrawVerticesUP, {kQuads, 4, kQuad, kStride});
    }
    std::memcpy(kernel::HostPtr(kQuad), saved, sizeof saved);
}

// Magma's masks, done on the CPU. A SETMASK image (mask mode 1) marks an area; the USEMASK elements drawn after it in
// the frame (mode 2: the outfitting screen's weapon rows sliding in, the artwork in Special Features) are hidden where
// they pass under it. The console does it with the depth buffer, which the renderer here does not reproduce for these
// draws, so the hidden parts of each USEMASK quad are cut off before it is drawn, in the game's 640x480 coordinates.
namespace {
struct MaskRect {
    float x0, x1, y0, y1, z;
};
std::vector<MaskRect> g_masks;
uint64_t g_masks_frame = ~0ull;

uint32_t MagmaMaskMode() {
    uint32_t magma = kernel::R32(0x0070A2CC);
    if (!magma) return 0;
    uint32_t slot = kernel::R32(magma + 0x12C) & 0xFF;
    return kernel::R32(magma + 0x130 + slot * 4);
}

// drawn under a mask: Magma's mask slot moves on past a SETMASK (slot 0 mode 1), and what follows in the next slot
// is the masked content (as the outfitting screen's weapon rows show)
bool UnderMask() {
    uint32_t magma = kernel::R32(0x0070A2CC);
    if (!magma) return false;
    uint32_t slot = kernel::R32(magma + 0x12C) & 0xFF;
    return slot >= 1 && slot < 8 && kernel::R32(magma + 0x130 + slot * 4) != 1 &&
           kernel::R32(magma + 0x130 + (slot - 1) * 4) == 1;
}

std::vector<MaskRect>& FrameMasks() {
    uint64_t now = g_frame.load(std::memory_order_relaxed);
    if (now != g_masks_frame) {
        g_masks.clear();
        g_masks_frame = now;
    }
    return g_masks;
}

void AddMask(uint32_t v, uint32_t first) {
    MaskRect r{1e9f, -1e9f, 1e9f, -1e9f, F(v + first * kStride + 8)};
    for (uint32_t i = first; i < first + 4; i++) {
        float x = F(v + i * kStride), y = F(v + i * kStride + 4);
        r.x0 = std::min(r.x0, x);
        r.x1 = std::max(r.x1, x);
        r.y0 = std::min(r.y0, y);
        r.y1 = std::max(r.y1, y);
    }
    FrameMasks().push_back(r);
}

// one axis aligned quad (vertices first..first+3): the part under a mask cut away, top or bottom, its v following
void ClipToMasks(uint32_t v, uint32_t first) {
    constexpr uint32_t kY = 4, kV = 24;
    // the console's depth test: what comes after a mask in the frame and lies behind it (greater z) is hidden there
    float z = F(v + first * kStride + 8);
    for (const MaskRect& m : FrameMasks()) {
        if (!(z > m.z)) continue;
        float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
        for (uint32_t i = first; i < first + 4; i++) {
            float x = F(v + i * kStride), y = F(v + i * kStride + kY);
            x0 = std::min(x0, x);
            x1 = std::max(x1, x);
            y0 = std::min(y0, y);
            y1 = std::max(y1, y);
        }
        if (x1 <= m.x0 || x0 >= m.x1 || y1 <= m.y0 || y0 >= m.y1 || y1 - y0 < 0.01f) continue;
        float v0 = 0.0f, v1 = 0.0f;
        for (uint32_t i = first; i < first + 4; i++) {
            float y = F(v + i * kStride + kY);
            if (std::fabs(y - y0) < 0.01f) v0 = F(v + i * kStride + kV);
            else if (std::fabs(y - y1) < 0.01f) v1 = F(v + i * kStride + kV);
            else return;  // not a rectangle
        }
        // what stays: below the mask if the quad reaches past its bottom, else above it if past its top, else nothing
        float a = y0, b = y1;
        if (y1 > m.y1) a = std::max(y0, m.y1);
        else if (y0 < m.y0) b = std::min(y1, m.y0);
        else b = a;
        for (uint32_t i = first; i < first + 4; i++) {
            uint32_t p = v + i * kStride;
            bool top = std::fabs(F(p + kY) - y0) < 0.01f;
            float ny = top ? a : b;
            SetF(p + kY, ny);
            SetF(p + kV, v0 + (v1 - v0) * (ny - y0) / (y1 - y0));
        }
    }
}
}  // namespace

// The pieces drawn where the game projects a point of the 3D view (the team's markers, HUD_reticule_friend, the
// objective pointer, the target brackets): that point is the widened view's own, so each stays where the game put
// it, but its image is narrowed and scaled about its middle like the rest of the HUD. Left as drawn, they came out a
// third wider than tall and at full size whatever HUD SIZE.
static void PlaceAtPoint(uint32_t v) {
    float cx = 0.0f, cy = 0.0f;
    for (uint32_t i = 0; i < 4; i++) {
        cx += F(v + i * kStride) / 4.0f;
        cy += F(v + i * kStride + 4) / 4.0f;
    }
    bool wide = app::Widescreen();
    float scale = InMission() ? HudScale() / 100.0f : 1.0f;
    for (uint32_t i = 0; i < 4; i++) {
        uint32_t px = v + i * kStride, py = px + 4;
        float dx = F(px) - cx;
        if (wide) dx /= kWiden;
        SetF(px, cx + dx * scale);
        SetF(py, cy + (F(py) - cy) * scale);
    }
}

bool HudQuad(X86Context& ctx, uint8_t* base) {
    (void)base;
    constexpr uint32_t kBoundTexture = 0x007091D0;
    const char* name = HudTextureName(kernel::R32(kBoundTexture));
    if (MissionPiece(name)) SawMissionPiece();
    if (MaskPiece(name)) return HudMaskMode() >= 1;
    if (VisionMaskPiece(name)) return HudMaskMode() == 2;
    if (Projected(name)) {
        PlaceAtPoint(kQuad);
        return false;
    }
    {
        // A Magma image in SETMASK mode (mask mode 1: the outfitting screen's "Mask", which clips its sliding weapon
        // rows) is drawn into the stencil only, colour writes off. The game turns them off only when its state cache
        // (0x7094F4) says they are on; here the cache and the device can disagree, and the mask went on screen as an
        // opaque panel over the TEAM OUTFITTING title. So for a mask draw the colour writes are turned off afresh.
        constexpr uint32_t kMagma = 0x0070A2CC, kColourCache = 0x007094F4, kLibraryColour = 0x0058141C;
        constexpr uint32_t kSetRenderStateSimple = 0x00572AD0, kColourMask = 0x00040358;
        uint32_t magma = kernel::R32(kMagma);
        if (magma) {
            uint32_t slot = kernel::R32(magma + 0x12C) & 0xFF, mode = kernel::R32(magma + 0x130 + slot * 4);
            {
                static std::mutex seen_lock;
                static std::unordered_map<uint64_t, bool> seen;
                uint64_t key = uint64_t(mode) << 40 | uint64_t(slot) << 32 | FrameMasks().size();
                std::lock_guard<std::mutex> lock(seen_lock);
                if (seen.emplace(key, true).second)
                    LOG_FIRST(60, "maskquad: mode %u slot %u masks %zu y %.1f x %.1f", mode, slot, FrameMasks().size(),
                              F(kQuad + 4), F(kQuad));
            }
            if (mode != 1 && !InMission()) ClipToMasks(kQuad, 0);
            if (mode == 1) {
                AddMask(kQuad, 0);
                LOG_FIRST(20, "mask: SETMASK draw with colour cache %08X library %08X", kernel::R32(kColourCache),
                          kernel::R32(kLibraryColour));
                (void)kSetRenderStateSimple;
                // the whole SETMASK state as the game's own code sets it (0x001CCDDC): alpha test on, greater than 0,
                // depth writes on, colour writes off; on the device itself (d3d8.cpp, local patch)
                LocalSetSimpleState(0x300, 1);
                LocalSetSimpleState(0x33C, 0x204);
                LocalSetSimpleState(0x340, 0);
                LocalSetSimpleState(0x35C, 1);
                LocalSetSimpleState(kColourMask, 0);
                // and, as the colour-writes-off state does not reliably reach the renderer, the mask's own colour is
                // made fully transparent: whatever the state, it can no longer paint over the page
                for (uint32_t i = 0; i < 4; i++) {
                    uint32_t c = kQuad + i * kStride + 16;
                    kernel::W32(c, kernel::R32(c) & 0x00FFFFFF);
                }
                kernel::W32(kColourCache, 0);
                kernel::W32(kLibraryColour, 0);
            }
        }
    }
    if (app::Widescreen() && !InMission()) {
        float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
        for (uint32_t i = 0; i < 4; i++) {
            x0 = std::min(x0, F(kQuad + i * kStride));
            x1 = std::max(x1, F(kQuad + i * kStride));
            y0 = std::min(y0, F(kQuad + i * kStride + 4));
            y1 = std::max(y1, F(kQuad + i * kStride + 4));
        }
        // only a piece across much of the page carries on into the bars: a small one at a page side (a stat bar's
        // track sliding in) would leave a stray strip there
        // only a band across the screen continues into the bars; an image at a side (artwork, a flag, a panel
        // sliding in) stays inside the 4:3 page
        if (ReachesSides(x0, x1, y0, y1) && x1 - x0 >= kFullWidth) FillBars(ctx);
    }
    Place(kQuad, 0, 4, "quad");
    return false;
}

// [[hook]] at 0x001CE4BC, before 0x001CE440 draws a font's quads ([esp+8] the font, [esp+0xC] the quad count).
// A run of glyphs on one line with no wide gap is one element, so a line of text moves as a whole.
void HudText(X86Context& ctx, uint8_t* base) {
    (void)base;
    uint32_t font = kernel::R32(ctx.esp + 8), quads = kernel::R32(ctx.esp + 0xC);
    uint32_t v = font ? kernel::R32(font + 0x480) : 0;
    if (!v || quads == 0 || quads > 4096) return;
    {
        // diagnostics: the mask mode text is drawn in, with how many masks this frame holds (once per mode and mask count)
        uint32_t magma = kernel::R32(0x0070A2CC), slot = magma ? kernel::R32(magma + 0x12C) & 0xFF : 0;
        static std::mutex seen_lock;
        static std::unordered_map<uint64_t, bool> seen;
        uint64_t key = uint64_t(MagmaMaskMode()) << 40 | uint64_t(slot) << 32 | FrameMasks().size();
        std::lock_guard<std::mutex> lock(seen_lock);
        if (seen.emplace(key, true).second)
            LOG_FIRST(60, "masktext: mode %u slot %u masks %zu first quad y %.1f x %.1f", MagmaMaskMode(), slot,
                      FrameMasks().size(), F(v + 4), F(v));
    }
    if (!InMission())
        for (uint32_t q = 0; q < quads; q++) ClipToMasks(v, q * 4);
    auto top = [v](uint32_t q) { return F(v + q * 4 * kStride + 4); };
    auto left = [v](uint32_t q) {
        float x = 1e9f;
        for (uint32_t i = 0; i < 4; i++) x = std::min(x, F(v + (q * 4 + i) * kStride));
        return x;
    };
    auto right = [v](uint32_t q) {
        float x = -1e9f;
        for (uint32_t i = 0; i < 4; i++) x = std::max(x, F(v + (q * 4 + i) * kStride));
        return x;
    };
    if (!InMission()) {
        // diagnostics: the menu title line (TEAM OUTFITTING drawn as TE): each glyph page's run once
        float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f;
        for (uint32_t q = 0; q < quads; q++) {
            x0 = std::min(x0, left(q));
            x1 = std::max(x1, right(q));
            y0 = std::min(y0, top(q));
        }
        if (y0 < 70.0f) {
            static std::mutex seen_lock;
            static std::unordered_map<uint64_t, bool> seen;
            uint32_t tex = kernel::R32(0x007091D0);
            std::lock_guard<std::mutex> lock(seen_lock);
            if (seen.emplace(uint64_t(tex) << 32 ^ uint64_t(quads) << 16 ^ uint32_t(int(x0)), true).second)
                LOG_FIRST(200, "titletext: tex %08X data %08X quads %u x %.1f..%.1f top %.1f colour %08X z %.6g rhw %.6g",
                          tex, tex ? kernel::R32(tex + 4) : 0, quads, x0, x1, y0, kernel::R32(v + 16), F(v + 8),
                          F(v + 12));
            // the 256x128 title page as the game holds it, and the glyphs' texture coordinates, to set against the
            // copy the renderer shows (a frame capture's tex_ file)
            static int dumps = 0;
            if (tex && kernel::R32(tex + 4) == 0x037C1000 && dumps < 8) {
                char name[64];
                snprintf(name, sizeof name, "logs/titlepage_%d.bin", dumps++);
                if (FILE* f = fopen(name, "wb")) {
                    fwrite(kernel::HostPtr(0x837C1000), 1, 256 * 128 * 4, f);
                    fclose(f);
                }
                for (uint32_t q = 0; q < quads; q++)
                    LOG_FIRST(400, "titleglyph %d: quad %u x %.1f..%.1f uv %.4f %.4f .. %.4f %.4f", dumps - 1, q, left(q),
                              right(q), F(v + q * 4 * kStride + 20), F(v + q * 4 * kStride + 24),
                              F(v + (q * 4 + 2) * kStride + 20), F(v + (q * 4 + 2) * kStride + 24));
            }
        }
    }
    if (!InMission()) {
        // test: menu text in the top band (the TEAM OUTFITTING title) brought to the front, z 0, to see whether a
        // depth test is what hides it after its first two letters
        for (uint32_t q = 0; q < quads; q++)
            if (top(q) < 60.0f)
                for (uint32_t i = 0; i < 4; i++) SetF(v + (q * 4 + i) * kStride + 8, 0.0f);
    }
    constexpr float kGap = 24.0f;  // pixels between glyphs of one line at most
    uint32_t start = 0;
    for (uint32_t q = 1; q <= quads; q++) {
        bool same = q < quads && std::fabs(top(q) - top(q - 1)) < 2.0f && left(q) - right(q - 1) < kGap &&
                    left(q) > left(q - 1) - kGap;
        if (same) continue;
        Place(v, start * 4, (q - start) * 4, "text");
        start = q;
    }
}

// game_info.cpp's ui hook: once a frame shown
void FrameTick() {
    g_frame.fetch_add(1, std::memory_order_relaxed);
    g_frame_ms.store(NowMs(), std::memory_order_relaxed);
}

// Night vision's and thermal's goggle frame is no Magma image: the vision effect draws it in the 3D pass, a strip of
// 24 vertices (primitive 5) textured with a 128x128 DXT5 alpha ring (d:\xboxdata\textures\goggle_mask.dds, as a
// thermal frame capture shows). HUD MASK ALL OFF leaves that draw out, through the runtime's draw filter.
extern bool (*g_draw_filter)(uint32_t prim, uint32_t count, uint32_t tex0);  // d3d8.cpp (local patch)

uint32_t GlowMode();  // game_info.cpp

namespace {
// The glow: each frame the game copies the scene into a 160x120 target (A8R8G8B8, linear), blurs it there twice
// (two 4 vertex fans, ping-ponging between two such targets) and lays it back over the screen (a 6 vertex list), so
// bright edges bleed. At 1080p the bleed shows as a broad halo round objects. settings.toml glow, the normal view
// only (night vision and thermal, which build their look on it, keep it as it is): 0 original, 1 sharp (the blurs
// left out: the glow as soft as its 160x120 copy, a quarter of the spread), 2 off (not laid over the screen).
uint64_t g_vision_frame = 0;  // the last frame night vision's or thermal's frame was drawn in
bool g_vision_seen = false;

bool GlowTarget(uint32_t tex) {
    uint32_t fmt = kernel::R32(tex + 0x0C);
    if (((fmt >> 8) & 0xFF) != 0x12) return false;  // linear A8R8G8B8
    uint32_t size = kernel::R32(tex + 0x10);
    return (size & 0xFFF) + 1 == 160 && ((size >> 12) & 0xFFF) + 1 == 120;
}

bool GoggleFrame(uint32_t prim, uint32_t count, uint32_t tex) {
    if (tex) {
        // diagnostics: each linear A8R8G8B8 texture drawn with, by size and draw shape, once (the glow's is 160x120)
        uint32_t fmt = kernel::R32(tex + 0x0C), size = kernel::R32(tex + 0x10);
        if (((fmt >> 8) & 0xFF) == 0x12) {
            static std::mutex lock;
            static std::unordered_map<uint64_t, bool> seen;
            uint64_t k = (uint64_t(size) << 32) | (prim << 16) | count;
            std::lock_guard<std::mutex> guard(lock);
            if (seen.size() < 40 && seen.emplace(k, true).second)
                LOGI("glow: linear texture %ux%u drawn as prim %u count %u (glow %s, mode %u)", (size & 0xFFF) + 1,
                     ((size >> 12) & 0xFFF) + 1, prim, count, GlowTarget(tex) ? "yes" : "no", GlowMode());
        }
    }
    // test (environment R6L_NO_HURT_LAYER=1): the 640x480 copy of the scene drawn as a 4 vertex fan, faint while
    // hurt (its colour's alpha 0x41), left out, to see whether it is the layer that sits off the centre
    static const bool no_hurt_layer = [] {
        const char* e = std::getenv("R6L_NO_HURT_LAYER");
        return e && *e == '1';
    }();
    if (no_hurt_layer && tex && prim == 6 && count == 4 && ((kernel::R32(tex + 0x0C) >> 8) & 0xFF) == 0x12) {
        uint32_t size = kernel::R32(tex + 0x10);
        if ((size & 0xFFF) + 1 == 640 && ((size >> 12) & 0xFFF) + 1 == 480) return true;
    }
    if (tex && GlowTarget(tex)) {
        bool vision = g_vision_seen && g_frame.load(std::memory_order_relaxed) - g_vision_frame <= 2;
        uint32_t mode = GlowMode();
        if (vision || mode == 0) return false;
        if (prim == 6 && count == 4) return true;               // the blurs
        if (prim == 5 && count == 6 && mode == 2) return true;  // laid over the screen
        return false;
    }
    // the vision pass ends with three 2D draws: the 24 vertex grain (128x128 DXT5 noise), a 6 vertex 4x4 DXT5 tint,
    // then the frame itself: 6 vertices with a 64x64 A8R8G8B8 texture whose alpha is the goggle outline. Only that
    // last one is left out, and only straight after the tint, so an ordinary 64x64 quad elsewhere is drawn
    static bool after_tint = false;
    bool was_after_tint = after_tint;
    after_tint = false;
    if (g_panel_pending && prim == 7 && count == 4) {
        // diagnostics: the outfitting Mask as its draw reaches the runtime, right after the hook placed it
        g_panel_pending = false;
        LOG_FIRST(40, "maskdraw: frame %u device colour %08X zwrite %u alphatest %u", unsigned(g_frame.load()),
                  LocalGetSimpleState(0x358), LocalGetSimpleState(0x35C), LocalGetSimpleState(0x300));
    }
    if (!tex || prim != 5 || count != 6) return false;
    uint32_t fmt = kernel::R32(tex + 0x0C);
    uint32_t width = 1u << ((fmt >> 20) & 15), height = 1u << ((fmt >> 24) & 15), color = (fmt >> 8) & 0xFF;
    if (width == 4 && height == 4 && color == 0x0F) {
        after_tint = true;
        return false;
    }
    if (!(was_after_tint && width == 64 && height == 64 && color == 0x06)) return false;
    g_vision_frame = g_frame.load(std::memory_order_relaxed);
    g_vision_seen = true;
    return HudMaskMode() == 2;
}
}  // namespace

extern void (*g_up_watch)(uint32_t prim, uint32_t count, const uint8_t* vertices, uint32_t stride, uint32_t tex0);

namespace {
// diagnostics: night vision's picture sits off the centre while hurt, more than thermal's. Each draw from memory
// with a linear A8R8G8B8 texture (the scene's copies: 640x480, 160x120) logged with its vertices, whenever its
// shape or place changes: position and texture coordinates of each, as floats
void WatchUp(uint32_t prim, uint32_t count, const uint8_t* v, uint32_t stride, uint32_t tex) {
    static std::atomic<bool> started{false};
    if (!started.exchange(true)) LOGI("vision: watching draws");
    if (!tex || !v || stride < 16 || stride > 64 || count == 0 || count > 8) return;
    uint32_t fmt = kernel::R32(tex + 0x0C), size = kernel::R32(tex + 0x10);
    if (((fmt >> 8) & 0xFF) != 0x12) return;
    const float* f = reinterpret_cast<const float*>(v);
    uint32_t n = stride / 4;
    // what identifies it: size, shape, its first vertex's place and texture coordinates, in whole units
    uint64_t key = (uint64_t(size) << 32) ^ (uint64_t(prim) << 24) ^ (uint64_t(count) << 20);
    for (uint32_t i = 0; i < std::min(n, 8u); i++) key = key * 31 + uint64_t(int64_t(f[i] * 4.0f));
    static std::mutex lock;
    static std::unordered_map<uint64_t, bool> seen;
    std::lock_guard<std::mutex> guard(lock);
    if (seen.size() >= 120 || !seen.emplace(key, true).second) return;
    std::string line;
    char buf[48];
    for (uint32_t i = 0; i < count; i++) {
        line += " [";
        for (uint32_t k = 0; k < std::min(n, 10u); k++) {
            float x = reinterpret_cast<const float*>(v + i * stride)[k];
            std::snprintf(buf, sizeof buf, k ? " %.3f" : "%.3f", std::isfinite(x) && std::fabs(x) < 1e6f ? x : 0.0f);
            line += buf;
        }
        line += "]";
    }
    LOGI("vision: %ux%u prim %u count %u stride %u frame %u%s", (size & 0xFFF) + 1, ((size >> 12) & 0xFFF) + 1, prim,
         count, stride, unsigned(g_frame.load()), line.c_str());
}
}  // namespace

void InstallDrawFilter() {
    g_draw_filter = GoggleFrame;
    g_up_watch = WatchUp;
}
