@echo off
rem Builds armor-lens with MSVC + CMake (Release, static runtime).
rem Finds Visual Studio / Build Tools via vswhere. To override, set VCVARS to a vcvars64.bat
rem and/or add a CMake folder to PATH, e.g. in an optional, git-ignored build.local.bat.
setlocal
if exist "%~dp0build.local.bat" call "%~dp0build.local.bat"

if not defined VCVARS (
  for /f "usebackq delims=" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath 2^>nul`) do set "VCVARS=%%i\VC\Auxiliary\Build\vcvars64.bat"
)
if not defined VCVARS (
  echo Visual Studio C++ build tools not found. Set VCVARS to your vcvars64.bat.
  exit /b 1
)
call "%VCVARS%" >nul || exit /b 1

where cmake >nul 2>nul || (
  echo CMake not found. Add it to PATH.
  exit /b 1
)

cmake -S "%~dp0." -B "%~dp0build" -G "NMake Makefiles" -DCMAKE_BUILD_TYPE=Release || exit /b 1
cmake --build "%~dp0build" || exit /b 1
