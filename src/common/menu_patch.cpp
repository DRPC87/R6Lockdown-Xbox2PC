// The Options menu's extra rows (Video, Gameplay and Controller pages), added to the game's own Options.mgb at boot.
//
// The package is read from the player's copy of the game (the disc image or the extracted files in assets), the rows
// are added, and the result is written to mods\xboxdata\magma\Options.mgb beside the exe, which the game then reads
// in place of the disc's (files.cpp). Nothing of the game ships with the port: each install makes its own copy, and
// makes it again whenever it is missing or no longer what this code would make.
//
// Each new row is a copy of the page's last row (a B_OptionItem button of Textures_Font) under a name of its own (its
// Magma id the CRC-32 of the name), placed under the last one and chained to it for Up/Down. The game code
// (src/game/video_options.cpp) gives each its label and value.
//
// A BUTTONINST record: u32 type 2, u32 id, 5 bytes, u32 keyframe count, keyframes of 20 bytes (u32 frame, u32
// interpolation, u32 colour, i16 x, i16 y, u32 0), 11 bytes, the link (u32 length, "Textures_Font", u8 1, u32 area),
// then neighbours up, down, left, right (u8 0, or u8 1 and u32 id), u32 default and one byte.
#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "app/app.h"
#include "core/log.h"
#include "kernel/disc.h"

