#include "core/Generator.h"
#include "core/CMakeFileWriter.h"
#include "core/Importer.h"

#include <QDir>
#include <QProcess>
#include <QRegularExpression>
#include <QVersionNumber>

namespace cmb {
namespace {

class Output {
public:
    explicit Output(bool comments) : m_comments(comments) {}
    void line(const QString &text = QString())
    {
        if (!text.isEmpty())
            m_text += m_indent + QString(text).replace('\n', '\n' + m_indent);
        m_text += '\n';
    }
    // Text that must not be indented or changed.
    void raw(const QString &text) { m_text += text + '\n'; }
    // if(...) ... endif()
    void beginIf(const QString &condition)
    {
        line("if(" + condition + ')');
        m_indent += "    ";
    }
    void endIf()
    {
        m_indent.chop(4);
        line("endif()");
    }
    void comment(const QString &text)
    {
        if (m_comments)
            line("# " + text);
    }
    // command(head
    //     item
    // )
    void block(const QString &head, const QStringList &items)
    {
        if (items.isEmpty()) {
            line(head + ')');
            return;
        }
        line(head);
        for (const QString &item : items)
            line("    " + item);
        line(")");
    }
    QString text() const { return m_text; }

private:
    bool m_comments;
    QString m_text;
    QString m_indent;
};

QStringList quoted(const QStringList &values)
{
    QStringList out;
    for (const QString &value : values)
        out << cmakeArg(value);
    return out;
}

QString onOff(bool value) { return value ? QStringLiteral("ON") : QStringLiteral("OFF"); }

// '*', '?' and '[' in a folder name must not act as wildcards inside file(GLOB).
QString globLiteral(const QString &folder)
{
    QString out;
    for (const QChar c : folder) {
        if (c == '*' || c == '?' || c == '[')
            out += QStringLiteral("[%1]").arg(c);
        else
            out += c;
    }
    return out;
}

// Matches text literally inside a CMake regular expression.
QString regexLiteral(const QString &text)
{
    static const QString special = QStringLiteral("^$.[]*+?|()\\");
    QString out;
    for (const QChar c : text) {
        if (special.contains(c))
            out += '\\';
        out += c;
    }
    return out;
}

// The CMake test for one system.
QString condition(System system)
{
    return system == System::Windows ? QStringLiteral("WIN32")
                                     : QStringLiteral("CMAKE_SYSTEM_NAME STREQUAL \"Linux\"");
}

QString systemName(System system)
{
    return system == System::Windows ? QStringLiteral("Windows") : QStringLiteral("Linux");
}

// Code carried over from an imported file. The markers are written even without comments,
// so that importing this file again finds it.
void writeKept(Output &out, const QString &code, const char *end)
{
    if (code.trimmed().isEmpty())
        return;
    out.raw(QString::fromLatin1(kKeptBegin) + '\n' + code.trimmed() + '\n' + end);
}

// file(GLOB_RECURSE) over some folders, without the folders and files that do not belong.
void writeGlob(Output &out, const QString &variable, const QStringList &folders,
               const QStringList &extensions, const QStringList &skipFolders,
               const QStringList &skipFiles)
{
    QStringList patterns;
    for (const QString &folder : folders) {
        const QString prefix = folder == "." ? QString() : globLiteral(folder) + '/';
        for (const QString &ext : extensions)
            patterns << cmakeArg(prefix + "*." + ext);
    }

    out.comment("CMake searches these folders for source files. CONFIGURE_DEPENDS makes it");
    out.comment("look again on each build, so new files are noticed.");
    out.block("file(GLOB_RECURSE " + variable + " CONFIGURE_DEPENDS\n"
              "    RELATIVE \"${CMAKE_CURRENT_SOURCE_DIR}\"",
              patterns);
    out.comment("Leave out build folders and hidden folders.");
    const QString filter = "list(FILTER " + variable + " EXCLUDE REGEX ";
    out.line(filter + R"("(^|/)(build|out|CMakeFiles|_deps)/"))");
    out.line(filter + R"("(^|/)(build[-_]|cmake-build|\\.[^./])[^/]*/"))");
    if (!skipFolders.isEmpty())
        out.comment("These folders are handled elsewhere.");
    for (const QString &folder : skipFolders)
        out.line(filter + cmakeArg("^" + regexLiteral(folder) + "/") + ')');
    if (!skipFiles.isEmpty())
        out.block("list(REMOVE_ITEM " + variable, quoted(skipFiles));
}

// Every usual extension of the enabled languages, so that a file added later is found even
// if it is the first of its kind.
QStringList globExtensions(const FileSet &files, bool c, bool cxx)
{
    QStringList extensions{"h", "hpp"};
    if (c)
        extensions << "c";
    if (cxx)
        extensions << "cpp" << "cc" << "cxx";
    for (const QString &file : files.found) {
        const QString ext = file.section('.', -1);
        if (!extensions.contains(ext))
            extensions << ext;
    }
    extensions.sort();
    return extensions;
}

// The search folders for one system; Any means those that are built everywhere.
QStringList foldersFor(const Target &target, System system)
{
    QStringList folders;
    for (const QString &folder : target.sourceFolders)
        if (target.systemOf(folder) == system) // a folder inside a tagged one follows it
            folders << folder;
    return folders;
}

// Folders inside the search for "system" that belong to a different one.
QStringList foreignFolders(const Target &target, System system)
{
    QStringList folders;
    for (const QString &folder : target.sourceFolders) {
        const System other = target.onlyOn.value(folder, System::Any);
        if (other != System::Any && other != system)
            folders << folder;
    }
    return folders;
}

// Targets in an order where every library comes before whatever uses it.
void addInOrder(const Project &p, int index, QList<int> &order, QList<int> &seen)
{
    if (seen.contains(index))
        return;
    seen << index;
    for (const Link &link : p.targets.at(index).links) {
        const int other = p.indexOfTarget(link.target);
        if (other >= 0)
            addInOrder(p, other, order, seen);
    }
    order << index;
}

// Static libraries that end up inside a shared one, directly or through other libraries.
void collectInsideShared(const Project &p, const Target &target, QList<int> &ids)
{
    for (const Link &link : target.links) {
        const int other = p.indexOfTarget(link.target);
        if (other < 0 || ids.contains(link.target))
            continue;
        const Target &library = p.targets.at(other);
        if (library.type == TargetType::SharedLibrary)
            continue;
        ids << link.target;
        collectInsideShared(p, library, ids);
    }
}

} // namespace

QString pkgPrefix(const QString &module)
{
    QString prefix = module;
    prefix.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9_]")), QStringLiteral("_"));
    return prefix;
}

