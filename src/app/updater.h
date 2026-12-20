// Update check and self-update from the project's GitHub releases.
//
// A release (tag v<version>) carries the program for each platform as a single file
// (armor-lens-windows-x64.exe, armor-lens-linux-x64, armor-lens-macos-arm64), SHA512SUMS with the
// SHA-512 of every file, and SHA512SUMS.sig, an Ed25519 signature of SHA512SUMS made with the
// project's release key. The update is installed only if the signature matches the public key
// built into the program and the downloaded file matches its SHA-512.
#pragma once
#include <filesystem>
#include <string>

namespace app {

const char* appVersion();                  // e.g. "0.1.0"
std::filesystem::path exePath();           // this program's file
void openUrl(const std::string& url);      // in the default browser

class Updater {
public:
    enum class State {
        Idle,
        Checking,
        UpToDate,
        Available,      // a newer release exists: latestVersion(), releasePage()
        Installing,
        Installed,      // the new program is in place: restart() to run it
        Failed,         // error()
    };

    // Asks GitHub for the latest release, in the background. Does nothing while busy.
    void check();
    // Downloads, verifies and puts the new program in place of this one, in the background.
    void install();
    // Starts the installed program. The caller then quits.
    bool restart();
    // Removes what an earlier update left behind (the old program on Windows).
    static void cleanUp();

    State state() const;
    std::string error() const;
    std::string latestVersion() const;
    std::string releasePage() const;
    static std::string releasesPage();     // all releases, for when updating is not possible
};

}  // namespace app
