#include "core/Scanner.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>

namespace cmb {

FileKind fileKind(const QString &path)
{
    const QString ext = QFileInfo(path).suffix(); // case matters: ".C" means C++
    if (ext == "c")
        return FileKind::CSource;
    static const QStringList cxx{"cpp", "cc", "cxx", "c++", "C", "CPP"};
    if (cxx.contains(ext))
        return FileKind::CxxSource;
    static const QStringList headers{"h", "hpp", "hh", "hxx", "h++", "H", "inl", "ipp", "tpp"};
    if (headers.contains(ext))
        return FileKind::Header;
    return FileKind::Other;
}

bool isIgnoredFolderName(const QString &name)
{
    return name.startsWith('.') || name == "build" || name == "out" || name == "CMakeFiles"
           || name == "_deps" || name.startsWith("build-") || name.startsWith("build_")
           || name.startsWith("cmake-build");
}

QString toProjectPath(const QString &root, const QString &path)
{
    const QDir dir(root);
    const QString absolute = QDir::cleanPath(dir.absoluteFilePath(path));
    const QString relative = dir.relativeFilePath(absolute);
    if (relative == ".." || relative.startsWith("../") || QDir::isAbsolutePath(relative))
        return absolute;
    return relative.isEmpty() ? QStringLiteral(".") : relative;
}

namespace {

void scanInto(const QDir &root, const QString &folder, QSet<QString> &files, int &visited)
{
    const QDir dir(folder);
    const auto entries = dir.entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QFileInfo &entry : entries) {
        if (++visited > kMaxScannedEntries)
            return;
        if (entry.isDir()) {
            // Linked folders are skipped so a link back to a parent cannot loop forever.
            if (entry.isSymLink() || isIgnoredFolderName(entry.fileName())
                || QFileInfo::exists(entry.filePath() + "/CMakeCache.txt"))
                continue;
            scanInto(root, entry.filePath(), files, visited);
        } else if (fileKind(entry.fileName()) != FileKind::Other) {
            files.insert(toProjectPath(root.path(), entry.filePath()));
        }
    }
}

bool definesMain(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > 2 * 1024 * 1024)
        return false;
    QString text = QString::fromUtf8(file.readAll());
    // Drop comments so a commented-out main() does not count. Strings are matched too,
    // so that text such as "src/*" is not mistaken for the start of a comment.
    static const QRegularExpression skip(
        QStringLiteral(R"("(?:\\.|[^"\\\n])*"|'(?:\\.|[^'\\\n])*'|//[^\n]*|/\*.*?\*/)"),
        QRegularExpression::DotMatchesEverythingOption);
    text.remove(skip);
    static const QRegularExpression mainRe(
        QStringLiteral("^\\s*(?:int|auto|void)\\s+w?main\\s*\\("),
        QRegularExpression::MultilineOption);
    return mainRe.match(text).hasMatch();
}

} // namespace

ScanResult scanFolders(const QString &root, const QStringList &folders)
{
    const QDir rootDir(root);
    QSet<QString> files;
    int visited = 0;
    for (const QString &folder : folders) {
        const QString absolute = rootDir.absoluteFilePath(folder);
        if (QFileInfo(absolute).isDir())
            scanInto(rootDir, absolute, files, visited);
    }
    ScanResult result;
    result.files = QStringList(files.cbegin(), files.cend());
    result.files.sort();
    result.truncated = visited > kMaxScannedEntries;
    return result;
}

namespace {

// Inside the project folder, as opposed to "../x" or an absolute path.
bool isInProject(const QString &folder)
{
    return folder != ".." && !folder.startsWith("../") && !QDir::isAbsolutePath(folder);
}

bool isAtOrBelow(const QString &folder, const QString &parent)
{
    if (folder == parent || folder.startsWith(parent + '/'))
        return true;
    return parent == "." && isInProject(folder);
}

} // namespace

QStringList claimedFolders(const Project &project, int index)
{
    const Target &target = project.targets.at(index);
    QStringList claimed;
    if (target.sourceMode == SourceMode::Manual)
        return claimed;
    for (int i = 0; i < project.targets.size(); ++i) {
        const Target &other = project.targets.at(i);
        if (i == index || other.sourceMode == SourceMode::Manual)
            continue;
        for (const QString &folder : other.sourceFolders) {
            if (folder == "." || !isInProject(folder) || claimed.contains(folder))
                continue;
            bool inside = false, askedToo = false;
            for (const QString &mine : target.sourceFolders) {
                inside |= isAtOrBelow(folder, mine);
                askedToo |= isAtOrBelow(mine, folder);
            }
            if (inside && !askedToo)
                claimed << folder;
        }
    }
    claimed.sort();
    return claimed;
}

QStringList claimedFiles(const Project &project, int index)
{
    QStringList claimed;
    if (project.targets.at(index).sourceMode == SourceMode::Manual)
        return claimed;
    for (int i = 0; i < project.targets.size(); ++i) {
        const Target &other = project.targets.at(i);
        if (i != index && other.sourceMode == SourceMode::Manual)
            claimed << other.manualFiles;
    }
    claimed.removeDuplicates();
    claimed.sort();
    return claimed;
}

FileSet resolveTarget(const Project &project, int index, const QString &root)
{
    return resolveFiles(project.targets.at(index), root, claimedFolders(project, index),
                        claimedFiles(project, index));
}

QList<FileSet> resolveAll(const Project &project, const QString &root)
{
    QList<FileSet> sets;
    for (int i = 0; i < project.targets.size(); ++i)
        sets << resolveTarget(project, i, root);
    return sets;
}

FileSet resolveFiles(const Target &target, const QString &root, const QStringList &otherFolders,
                     const QStringList &otherFiles)
{
    FileSet set;
    const QDir rootDir(root);
    const bool manual = target.sourceMode == SourceMode::Manual;
    if (manual) {
        set.found = target.manualFiles;
    } else {
        const ScanResult scan = scanFolders(root, target.sourceFolders);
        for (const QString &file : scan.files) {
            bool claimed = otherFiles.contains(file);
            for (const QString &folder : otherFolders)
                claimed |= file.startsWith(folder + '/');
            if (!claimed)
                set.found << file;
        }
        set.truncated = scan.truncated;
    }

    for (const QString &file : std::as_const(set.found)) {
        if (!manual && target.excludedFiles.contains(file))
            continue;
        const QString absolute = rootDir.absoluteFilePath(file);
        if (!QFileInfo(absolute).isFile()) {
            set.missing << file;
            continue;
        }
        switch (fileKind(file)) {
        case FileKind::CSource:
        case FileKind::CxxSource:
            set.sources << file;
            if (definesMain(absolute))
                set.mainFiles << file;
            break;
        case FileKind::Header:
            set.headers << file;
            break;
        case FileKind::Other:
            break;
        }
    }
    return set;
}

} // namespace cmb
