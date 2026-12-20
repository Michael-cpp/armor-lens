// State shared by the app's screens: the opened game, its vehicles, layouts, names and assets.
#pragma once
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "gamedir.h"
#include "i18n.h"
#include "imgui.h"
#include "localization.h"
#include "pkg.h"
#include "techtree.h"
#include "textures.h"
#include "vehicle.h"

namespace app {

struct Fonts {
    ImFont* ui = nullptr;      // Warhelios Regular (falls back to ImGui's vector font)
    ImFont* bold = nullptr;    // Warhelios Bold
    ImFont* title = nullptr;   // PF DIN Max Compressed Bold: nation names, tier numerals
};

struct Game {
    std::string dir;
    wot::GameInstall install;
    std::unique_ptr<wot::PackageSet> pkgs;
    std::vector<wot::VehicleInfo> vehicles;
    std::map<std::string, const wot::VehicleInfo*> byId;  // vehicle id -> info
    std::map<std::string, wot::NationTree> trees;         // nation -> layouts
    std::vector<std::string> nations;                     // nations in the game's order
    wot::Localizer text;

    const wot::VehicleInfo* info(const std::string& id) const;
    std::string displayName(const std::string& id, bool shortName = true);  // localized, id as fallback
    std::string nationName(const std::string& nation);
};

struct Context {
    std::unique_ptr<Game> game;   // null until a valid game folder is opened
    TextureCache textures;
    Fonts fonts;
};

// Icon paths in the game packages.
std::string vehicleIconPath(const wot::VehicleInfo& v);   // x120x96 render
std::string vehicleIconFallback(const wot::VehicleInfo& v);
// Images that sit at different paths in Wargaming and Lesta clients: the first one found.
const Texture& nationFlag(Context& ctx, const std::string& nation, TexEffect effect = TexEffect::None);  // 3:2
std::vector<std::string> nationFlagPaths(const std::string& nation);

// The app's own vehicle class mark, `size` px tall, centered on `c`: a rhombus with 1, 2 or 3 bars
// for light, medium and heavy tanks, an inverted triangle for tank destroyers, a square for SPGs.
void drawClassMark(ImDrawList* dl, ImVec2 c, float size, const std::string& cls, ImU32 color);

// Game images the app draws, each with its paths in Wargaming and Lesta clients, for
// --check-all. `fallback`: the app has a replacement (its own drawing, a gradient, another font).
struct AssetCheck { std::string name; std::vector<std::string> paths; bool fallback; };
std::vector<AssetCheck> assetChecks(const std::vector<std::string>& nations);
const char* className(const std::string& cls);                  // "Heavy tank", ...
const char* romanTier(int tier);

// Case mapping for UTF-8 text: ASCII, Latin-1 letters and Cyrillic (Russian client names).
std::string upperUtf8(const std::string& s);
std::string lowerUtf8(const std::string& s);

}  // namespace app
