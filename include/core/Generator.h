#pragma once

#include "core/Project.h"
#include "core/Scanner.h"

#include <QList>
#include <QString>

namespace cmb {

// Quotes and escapes one CMake argument when it needs it.
QString cmakeArg(const QString &value);

// The variable and target name used for a pkg-config module.
QString pkgPrefix(const QString &module);

// The oldest CMake that understands everything this project uses.
QString requiredCMakeVersion(const Project &project);

// The install and CPack lines at the end of the file, between their two marker comments.
QString packagingSection(const Project &project);

// Builds the full text of CMakeLists.txt, including the checksum header.
QString generateCMakeLists(const Project &project, const QList<FileSet> &files);

} // namespace cmb
