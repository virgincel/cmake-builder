#include "core/Packages.h"
#include "core/Generator.h"

#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>

namespace cmb {
namespace {

Dependency package(const QString &name, const QStringList &targets,
                   const QStringList &components = {})
{
    Dependency d;
    d.name = name;
    d.targets = targets;
    d.components = components;
    return d;
}

Dependency fetch(const QString &name, const QString &url, const QString &tag,
                 const QStringList &targets)
{
    Dependency d;
    d.kind = DependencyKind::Fetch;
    d.name = name;
    d.url = url;
    d.tag = tag;
    d.targets = targets;
    return d;
}

} // namespace

const QList<CatalogEntry> &libraryCatalog()
{
    static const QList<CatalogEntry> catalog = [] {
        const QString games = "Games and graphics", general = "General", data = "Network and data";
        const QString github = "https://github.com/";
        Dependency llvm = package("LLVM", {}, {"support", "core"});
        llvm.includeDirs = QStringList{"${LLVM_INCLUDE_DIRS}"};
        llvm.libraries = QStringList{"${LLVM_LIBRARIES}"};
        return QList<CatalogEntry>{
            {"SDL3", games, "Windows, input, sound and 2D graphics for games",
             package("SDL3", {"SDL3::SDL3"}),
             fetch("SDL3", github + "libsdl-org/SDL.git", "release-3.2.24", {"SDL3::SDL3"}),
             "SDL3/SDL.h"},
            {"SFML 3", games, "Simple windows, 2D graphics, sound and networking",
             package("SFML", {"SFML::Graphics", "SFML::Window", "SFML::System"},
                     {"Graphics", "Window", "System"}),
             fetch("SFML", github + "SFML/SFML.git", "3.0.2",
                   {"SFML::Graphics", "SFML::Window", "SFML::System"}),
             "SFML/Graphics.hpp"},
            {"raylib", games, "A very beginner-friendly game library",
             package("raylib", {"raylib"}),
             fetch("raylib", github + "raysan5/raylib.git", "5.5", {"raylib"}), "raylib.h"},
            {"GLFW", games, "Opens a window for OpenGL or Vulkan", package("glfw3", {"glfw"}),
             fetch("glfw", github + "glfw/glfw.git", "3.4", {"glfw"}), "GLFW/glfw3.h"},
            {"OpenGL", games, "3D graphics that every computer has",
             package("OpenGL", {"OpenGL::GL"}), {}, "GL/gl.h"},
            {"Vulkan", games, "Low-level 3D graphics", package("Vulkan", {"Vulkan::Vulkan"}), {},
             "vulkan/vulkan.h"},
            {"fmt", general, "Easy text formatting", package("fmt", {"fmt::fmt"}),
             fetch("fmt", github + "fmtlib/fmt.git", "12.1.0", {"fmt::fmt"}), "fmt/format.h"},
            {"spdlog", general, "Logging messages to the screen and files",
             package("spdlog", {"spdlog::spdlog"}),
             fetch("spdlog", github + "gabime/spdlog.git", "v1.16.0", {"spdlog::spdlog"}),
             "spdlog/spdlog.h"},
            {"nlohmann/json", general, "Reading and writing JSON",
             package("nlohmann_json", {"nlohmann_json::nlohmann_json"}),
             fetch("nlohmann_json", github + "nlohmann/json.git", "v3.12.0",
                   {"nlohmann_json::nlohmann_json"}),
             "nlohmann/json.hpp"},
            {"Threads", general, "Running several things at once (std::thread)",
             package("Threads", {"Threads::Threads"}), {}, "pthread.h"},
            {"LLVM", general, "Building compilers and code tools", llvm, {},
             "llvm/IR/Module.h"},
            {"libcurl", data, "Downloading and uploading over the internet",
             package("CURL", {"CURL::libcurl"}), {}, "curl/curl.h"},
            {"OpenSSL", data, "Encryption and secure connections",
             package("OpenSSL", {"OpenSSL::SSL", "OpenSSL::Crypto"}), {}, "openssl/ssl.h"},
            {"SQLite", data, "A small database kept in one file",
             package("SQLite3", {"SQLite3::SQLite3"}), {}, "sqlite3.h"},
            {"zlib", data, "Compressing data", package("ZLIB", {"ZLIB::ZLIB"}), {}, "zlib.h"},
        };
    }();
    return catalog;
}

QStringList searchPrefixes()
{
    QStringList prefixes;
    const auto add = [&prefixes](const QString &path) {
        const QString canonical = QFileInfo(path).canonicalFilePath();
        if (!path.isEmpty() && !canonical.isEmpty() && !prefixes.contains(canonical))
            prefixes << canonical;
    };
    for (const char *name : {"CMAKE_PREFIX_PATH", "VULKAN_SDK"})
        for (const QString &path :
             qEnvironmentVariable(name).split(QDir::listSeparator(), Qt::SkipEmptyParts))
            add(path);
#ifdef Q_OS_WIN
    // Libraries there have a folder each, or sit next to the compiler.
    for (const char *name : {"ProgramFiles", "ProgramFiles(x86)"}) {
        const QDir dir(qEnvironmentVariable(name));
        for (const QString &sub : dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot))
            add(dir.filePath(sub));
    }
    const QString compiler = QStandardPaths::findExecutable("g++");
    if (!compiler.isEmpty())
        add(QFileInfo(compiler).path() + "/..");
#else
    add("/usr");
    add("/usr/local");
    add("/opt/homebrew");
#endif
    return prefixes;
}

