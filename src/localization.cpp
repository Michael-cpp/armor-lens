#include "localization.h"

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace wot {

bool parseMo(const std::string& d, std::unordered_map<std::string, std::string>& out) {
    if (d.size() < 28) return false;
    auto le32 = [&](size_t p) { uint32_t v; memcpy(&v, d.data() + p, 4); return v; };
    auto be32 = [&](size_t p) {
        const uint8_t* b = (const uint8_t*)d.data() + p;
        return uint32_t(b[0]) << 24 | b[1] << 16 | b[2] << 8 | b[3];
    };
    bool little = le32(0) == 0x950412de;
    if (!little && be32(0) != 0x950412de) return false;
    auto u32 = [&](size_t p) { return little ? le32(p) : be32(p); };
    uint32_t n = u32(8), origTable = u32(12), transTable = u32(16);
    if ((uint64_t)origTable + 8ull * n > d.size() || (uint64_t)transTable + 8ull * n > d.size()) return false;
    for (uint32_t i = 0; i < n; ++i) {
        uint32_t ol = u32(origTable + 8 * i), oo = u32(origTable + 8 * i + 4);
        uint32_t tl = u32(transTable + 8 * i), to = u32(transTable + 8 * i + 4);
        if ((uint64_t)oo + ol > d.size() || (uint64_t)to + tl > d.size()) continue;
        out[d.substr(oo, ol)] = d.substr(to, tl);
    }
    return true;
}

const std::unordered_map<std::string, std::string>& Localizer::domain(const std::string& name) {
    auto it = domains_.find(name);
    if (it != domains_.end()) return it->second;
    auto& cat = domains_[name];
    namespace fs = std::filesystem;
    fs::path text = fs::u8path(gameDir_) / "res" / "text";
    fs::path p = text / "lc_messages" / (name + ".mo");
    std::error_code ec;
    if (!language_.empty() && fs::exists(text / fs::u8path(language_) / "lc_messages" / (name + ".mo"), ec))
        p = text / fs::u8path(language_) / "lc_messages" / (name + ".mo");
    std::ifstream in(p, std::ios::binary);
    if (in) {
        std::stringstream ss;
        ss << in.rdbuf();
        parseMo(ss.str(), cat);
    }
    return cat;
}

std::string Localizer::get(const std::string& ref) {
    if (ref.size() < 2 || ref[0] != '#') return "";
    size_t colon = ref.find(':');
    if (colon == std::string::npos) return "";
    const auto& cat = domain(ref.substr(1, colon - 1));
    auto it = cat.find(ref.substr(colon + 1));
    return it == cat.end() ? std::string() : it->second;
}

}  // namespace wot