namespace {

using Bytes = std::vector<uint8_t>;

uint32_t Crc32(std::string_view s) {
    uint32_t c = 0xFFFFFFFFu;
    for (unsigned char ch : s) {
        c ^= ch;
        for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    return ~c;
}

uint32_t U32(const Bytes& d, size_t at) {
    uint32_t v;
    std::memcpy(&v, d.data() + at, 4);
    return v;
}
void PutU32(Bytes& d, size_t at, uint32_t v) { std::memcpy(d.data() + at, &v, 4); }
int16_t I16(const uint8_t* p) {
    int16_t v;
    std::memcpy(&v, p, 2);
    return v;
}
void PutI16(uint8_t* p, int16_t v) { std::memcpy(p, &v, 2); }
void AppendU32(Bytes& d, uint32_t v) {
    uint8_t b[4];
    std::memcpy(b, &v, 4);
    d.insert(d.end(), b, b + 4);
}

// the first place a byte pattern is found at or after start, or npos
size_t Find(const Bytes& d, const Bytes& what, size_t start = 0) {
    if (start >= d.size()) return std::string::npos;
    auto it = std::search(d.begin() + start, d.end(), what.begin(), what.end());
    return it == d.end() ? std::string::npos : size_t(it - d.begin());
}
Bytes Id(uint32_t id) {
    Bytes b;
    AppendU32(b, id);
    return b;
}
Bytes ButtonTag(uint32_t id) {
    Bytes b = {2, 0, 0, 0};
    AppendU32(b, id);
    return b;
}

using Neighbours = std::array<std::optional<uint32_t>, 4>;  // up, down, left, right

// a BUTTONINST record, from its type: head (17 bytes, the id at 4), keyframes, middle, neighbours, tail (5 bytes)
struct Button {
    Bytes head;
    std::vector<std::array<uint8_t, 20>> keys;
    Bytes mid;
    Neighbours nb;
    Bytes tail;
    size_t length = 0;  // bytes the record took where it was read
};

bool Parse(const Bytes& d, size_t at, Button& b) {
    if (at + 17 > d.size()) return false;
    uint32_t n = U32(d, at + 13);
    if (n > 64) return false;
    size_t p = at + 17;
    if (p + 20 * size_t(n) + 11 + 4 > d.size()) return false;
    b.head.assign(d.begin() + at, d.begin() + at + 17);
    b.keys.resize(n);
    for (uint32_t i = 0; i < n; i++) std::memcpy(b.keys[i].data(), d.data() + p + 20 * i, 20);
    size_t mid = p + 20 * size_t(n);
    size_t q = mid + 11;
    uint32_t link = U32(d, q);
    q += 4 + size_t(link) + 1 + 4;
    if (link > 256 || q > d.size()) return false;
    b.mid.assign(d.begin() + mid, d.begin() + q);
    for (auto& v : b.nb) {
        if (q >= d.size()) return false;
        if (d[q] == 0) {
            v.reset();
            q += 1;
        } else {
            if (q + 5 > d.size()) return false;
            v = U32(d, q + 1);
            q += 5;
        }
    }
    if (q + 5 > d.size()) return false;
    b.tail.assign(d.begin() + q, d.begin() + q + 5);
    b.length = q + 5 - at;
    return true;
}

Bytes Build(const Button& b, std::optional<uint32_t> id = {}) {
    Bytes head = b.head;
    if (id) PutU32(head, 4, *id);
    Bytes out(head.begin(), head.begin() + 13);
    AppendU32(out, uint32_t(b.keys.size()));
    for (const auto& k : b.keys) out.insert(out.end(), k.begin(), k.end());
    out.insert(out.end(), b.mid.begin(), b.mid.end());
    for (const auto& v : b.nb) {
        if (!v) {
            out.push_back(0);
        } else {
            out.push_back(1);
            AppendU32(out, *v);
        }
    }
    out.insert(out.end(), b.tail.begin(), b.tail.end());
    return out;
}

void MoveKeys(Button& b, int dx, int dy, std::optional<int16_t> set_x = {}) {
    for (auto& k : b.keys) {
        PutI16(k.data() + 12, set_x ? *set_x : int16_t(I16(k.data() + 12) + dx));
        PutI16(k.data() + 14, int16_t(I16(k.data() + 14) + dy));
    }
}

// replaces the record at `at` (which took old_length bytes) with `with`
void Splice(Bytes& d, size_t at, size_t old_length, const Bytes& with) {
    d.erase(d.begin() + at, d.begin() + at + old_length);
    d.insert(d.begin() + at, with.begin(), with.end());
}

struct Page {
    const char* page;      // the page's name
    const char* anchor;    // its last row, the new ones follow
    int spacing;           // pixels between rows (the pages don't scroll: 27 where more rows go in than fit at 30)
    std::vector<const char*> rows;
    bool hide;             // the anchor is taken off the page: its place goes to the first new row, it is moved off
                           // screen and out of the Up/Down chain, still there for the code that finds it by name
    int after_shift;       // pixels the row that followed the anchor moves down by (it stays below the new rows)
};

const Page kPages[] = {
    {"P_OptionsVideo", "HeadUpDisplay", 27,
     {"FpsCap", "Vsync", "Anisotropy", "DisplayMode", "Resolution", "RenderScale", "MovieAspect"}, true, 0},
    {"P_OptionsGamePlay", "AutoDetection", 27, {"HudDisplay", "HudMask", "HudScale"}, false, 0},
    {"P_OptionsInput", "YAxisSensitivity", 30, {"StickResponse", "StickDeadZone"}, false, 12},
};

bool AddRows(Bytes& d, const Page& pg) {
    size_t page = Find(d, Id(Crc32(pg.page)));
    if (page == std::string::npos) return false;
    size_t count_at = page + 12;  // the page: id, frame rate, current frame, child count
    uint32_t anchor_id = Crc32(pg.anchor);
    size_t anchor = Find(d, ButtonTag(anchor_id), page);
    Button a;
    if (anchor == std::string::npos || !Parse(d, anchor, a)) return false;
    std::vector<uint32_t> ids;
    for (const char* r : pg.rows) ids.push_back(Crc32(r));
    if (Find(d, ButtonTag(ids[0]), page) != std::string::npos) return false;  // added already
    int first = pg.hide ? 0 : 1;  // rows below the anchor, or in its place
    std::optional<uint32_t> above = a.nb[0];
    std::optional<uint32_t> after = pg.hide ? std::nullopt : a.nb[1];
    Bytes rows;
    std::optional<uint32_t> prev = pg.hide ? above : std::optional<uint32_t>(anchor_id);
    for (size_t i = 0; i < ids.size(); i++) {
        Button r = a;
        MoveKeys(r, 0, pg.spacing * int(i + first));
        std::optional<uint32_t> down = i + 1 < ids.size() ? std::optional<uint32_t>(ids[i + 1]) : after;
        r.nb = {prev, down, std::nullopt, std::nullopt};
        Bytes rec = Build(r, ids[i]);
        rows.insert(rows.end(), rec.begin(), rec.end());
        prev = ids[i];
    }
    Button na = a;
    if (pg.hide) {
        MoveKeys(na, 0, 0, int16_t(-2000));
        na.nb = {std::nullopt, std::nullopt, std::nullopt, std::nullopt};
    } else {
        na.nb = {a.nb[0], ids[0], a.nb[2], a.nb[3]};
    }
    Bytes with = Build(na);
    with.insert(with.end(), rows.begin(), rows.end());
    Splice(d, anchor, a.length, with);
    if (pg.hide && above) {
        // the row above now leads down to the first new row
        size_t at = Find(d, ButtonTag(*above), page);
        Button b;
        if (at == std::string::npos || !Parse(d, at, b)) return false;
        size_t len = b.length;
        b.nb = {b.nb[0], ids[0], b.nb[2], b.nb[3]};
        Splice(d, at, len, Build(b));
    }
    if (after) {
        // the row that followed: up to the last new row, and down by after_shift
        size_t at = Find(d, ButtonTag(*after), page);
        Button b;
        if (at == std::string::npos || !Parse(d, at, b)) return false;
        size_t len = b.length;
        MoveKeys(b, 0, pg.after_shift);
        b.nb = {ids.back(), b.nb[1], b.nb[2], b.nb[3]};
        Splice(d, at, len, Build(b));
    }
    PutU32(d, count_at, U32(d, count_at) + uint32_t(ids.size()));
    return true;
}

// a path under a folder whose names may differ in case
std::filesystem::path MatchCase(const std::filesystem::path& base, const std::vector<std::string>& parts) {
    namespace fs = std::filesystem;
    fs::path p = base;
    std::error_code ec;
    for (const auto& part : parts) {
        fs::path next = p / part;
        if (!fs::exists(next, ec) && fs::is_directory(p, ec)) {
            for (const auto& e : fs::directory_iterator(p, ec)) {
                std::string a = e.path().filename().string(), b = part;
                std::transform(a.begin(), a.end(), a.begin(), [](unsigned char c) { return char(std::tolower(c)); });
                std::transform(b.begin(), b.end(), b.begin(), [](unsigned char c) { return char(std::tolower(c)); });
                if (a == b) {
                    next = e.path();
                    break;
                }
            }
        }
        p = next;
    }
    return p;
}

bool ReadFile(const std::filesystem::path& path, Bytes& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    out.assign(std::istreambuf_iterator<char>(f), {});
    return true;
}

// the game's own package: from the mounted disc image, else from the extracted files in assets
bool ReadOriginal(Bytes& out) {
    if (const kernel::Disc* disc = kernel::MountedDisc())
        if (disc->Load("xboxdata\\magma\\Options.mgb", out)) return true;
    return ReadFile(MatchCase(app::ExeDir() / "assets", {"xboxdata", "magma", "Options.mgb"}), out);
}

}  // namespace

// at boot, before the game reads its menus (game_info.cpp Init)
void PatchOptionsMenu() {
    namespace fs = std::filesystem;
    Bytes d;
    if (!ReadOriginal(d) || d.empty()) {
        LOGI("menu: the game's Options.mgb was not found, the Options pages keep their own rows");
        return;
    }
    size_t original = d.size();
    for (const Page& pg : kPages)
        if (!AddRows(d, pg)) {
            LOGI("menu: rows not added to %s (not found, or the package is not the one this port knows)", pg.page);
            return;
        }
    fs::path out = app::ExeDir() / "mods" / "xboxdata" / "magma" / "Options.mgb";
    Bytes have;
    if (ReadFile(out, have) && have == d) return;  // made already
    std::error_code ec;
    fs::create_directories(out.parent_path(), ec);
    std::ofstream f(out, std::ios::binary | std::ios::trunc);
    f.write(reinterpret_cast<const char*>(d.data()), std::streamsize(d.size()));
    if (!f) {
        LOGI("menu: %s could not be written", out.string().c_str());
        return;
    }
    LOGI("menu: Options.mgb with the port's rows written (%zu bytes, %zu before)", d.size(), original);
}
