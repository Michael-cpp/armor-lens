// Reader for WoT .pkg archives (plain ZIP files, entries stored without compression).
#pragma once
#include <cstdint>
#include <fstream>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace wot {

class PkgArchive {
public:
    explicit PkgArchive(const std::string& path);
    PkgArchive(const PkgArchive&) = delete;
    PkgArchive& operator=(const PkgArchive&) = delete;

    const std::string& path() const { return path_; }
    std::vector<std::string> names() const;
    bool contains(const std::string& name) const;
    std::vector<uint8_t> read(const std::string& name) const;

private:
    struct Entry { uint64_t localOffset; uint32_t size; uint16_t method; };
    std::string path_;
    mutable std::ifstream in_;
    std::unordered_map<std::string, Entry> entries_;  // lower-case path -> entry
};

// All packages in <game>/res/packages, searched by path.
class PackageSet {
public:
    explicit PackageSet(const std::string& gameDir);
    // Finds the file in any package (case-insensitive). Throws if not found.
    std::vector<uint8_t> read(const std::string& name) const;
    bool find(const std::string& name, std::vector<uint8_t>& out) const;
    // Lists entry names in all packages that start with prefix and end with suffix.
    std::vector<std::string> list(const std::string& prefix, const std::string& suffix) const;

private:
    std::vector<std::unique_ptr<PkgArchive>> pkgs_;
};

std::string toLower(std::string s);

}  // namespace wot
