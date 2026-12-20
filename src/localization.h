// Game text lookup: GNU gettext catalogs in <game>/res/text/<language>/lc_messages/<domain>.mo
// (Lesta clients) or <game>/res/text/lc_messages/<domain>.mo (Wargaming clients).
// Game strings are referenced as "#domain:key", e.g. "#usa_vehicles:A69_T110E5".
#pragma once
#include <map>
#include <string>
#include <unordered_map>

namespace wot {

class Localizer {
public:
    // `language`: the client's text language folder, e.g. "ru"; empty for the plain lc_messages
    explicit Localizer(std::string gameDir = "", std::string language = "")
        : gameDir_(std::move(gameDir)), language_(std::move(language)) {}
    // Translated text for "#domain:key", or "" if the catalog or key does not exist.
    std::string get(const std::string& ref);

private:
    const std::unordered_map<std::string, std::string>& domain(const std::string& name);
    std::string gameDir_, language_;
    std::map<std::string, std::unordered_map<std::string, std::string>> domains_;
};

// Parses a .mo file (both byte orders). Returns false if it is not a gettext catalog.
bool parseMo(const std::string& data, std::unordered_map<std::string, std::string>& out);

}  // namespace wot
