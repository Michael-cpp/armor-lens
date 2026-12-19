#include "pkg.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <stdexcept>

namespace wot {

std::string toLower(std::string s) {
    for (char& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

static uint16_t rd16(const uint8_t* p) { return uint16_t(p[0] | (p[1] << 8)); }
static uint32_t rd32(const uint8_t* p) { return uint32_t(p[0] | (p[1] << 8) | (p[2] << 16) | (uint32_t(p[3]) << 24)); }

PkgArchive::PkgArchive(const std::string& path) : path_(path) {
    fp_ = _wfopen(std::filesystem::u8path(path).wstring().c_str(), L"rb");
    if (!fp_) throw std::runtime_error("cannot open " + path);
    _fseeki64(fp_, 0, SEEK_END);
    int64_t fileSize = _ftelli64(fp_);
    // End of central directory record: last 22..(22+65535) bytes.
    int64_t tailSize = std::min<int64_t>(fileSize, 22 + 65535);
    std::vector<uint8_t> tail((size_t)tailSize);
    _fseeki64(fp_, fileSize - tailSize, SEEK_SET);
    fread(tail.data(), 1, tail.size(), fp_);
    int64_t eocd = -1;
    for (int64_t i = tailSize - 22; i >= 0; --i)
        if (rd32(&tail[(size_t)i]) == 0x06054b50) { eocd = i; break; }
    if (eocd < 0) throw std::runtime_error("not a zip: " + path);
    const uint8_t* e = &tail[(size_t)eocd];
    uint32_t count = rd16(e + 10), cdSize = rd32(e + 12), cdOffset = rd32(e + 16);
    std::vector<uint8_t> cd(cdSize);
    _fseeki64(fp_, cdOffset, SEEK_SET);
    fread(cd.data(), 1, cd.size(), fp_);
    size_t p = 0;
    for (uint32_t i = 0; i < count && p + 46 <= cd.size(); ++i) {
        const uint8_t* h = &cd[p];
        if (rd32(h) != 0x02014b50) throw std::runtime_error("bad central directory in " + path);
        uint16_t method = rd16(h + 10);
        uint32_t csize = rd32(h + 20);
        uint16_t nlen = rd16(h + 28), xlen = rd16(h + 30), clen = rd16(h + 32);
        uint32_t lho = rd32(h + 42);
        std::string name((const char*)h + 46, nlen);
        if (!name.empty() && name.back() != '/') entries_[toLower(name)] = Entry{lho, csize, method};
        p += 46 + nlen + xlen + clen;
    }
}

PkgArchive::~PkgArchive() { if (fp_) fclose(fp_); }

std::vector<std::string> PkgArchive::names() const {
    std::vector<std::string> v;
    v.reserve(entries_.size());
    for (auto& kv : entries_) v.push_back(kv.first);
    return v;
}

bool PkgArchive::contains(const std::string& name) const { return entries_.count(toLower(name)) != 0; }

std::vector<uint8_t> PkgArchive::read(const std::string& name) const {
    auto it = entries_.find(toLower(name));
    if (it == entries_.end()) throw std::runtime_error("not in archive: " + name);
    const Entry& en = it->second;
    if (en.method != 0) throw std::runtime_error("compressed zip entries are not supported: " + name);
    uint8_t lh[30];
    _fseeki64(fp_, (int64_t)en.localOffset, SEEK_SET);
    if (fread(lh, 1, 30, fp_) != 30 || rd32(lh) != 0x04034b50) throw std::runtime_error("bad local header: " + name);
    int64_t dataOff = (int64_t)en.localOffset + 30 + rd16(lh + 26) + rd16(lh + 28);
    std::vector<uint8_t> out(en.size);
    _fseeki64(fp_, dataOff, SEEK_SET);
    if (fread(out.data(), 1, out.size(), fp_) != out.size()) throw std::runtime_error("short read: " + name);
    return out;
}

PackageSet::PackageSet(const std::string& gameDir) {
    namespace fs = std::filesystem;
    fs::path dir = fs::u8path(gameDir) / "res" / "packages";
    if (!fs::is_directory(dir)) throw std::runtime_error("no res/packages in " + gameDir);
    std::vector<fs::path> files;
    for (auto& de : fs::directory_iterator(dir))
        if (de.path().extension() == ".pkg") files.push_back(de.path());
    std::sort(files.begin(), files.end());
    for (auto& f : files) pkgs_.push_back(std::make_unique<PkgArchive>(f.u8string()));
}

bool PackageSet::find(const std::string& name, std::vector<uint8_t>& out) const {
    for (auto& p : pkgs_)
        if (p->contains(name)) { out = p->read(name); return true; }
    return false;
}

std::vector<uint8_t> PackageSet::read(const std::string& name) const {
    std::vector<uint8_t> out;
    if (!find(name, out)) throw std::runtime_error("file not found in packages: " + name);
    return out;
}

std::vector<std::string> PackageSet::list(const std::string& prefix, const std::string& suffix) const {
    std::string pre = toLower(prefix), suf = toLower(suffix);
    std::vector<std::string> v;
    for (auto& p : pkgs_)
        for (auto& n : p->names())
            if (n.compare(0, pre.size(), pre) == 0 && n.size() >= suf.size() &&
                n.compare(n.size() - suf.size(), suf.size(), suf) == 0)
                v.push_back(n);
    return v;
}

}  // namespace wot
