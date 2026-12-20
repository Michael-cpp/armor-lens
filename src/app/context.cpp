#include "context.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>

#include "i18n.h"

namespace app {

const wot::VehicleInfo* Game::info(const std::string& id) const {
    auto it = byId.find(id);
    return it == byId.end() ? nullptr : it->second;
}

std::string Game::displayName(const std::string& id, bool shortName) {
    const wot::VehicleInfo* v = info(id);
    if (!v) return id;
    if (shortName && !v->shortUserString.empty()) {
        std::string s = text.get(v->shortUserString);
        if (!s.empty()) return s;
    }
    std::string s = text.get(v->userString);
    return s.empty() ? id : s;
}

std::string Game::nationName(const std::string& nation) {
    std::string s = text.get("#nations:" + nation);
    if (!s.empty()) return s;
    static const std::map<std::string, std::string> en = {
        {"germany", "Germany"}, {"ussr", "U.S.S.R."}, {"usa", "U.S.A."},    {"france", "France"},
        {"uk", "U.K."},         {"china", "China"},   {"japan", "Japan"},   {"czech", "Czechoslovakia"},
        {"poland", "Poland"},   {"sweden", "Sweden"}, {"italy", "Italy"},   {"intunion", "International Union"}};
    auto it = en.find(nation);
    return it == en.end() ? nation : it->second;
}

static std::string lower(std::string s) {
    for (char& c : s) c = (char)tolower((unsigned char)c);
    return s;
}

std::string vehicleIconPath(const wot::VehicleInfo& v) { return "gui/maps/icons/vehicle/x120x96/" + lower(v.id) + ".png"; }
std::string vehicleIconFallback(const wot::VehicleInfo& v) { return "gui/maps/icons/vehicle/" + v.nation + "-" + v.id + ".png"; }

std::vector<std::string> nationFlagPaths(const std::string& nation) {
    return {"gui/maps/icons/tech_tree/nations/" + nation + ".png",  // Wargaming, 66 x 46
            "gui/maps/icons/flags/60x40/" + nation + ".png"};       // Lesta's nation menu
}

const Texture& nationFlag(Context& ctx, const std::string& nation, TexEffect effect) {
    return ctx.textures.first(*ctx.game->pkgs, nationFlagPaths(nation), effect);
}

void drawClassMark(ImDrawList* dl, ImVec2 c, float size, const std::string& cls, ImU32 color) {
    const float s = size / 2, line = std::max(1.0f, size / 12);
    if (cls == "TD") {
        ImVec2 a(c.x - s * 0.95f, c.y - s * 0.62f), b(c.x + s * 0.95f, c.y - s * 0.62f), d(c.x, c.y + s * 0.88f);
        dl->AddTriangle(a, b, d, color, line);
        dl->AddTriangleFilled(ImVec2(c.x - s * 0.42f, c.y - s * 0.30f), ImVec2(c.x + s * 0.42f, c.y - s * 0.30f), ImVec2(c.x, c.y + s * 0.38f), color);
        return;
    }
    if (cls == "SPG") {
        float h = s * 0.72f;
        dl->AddRect(ImVec2(c.x - h, c.y - h), ImVec2(c.x + h, c.y + h), color, 0, 0, line);
        dl->AddRectFilled(ImVec2(c.x - h * 0.45f, c.y - h * 0.45f), ImVec2(c.x + h * 0.45f, c.y + h * 0.45f), color);
        return;
    }
    // rhombus with bars across it
    ImVec2 top(c.x, c.y - s), right(c.x + s * 0.82f, c.y), bottom(c.x, c.y + s), left(c.x - s * 0.82f, c.y);
    dl->AddQuad(top, right, bottom, left, color, line);
    int bars = cls == "LT" ? 1 : cls == "MT" ? 2 : 3;
    float gap = s * 0.42f, bh = std::max(1.0f, s * 0.20f);
    for (int i = 0; i < bars; ++i) {
        float y = c.y + (i - (bars - 1) / 2.0f) * gap;
        float half = s * 0.82f * (1 - std::fabs(y - c.y) / s) * 0.62f;  // within the rhombus, with a margin
        dl->AddRectFilled(ImVec2(c.x - half, y - bh / 2), ImVec2(c.x + half, y + bh / 2), color);
    }
}

std::vector<AssetCheck> assetChecks(const std::vector<std::string>& nations) {
    std::vector<AssetCheck> a;
    for (auto& n : nations) a.push_back({"flag " + n, nationFlagPaths(n), false});
    return a;
}

const char* className(const std::string& cls) {
    if (cls == "LT") return tr("Light tank");
    if (cls == "MT") return tr("Medium tank");
    if (cls == "HT") return tr("Heavy tank");
    if (cls == "TD") return tr("Tank destroyer");
    if (cls == "SPG") return tr("SPG");
    return tr("Vehicle");
}

const char* romanTier(int tier) {
    static const char* r[] = {"", "I", "II", "III", "IV", "V", "VI", "VII", "VIII", "IX", "X", "XI", "XII"};
    return tier >= 0 && tier <= 12 ? r[tier] : "?";
}

namespace {

// Maps one code point; `upper` chooses the direction.
uint32_t mapCase(uint32_t c, bool upper) {
    if (upper) {
        if (c >= 'a' && c <= 'z') return c - 32;
        if (c >= 0xE0 && c <= 0xFE && c != 0xF7) return c - 32;  // Latin-1
        if (c >= 0x430 && c <= 0x44F) return c - 32;               // Cyrillic small a..ya
        if (c >= 0x450 && c <= 0x45F) return c - 80;               // Cyrillic small ie with grave..dzhe (yo)
    } else {
        if (c >= 'A' && c <= 'Z') return c + 32;
        if (c >= 0xC0 && c <= 0xDE && c != 0xD7) return c + 32;
        if (c >= 0x410 && c <= 0x42F) return c + 32;
        if (c >= 0x400 && c <= 0x40F) return c + 80;
    }
    return c;
}

std::string convertCase(const std::string& s, bool upper) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size();) {
        unsigned char b = (unsigned char)s[i];
        if (b < 0x80) { out += (char)mapCase(b, upper); ++i; continue; }
        if ((b & 0xE0) == 0xC0 && i + 1 < s.size()) {  // two-byte sequence: Latin-1 and Cyrillic
            uint32_t c = mapCase((b & 0x1Fu) << 6 | ((unsigned char)s[i + 1] & 0x3Fu), upper);
            out += (char)(0xC0 | (c >> 6));
            out += (char)(0x80 | (c & 0x3F));
            i += 2;
            continue;
        }
        out += s[i++];  // longer sequences and stray bytes are copied as they are
    }
    return out;
}

}  // namespace

std::string upperUtf8(const std::string& s) { return convertCase(s, true); }
std::string lowerUtf8(const std::string& s) { return convertCase(s, false); }

}  // namespace app
