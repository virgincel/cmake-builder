#pragma once

#include "core/Project.h"

#include <QList>
#include <QString>
#include <QStringList>

namespace cmb {

// A well-known library, so nobody has to know the names CMake expects.
struct CatalogEntry {
    QString title;    // shown to the user
    QString category;
    QString about;    // one line in everyday words
    Dependency installed; // used with find_package; empty name = not offered
    Dependency download;  // used with FetchContent; empty name = not offered
    QString header;       // a header that shows it is installed
};

const QList<CatalogEntry> &libraryCatalog();

// Folders that CMake searches for installed libraries.
QStringList searchPrefixes();
// Names that find_package() should accept, found in those folders.
QStringList findCMakePackages(const QStringList &prefixes);
// pkg-config modules, empty when pkg-config is not installed.
QStringList findPkgConfigModules();
bool isInstalled(const CatalogEntry &entry, const QStringList &prefixes,
                 const QStringList &packages);

// What a package offers once CMake has loaded it.
struct PackageInfo {
    bool found = false;
    QStringList targets;   // every target it creates
    QStringList suggested; // the ones to link
    bool hasLibraries = false; // sets <name>_LIBRARIES without creating targets
    bool hasIncludeDirs = false;
};

// A tiny project that loads the package and prints what it created (CMake 3.21 or newer).
QString probeScript(const Dependency &dependency);
PackageInfo parseProbe(const QString &output, const QString &name);
// Copies what was looked up into a dependency that does not say what to link yet.
void applyInfo(const PackageInfo &info, Dependency *dependency);

} // namespace cmb
