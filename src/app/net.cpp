// On macOS this file is compiled as Objective-C++ (see CMakeLists.txt).
#include "net.h"

#if defined(_WIN32)
#include <windows.h>
#include <winhttp.h>

#include <vector>
#elif defined(__APPLE__)
#import <Foundation/Foundation.h>
#else
#include <sys/wait.h>

#include <cctype>
#include <cstdio>
#endif

namespace app {

namespace {

bool plainHttpsUrl(const std::string& url) {
    if (url.rfind("https://", 0) != 0) return false;
    for (char c : url)  // the Linux version passes it to a shell: no quoting characters
        if (c == '\'' || c == '"' || c == '\\' || c == '`' || c == '$' || (unsigned char)c <= ' ') return false;
    return true;
}

}  // namespace

#if defined(_WIN32)

namespace {

std::wstring widen(const std::string& s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}

struct Handle {
    HINTERNET h = nullptr;
    ~Handle() { if (h) WinHttpCloseHandle(h); }
};

}  // namespace

bool httpGet(const std::string& url, const std::string& userAgent, std::string& body, std::string& error) {
    body.clear();
    if (!plainHttpsUrl(url)) { error = "not an https URL"; return false; }
    std::wstring wurl = widen(url);
    URL_COMPONENTS uc = {};
    uc.dwStructSize = sizeof uc;
    wchar_t host[256] = {}, path[2048] = {};
    uc.lpszHostName = host;
    uc.dwHostNameLength = 256;
    uc.lpszUrlPath = path;
    uc.dwUrlPathLength = 2048;
    wchar_t extra[2048] = {};
    uc.lpszExtraInfo = extra;
    uc.dwExtraInfoLength = 2048;
    if (!WinHttpCrackUrl(wurl.c_str(), 0, 0, &uc)) { error = "bad URL"; return false; }
    std::wstring object = std::wstring(path) + extra;

    Handle session{WinHttpOpen(widen(userAgent).c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                               WINHTTP_NO_PROXY_BYPASS, 0)};
    if (!session.h) { error = "cannot start WinHTTP"; return false; }
    WinHttpSetTimeouts(session.h, 10000, 10000, 30000, 60000);
    Handle connect{WinHttpConnect(session.h, host, uc.nPort, 0)};
    if (!connect.h) { error = "cannot connect"; return false; }
    Handle request{WinHttpOpenRequest(connect.h, L"GET", object.c_str(), nullptr, WINHTTP_NO_REFERER,
                                      WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)};
    if (!request.h) { error = "cannot create the request"; return false; }
    if (!WinHttpSendRequest(request.h, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(request.h, nullptr)) {
        error = "no connection (error " + std::to_string(GetLastError()) + ")";
        return false;
    }
    DWORD status = 0, size = sizeof status;
    WinHttpQueryHeaders(request.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status,
                        &size, WINHTTP_NO_HEADER_INDEX);
    if (status != 200) { error = "HTTP " + std::to_string(status); return false; }
    for (;;) {
        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(request.h, &avail)) { error = "download interrupted"; return false; }
        if (!avail) break;
        size_t at = body.size();
        body.resize(at + avail);
        DWORD read = 0;
        if (!WinHttpReadData(request.h, &body[at], avail, &read)) { error = "download interrupted"; return false; }
        body.resize(at + read);
    }
    return true;
}

#elif defined(__APPLE__)

bool httpGet(const std::string& url, const std::string& userAgent, std::string& body, std::string& error) {
    body.clear();
    if (!plainHttpsUrl(url)) { error = "not an https URL"; return false; }
    @autoreleasepool {
        NSMutableURLRequest* req = [NSMutableURLRequest requestWithURL:[NSURL URLWithString:[NSString stringWithUTF8String:url.c_str()]]];
        [req setValue:[NSString stringWithUTF8String:userAgent.c_str()] forHTTPHeaderField:@"User-Agent"];
        req.timeoutInterval = 60;
        __block NSData* data = nil;
        __block NSInteger status = 0;
        __block NSString* failure = nil;
        dispatch_semaphore_t done = dispatch_semaphore_create(0);
        NSURLSessionDataTask* task = [[NSURLSession sharedSession]
            dataTaskWithRequest:req
              completionHandler:^(NSData* d, NSURLResponse* r, NSError* e) {
                data = d;
                status = [r isKindOfClass:[NSHTTPURLResponse class]] ? ((NSHTTPURLResponse*)r).statusCode : 0;
                failure = e ? e.localizedDescription : nil;
                dispatch_semaphore_signal(done);
              }];
        [task resume];
        dispatch_semaphore_wait(done, DISPATCH_TIME_FOREVER);
        if (failure) { error = failure.UTF8String; return false; }
        if (status != 200) { error = "HTTP " + std::to_string((long)status); return false; }
        body.assign((const char*)data.bytes, data.length);
    }
    return true;
}

#else

bool httpGet(const std::string& url, const std::string& userAgent, std::string& body, std::string& error) {
    body.clear();
    if (!plainHttpsUrl(url)) { error = "not an https URL"; return false; }
    std::string ua;
    for (char c : userAgent)
        if (isalnum((unsigned char)c) || c == '.' || c == '/' || c == '-' || c == '_') ua += c;
    std::string cmd = "curl -fsSL --proto =https --max-time 120 -A '" + ua + "' '" + url + "' 2>/dev/null";
    FILE* p = popen(cmd.c_str(), "r");
    if (!p) { error = "cannot run curl"; return false; }
    char buf[65536];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, p)) > 0) body.append(buf, n);
    int rc = pclose(p);
    if (rc != 0) {
        error = WIFEXITED(rc) && WEXITSTATUS(rc) == 127 ? "curl is not installed" : "download failed (curl " + std::to_string(WEXITSTATUS(rc)) + ")";
        body.clear();
        return false;
    }
    return true;
}

#endif

}  // namespace app
