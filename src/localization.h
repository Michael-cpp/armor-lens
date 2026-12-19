// Game text lookup: GNU gettext catalogs in <game>/res/text/lc_messages/<domain>.mo.
// Game strings are referenced as "#domain:key", e.g. "#usa_vehicles:A69_T110E5".
#pragma once
#include <map>
#include <string>
#include <unordered_map>

namespace wot {

class Localizer {
public:
    explicit Localizer(std::string gameDir = "") : gameDir_(std::move(gameDir)) {}
    // Translated text for "#domain:key", or "" if the catalog or key does not exist.
    std::string get(const std::string& ref);

private:
    const std::unordered_map<std::string, std::string>& domain(const std::string& name);
    std::string gameDir_;
    std::map<std::string, std::unordered_map<std::string, std::string>> domains_;
};

// Parses a .mo file (both byte orders). Returns false if it is not a gettext catalog.
bool parseMo(const std::string& data, std::unordered_map<std::string, std::string>& out);

}  // namespace wot