QString cmakeArg(const QString &value)
{
    static const QRegularExpression plain(QStringLiteral("^[A-Za-z0-9_./+:-]+$"));
    if (plain.match(value).hasMatch())
        return value;
    QString escaped = value;
    escaped.replace('\\', "\\\\");
    escaped.replace('"', "\\\"");
    escaped.replace('$', "\\$");
    escaped.replace('\n', ' ');
    escaped.remove('\r');
    return '"' + escaped + '"';
}

QString requiredCMakeVersion(const Project &p)
{
    QVersionNumber needed = QVersionNumber::fromString(p.minimumCMake);
    const auto raise = [&needed](int major, int minor) {
        const QVersionNumber v(major, minor);
        if (QVersionNumber::compare(needed, v) < 0)
            needed = v;
    };
    raise(3, 16);
    if (p.useCxx && p.cxxStandard == 23)
        raise(3, 20);
    if (p.useCxx && p.cxxStandard == 26)
        raise(3, 25);
    if (p.useC && (p.cStandard == 17 || p.cStandard == 23))
        raise(3, 21);
    return needed.toString();
}

namespace {

bool isVariable(const QString &text)
{
    static const QRegularExpression re(QStringLiteral("^\\$\\{[A-Za-z0-9_]+\\}$"));
    return re.match(text).hasMatch();
}

// A path inside the project is written so that it works from any build folder.
QString fileArg(const QString &path)
{
    QString escaped = cmakeArg(path);
    if (escaped.startsWith('"'))
        escaped = escaped.mid(1, escaped.size() - 2);
    if (QDir::isAbsolutePath(path))
        return '"' + escaped + '"';
    return "\"${CMAKE_CURRENT_SOURCE_DIR}/" + escaped + '"';
}

// A library is a ${VARIABLE}, a file, or the name of a system library such as m or ws2_32.
QString libraryArg(const QString &text)
{
    static const QRegularExpression file(
        QStringLiteral("[/\\\\]|\\.(a|lib|so|dylib|dll)(\\.\\d+)*$"));
    if (isVariable(text))
        return text;
    return file.match(text).hasMatch() ? fileArg(text) : cmakeArg(text);
}

bool isArchive(const QString &url)
{
    static const QRegularExpression re(
        QStringLiteral("\\.(zip|tar|tar\\.gz|tar\\.xz|tar\\.bz2|tgz)$"),
        QRegularExpression::CaseInsensitiveOption);
    return re.match(url).hasMatch();
}

void writeDependencyBody(Output &out, const Dependency &d)
{
    switch (d.kind) {
    case DependencyKind::Package: {
        QString line = "find_package(" + cmakeArg(d.name);
        if (!d.version.isEmpty())
            line += ' ' + cmakeArg(d.version);
        line += " REQUIRED";
        out.comment(QStringLiteral("%1 must be installed on this computer.").arg(d.name));
        // LLVM's components are not passed to find_package but looked up afterwards.
        if (d.name == "LLVM") {
            out.line(line + " CONFIG)");
            out.line("if(LLVM_LINK_LLVM_DYLIB)");
            out.line("    set(LLVM_LIBRARIES LLVM)");
            out.line("else()");
            const QStringList parts = d.components.isEmpty() ? QStringList{"support", "core"}
                                                             : d.components;
            out.line("    llvm_map_components_to_libnames(LLVM_LIBRARIES "
                     + quoted(parts).join(' ') + ')');
            out.line("endif()");
        } else {
            if (!d.components.isEmpty())
                line += " COMPONENTS " + quoted(d.components).join(' ');
            out.line(line + ')');
        }
        // CMake 4.3 renamed this one; older versions only know the old name.
        if (d.name == "SQLite3" && d.targets.contains("SQLite3::SQLite3")) {
            out.line("if(NOT TARGET SQLite3::SQLite3)");
            out.line("    add_library(SQLite3::SQLite3 INTERFACE IMPORTED)");
            out.line("    set_property(TARGET SQLite3::SQLite3 PROPERTY "
                     "INTERFACE_LINK_LIBRARIES SQLite::SQLite3)");
            out.line("endif()");
        }
        break;
    }
    case DependencyKind::PkgConfig: {
        QString module = d.name;
        if (!d.version.isEmpty())
            module += ">=" + d.version;
        out.comment(QStringLiteral("%1 must be installed; pkg-config says where.").arg(d.name));
        out.line("find_package(PkgConfig REQUIRED)");
        out.line("pkg_check_modules(" + pkgPrefix(d.name) + " REQUIRED IMPORTED_TARGET "
                 + cmakeArg(module) + ')');
        break;
    }
    case DependencyKind::Fetch: {
        static const QRegularExpression commit(QStringLiteral("^[0-9a-fA-F]{40}$"));
        out.comment(QStringLiteral("Downloads %1 while configuring (needs the internet the first time).")
                        .arg(d.name));
        QStringList args;
        if (isArchive(d.url)) {
            args << "URL " + cmakeArg(d.url);
        } else {
            args << "GIT_REPOSITORY " + cmakeArg(d.url) << "GIT_TAG " + cmakeArg(d.tag);
            // A short download, which only works for tags and branches.
            if (!commit.match(d.tag).hasMatch())
                args << "GIT_SHALLOW TRUE";
        }
        out.block("FetchContent_Declare(" + cmakeArg(d.name), args);
        out.line("FetchContent_MakeAvailable(" + cmakeArg(d.name) + ')');
        break;
    }
    case DependencyKind::Manual:
        break;
    }
}

void writeDependency(Output &out, const Dependency &d)
{
    if (d.kind == DependencyKind::Manual)
        return; // nothing to look for
    if (d.system != System::Any)
        out.beginIf(condition(d.system));
    writeDependencyBody(out, d);
    if (d.system != System::Any)
        out.endIf();
    out.line();
}

// What a target links for one outside library.
QStringList dependencyItems(const Dependency &d)
{
    if (d.kind == DependencyKind::PkgConfig)
        return {"PkgConfig::" + pkgPrefix(d.name)};
    QStringList items = quoted(d.targets);
    for (const QString &library : d.libraries)
        items << libraryArg(library);
    return items;
}

// Header folders of outside libraries (for one system) that do not bring their own.
QStringList dependencyDirs(const Project &p, const Target &t, System system)
{
    QStringList dirs;
    for (const Link &use : t.uses) {
        const int i = p.indexOfDependency(use.target);
        if (i < 0 || p.dependencies.at(i).system != system)
            continue;
        for (const QString &dir : p.dependencies.at(i).includeDirs)
            dirs << (isVariable(dir) ? dir : fileArg(dir));
    }
    return dirs;
}

QString headerScope(const Target &t)
{
    return t.type == TargetType::HeaderOnly   ? QStringLiteral("INTERFACE")
           : t.type == TargetType::Executable ? QStringLiteral("PRIVATE")
                                              : QStringLiteral("PUBLIC");
}

QString linkScope(const Target &t, const Link &link)
{
    if (t.type == TargetType::HeaderOnly)
        return QStringLiteral("INTERFACE");
    return link.passOn && t.type != TargetType::Executable ? QStringLiteral("PUBLIC")
                                                           : QStringLiteral("PRIVATE");
}

QStringList dependencyLinks(const Project &p, const Target &t, System system)
{
    QStringList links;
    for (const Link &use : t.uses) {
        const int i = p.indexOfDependency(use.target);
        if (i < 0 || p.dependencies.at(i).system != system)
            continue;
        const QStringList items = dependencyItems(p.dependencies.at(i));
        for (const QString &item : items)
            links << linkScope(t, use) + ' ' + item;
    }
    return links;
}

// Like cmakeArg(), but ${VARIABLE} and $<...> keep working, as people type them in commands.
QString commandArg(const QString &value)
{
    static const QRegularExpression plain(QStringLiteral("^[A-Za-z0-9_./+:=-]+$"));
    if (plain.match(value).hasMatch())
        return value;
    QString escaped = value;
    escaped.replace('\\', "\\\\");
    escaped.replace('"', "\\\"");
    return '"' + escaped + '"';
}

QStringList commandLines(const QStringList &commands)
{
    QStringList lines;
    for (const QString &command : commands) {
        QStringList words;
        const QStringList split = QProcess::splitCommand(command);
        for (const QString &word : split)
            words << commandArg(word);
        if (!words.isEmpty())
            lines << "COMMAND " + words.join(' ');
    }
    return lines;
}

// The user's own commands around the build of one target.
void writeCommands(Output &out, const Target &t)
{
    if (t.type == TargetType::HeaderOnly)
        return; // nothing is built, so there is no before or after
    const QString name = cmakeArg(t.name);
    const QStringList ending{"WORKING_DIRECTORY \"${CMAKE_CURRENT_SOURCE_DIR}\"", "VERBATIM"};
    const QStringList before = commandLines(t.beforeBuild);
    if (!before.isEmpty()) {
        const QString step = cmakeArg(t.name + "_before");
        out.line();
        out.comment("Your commands, run in the project folder before this is built.");
        out.block("add_custom_target(" + step, before + ending);
        out.line("add_dependencies(" + name + ' ' + step + ')');
    }
    const QStringList after = commandLines(t.afterBuild);
    if (!after.isEmpty()) {
        out.line();
        out.comment("Your commands, run in the project folder each time this has been rebuilt.");
        out.block("add_custom_command(TARGET " + name + " POST_BUILD", after + ending);
    }
}

// Installed programs look for the project's shared libraries in ../lib.
bool needsInstallPath(const Project &p)
{
    bool program = false, shared = false;
    for (const Target &t : p.targets) {
        program |= t.inPackage && t.type == TargetType::Executable;
        shared |= t.inPackage && t.type == TargetType::SharedLibrary;
    }
    return p.package && program && shared;
}

// Everything a target gets on one system only, inside if(...).
void writeSystemBlock(Output &out, const Project &p, int index, const FileSet &files,
                      System system, bool c, bool cxx)
{
    const Target &t = p.targets.at(index);
    const bool headerOnly = t.type == TargetType::HeaderOnly;
    const bool glob = t.sourceMode == SourceMode::Glob && !headerOnly;
    const QString name = cmakeArg(t.name);
    const QString own = headerOnly ? "INTERFACE" : "PRIVATE";
    const SystemSettings &s = system == System::Windows ? t.onWindows : t.onLinux;

    // Files picked for this system one by one, or through a folder without globbing.
    QStringList sources;
    if (!headerOnly)
        for (const QString &file : files.sources + files.headers)
            if (t.systemOf(file) == system && (!glob || t.onlyOn.contains(file)))
                sources << cmakeArg(file);
    const QStringList folders = glob ? foldersFor(t, system) : QStringList();
    const QStringList dirs = dependencyDirs(p, t, system);
    const QStringList flags
        = headerOnly ? QStringList() : QProcess::splitCommand(s.compileFlags);
    QStringList links;
    for (const QString &library : s.libraries)
        links << own + ' ' + libraryArg(library);
    links += dependencyLinks(p, t, system);

    if (sources.isEmpty() && folders.isEmpty() && dirs.isEmpty() && s.definitions.isEmpty()
        && flags.isEmpty() && links.isEmpty())
        return;

    out.line();
    out.comment(QStringLiteral("Only on %1.").arg(systemName(system)));
    out.beginIf(condition(system));
    if (!folders.isEmpty()) {
        const QString variable = (p.targets.size() == 1 ? QStringLiteral("PROJECT") : t.name) + '_'
                                 + systemName(system).toUpper() + "_SOURCES";
        QStringList skipFiles = t.excludedFiles + claimedFiles(p, index);
        for (auto it = t.onlyOn.cbegin(); it != t.onlyOn.cend(); ++it)
            if (files.sources.contains(it.key()) || files.headers.contains(it.key()))
                skipFiles << it.key();
        writeGlob(out, variable, folders, globExtensions(files, c, cxx),
                  claimedFolders(p, index) + foreignFolders(t, system), skipFiles);
        sources.prepend("${" + variable + "}");
    }
    if (!sources.isEmpty())
        out.block("target_sources(" + name + " PRIVATE", sources);
    if (!dirs.isEmpty())
        out.block(QStringLiteral("target_include_directories(%1 %2").arg(name, headerScope(t)),
                  dirs);
    if (!s.definitions.isEmpty())
        out.block(QStringLiteral("target_compile_definitions(%1 %2").arg(name, own),
                  quoted(s.definitions));
    if (!flags.isEmpty())
        out.block("target_compile_options(" + name + " PRIVATE", quoted(flags));
    if (!links.isEmpty())
        out.block("target_link_libraries(" + name, links);
    out.endIf();
}

void writeTarget(Output &out, const Project &p, int index, const FileSet &files, bool c, bool cxx,
                 bool insideShared)
{
    const Target &t = p.targets.at(index);
    const bool headerOnly = t.type == TargetType::HeaderOnly;
    const bool glob = t.sourceMode == SourceMode::Glob && !headerOnly;
    const QString name = cmakeArg(t.name);

    const QString variable = p.targets.size() == 1 ? QStringLiteral("PROJECT_SOURCES")
                                                   : t.name + "_SOURCES";
    const QStringList folders = glob ? foldersFor(t, System::Any) : QStringList();
    if (!folders.isEmpty()) {
        QStringList skipFiles = t.excludedFiles + claimedFiles(p, index);
        // Files with their own system are added further down.
        for (auto it = t.onlyOn.cbegin(); it != t.onlyOn.cend(); ++it)
            if (files.sources.contains(it.key()) || files.headers.contains(it.key()))
                skipFiles << it.key();
        writeGlob(out, variable, folders, globExtensions(files, c, cxx),
                  claimedFolders(p, index) + foreignFolders(t, System::Any), skipFiles);
        out.line();
    }

    QStringList items;
    if (!folders.isEmpty()) {
        items << "${" + variable + "}";
    } else if (!glob) {
        for (const QString &file : files.sources + files.headers)
            if (t.systemOf(file) == System::Any)
                items << cmakeArg(file);
    }

    switch (t.type) {
    case TargetType::Executable:
        out.comment("Build a program from these files.");
        out.block("add_executable(" + name, items);
        break;
    case TargetType::StaticLibrary:
        out.comment("Build a static library: its code is copied into whatever uses it.");
        out.block("add_library(" + name + " STATIC", items);
        if (insideShared) {
            out.comment("Needed because a shared library contains this one.");
            out.line("set_target_properties(" + name
                     + " PROPERTIES POSITION_INDEPENDENT_CODE ON)");
        }
        break;
    case TargetType::SharedLibrary:
        out.comment("Build a shared library (.dll on Windows, .so on Linux).");
        out.block("add_library(" + name + " SHARED", items);
        out.comment("Windows hides library functions unless told to export them.");
        out.line("set_target_properties(" + name
                 + " PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON)");
        break;
    case TargetType::HeaderOnly:
        out.comment("A header-only library: nothing is compiled, users just include it.");
        out.line("add_library(" + name + " INTERFACE)");
        break;
    }

    // How settings apply: to this target, or (header-only) to whatever uses it.
    const QString own = headerOnly ? "INTERFACE" : "PRIVATE";

    if (!t.includeDirs.isEmpty()) {
        out.line();
        out.comment("Folders searched by #include.");
        out.block(QStringLiteral("target_include_directories(%1 %2").arg(name, headerScope(t)),
                  quoted(t.includeDirs));
    }

    const QStringList outsideDirs = dependencyDirs(p, t, System::Any);
    if (!outsideDirs.isEmpty()) {
        out.line();
        out.comment("Headers of outside libraries.");
        out.block(QStringLiteral("target_include_directories(%1 %2").arg(name, headerScope(t)),
                  outsideDirs);
    }

    if (!t.definitions.isEmpty()) {
        out.line();
        out.comment("Names your code can test with #ifdef.");
        out.block(QStringLiteral("target_compile_definitions(%1 %2").arg(name, own),
                  quoted(t.definitions));
    }

    if (t.warnings != Warnings::Default && !headerOnly) {
        const bool strict = t.warnings == Warnings::Strict;
        const QString head = "    target_compile_options(" + name + " PRIVATE ";
        out.line();
        out.comment(strict ? "Show more warnings, and stop the build when there is one."
                           : "Show more warnings.");
        out.line("if(MSVC)");
        out.line(head + (strict ? "/W4 /WX)" : "/W4)"));
        out.line("else()");
        out.line(head + (strict ? "-Wall -Wextra -Wpedantic -Werror)"
                                : "-Wall -Wextra -Wpedantic)"));
        out.line("endif()");
    }

    const QStringList flags = QProcess::splitCommand(t.compileFlags);
    if (!flags.isEmpty() && !headerOnly) {
        out.line();
        out.comment("Extra options for the compiler.");
        out.block("target_compile_options(" + name + " PRIVATE", quoted(flags));
    }

    QStringList links;
    for (const Link &link : t.links) {
        const int other = p.indexOfTarget(link.target);
        if (other < 0 || other == index || p.targets.at(other).type == TargetType::Executable)
            continue;
        links << linkScope(t, link) + ' ' + cmakeArg(p.targets.at(other).name);
    }
    links += dependencyLinks(p, t, System::Any);
    if (!links.isEmpty()) {
        out.line();
        out.comment("Libraries used. PUBLIC also hands them to whatever uses this one.");
        out.block("target_link_libraries(" + name, links);
    }

    writeSystemBlock(out, p, index, files, System::Windows, c, cxx);
    writeSystemBlock(out, p, index, files, System::Linux, c, cxx);
    writeCommands(out, t);
}

} // namespace

