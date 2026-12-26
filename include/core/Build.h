#pragma once

#include "core/Project.h"

#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

namespace cmb {

// How to build on this computer. Kept apart from the project settings because compiler
// paths differ from one machine to the next.
struct BuildSettings {
    QString generator;   // empty = CMake's default
    QString cxxCompiler; // empty = CMake's default
    QString cCompiler;
    QString buildType = QStringLiteral("Debug");
    int jobs = 0;          // 0 = one per processor core
    QString extraArgs;     // added to the configure command
    QString runArguments;  // given to the program
    int runTarget = 0;     // Target::id of the program to run; 0 = the first one
    QString buildFor;      // empty = this computer, "windows" = cross-compile with MinGW

    bool forWindows() const; // cross-compiling; always false on Windows itself
    QString folder() const;  // the build folder used with these settings

    QJsonObject toJson() const;
    static BuildSettings fromJson(const QJsonObject &json);
};

constexpr const char *kUserFileName = "cmakebuilder.user.json";
constexpr const char *kBuildFolder = "build";
constexpr const char *kWindowsBuildFolder = "build-windows";

// True when the MinGW compilers for making Windows programs are installed here.
bool canCrossBuildWindows();

struct Compiler {
    QString label; // e.g. "GCC 14.2 (/usr/bin/g++)"
    QString cxx;
    QString c;
};

QList<Compiler> findCompilers();
// Generators this CMake offers whose build tool is installed.
QStringList findGenerators();

bool isVisualStudio(const QString &generator);
// Multi-config generators choose Debug/Release when building, not when configuring.
bool isMultiConfig(const QString &generator);
// The generator that will really be used; empty means CMake's own default.
QString effectiveGenerator(const BuildSettings &settings);

QStringList configureArguments(const Project &project, const BuildSettings &settings,
                               const QString &root);
QStringList buildArguments(const BuildSettings &settings, const QString &root);
QString packageFolder(const BuildSettings &settings, const QString &root);
QStringList packageArguments(const BuildSettings &settings, const QString &root); // for cpack
QStringList cleanArguments(const BuildSettings &settings, const QString &root);

enum class CacheState {
    Missing,  // never configured
    Current,  // configured with these settings
    Outdated, // configure again
    Conflict  // made with another compiler or generator: must be cleared first
};
CacheState cacheState(const Project &project, const BuildSettings &settings, const QString &root);
// Remembers what the build folder was configured with, and whether that worked.
bool writeStamp(const Project &project, const BuildSettings &settings, const QString &root,
                bool succeeded);
// Deletes CMakeCache.txt and CMakeFiles inside the build folder, and nothing else.
bool clearCache(const QString &root, QString *error, const QString &folder = kBuildFolder);

// Asks CMake to describe the targets it creates (the "file API").
bool requestTargetInfo(const QString &root, const QString &folder = kBuildFolder);
// Full path of the program the last configure will produce, or empty.
QString findProgram(const QString &root, const QString &targetName, const QString &buildType,
                    const QString &folder = kBuildFolder);

// Plain-English advice for common errors found in build output.
QStringList explainErrors(const QString &output);

} // namespace cmb
