# armor-lens

A viewer for World of Tanks and Mir Tankov armor. It reads the armor models straight from your own
game installation and shows them in 3D, with the game's tech tree to pick vehicles from.

A single portable program for Windows, Linux and macOS. No game files are included: the models,
vehicle names, flags and tech tree images come from the game you have installed.

Not affiliated with or endorsed by Wargaming or Lesta Games.

## Install

Download the file for your system from the
[latest release](https://github.com/Michael-cpp/armor-lens/releases/latest):

| System | File |
|---|---|
| Windows 10/11 (x64) | `armor-lens-windows-x64.exe` |
| Linux (x64) | `armor-lens-linux-x64.tar.gz` |
| macOS (Apple silicon) | `armor-lens-macos-arm64.tar.gz` |

Put it in a folder of its own and run it; there is no installer. The program keeps its settings
(`armor-lens.ini`) next to itself, so that folder must be writable.

- **Windows:** the exe is not signed, so SmartScreen may ask before the first start
  ("More info" → "Run anyway").
- **Linux:** `tar -xzf armor-lens-linux-x64.tar.gz && ./armor-lens-linux-x64`. The folder dialog uses
  zenity or kdialog when one is installed; otherwise type the path. Updates use `curl`.
- **macOS:** `tar -xzf armor-lens-macos-arm64.tar.gz && ./armor-lens-macos-arm64`. It is not signed
  by Apple, so if macOS refuses to open it, allow it once in System Settings → Privacy & Security,
  or run `xattr -d com.apple.quarantine armor-lens-macos-arm64`.

On first start the program asks for the game folder (the one that contains `res/packages`). It finds
the usual install locations itself; Settings changes the folder later.

### Updates

Settings → Updates checks GitHub for a newer release, on request and at every start (this can be
turned off). "Update" downloads the new version, installs it only if its signature matches the
release key built into the program, and restarts. The check sends GitHub a plain HTTPS request with
the user agent `armor-lens/<version>` and nothing else.

## Build

C++17 and CMake 3.20 or later.

- **Windows:** run `build.bat` (needs the Visual Studio 2022 C++ build tools). It finds Visual Studio
  through vswhere; for a custom setup, set `VCVARS` and `PATH` in a `build.local.bat` next to it.
- **Linux:** install the X11, Xi, Xcursor and OpenGL development packages
  (`libx11-dev libxi-dev libxcursor-dev libgl1-mesa-dev` on Debian and Ubuntu), then
  `cmake -S . -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build`.
- **macOS:** `cmake -S . -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build` (Xcode command
  line tools).

The program is `build/armor-lens` (`armor-lens.exe` on Windows).

## License

Copyright (C) 2026 Michael-cpp

This program is free software: you can redistribute it and/or modify it under the terms of the
GNU Affero General Public License as published by the Free Software Foundation, either version 3
of the License, or (at your option) any later version. See [LICENSE](LICENSE).

Third-party code, each under its own license (details in `third_party/README.md`):

- [sokol](https://github.com/floooh/sokol): zlib license
- [Dear ImGui](https://github.com/ocornut/imgui): MIT license
- [stb_image](https://github.com/nothings/stb): public domain or MIT
- The SHA-512 and Ed25519 code in `src/app/signature.cpp` follows
  [TweetNaCl](https://tweetnacl.cr.yp.to/) (public domain).
- [PT Sans](https://github.com/google/fonts/tree/main/ofl/ptsans) and PT Sans Narrow by ParaType,
  built into the program: SIL Open Font License 1.1 (`assets/fonts/OFL.txt`).

World of Tanks and Mir Tankov and their game data belong to Wargaming and Lesta Games. This project
contains none of it; it only reads a game installation you already have.
