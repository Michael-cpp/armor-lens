// State shared by the app's screens: the opened game, its vehicles, layouts, names and assets.
#pragma once
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "gamedir.h"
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
std::string classIconPath(const std::string& cls, bool elite);  // cls: LT, MT, HT, TD, SPG
const char* className(const std::string& cls);                  // "Heavy tank", ...
const char* romanTier(int tier);

}  // namespace app