QStringList findCMakePackages(const QStringList &prefixes)
{
    static const QRegularExpression config(QStringLiteral("^(.+?)(Config|-config)\\.cmake$"));
    QSet<QString> names;
    // Looks in <base>/<folder>/ and <base>/<folder>/cmake/.
    const auto scan = [&](const QString &base) {
        const QDir dir(base);
        for (const QString &folder : dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
            for (const QString &path :
                 {dir.filePath(folder), dir.filePath(folder) + "/cmake"}) {
                for (const QString &file : QDir(path).entryList({"*.cmake"}, QDir::Files)) {
                    const QString name = config.match(file).captured(1);
                    // Qt's inner modules are asked for through Qt6 itself.
                    if (!name.isEmpty() && !name.endsWith("Private"))
                        names << name;
                }
            }
        }
    };
    for (const QString &prefix : prefixes) {
        scan(prefix);
        for (const char *lib : {"lib", "lib64", "lib/x86_64-linux-gnu", "lib/aarch64-linux-gnu"})
            scan(prefix + '/' + lib + "/cmake");
        scan(prefix + "/share");
        scan(prefix + "/share/cmake");
        scan(prefix + "/cmake");
    }
    QStringList sorted(names.begin(), names.end());
    sorted.sort(Qt::CaseInsensitive);
    return sorted;
}

QStringList findPkgConfigModules()
{
    QString program = QStandardPaths::findExecutable("pkg-config");
    if (program.isEmpty())
        program = QStandardPaths::findExecutable("pkgconf");
    if (program.isEmpty())
        return {};
    QProcess process;
    process.start(program, {"--list-all"});
    if (!process.waitForFinished(15000)) {
        process.kill();
        process.waitForFinished(1000);
        return {};
    }
    QStringList modules;
    const QStringList lines = QString::fromLocal8Bit(process.readAllStandardOutput()).split('\n');
    for (const QString &line : lines) {
        const QString name = line.section(' ', 0, 0).trimmed();
        if (!name.isEmpty())
            modules << name;
    }
    modules.sort(Qt::CaseInsensitive);
    return modules;
}

