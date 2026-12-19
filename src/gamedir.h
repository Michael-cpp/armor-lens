// Recognizing and finding a World of Tanks installation.
#pragma once
#include <string>
#include <vector>

namespace wot {

struct GameInstall {
    bool ok = false;
    std::string error;      // why the folder is not usable
    std::string version;    // e.g. "v.2.4.2.2 #1018"
    std::string realm;      // e.g. "EU"
    std::string language;   // client language from game_info.xml, e.g. "EN"
};

// Checks that `dir` is a game folder: res/packages with scripts.pkg and vehicle packages.
GameInstall inspectGameDir(const std::string& dir);

// Folders that look like game installations, found in the usual install locations.
std::vector<std::string> detectGameDirs();

}  // namespace wot
