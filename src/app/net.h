// HTTPS GET with the system's own networking: WinHTTP on Windows, NSURLSession on macOS and the
// curl command on Linux. Blocking: call it from a background thread.
#pragma once
#include <string>

namespace app {

// Fetches an https:// URL (redirects are followed). Returns false and sets `error` on failure,
// including HTTP status codes other than 200. `userAgent` is sent as is; nothing else about the
// user or the computer is.
bool httpGet(const std::string& url, const std::string& userAgent, std::string& body, std::string& error);

}  // namespace app