bool isInstalled(const CatalogEntry &entry, const QStringList &prefixes,
                 const QStringList &packages)
{
    if (entry.installed.name.isEmpty())
        return false;
    for (const QString &prefix : prefixes) {
        // Vulkan's SDK for Windows capitalises the folder.
        for (const char *folder : {"include", "Include"})
            if (QFileInfo::exists(prefix + '/' + folder + '/' + entry.header))
                return true;
    }
    // LLVM's headers may sit in a folder per version, so trust its CMake files.
    return packages.contains(entry.installed.name);
}

QString probeScript(const Dependency &d)
{
    const QString name = cmakeArg(d.name);
    QString find = "find_package(" + name + " REQUIRED";
    if (!d.components.isEmpty() && d.name != "LLVM") {
        QStringList parts;
        for (const QString &part : d.components)
            parts << cmakeArg(part);
        find += " COMPONENTS " + parts.join(' ');
    }
    find += ")\n";
    const QString lower = cmakeArg(d.name.toLower());
    return "cmake_minimum_required(VERSION 3.21)\n"
           "project(probe C CXX)\n"
           + find
           + "get_property(found DIRECTORY PROPERTY IMPORTED_TARGETS)\n"
             // Aliases are not in that list, so ask for the usual names.
             "foreach(candidate " + name + "::" + name + " " + name + "::" + lower + " " + lower
           + "::" + lower + " " + name + " ${" + d.name + "_LIBRARIES})\n"
             "    if(TARGET \"${candidate}\")\n"
             "        message(\"CMB_USUAL=${candidate}\")\n"
             "    endif()\n"
             "endforeach()\n"
             "foreach(target IN LISTS found)\n"
             "    message(\"CMB_TARGET=${target}\")\n"
             "endforeach()\n"
             "if(DEFINED " + d.name + "_LIBRARIES)\n    message(\"CMB_HAS=libraries\")\nendif()\n"
             "if(DEFINED " + d.name + "_INCLUDE_DIRS)\n    message(\"CMB_HAS=includes\")\nendif()\n"
             "message(\"CMB_FOUND\")\n";
}

PackageInfo parseProbe(const QString &output, const QString &name)
{
    PackageInfo info;
    QStringList usual;
    const QStringList lines = output.split('\n');
    for (const QString &raw : lines) {
        const QString line = raw.trimmed();
        const QString value = line.section('=', 1);
        if (line == "CMB_FOUND")
            info.found = true;
        else if (line.startsWith("CMB_USUAL="))
            usual << value;
        else if (line.startsWith("CMB_TARGET=") && !value.startsWith("PkgConfig::"))
            info.targets << value;
        else if (line == "CMB_HAS=libraries")
            info.hasLibraries = true;
        else if (line == "CMB_HAS=includes")
            info.hasIncludeDirs = true;
    }
    usual.removeDuplicates();
    for (const QString &target : std::as_const(usual))
        if (!info.targets.contains(target))
            info.targets << target;
    info.targets.sort(Qt::CaseInsensitive);

    // The first usual name, else the only target there is.
    if (!usual.isEmpty())
        info.suggested = QStringList{usual.first()};
    else if (info.targets.size() == 1)
        info.suggested = info.targets;
    else
        for (const QString &target : std::as_const(info.targets))
            if (target.section("::", -1).compare(name, Qt::CaseInsensitive) == 0) {
                info.suggested = QStringList{target};
                break;
            }
    return info;
}

void applyInfo(const PackageInfo &info, Dependency *d)
{
    if (!info.found || !d->targets.isEmpty() || !d->libraries.isEmpty())
        return;
    d->targets = info.suggested;
    // Older packages only set variables.
    if (info.targets.isEmpty() && info.hasLibraries) {
        d->libraries = QStringList{"${" + d->name + "_LIBRARIES}"};
        if (info.hasIncludeDirs)
            d->includeDirs = QStringList{"${" + d->name + "_INCLUDE_DIRS}"};
    }
}

} // namespace cmb
