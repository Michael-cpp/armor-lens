#include "context.h"

#include <cctype>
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

std::vector<std::string> classIconPaths(const std::string& cls, bool elite) {
    const char* wg = cls == "LT" ? "lightTank" : cls == "MT" ? "mediumTank" : cls == "HT" ? "heavyTank" : cls == "TD" ? "atSpg" : "spg";
    const char* lesta = cls == "LT" ? "lt" : cls == "MT" ? "st" : cls == "HT" ? "tt" : cls == "TD" ? "pt" : "sau";
    return {std::string("gui/maps/icons/tech_tree/vehicle_classes/") + (elite ? "elite/" : "regular/") + wg + ".png",
            std::string("gui/maps/icons/techtree/researchTree/node/vehicleTypeIcons/") + lesta + (elite ? "_gold" : "") + ".png"};
}

const Texture& nationFlag(Context& ctx, const std::string& nation, TexEffect effect) {
    return ctx.textures.first(*ctx.game->pkgs, nationFlagPaths(nation), effect);
}

const Texture& classIcon(Context& ctx, const std::string& cls, bool elite) {
    return ctx.textures.first(*ctx.game->pkgs, classIconPaths(cls, elite));
}

std::vector<AssetCheck> assetChecks(const std::vector<std::string>& nations) {
    std::vector<AssetCheck> a = {
        {"font Warhelios Regular", {"gui/gameface/fonts/Warhelios-Regular.ttf"}, false},
        {"font Warhelios Bold", {"gui/gameface/fonts/Warhelios-Bold.ttf"}, false},
        {"font PF DIN Max (titles)", {"gui/gameface/fonts/pfdinmax/PFDINMax-CompressedBold.ttf"}, true},
        {"tree background", {"gui/maps/icons/tech_tree/background.png"}, true},
        {"premium strip", {"gui/maps/icons/tech_tree/premium_background.png"}, true},
        {"settings gear", {"gui/maps/icons/header_footer/footer_upscale.png", "gui/maps/icons/buttons/settings.png"}, true},
        {"search icon", {"gui/maps/icons/ui_kit/input/icons/search_upscale.png", "gui/maps/icons/components/input/search_large.png"}, true},
        {"back button", {"gui/maps/icons/header_footer/backNavigation_medium_default.png", "gui/maps/icons/components/text_button/back.png"}, true},
        {"checkbox", {"gui/maps/icons/ui_kit/checkbox/primary_checkbox_border.png", "gui/maps/icons/components/checkbox/checkbox_m.png"}, true},
        {"checkbox tick", {"gui/maps/icons/ui_kit/checkbox/icon_check.png", "gui/maps/icons/components/checkbox/icon_checked_m.png"}, true},
        {"dropdown arrow", {"gui/maps/icons/lobby/armor_inspector/arrow.png"}, true},
        {"penetration-chance gradient", {"gui/maps/icons/armor_inspector/penetration_chance.png"}, true},
        {"shell icon", {"gui/maps/icons/shell/medium/ARMOR_PIERCING.png"}, false},
    };
    for (const char* cls : {"LT", "MT", "HT", "TD", "SPG"}) {
        a.push_back({std::string("class icon ") + cls, classIconPaths(cls, false), false});
        a.push_back({std::string("class icon ") + cls + " (premium)", classIconPaths(cls, true), false});
    }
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