QString packagingSection(const Project &p)
{
    Output out(p.addComments);
    out.raw(QString::fromLatin1(kPackageBegin));
    out.comment("\"cmake --install\" copies these files; CPack puts the same into an archive.");
    out.line("include(GNUInstallDirs)");

    // With a program, only what it needs to run. A project of libraries alone ships those
    // libraries together with their headers.
    bool programs = false;
    for (const Target &t : p.targets)
        programs |= t.inPackage && t.type == TargetType::Executable;
    // In the order they are written above, which is also how an import reads them back.
    QList<int> order, seen;
    for (int i = 0; i < p.targets.size(); ++i)
        addInOrder(p, i, order, seen);
    QStringList names, headers;
    for (const int index : std::as_const(order)) {
        const Target &t = p.targets.at(index);
        if (!t.inPackage)
            continue;
        if (t.type == TargetType::Executable || t.type == TargetType::SharedLibrary
            || (!programs && t.type == TargetType::StaticLibrary))
            names << cmakeArg(t.name);
        if (!programs && t.type != TargetType::Executable)
            for (const QString &dir : t.includeDirs)
                if (dir != "." && !headers.contains(dir))
                    headers << dir;
    }
    if (!names.isEmpty()) {
        out.block("install(TARGETS " + names.join(' '),
                  {"RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}",
                   "LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}",
                   "ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}"});
    }
    for (const QString &dir : std::as_const(headers))
        out.block("install(DIRECTORY " + cmakeArg(dir + '/'),
                  {"DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}",
                   "FILES_MATCHING PATTERN \"*.h\" PATTERN \"*.hpp\""});
    if (!p.packageFolders.isEmpty() || !p.packageFiles.isEmpty())
        out.comment("Extra files your program needs, placed next to it.");
    for (const QString &folder : p.packageFolders)
        out.line("install(DIRECTORY " + cmakeArg(folder)
                 + " DESTINATION ${CMAKE_INSTALL_BINDIR})");
    if (!p.packageFiles.isEmpty())
        out.block("install(FILES " + quoted(p.packageFiles).join(' '),
                  {"DESTINATION ${CMAKE_INSTALL_BINDIR}"});

    out.line();
    out.comment("Which kind of archive \"Make package\" produces.");
    out.line("if(WIN32)");
    out.line("    set(CPACK_GENERATOR ZIP)");
    out.line("else()");
    out.line("    set(CPACK_GENERATOR TGZ)");
    out.line("endif()");
    out.line("include(CPack)");
    out.raw(QString::fromLatin1(kPackageEnd));
    return out.text();
}

