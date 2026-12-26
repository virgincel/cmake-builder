#include "core/Validator.h"

#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>

#include <functional>

namespace cmb {
namespace {

bool isValidName(const QString &name)
{
    static const QRegularExpression re(QStringLiteral("^[A-Za-z0-9_.+-]+$"));
    return re.match(name).hasMatch();
}

QString preview(const QStringList &list)
{
    const QString shown = list.mid(0, 3).join(", ");
    return list.size() > 3 ? shown + QStringLiteral(" and %1 more").arg(list.size() - 3) : shown;
}

} // namespace

namespace {

using Report = std::function<void(const QString &, const QString &)>;

// True when following the links from "from" leads to the target with this id.
bool reaches(const Project &p, const Target &from, int id, QList<int> &seen)
{
    for (const Link &link : from.links) {
        if (link.target == id)
            return true;
        const int other = p.indexOfTarget(link.target);
        if (other >= 0 && !seen.contains(link.target)) {
            seen << link.target;
            if (reaches(p, p.targets.at(other), id, seen))
                return true;
        }
    }
    return false;
}

void checkTarget(const Project &p, int index, const FileSet &files, const QString &root,
                 const Report &error, const Report &warn)
{
    const Target &t = p.targets.at(index);
    const bool headerOnly = t.type == TargetType::HeaderOnly;

    if (!isValidName(t.name))
        error("The output name may only use letters, numbers and _ . + - (no spaces).",
              "executable");
    static const QStringList reserved{"all",  "clean",   "help", "install",
                                      "test", "package", "ALL_BUILD"};
    if (reserved.contains(t.name))
        error(QStringLiteral("\"%1\" is reserved by CMake. Choose another output name.")
                  .arg(t.name),
              "executable");
    for (int i = 0; i < index; ++i)
        if (p.targets.at(i).name.compare(t.name, Qt::CaseInsensitive) == 0)
            error(QStringLiteral("Two targets are called \"%1\". Give each its own name.")
                      .arg(t.name),
                  "multipleTargets");

    if (files.truncated)
        error("This folder is too large to search completely. Choose narrower source folders.",
              "sources");

    if (!headerOnly) {
        if (files.sources.isEmpty() && p.keptAfter.contains(t.name))
            warn("No .c or .cpp files are listed here. This is fine if the kept code adds them.",
                 "import");
        else if (files.sources.isEmpty())
            error("There are no .c or .cpp files to compile. Add some on the Files page.",
                  "sources");
    } else if (!files.sources.isEmpty()) {
        warn("A header-only library compiles nothing, so the .c/.cpp files are ignored.",
             "headerOnly");
    }

    if (t.sourceMode == SourceMode::Glob && !headerOnly) {
        QStringList skipped;
        for (const QString &path : files.sources) {
            const QStringList folders = path.split('/').mid(0, path.count('/'));
            for (const QString &folder : folders) {
                if (folder != ".." && isIgnoredFolderName(folder)) {
                    skipped << path;
                    break;
                }
            }
        }
        if (!skipped.isEmpty())
            error("Picking up new files always leaves out build and hidden folders, so these "
                  "would be missed. Untick that box on the Files page: " + preview(skipped),
                  "sources");
    }

    if (!files.missing.isEmpty())
        error("These files no longer exist: " + preview(files.missing), "sources");

    QStringList outside, unusable;
    for (const QString &path : files.sources + files.headers + t.includeDirs) {
        if (QDir::isAbsolutePath(path))
            outside << path;
        if (path.contains(';') || path.contains("$<"))
            unusable << path;
    }
    if (!unusable.isEmpty())
        error("CMake cannot handle ';' or '$<' in file names: " + preview(unusable), "sources");
    if (!outside.isEmpty())
        warn("These are outside the project folder, so it will not build on another computer: "
                 + preview(outside),
             "sources");

    for (const QString &dir : t.includeDirs)
        if (!QFileInfo(QDir(root).absoluteFilePath(dir)).isDir())
            warn(QStringLiteral("The include folder \"%1\" does not exist.").arg(dir), "includes");

    bool perSystem = false;
    for (const QString &path : files.sources)
        perSystem |= t.systemOf(path) != System::Any;
    // With files for one system only, each system is checked on its own.
    const QList<System> systems
        = perSystem ? QList<System>{System::Windows, System::Linux} : QList<System>{System::Any};
    for (const System system : systems) {
        const QString where = system == System::Windows ? " on Windows"
                              : system == System::Linux ? " on Linux"
                                                        : "";
        const auto built = [&](const QString &path) {
            const System only = t.systemOf(path);
            return only == System::Any || only == system;
        };
        QStringList sources = files.sources, mains = files.mainFiles;
        sources.removeIf([&](const QString &path) { return !built(path); });
        mains.removeIf([&](const QString &path) { return !built(path); });
        if (headerOnly || files.sources.isEmpty())
            continue;
        if (sources.isEmpty())
            warn("There are no .c or .cpp files to compile" + where + ".", "platforms");
        else if (t.type == TargetType::Executable && mains.isEmpty())
            warn("No main() function was found" + where + ". A program needs exactly one.",
                 "executable");
        else if (t.type == TargetType::Executable && mains.size() > 1)
            warn("More than one file has main()" + where + ": " + preview(mains)
                     + ". Untick all but one on the Files page.",
                 "executable");
    }
    if ((t.type == TargetType::StaticLibrary || t.type == TargetType::SharedLibrary)
        && !files.mainFiles.isEmpty())
        warn("A library normally has no main(): " + preview(files.mainFiles), "staticLib");

    static const QRegularExpression definition(
        QStringLiteral("^[A-Za-z_][A-Za-z0-9_]*(=.*)?$"));
    for (const QString &text : t.definitions + t.onWindows.definitions + t.onLinux.definitions)
        if (!definition.match(text).hasMatch() || text.contains(';') || text.contains("$<"))
            error(QStringLiteral("The definition \"%1\" should look like NAME or NAME=value.")
                      .arg(text),
                  "definitions");
    const QString flags = t.compileFlags + t.onWindows.compileFlags + t.onLinux.compileFlags;
    if (flags.contains(';') || flags.contains("$<"))
        error("Compiler flags cannot contain ';' or '$<'.", "options");

    for (const QString &library : t.onWindows.libraries + t.onLinux.libraries)
        if (library.contains(';') || library.contains("$<"))
            error("Library names cannot contain ';' or '$<': " + library, "platforms");

    const QStringList commands = t.beforeBuild + t.afterBuild;
    if (headerOnly && !commands.isEmpty())
        warn("A header-only library is never built, so its commands are left out.",
             "customCommands");
    for (const QString &command : commands) {
        static const QStringList shell{"&&", "||", "|", ">", ">>", "<"};
        const QStringList words = QProcess::splitCommand(command);
        if (command.contains(';'))
            error("A command cannot contain ';'. Put each command on its own line.",
                  "customCommands");
        for (const QString &word : words)
            if (shell.contains(word)) {
                warn(QStringLiteral("\"%1\" does not work in a command: \"%2\". Put each command "
                                    "on its own line.").arg(word, command),
                     "customCommands");
                break;
            }
    }
    if (!t.beforeBuild.isEmpty())
        for (const Target &other : p.targets)
            if (other.name == t.name + "_before")
                error(QStringLiteral("The name \"%1\" is needed for the commands run before "
                                     "building. Rename that target.").arg(other.name),
                      "customCommands");

    for (const Link &link : t.links) {
        const int other = p.indexOfTarget(link.target);
        if (other >= 0 && p.targets.at(other).type == TargetType::Executable)
            error(QStringLiteral("It links to \"%1\", which is a program. Only libraries can "
                                 "be linked; untick it on the Targets page.")
                      .arg(p.targets.at(other).name),
                  "linking");
    }
    QList<int> seen;
    if (reaches(p, t, t.id, seen))
        error("Its libraries lead back to itself. Untick one of the links on the Targets page.",
              "linking");
}

void checkDependencies(const Project &p, const QString &root, const Report &error,
                       const Report &warn)
{
    static const QRegularExpression plainName(QStringLiteral("^[A-Za-z0-9_.+-]+$"));
    static const QRegularExpression version(QStringLiteral("^\\d+(\\.\\d+){0,3}$"));
    static const QStringList topics{"findPackage", "pkgConfig", "fetchContent", "manualLibrary"};
    for (int i = 0; i < p.dependencies.size(); ++i) {
        const Dependency &d = p.dependencies.at(i);
        const QString topic = topics.at(static_cast<int>(d.kind));
        const QString prefix = "Library \"" + d.name + "\": ";
        const auto bad = [&](const QString &m) { error(prefix + m, topic); };

        if (!plainName.match(d.name).hasMatch())
            bad("its name may only use letters, numbers and _ . + - (no spaces).");
        for (int j = 0; j < i; ++j)
            if (p.dependencies.at(j).name.compare(d.name, Qt::CaseInsensitive) == 0
                && p.dependencies.at(j).kind == d.kind && p.dependencies.at(j).targets == d.targets
                && p.dependencies.at(j).libraries == d.libraries)
                bad("it is listed twice. Remove one on the Libraries page.");
        if (!d.version.isEmpty() && !version.match(d.version).hasMatch())
            bad("the version must be numbers separated by dots.");
        const QStringList all = d.components + d.targets + d.includeDirs + d.libraries
                                + QStringList{d.url, d.tag};
        for (const QString &text : all)
            if (text.contains(';') || text.contains("$<")) {
                bad("CMake cannot handle ';' or '$<' here.");
                break;
            }
        if (!p.isUsed(d.id)) {
            warn(prefix + "nothing uses it yet, so it is left out. Tick who uses it on the "
                          "Libraries page.",
                 topic);
            continue;
        }
        if (d.kind == DependencyKind::Fetch) {
            if (QStandardPaths::findExecutable("git").isEmpty())
                warn(prefix + "git was not found, so git addresses cannot be downloaded.", topic);
            if (d.url.trimmed().isEmpty())
                bad("give the address to download it from.");
            static const QRegularExpression archive(
                QStringLiteral("\\.(zip|tar|tar\\.gz|tar\\.xz|tar\\.bz2|tgz)$"),
                QRegularExpression::CaseInsensitiveOption);
            if (d.tag.trimmed().isEmpty() && !archive.match(d.url).hasMatch())
                bad("give the version to download (a git tag, branch or commit).");
        }
        if ((d.kind == DependencyKind::Package || d.kind == DependencyKind::Fetch)
            && d.targets.isEmpty() && d.libraries.isEmpty())
            bad("say what to link. Fill in \"Link these\" on the Libraries page.");
        if (d.kind == DependencyKind::Manual) {
            if (d.libraries.isEmpty() && d.includeDirs.isEmpty())
                bad("add a header folder or a library file.");
            bool outside = false;
            for (const QString &path : d.includeDirs + d.libraries) {
                if (path.startsWith("${") || (!path.contains('/') && !path.contains('.')))
                    continue; // a variable or a system library name
                const QString full = QDir(root).absoluteFilePath(path);
                if (!QFileInfo::exists(full))
                    warn(prefix + "\"" + path + "\" does not exist.", topic);
                outside |= QDir::isAbsolutePath(path);
            }
            if (outside)
                warn(prefix + "it uses paths that exist on this computer only.", topic);
        }
    }
}

void checkOptions(const Project &p, const Report &error)
{
    static const QRegularExpression valid(QStringLiteral("^[A-Za-z_][A-Za-z0-9_]*$"));
    QStringList seen;
    for (const Option &option : p.options) {
        if (!valid.match(option.name).hasMatch())
            error(QStringLiteral("The switch name \"%1\" may only use letters, numbers and _ "
                                 "(not starting with a number).").arg(option.name),
                  "switches");
        else if (isReservedOption(option.name))
            error(QStringLiteral("CMake already uses the name \"%1\". Choose another switch name.")
                      .arg(option.name),
                  "switches");
        if (seen.contains(option.name, Qt::CaseInsensitive))
            error(QStringLiteral("Two switches are called \"%1\".").arg(option.name), "switches");
        seen << option.name;
    }
}

void checkPackaging(const Project &p, const QString &root, const Report &error, const Report &warn)
{
    if (!p.package)
        return;
    const auto check = [&](const QStringList &paths, bool folder) {
        for (const QString &path : paths) {
            const QFileInfo info(QDir(root).absoluteFilePath(path));
            const QString clean = QDir::cleanPath(path);
            if (path.contains(';') || path.contains("$<"))
                error("Package paths cannot contain ';' or '$<': " + path, "install");
            else if (clean == "." || clean == ".." || clean.startsWith("../")
                     || QDir::isAbsolutePath(path))
                error("Only files and folders inside the project can be packaged: " + path,
                      "install");
            else if (folder ? !info.isDir() : !info.isFile())
                error(QStringLiteral("The package needs the %1 \"%2\", which does not exist.")
                          .arg(folder ? "folder" : "file", path),
                      "install");
        }
    };
    check(p.packageFolders, true);
    check(p.packageFiles, false);

    bool programs = false, anything = !p.packageFolders.isEmpty() || !p.packageFiles.isEmpty();
    for (const Target &t : p.targets) {
        programs |= t.inPackage && t.type == TargetType::Executable;
        anything |= t.inPackage;
    }
    if (!anything)
        warn("The package would be empty. Tick \"Include in the package\" on the Targets page.",
             "install");
    for (const Target &t : p.targets) {
        if (!t.inPackage)
            continue;
        if (!programs && t.type != TargetType::Executable && t.includeDirs.contains("."))
            warn(t.name + ": headers in the project folder itself are not packaged. Put them in "
                          "a folder such as include.",
                 "install");
        for (const Link &link : t.links) {
            const int other = p.indexOfTarget(link.target);
            if (other >= 0 && p.targets.at(other).type == TargetType::SharedLibrary
                && !p.targets.at(other).inPackage)
                warn(QStringLiteral("%1 needs the shared library %2, which is not in the package.")
                         .arg(t.name, p.targets.at(other).name),
                     "install");
        }
    }
    static const QRegularExpression cpack(
        QStringLiteral("^\\s*include\\s*\\(\\s*CPack\\s*\\)"),
        QRegularExpression::MultilineOption | QRegularExpression::CaseInsensitiveOption);
    if ((p.keptBefore + '\n' + p.keptSetup + '\n' + p.keptAfter).contains(cpack))
        warn("The kept code already has include(CPack). Remove it there, or untick packaging.",
             "install");
}

} // namespace

QList<Issue> validate(const Project &p, const QList<FileSet> &files, const QString &root)
{
    Q_ASSERT(files.size() == p.targets.size());
    QList<Issue> issues;
    const Report error = [&](const QString &m, const QString &topic) {
        issues.append({Severity::Error, m, topic});
    };
    const Report warn = [&](const QString &m, const QString &topic) {
        issues.append({Severity::Warning, m, topic});
    };

    if (!isValidName(p.name))
        error("The project name may only use letters, numbers and _ . + - (no spaces).",
              "project");
    static const QRegularExpression version(QStringLiteral("^\\d+(\\.\\d+){0,3}$"));
    if (!p.version.isEmpty() && !version.match(p.version).hasMatch())
        error("The version must be numbers separated by dots, such as 1.0.0.", "project");
    static const QRegularExpression cmakeVersion(QStringLiteral("^\\d+\\.\\d+(\\.\\d+)?$"));
    if (!cmakeVersion.match(p.minimumCMake).hasMatch())
        error("The minimum CMake version must look like 3.16.", "minimum");

    bool anySource = false;
    for (const FileSet &set : files)
        anySource |= !set.sources.isEmpty();
    if (!p.useC && !p.useCxx && !anySource)
        error("Tick at least one language (C or C++).", "standard");

    checkDependencies(p, root, error, warn);
    checkOptions(p, error);
    checkPackaging(p, root, error, warn);

    for (int i = 0; i < p.targets.size(); ++i) {
        // With several targets, each message says which one it is about.
        const QString prefix = p.targets.size() > 1 ? p.targets.at(i).name + ": " : QString();
        checkTarget(
            p, i, files.at(i), root,
            [&](const QString &m, const QString &topic) { error(prefix + m, topic); },
            [&](const QString &m, const QString &topic) { warn(prefix + m, topic); });
    }
    return issues;
}

bool hasErrors(const QList<Issue> &issues)
{
    for (const Issue &issue : issues)
        if (issue.severity == Severity::Error)
            return true;
    return false;
}

} // namespace cmb
