#pragma once

#include <QString>

namespace cmb {

// Relative to the project folder.
constexpr const char *kToolchainPath = "cmake/windows-mingw.cmake";
constexpr const char *kPresetsFileName = "CMakePresets.json";

// Tells CMake to build Windows programs with the MinGW compiler on another system.
QString windowsToolchainText();

// Ready-made Debug and Release settings, plus cross-builds for Windows.
QString presetsText();

} // namespace cmb