QString generateCMakeLists(const Project &p, const QList<FileSet> &files)
{
    Q_ASSERT(files.size() == p.targets.size());
    Output out(p.addComments);
    out.line(); // separates the body from the header

    // A language is switched on if it was ticked or if a file needs it.
    bool c = p.useC, cxx = p.useCxx;
    for (const FileSet &set : files) {
        for (const QString &file : set.sources) {
            c |= fileKind(file) == FileKind::CSource;
            cxx |= fileKind(file) == FileKind::CxxSource;
        }
    }
    bool fetches = false, fetchInShared = false, archives = false;
    for (const Dependency &d : p.dependencies) {
        if (!p.isUsed(d.id))
            continue;
        fetches |= d.kind == DependencyKind::Fetch;
        archives |= d.kind == DependencyKind::Fetch && isArchive(d.url);
        // LLVM's own CMake files run C checks while being loaded.
        c |= d.kind == DependencyKind::Package && d.name == "LLVM";
    }
    for (const Target &t : p.targets)
        for (const Link &use : t.uses) {
            const int i = p.indexOfDependency(use.target);
            fetchInShared |= t.type == TargetType::SharedLibrary && i >= 0
                             && p.dependencies.at(i).kind == DependencyKind::Fetch;
        }
    // C may be on only because a file needs it, and its standard counts all the same.
    Project enabled = p;
    enabled.useC = c;
    enabled.useCxx = cxx;

    out.comment("The oldest CMake version able to read this file.");
    out.line(QStringLiteral("cmake_minimum_required(VERSION %1)").arg(requiredCMakeVersion(enabled)));
    out.line();

    QStringList languages;
    if (c)
        languages << "C";
    if (cxx)
        languages << "CXX";

    QStringList projectArgs;
    if (!p.version.isEmpty())
        projectArgs << "VERSION " + cmakeArg(p.version);
    if (!p.description.trimmed().isEmpty())
        projectArgs << "DESCRIPTION " + cmakeArg(p.description.trimmed());
    projectArgs << "LANGUAGES " + (languages.isEmpty() ? QStringLiteral("NONE")
                                                       : languages.join(' '));
    out.comment("Project name, version and the programming languages used.");
    out.block("project(" + cmakeArg(p.name), projectArgs);
    out.line();

    const auto standard = [&](const QString &lang, const QString &label, int value) {
        out.comment(QStringLiteral("Which %1 standard to compile with.").arg(label));
        out.line(QStringLiteral("set(CMAKE_%1_STANDARD %2)").arg(lang).arg(value));
        out.line(QStringLiteral("set(CMAKE_%1_STANDARD_REQUIRED %2)")
                     .arg(lang, onOff(p.requireStandard)));
        out.line(QStringLiteral("set(CMAKE_%1_EXTENSIONS %2)")
                     .arg(lang, onOff(p.compilerExtensions)));
        out.line();
    };
    if (c)
        standard("C", "C", p.cStandard);
    if (cxx)
        standard("CXX", "C++", p.cxxStandard);

    bool compiles = false, shared = false, program = false;
    QList<int> insideShared;
    for (const Target &t : p.targets) {
        compiles |= t.type != TargetType::HeaderOnly;
        program |= t.type == TargetType::Executable;
        if (t.type == TargetType::SharedLibrary) {
            shared = true;
            collectInsideShared(p, t, insideShared);
        }
    }

    if (p.exportCompileCommands && compiles) {
        out.comment("Writes compile_commands.json, used by code editors for autocomplete.");
        out.line("set(CMAKE_EXPORT_COMPILE_COMMANDS ON)");
        out.line();
    }
    if (shared && program) {
        out.comment("Put programs and .dll files together, so Windows finds the libraries.");
        out.line(R"(set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"))");
        out.line();
    }

    if (fetchInShared) {
        out.comment("Needed because a shared library contains downloaded code.");
        out.line("set(CMAKE_POSITION_INDEPENDENT_CODE ON)");
        out.line();
    }
    if (archives) {
        out.comment("Unpacked files get the current time, so changes are noticed.");
        out.line("if(POLICY CMP0135)");
        out.line("    cmake_policy(SET CMP0135 NEW)");
        out.line("endif()");
        out.line();
    }
    if (needsInstallPath(p)) {
        out.comment("Lets the installed program find its libraries.");
        out.line("include(GNUInstallDirs)");
        out.line(R"(set(CMAKE_INSTALL_RPATH "$ORIGIN/../${CMAKE_INSTALL_LIBDIR}"))");
        out.line();
    }
    if (!p.options.isEmpty()) {
        out.comment("On/off switches. Choose when configuring, for example -DNAME=ON.");
        for (const Option &option : p.options) {
            out.line("option(" + cmakeArg(option.name) + ' ' + cmakeArg(option.description) + ' '
                     + onOff(option.on) + ')');
            if (option.define) {
                out.beginIf(cmakeArg(option.name));
                out.line("add_compile_definitions(" + cmakeArg(option.name) + ')');
                out.endIf();
            }
        }
        out.line();
    }
    if (!p.keptBefore.trimmed().isEmpty()) {
        writeKept(out, p.keptBefore, kKeptBeforeEnd);
        out.line();
    }
    if (fetches) {
        out.line("include(FetchContent)");
        out.line();
    }
    // Only libraries something uses, so nothing is searched for or downloaded in vain.
    QStringList searched; // a package listed twice, to link different parts, is found once
    for (const Dependency &d : p.dependencies) {
        const QString key = QStringLiteral("%1 %2 %3")
                                .arg(static_cast<int>(d.kind))
                                .arg(static_cast<int>(d.system))
                                .arg(d.name);
        if (p.isUsed(d.id) && !searched.contains(key)) {
            searched << key;
            writeDependency(out, d);
        }
    }

    if (!p.keptSetup.trimmed().isEmpty()) {
        writeKept(out, p.keptSetup, kKeptSetupEnd);
        out.line();
    }

    QList<int> order, seen;
    for (int i = 0; i < p.targets.size(); ++i)
        addInOrder(p, i, order, seen);
    for (int i = 0; i < order.size(); ++i) {
        const int index = order.at(i);
        if (i > 0)
            out.line();
        writeTarget(out, p, index, files.at(index), c, cxx,
                    insideShared.contains(p.targets.at(index).id));
    }

    if (!p.keptAfter.trimmed().isEmpty()) {
        out.line();
        writeKept(out, p.keptAfter, kKeptAfterEnd);
    }
    // Last, so that CPACK_ settings in kept code are seen by include(CPack).
    if (p.package) {
        out.line();
        out.raw(packagingSection(p).trimmed());
    }

    return withHeader(out.text());
}

} // namespace cmb
