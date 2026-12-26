#include "core/Presets.h"
#include "core/CMakeFileWriter.h"

#include <QJsonArray>
#include <QJsonObject>

namespace cmb {

QString windowsToolchainText()
{
    return withHeader(QStringLiteral(R"(
# Builds Windows programs on Linux using MinGW-w64.
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR x86_64)

set(CMAKE_C_COMPILER x86_64-w64-mingw32-gcc)
set(CMAKE_CXX_COMPILER x86_64-w64-mingw32-g++)
set(CMAKE_RC_COMPILER x86_64-w64-mingw32-windres)

# Look for Windows libraries only, never the ones of this computer.
set(CMAKE_FIND_ROOT_PATH /usr/x86_64-w64-mingw32 /usr/x86_64-w64-mingw32/sys-root/mingw)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
set(ENV{PKG_CONFIG_LIBDIR} "/usr/x86_64-w64-mingw32/lib/pkgconfig")

# Put the compiler's own libraries inside the program, so no extra .dll files are needed.
set(CMAKE_EXE_LINKER_FLAGS_INIT "-static")
set(CMAKE_SHARED_LINKER_FLAGS_INIT "-static")
)"));
}

QString presetsText()
{
    QJsonArray configure{QJsonObject{{"name", "base"},
                                     {"hidden", true},
                                     {"binaryDir", "${sourceDir}/build/${presetName}"}}};
    QJsonArray build;
    for (const bool windows : {false, true}) {
        for (const char *type : {"Debug", "Release"}) {
            const QString name
                = QString(windows ? "windows-" : "") + QString::fromLatin1(type).toLower();
            QJsonObject preset{
                {"name", name},
                {"displayName", QString(type) + (windows ? " for Windows (MinGW)" : "")},
                {"inherits", "base"},
                {"cacheVariables", QJsonObject{{"CMAKE_BUILD_TYPE", type}}}};
            if (windows) {
                preset.insert("toolchainFile", QString("${sourceDir}/") + kToolchainPath);
                // On Windows itself the normal presets already make Windows programs.
                preset.insert("condition", QJsonObject{{"type", "notEquals"},
                                                       {"lhs", "${hostSystemName}"},
                                                       {"rhs", "Windows"}});
            }
            configure.append(preset);
            build.append(QJsonObject{
                {"name", name}, {"configurePreset", name}, {"configuration", type}});
        }
    }
    return jsonWithChecksum(QJsonObject{
        {"version", 3}, {"configurePresets", configure}, {"buildPresets", build}});
}

} // namespace cmb
