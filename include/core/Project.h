#pragma once

#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>

namespace cmb {

enum class TargetType { Executable, StaticLibrary, SharedLibrary, HeaderOnly };

// How the list of source files is decided.
enum class SourceMode {
    ScanList, // the app searches the folders and writes every file into CMakeLists.txt
    Glob,     // CMake searches the folders itself with file(GLOB_RECURSE)
    Manual    // only the files the user picked
};

// Which warnings the compiler shows for one target.
enum class Warnings { Default, More, Strict }; // Strict: warnings stop the build

// Which operating system something is for.
enum class System { Any, Windows, Linux };

// Extra settings of a target that apply on one system only.
struct SystemSettings {
    QStringList libraries; // system library names such as ws2_32, or library files
    QStringList definitions;
    QString compileFlags;

    bool isEmpty() const
    {
        return libraries.isEmpty() && definitions.isEmpty() && compileFlags.isEmpty();
    }
};

// "This target uses that library."
struct Link {
    int target = 0;      // Target::id of the library
    bool passOn = false; // PUBLIC: whoever uses this target gets the library too
};

// How an outside library (one that is not part of this project) is found.
enum class DependencyKind {
    Package,   // find_package: installed on the computer, described for CMake
    PkgConfig, // installed, described for pkg-config
    Fetch,     // FetchContent: downloaded while configuring
    Manual     // a header folder and library files picked by hand
};

struct Dependency {
    int id = 1;
    DependencyKind kind = DependencyKind::Package;
    QString name;           // package, pkg-config module, download or plain label
    QString version;        // oldest acceptable version (Package, PkgConfig)
    QStringList components; // parts of a package (Package)
    QStringList targets;    // CMake target names to link (Package, Fetch)
    QString url;            // git repository or source archive (Fetch)
    QString tag;            // git tag, branch or commit (Fetch)
    QStringList includeDirs; // folders, or ${VARIABLE} set by the package
    QStringList libraries;   // files, system library names, or ${VARIABLE}
    System system = System::Any; // only searched for and linked on this system
};

struct Target {
    int id = 1; // stays the same when the target is renamed
    QString name;
    TargetType type = TargetType::Executable;
    SourceMode sourceMode = SourceMode::ScanList;
    QStringList sourceFolders{QStringLiteral(".")}; // relative to the project folder
    QStringList manualFiles;
    QStringList excludedFiles;
    QStringList includeDirs;
    QList<Link> links;
    QList<Link> uses; // outside libraries: Link::target is a Dependency::id
    QStringList definitions; // NAME or NAME=value
    Warnings warnings = Warnings::Default;
    QString compileFlags; // as typed, split like a command line

    SystemSettings onWindows;
    SystemSettings onLinux;
    // Files and search folders that are built on one system only.
    QMap<QString, System> onlyOn;

    bool inPackage = true;   // copied by "install" and put into packages
    QStringList beforeBuild; // command lines run before this target is built
    QStringList afterBuild;  // command lines run after it has been built

    // For a file: its own entry, else that of the closest search folder around it.
    System systemOf(const QString &path) const;

    int linkIndex(int targetId) const; // position in links, or -1
    int useIndex(int dependencyId) const; // position in uses, or -1
};

// An on/off switch: option() in CMake. Whoever builds can change it with -DNAME=ON.
struct Option {
    QString name;
    QString description;
    bool on = false;    // the value unless someone chooses otherwise
    bool define = true; // while on, the code can test it with #ifdef NAME
};

struct Project {
    QString name = QStringLiteral("MyProject");
    QString version = QStringLiteral("1.0.0");
    QString description;
    bool useC = false;
    bool useCxx = true;
    int cStandard = 17;
    int cxxStandard = 17;
    bool requireStandard = true;
    bool compilerExtensions = false;
    bool exportCompileCommands = true;
    bool addComments = true;
    bool writePresets = false; // also write CMakePresets.json
    QString minimumCMake = QStringLiteral("3.16");
    QList<Target> targets{Target()}; // never empty

    QList<Dependency> dependencies;

    QList<Option> options;

    bool package = false;       // write install rules and set up CPack
    QStringList packageFolders; // extra folders shipped next to the program
    QStringList packageFiles;   // extra files shipped next to the program

    // CMake code from an imported file that no setting stands for; written back as it is.
    QString keptBefore; // before the outside libraries are looked for
    QString keptSetup;  // after that, and before the targets
    QString keptAfter;  // after the targets

    int indexOfTarget(int id) const; // -1 when there is no such target
    int indexOfDependency(int id) const;
    // Gives it a free id and returns its position.
    int addDependency(Dependency dependency);
    void removeDependency(int index); // also from every target that uses it
    bool isUsed(int dependencyId) const;
    // Adds a program or library with its own folder and returns its position.
    int addTarget(TargetType type);
    // Also removes every link to it. The last target cannot be removed.
    bool removeTarget(int index);

    QJsonObject toJson() const;
    static Project fromJson(const QJsonObject &json);

    bool save(const QString &filePath, QString *error = nullptr) const;
    static bool load(const QString &filePath, Project *out, QString *error = nullptr);

    // Sensible starting settings for a folder that has no project file yet.
    static Project defaultsForFolder(const QString &folder);
};

constexpr const char *kProjectFileName = "cmakebuilder.json";

// Names CMake gives a meaning of its own, which a switch must not take.
bool isReservedOption(const QString &name);

// Turns any text into something CMake accepts as a target or project name.
QString sanitizeName(const QString &raw);

} // namespace cmb
