// Native "choose folder" dialog: IFileOpenDialog on Windows, NSOpenPanel on macOS,
// zenity or kdialog on Linux.
#pragma once
#include <string>

namespace app {

// Shows the dialog (blocking). Returns the chosen folder as UTF-8, or "" if cancelled or no
// dialog is available. `available` is set to false when the platform has no dialog to show.
std::string pickFolder(const std::string& title, const std::string& startDir, bool* available = nullptr);

}  // namespace app
