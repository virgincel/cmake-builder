#pragma once

#include "core/Project.h"

#include <QList>
#include <QString>
#include <QStringList>

namespace cmb {

enum class FileKind { CSource, CxxSource, Header, Other };

FileKind fileKind(const QString &path);

// Folders that hold build output or tool data, never the user's own code.
bool isIgnoredFolderName(const QString &name);

struct ScanResult {
    QStringList files;      // sources and headers, relative to the root, sorted
    bool truncated = false; // gave up because the folder is enormous
};

constexpr int kMaxScannedEntries = 20000;

ScanResult scanFolders(const QString &root, const QStringList &folders);

// Everything the generator and validator need to know about files on disk.
struct FileSet {
    QStringList found;     // every candidate file, including excluded ones
    QStringList sources;   // C/C++ files that will be compiled
    QStringList headers;
    QStringList missing;   // picked by hand but not on disk
    QStringList mainFiles; // compiled files that define main()
    bool truncated = false;
};

FileSet resolveFiles(const Target &target, const QString &root,
                     const QStringList &otherFolders = {}, const QStringList &otherFiles = {});

// Folders inside this target's search folders that another target asked for by name.
// Their files belong to that other target, so this one leaves them out.
QStringList claimedFolders(const Project &project, int index);
// Files another target picked by hand.
QStringList claimedFiles(const Project &project, int index);

FileSet resolveTarget(const Project &project, int index, const QString &root);
QList<FileSet> resolveAll(const Project &project, const QString &root);

// Relative to root when inside it, otherwise absolute. Always forward slashes.
QString toProjectPath(const QString &root, const QString &path);

} // namespace cmb
