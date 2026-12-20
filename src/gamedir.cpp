#include "gamedir.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace wot {

namespace fs = std::filesystem;

namespace {

std::string readFile(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

// Text of the first <tag>...</tag> in a plain XML file, trimmed.
std::string tagText(const std::string& xml, const std::string& tag) {
    size_t a = xml.find("<" + tag + ">");
    if (a == std::string::npos) return "";
    a += tag.size() + 2;
    size_t b = xml.find("</" + tag + ">", a);
    if (b == std::string::npos) return "";
    std::string s = xml.substr(a, b - a);
    size_t f = s.find_first_not_of(" \t\r\n"), l = s.find_last_not_of(" \t\r\n");
    return f == std::string::npos ? "" : s.substr(f, l - f + 1);
}

void addIfGame(const fs::path& p, std::vector<std::string>& out) {
    std::error_code ec;
    if (fs::exists(p / "res" / "packages" / "scripts.pkg", ec)) {
        std::string s = p.u8string();
        if (std::find(out.begin(), out.end(), s) == out.end()) out.push_back(s);
    }
}

// Every subfolder of `parent` whose name starts with one of the prefixes.
void scan(const fs::path& parent, const std::vector<std::string>& prefixes, std::vector<std::string>& out) {
    std::error_code ec;
    if (!fs::is_directory(parent, ec)) return;
    for (auto& e : fs::directory_iterator(parent, ec)) {
        std::string name = e.path().filename().u8string();
        for (auto& pre : prefixes)
            if (name.rfind(pre, 0) == 0) addIfGame(e.path(), out);
    }
}

}  // namespace

GameInstall inspectGameDir(const std::string& dir) {
    GameInstall g;
    std::error_code ec;
    fs::path root = fs::u8path(dir);
    if (dir.empty() || !fs::is_directory(root, ec)) { g.error = "Folder not found."; return g; }
    fs::path packages = root / "res" / "packages";
    if (!fs::is_directory(packages, ec)) { g.error = "No res/packages folder: this is not a World of Tanks folder."; return g; }
    if (!fs::exists(packages / "scripts.pkg", ec)) { g.error = "res/packages has no scripts.pkg."; return g; }
    bool vehicles = false;
    for (auto& e : fs::directory_iterator(packages, ec))
        if (e.path().filename().u8string().rfind("vehicles_level_", 0) == 0) { vehicles = true; break; }
    if (!vehicles) { g.error = "No vehicle packages (vehicles_level_*.pkg) in res/packages."; return g; }

    std::string version = readFile(root / "version.xml");
    g.version = tagText(version, "version");
    g.realm = tagText(version, "realm");
    std::string info = readFile(root / "game_info.xml");
    g.language = tagText(info, "localization");
    g.lesta = info.find("wgc_publisher_id=\"lesta\"") != std::string::npos || fs::exists(root / "Tanki.exe", ec);
    // Lesta clients keep their catalogs per language: res/text/<lang>/lc_messages
    std::string lang;
    for (char c : g.language) lang += (char)tolower((unsigned char)c);
    if (!lang.empty() && fs::is_directory(root / "res" / "text" / fs::u8path(lang) / "lc_messages", ec)) g.textFolder = lang;
    g.ok = true;
    return g;
}

std::vector<std::string> detectGameDirs() {
    std::vector<std::string> out;
    const std::vector<std::string> prefixes = {"World_of_Tanks", "World of Tanks", "Tanki", "Mir Tankov", "Lesta"};
#if defined(_WIN32)
    for (char d = 'C'; d <= 'Z'; ++d) {
        fs::path drive = std::string(1, d) + ":\\";
        std::error_code ec;
        if (!fs::exists(drive, ec)) continue;
        scan(drive, prefixes, out);
        scan(drive / "Games", prefixes, out);
        scan(drive / "Program Files (x86)", prefixes, out);
        scan(drive / "Program Files", prefixes, out);
        scan(drive / "Wargaming.net", prefixes, out);
        scan(drive / "SteamLibrary" / "steamapps" / "common", prefixes, out);
        scan(drive / "Program Files (x86)" / "Steam" / "steamapps" / "common", prefixes, out);
    }
#else
    const char* home = getenv("HOME");
    if (home) {
        fs::path h = home;
        scan(h / ".steam" / "steam" / "steamapps" / "common", prefixes, out);
        scan(h / ".local" / "share" / "Steam" / "steamapps" / "common", prefixes, out);
        scan(h / "Games", prefixes, out);
        scan(h / "Applications", prefixes, out);
        scan(h / "Library" / "Application Support" / "Steam" / "steamapps" / "common", prefixes, out);
    }
#endif
    return out;
}

}  // namespace wot
