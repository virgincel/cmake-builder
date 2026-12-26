#pragma once

#include "core/Project.h"

#include <QString>
#include <QStringList>

namespace cmb {

// Comment lines around code that was carried over from someone's own CMakeLists.txt.
// The second marker of each pair says where in the file the code belongs.
constexpr const char *kKeptBegin = "# >>> Kept from your CMakeLists.txt";
constexpr const char *kKeptBeforeEnd = "# <<< End of kept code (before the libraries)";
constexpr const char *kKeptSetupEnd = "# <<< End of kept code (before the targets)";
constexpr const char *kKeptAfterEnd = "# <<< End of kept code (after the targets)";

// Around the install and CPack lines the app writes.
constexpr const char *kPackageBegin = "# >>> Packaging (written by CMake Builder)";
constexpr const char *kPackageEnd = "# <<< End of packaging";

struct ImportResult {
    bool ok = false;
    QString error;      // why nothing could be read
    Project project;    // only meaningful when ok
    QStringList kept;   // "CMakeLists.txt line 12: install()" for everything carried over
    QStringList notes;  // things that will behave differently, in plain words
};

// Reads <root>/CMakeLists.txt, and the ones it adds with add_subdirectory(), into project
// settings. The files are only read as text: nothing in them is run.
ImportResult importCMakeLists(const QString &root);

} // namespace cmb
