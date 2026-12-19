// On macOS this file is compiled as Objective-C++ (see CMakeLists.txt).
#include "folder_picker.h"

#if defined(_WIN32)
#include <windows.h>
#include <shobjidl.h>

#include <string>
#elif defined(__APPLE__)
#import <Cocoa/Cocoa.h>
#else
#include <sys/wait.h>

#include <cstdio>
#include <cstdlib>
#include <string>
#endif

namespace app {

#if defined(_WIN32)

static std::wstring widen(const std::string& s) {
    if (s.empty()) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}

static std::string narrow(const wchar_t* w) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    std::string s(n > 0 ? n - 1 : 0, '\0');
    if (n > 1) WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
    return s;
}

std::string pickFolder(const std::string& title, const std::string& startDir, bool* available) {
    if (available) *available = true;
    std::string result;
    HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    IFileOpenDialog* dlg = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) {
        DWORD opts = 0;
        dlg->GetOptions(&opts);
        dlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
        dlg->SetTitle(widen(title).c_str());
        IShellItem* start = nullptr;
        std::wstring startW = widen(startDir);
        for (wchar_t& c : startW)
            if (c == L'/') c = L'\\';  // the shell parser rejects forward slashes
        if (!startW.empty() && SUCCEEDED(SHCreateItemFromParsingName(startW.c_str(), nullptr, IID_PPV_ARGS(&start)))) {
            dlg->SetFolder(start);
            start->Release();
        }
        if (SUCCEEDED(dlg->Show(GetActiveWindow()))) {
            IShellItem* item = nullptr;
            if (SUCCEEDED(dlg->GetResult(&item))) {
                PWSTR path = nullptr;
                if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
                    result = narrow(path);
                    CoTaskMemFree(path);
                }
                item->Release();
            }
        }
        dlg->Release();
    }
    if (SUCCEEDED(init)) CoUninitialize();
    return result;
}

#elif defined(__APPLE__)

std::string pickFolder(const std::string& title, const std::string& startDir, bool* available) {
    if (available) *available = true;
    @autoreleasepool {
        NSOpenPanel* panel = [NSOpenPanel openPanel];
        panel.canChooseDirectories = YES;
        panel.canChooseFiles = NO;
        panel.allowsMultipleSelection = NO;
        panel.message = [NSString stringWithUTF8String:title.c_str()];
        if (!startDir.empty())
            panel.directoryURL = [NSURL fileURLWithPath:[NSString stringWithUTF8String:startDir.c_str()]];
        if ([panel runModal] == NSModalResponseOK) return std::string(panel.URL.path.UTF8String);
    }
    return "";
}

#else

// Runs a dialog program and returns its first output line, or "" (cancelled / not installed).
static std::string run(const std::string& cmd, bool* found) {
    FILE* p = popen((cmd + " 2>/dev/null").c_str(), "r");
    if (!p) return "";
    char buf[4096];
    std::string out;
    if (fgets(buf, sizeof buf, p)) out = buf;
    int status = pclose(p);
    if (status != -1 && WIFEXITED(status) && WEXITSTATUS(status) != 127) *found = true;
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) out.pop_back();
    return out;
}

static std::string quote(const std::string& s) {
    std::string q = "'";
    for (char c : s) q += c == '\'' ? std::string("'\\''") : std::string(1, c);
    return q + "'";
}

std::string pickFolder(const std::string& title, const std::string& startDir, bool* available) {
    bool found = false;
    std::string start = startDir.empty() ? std::string(getenv("HOME") ? getenv("HOME") : "/") : startDir;
    std::string r = run("zenity --file-selection --directory --title=" + quote(title) + " --filename=" + quote(start + "/"), &found);
    if (!found) r = run("kdialog --getexistingdirectory " + quote(start) + " --title " + quote(title), &found);
    if (available) *available = found;
    return r;
}

#endif

}  // namespace app
