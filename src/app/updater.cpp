#include "updater.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstring>
#include <cstdlib>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <thread>
#include <vector>

#include "i18n.h"
#include "net.h"
#include "signature.h"

#if defined(_WIN32)
#include <windows.h>
#include <shellapi.h>
#else
#include <spawn.h>
#include <sys/stat.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif
extern char** environ;
#endif

#ifndef ARMOR_LENS_VERSION
#define ARMOR_LENS_VERSION "0.0.0"
#endif

namespace app {

namespace fs = std::filesystem;

namespace {

const char* kRepo = "Michael-cpp/armor-lens";

// The project's release key (Ed25519). Its private half signs SHA512SUMS in the release workflow.
const uint8_t kReleaseKey[32] = {0xf4, 0x8f, 0x07, 0x97, 0x88, 0x37, 0xf1, 0xa7, 0x70, 0x5a, 0xd1, 0x62, 0xe3, 0x34, 0xcd, 0xa2,
                                 0x88, 0x64, 0x53, 0x14, 0x98, 0x65, 0x40, 0x78, 0x07, 0xc7, 0x92, 0x43, 0x55, 0xa0, 0x48, 0x7d};

// The release file for this build, or "" for a platform without releases.
std::string assetName() {
#if defined(_WIN32) && (defined(_M_X64) || defined(__x86_64__))
    return "armor-lens-windows-x64.exe";
#elif defined(__APPLE__) && defined(__aarch64__)
    return "armor-lens-macos-arm64";
#elif defined(__linux__) && defined(__x86_64__)
    return "armor-lens-linux-x64";
#else
    return "";
#endif
}

std::string userAgent() { return std::string("armor-lens/") + ARMOR_LENS_VERSION; }

// ------------------------------------------------------------------ a small JSON reader

struct Json {
    enum Type { Null, Bool, Number, String, Array, Object } type = Null;
    std::string str;
    std::vector<Json> items;
    std::map<std::string, Json> fields;
    const Json& operator[](const std::string& k) const {
        static const Json none;
        auto it = fields.find(k);
        return it == fields.end() ? none : it->second;
    }
};

struct JsonReader {
    const std::string& s;
    size_t i = 0;
    void ws() { while (i < s.size() && isspace((unsigned char)s[i])) ++i; }
    bool lit(const char* w) {
        size_t n = strlen(w);
        if (s.compare(i, n, w) != 0) return false;
        i += n;
        return true;
    }
    bool string(std::string& out) {
        if (i >= s.size() || s[i] != '"') return false;
        ++i;
        while (i < s.size() && s[i] != '"') {
            char c = s[i++];
            if (c != '\\') { out += c; continue; }
            if (i >= s.size()) return false;
            char e = s[i++];
            switch (e) {
            case 'n': out += '\n'; break;
            case 't': out += '\t'; break;
            case 'r': out += '\r'; break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'u': {
                if (i + 4 > s.size()) return false;
                unsigned cp = (unsigned)strtoul(s.substr(i, 4).c_str(), nullptr, 16);
                i += 4;
                if (cp >= 0xD800 && cp < 0xDC00 && i + 6 <= s.size() && s[i] == '\\' && s[i + 1] == 'u') {  // surrogate pair
                    unsigned lo = (unsigned)strtoul(s.substr(i + 2, 4).c_str(), nullptr, 16);
                    i += 6;
                    cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                }
                if (cp < 0x80) out += (char)cp;
                else if (cp < 0x800) { out += (char)(0xC0 | cp >> 6); out += (char)(0x80 | (cp & 63)); }
                else if (cp < 0x10000) { out += (char)(0xE0 | cp >> 12); out += (char)(0x80 | (cp >> 6 & 63)); out += (char)(0x80 | (cp & 63)); }
                else { out += (char)(0xF0 | cp >> 18); out += (char)(0x80 | (cp >> 12 & 63)); out += (char)(0x80 | (cp >> 6 & 63)); out += (char)(0x80 | (cp & 63)); }
                break;
            }
            default: out += e;
            }
        }
        if (i >= s.size()) return false;
        ++i;
        return true;
    }
    bool value(Json& v, int depth = 0) {
        if (depth > 64) return false;
        ws();
        if (i >= s.size()) return false;
        char c = s[i];
        if (c == '{') {
            v.type = Json::Object;
            ++i;
            ws();
            if (i < s.size() && s[i] == '}') { ++i; return true; }
            for (;;) {
                ws();
                std::string k;
                if (!string(k)) return false;
                ws();
                if (i >= s.size() || s[i++] != ':') return false;
                if (!value(v.fields[k], depth + 1)) return false;
                ws();
                if (i < s.size() && s[i] == ',') { ++i; continue; }
                if (i < s.size() && s[i] == '}') { ++i; return true; }
                return false;
            }
        }
        if (c == '[') {
            v.type = Json::Array;
            ++i;
            ws();
            if (i < s.size() && s[i] == ']') { ++i; return true; }
            for (;;) {
                v.items.emplace_back();
                if (!value(v.items.back(), depth + 1)) return false;
                ws();
                if (i < s.size() && s[i] == ',') { ++i; continue; }
                if (i < s.size() && s[i] == ']') { ++i; return true; }
                return false;
            }
        }
        if (c == '"') { v.type = Json::String; return string(v.str); }
        if (lit("true")) { v.type = Json::Bool; v.str = "true"; return true; }
        if (lit("false")) { v.type = Json::Bool; v.str = "false"; return true; }
        if (lit("null")) { v.type = Json::Null; return true; }
        size_t st = i;
        while (i < s.size() && (isdigit((unsigned char)s[i]) || strchr("+-.eE", s[i]))) ++i;
        if (i == st) return false;
        v.type = Json::Number;
        v.str = s.substr(st, i - st);
        return true;
    }
};

// "v1.2.3" / "1.2.3" -> {1, 2, 3}
std::vector<int> versionParts(const std::string& v) {
    std::vector<int> p;
    size_t i = (!v.empty() && (v[0] == 'v' || v[0] == 'V')) ? 1 : 0;
    while (i < v.size() && isdigit((unsigned char)v[i])) {
        int n = 0;
        while (i < v.size() && isdigit((unsigned char)v[i])) n = n * 10 + (v[i++] - '0');
        p.push_back(n);
        if (i < v.size() && v[i] == '.') ++i;
        else break;
    }
    return p;
}

bool newer(const std::string& a, const std::string& b) {  // a > b
    auto x = versionParts(a), y = versionParts(b);
    size_t n = std::max(x.size(), y.size());
    x.resize(n);
    y.resize(n);
    return x > y;
}

// ------------------------------------------------------------------ shared state

struct Shared {
    std::mutex m;
    Updater::State state = Updater::State::Idle;
    std::string error, errorDetail;  // error: English text (a tr() key), shown translated, then the detail
    std::string version, page, binaryUrl, sumsUrl, sigUrl;
};

Shared& shared() {
    static Shared s;
    return s;
}

void fail(const char* text, const std::string& detail = "") {
    std::lock_guard<std::mutex> l(shared().m);
    shared().state = Updater::State::Failed;
    shared().error = text;
    shared().errorDetail = detail;
}

fs::path newPath() { fs::path p = exePath(); p += ".new"; return p; }
fs::path oldPath() { fs::path p = exePath(); p += ".old"; return p; }

void checkThread() {
    std::string body, err;
    std::string url = std::string("https://api.github.com/repos/") + kRepo + "/releases/latest";
    if (!httpGet(url, userAgent(), body, err)) {
        if (err == "HTTP 404") fail("No releases are published yet.");
        else fail("Cannot reach GitHub: ", err);
        return;
    }
    Json j;
    JsonReader r{body};
    if (!r.value(j) || j.type != Json::Object) { fail("GitHub sent an unexpected answer."); return; }
    std::string tag = j["tag_name"].str;
    std::string bin, sums, sig, want = assetName();
    for (auto& a : j["assets"].items) {
        const std::string& n = a["name"].str;
        if (n == want) bin = a["browser_download_url"].str;
        if (n == "SHA512SUMS") sums = a["browser_download_url"].str;
        if (n == "SHA512SUMS.sig") sig = a["browser_download_url"].str;
    }
    std::lock_guard<std::mutex> l(shared().m);
    Shared& s = shared();
    s.version = tag.empty() ? "" : (tag[0] == 'v' ? tag.substr(1) : tag);
    s.page = j["html_url"].str;
    s.binaryUrl = bin;
    s.sumsUrl = sums;
    s.sigUrl = sig;
    s.error.clear();
    s.state = !tag.empty() && newer(tag, ARMOR_LENS_VERSION) ? Updater::State::Available : Updater::State::UpToDate;
}

bool writeFile(const fs::path& p, const std::string& data) {
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    out.write(data.data(), (std::streamsize)data.size());
    return (bool)out;
}

void installThread(std::string binUrl, std::string sumsUrl, std::string sigUrl) {
    std::string want = assetName();
    if (want.empty()) { fail("There is no release build for this platform."); return; }
    if (binUrl.empty() || sumsUrl.empty() || sigUrl.empty()) { fail("The release has no signed build for this platform."); return; }
    std::string sums, sig, bin, err;
    if (!httpGet(sumsUrl, userAgent(), sums, err) || !httpGet(sigUrl, userAgent(), sig, err)) { fail("Download failed: ", err); return; }
    if (!ed25519Verify(kReleaseKey, sums, sig)) { fail("The release signature is not valid. Nothing was installed."); return; }
    // the line "version <x.y.z>", then lines "<sha512>  <file>" (sha512sum's format; "*<file>" in binary mode)
    std::string expected, signedVersion;
    std::istringstream lines(sums);
    for (std::string line; std::getline(lines, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.rfind("version ", 0) == 0) { signedVersion = line.substr(8); continue; }
        size_t sp = line.find(' ');
        if (sp == std::string::npos) continue;
        std::string name = line.substr(line.find_first_not_of(" *", sp));
        if (name == want) expected = line.substr(0, sp);
    }
    // the signed version, not the one GitHub reports, must be newer than this program
    if (signedVersion.empty() || !newer(signedVersion, ARMOR_LENS_VERSION)) { fail("The release is not newer than this version. Nothing was installed."); return; }
    if (expected.size() != 128) { fail("The release does not list this platform's file."); return; }
    if (!httpGet(binUrl, userAgent(), bin, err)) { fail("Download failed: ", err); return; }
    if (sha512Hex(bin) != expected) { fail("The downloaded file does not match the release. Nothing was installed."); return; }

    // put the new program next to this one, then swap them
    fs::path exe = exePath(), next = newPath();
    std::error_code ec;
    if (!writeFile(next, bin)) {
        fs::remove(next, ec);
        fail("Cannot write to the program's folder. Download the release by hand.");
        return;
    }
#if defined(_WIN32)
    // A running exe can't be overwritten but can be renamed: this one becomes .old (removed on
    // the next start) and the new one takes its name.
    fs::path old = oldPath();
    fs::remove(old, ec);
    if (!MoveFileExW(exe.c_str(), old.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        fs::remove(next, ec);
        fail("Cannot replace the program file. Download the release by hand.");
        return;
    }
    if (!MoveFileExW(next.c_str(), exe.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        MoveFileExW(old.c_str(), exe.c_str(), MOVEFILE_REPLACE_EXISTING);  // put this one back
        fs::remove(next, ec);
        fail("Cannot replace the program file. Download the release by hand.");
        return;
    }
#else
    chmod(next.c_str(), 0755);
    if (rename(next.c_str(), exe.c_str()) != 0) {
        fs::remove(next, ec);
        fail("Cannot replace the program file. Download the release by hand.");
        return;
    }
#endif
    std::lock_guard<std::mutex> l(shared().m);
    shared().state = Updater::State::Installed;
}

}  // namespace

const char* appVersion() { return ARMOR_LENS_VERSION; }

namespace {

fs::path findExePath() {
#if defined(_WIN32)
    wchar_t buf[MAX_PATH * 4];
    DWORD n = GetModuleFileNameW(nullptr, buf, (DWORD)(sizeof buf / sizeof buf[0]));
    if (n) return fs::path(std::wstring(buf, n));
#elif defined(__APPLE__)
    char buf[4096];
    uint32_t size = sizeof buf;
    if (_NSGetExecutablePath(buf, &size) == 0) {
        std::error_code ec;
        fs::path p = fs::canonical(buf, ec);
        return ec ? fs::path(buf) : p;
    }
#else
    std::error_code ec;
    auto p = fs::read_symlink("/proc/self/exe", ec);
    if (!ec) return p;
#endif
    return fs::current_path() / "armor-lens";
}

}  // namespace

// Found once, at startup: after an update has replaced the file, Linux reports the running
// program as "<path> (deleted)".
fs::path exePath() {
    static const fs::path path = findExePath();
    return path;
}

void openUrl(const std::string& url) {
    if (url.rfind("https://", 0) != 0) return;
    for (char c : url)
        if (c == '\'' || c == '"' || c == '\\' || c == '`' || c == '$' || (unsigned char)c <= ' ') return;
#if defined(_WIN32)
    int n = MultiByteToWideChar(CP_UTF8, 0, url.c_str(), -1, nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, url.c_str(), -1, w.data(), n);
    ShellExecuteW(nullptr, L"open", w.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
#else
#if defined(__APPLE__)
    const char* opener = "/usr/bin/open";
#else
    const char* opener = "xdg-open";
#endif
    pid_t pid;
    char* argv[] = {(char*)opener, (char*)url.c_str(), nullptr};
    posix_spawnp(&pid, opener, nullptr, nullptr, argv, environ);
#endif
}

void Updater::check() {
    {
        std::lock_guard<std::mutex> l(shared().m);
        State s = shared().state;
        if (s == State::Checking || s == State::Installing || s == State::Installed) return;
        shared().state = State::Checking;
        shared().error.clear();
        shared().errorDetail.clear();
    }
    std::thread(checkThread).detach();
}

void Updater::install() {
    std::string bin, sums, sig;
    {
        std::lock_guard<std::mutex> l(shared().m);
        if (shared().state != State::Available) return;
        shared().state = State::Installing;
        bin = shared().binaryUrl;
        sums = shared().sumsUrl;
        sig = shared().sigUrl;
    }
    std::thread(installThread, bin, sums, sig).detach();
}

bool Updater::restart() {
    fs::path exe = exePath();
#if defined(_WIN32)
    STARTUPINFOW si = {};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi = {};
    std::wstring cmd = L"\"" + exe.wstring() + L"\"";
    if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, exe.parent_path().c_str(), &si, &pi)) return false;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
#else
    pid_t pid;
    std::string p = exe.u8string();
    char* argv[] = {(char*)p.c_str(), nullptr};
    return posix_spawn(&pid, p.c_str(), nullptr, nullptr, argv, environ) == 0;
#endif
}

void Updater::cleanUp() {
    // Right after an update the old program may still be closing (and on Windows its file can't be
    // removed until it has): keep trying for a while in the background.
    std::thread([] {
        for (int attempt = 0; attempt < 40; ++attempt) {
            std::error_code ec;
            fs::remove(newPath(), ec);
            if (!fs::exists(oldPath(), ec)) return;
            if (fs::remove(oldPath(), ec)) return;
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
        }
    }).detach();
}

Updater::State Updater::state() const {
    std::lock_guard<std::mutex> l(shared().m);
    return shared().state;
}

std::string Updater::error() const {
    std::lock_guard<std::mutex> l(shared().m);
    return shared().error.empty() ? "" : tr(shared().error.c_str()) + shared().errorDetail;
}

std::string Updater::latestVersion() const {
    std::lock_guard<std::mutex> l(shared().m);
    return shared().version;
}

std::string Updater::releasePage() const {
    std::lock_guard<std::mutex> l(shared().m);
    return shared().page.empty() ? releasesPage() : shared().page;
}

std::string Updater::releasesPage() { return std::string("https://github.com/") + kRepo + "/releases"; }

}  // namespace app
