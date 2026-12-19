#include "context.h"

#include <cctype>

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
        {"poland", "Poland"},   {"sweden", "Sweden"}, {"italy", "Italy"}};
    auto it = en.find(nation);
    return it == en.end() ? nation : it->second;
}

static std::string lower(std::string s) {
    for (char& c : s) c = (char)tolower((unsigned char)c);
    return s;
}

std::string vehicleIconPath(const wot::VehicleInfo& v) { return "gui/maps/icons/vehicle/x120x96/" + lower(v.id) + ".png"; }
std::string vehicleIconFallback(const wot::VehicleInfo& v) { return "gui/maps/icons/vehicle/" + v.nation + "-" + v.id + ".png"; }

std::string classIconPath(const std::string& cls, bool elite) {
    const char* file = cls == "LT" ? "lightTank" : cls == "MT" ? "mediumTank" : cls == "HT" ? "heavyTank"
                     : cls == "TD" ? "atSpg" : "spg";
    return std::string("gui/maps/icons/tech_tree/vehicle_classes/") + (elite ? "elite/" : "regular/") + file + ".png";
}

const char* className(const std::string& cls) {
    if (cls == "LT") return "Light tank";
    if (cls == "MT") return "Medium tank";
    if (cls == "HT") return "Heavy tank";
    if (cls == "TD") return "Tank destroyer";
    if (cls == "SPG") return "SPG";
    return "Vehicle";
}

const char* romanTier(int tier) {
    static const char* r[] = {"", "I", "II", "III", "IV", "V", "VI", "VII", "VIII", "IX", "X", "XI", "XII"};
    return tier >= 0 && tier <= 12 ? r[tier] : "?";
}

}  // namespace app
