#include "core/Build.h"
#include "core/Presets.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QThread>

namespace cmb {
namespace {

// CMake remembers a switch's first value, so the chosen ones are given every time.
QStringList switchArguments(const Project &p)
{
    QStringList args;
    for (const Option &option : p.options)
        args << "-D" + option.name + (option.on ? "=ON" : "=OFF");
    return args;
}

QString buildDir(const QString &root, const QString &folder) { return QDir(root).filePath(folder); }
QString stampPath(const QString &root, const QString &folder)
{
    return buildDir(root, folder) + "/cmakebuilder-configured.json";
}

QByteArray readAll(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

QJsonObject readJson(const QString &path)
{
    return QJsonDocument::fromJson(readAll(path)).object();
}

QString commandOutput(const QString &program, const QStringList &args)
{
    QProcess process;
    process.start(program, args);
    if (!process.waitForFinished(5000)) {
        process.kill();
        process.waitForFinished(1000);
        return {};
    }
    return QString::fromLocal8Bit(process.readAllStandardOutput());
}

bool has(const char *program) { return !QStandardPaths::findExecutable(program).isEmpty(); }

// The parts of the settings that decide what CMake writes into its cache.
QJsonObject stampFor(const Project &p, const BuildSettings &s)
{
    QJsonObject stamp{
        {"generator", effectiveGenerator(s)},
        // A cross-build takes its compilers from the toolchain file.
        {"cxx", s.forWindows() ? QString() : s.cxxCompiler},
        {"c", s.forWindows() ? QString() : s.cCompiler},
        {"languages", QString(p.useC ? "C " : "") + (p.useCxx ? "CXX" : "")},
        {"buildType", isMultiConfig(effectiveGenerator(s)) ? QString() : s.buildType},
        {"extraArgs", s.extraArgs},
    };
    const QStringList switches = switchArguments(p);
    if (!switches.isEmpty())
        stamp.insert("switches", switches.join(' '));
    return stamp;
}

QString cacheValue(const QString &cache, const QString &name)
{
    const QRegularExpression re("^" + name + ":[A-Z]+=(.*?)\\r?$",
                                QRegularExpression::MultilineOption);
    return re.match(cache).captured(1);
}

bool samePath(const QString &a, const QString &b)
{
    return QFileInfo(a).canonicalFilePath() == QFileInfo(b).canonicalFilePath();
}

} // namespace

QJsonObject BuildSettings::toJson() const
{
    return QJsonObject{{"generator", generator},     {"cxxCompiler", cxxCompiler},
                       {"cCompiler", cCompiler},     {"buildType", buildType},
                       {"jobs", jobs},               {"extraArgs", extraArgs},
                       {"runArguments", runArguments},
                       {"runTarget", runTarget},
                       {"buildFor", buildFor}};
}

BuildSettings BuildSettings::fromJson(const QJsonObject &j)
{
    BuildSettings s;
    s.generator = j.value("generator").toString();
    s.cxxCompiler = j.value("cxxCompiler").toString();
    s.cCompiler = j.value("cCompiler").toString();
    s.buildType = j.value("buildType").toString(s.buildType);
    s.jobs = j.value("jobs").toInt();
    s.extraArgs = j.value("extraArgs").toString();
    s.runArguments = j.value("runArguments").toString();
    s.runTarget = j.value("runTarget").toInt();
    s.buildFor = j.value("buildFor").toString();
    return s;
}

bool BuildSettings::forWindows() const
{
#ifdef Q_OS_WIN
    return false;
#else
    return buildFor == "windows";
#endif
}

QString BuildSettings::folder() const
{
    return forWindows() ? kWindowsBuildFolder : kBuildFolder;
}

bool canCrossBuildWindows()
{
#ifdef Q_OS_WIN
    return false;
#else
    return has("x86_64-w64-mingw32-g++") && has("x86_64-w64-mingw32-gcc");
#endif
}

QList<Compiler> findCompilers()
{
    struct Family {
        const char *name, *cxx, *c;
    };
    static const Family families[] = {
        {"GCC", "g++", "gcc"},
        {"Clang", "clang++", "clang"},
#ifdef Q_OS_WIN
        {"Microsoft C++", "cl", "cl"},
        {"Clang (MSVC style)", "clang-cl", "clang-cl"},
#endif
    };
    QList<Compiler> found;
    for (const Family &family : families) {
        const QString cxx = QStandardPaths::findExecutable(family.cxx);
        if (cxx.isEmpty())
            continue;
        QString c = QStandardPaths::findExecutable(family.c, {QFileInfo(cxx).path()});
        if (c.isEmpty())
            c = QStandardPaths::findExecutable(family.c);
        static const QRegularExpression number(QStringLiteral("\\b(\\d+\\.\\d+(\\.\\d+)?)\\b"));
        const QString version
            = number.match(commandOutput(cxx, {"--version"}).section('\n', 0, 0)).captured(1);
        QString label = family.name;
        if (!version.isEmpty())
            label += ' ' + version;
        found.append({label + " (" + QDir::toNativeSeparators(cxx) + ')', cxx, c});
    }
    return found;
}

QStringList findGenerators()
{
    const QJsonArray all = QJsonDocument::fromJson(
                               commandOutput("cmake", {"-E", "capabilities"}).toUtf8())
                               .object()
                               .value("generators")
                               .toArray();
    QStringList usable;
    for (const QJsonValue &value : all) {
        const QString name = value.toObject().value("name").toString();
        const bool ok = (name.startsWith("Ninja") && has("ninja"))
                        || (name == "Unix Makefiles" && has("make"))
                        || (name == "MinGW Makefiles" && has("mingw32-make"))
                        || (name == "NMake Makefiles" && has("nmake"))
                        || (name == "Xcode" && has("xcodebuild")) || isVisualStudio(name);
        if (ok)
            usable << name;
    }
    return usable;
}

bool isVisualStudio(const QString &generator) { return generator.startsWith("Visual Studio"); }

bool isMultiConfig(const QString &generator)
{
    if (generator.isEmpty()) {
#ifdef Q_OS_WIN
        return true; // the default there is Visual Studio
#else
        return false;
#endif
    }
    return isVisualStudio(generator) || generator == "Xcode" || generator.endsWith("Multi-Config");
}

QString effectiveGenerator(const BuildSettings &s)
{
    if (!s.generator.isEmpty())
        return s.generator;
    const QString fromEnvironment = qEnvironmentVariable("CMAKE_GENERATOR");
    if (!fromEnvironment.isEmpty())
        return fromEnvironment;
#ifdef Q_OS_WIN
    // Visual Studio, the default, ignores a chosen compiler, so switch to one that obeys.
    if (!s.cxxCompiler.isEmpty()) {
        if (has("ninja"))
            return QStringLiteral("Ninja");
        if (has("mingw32-make"))
            return QStringLiteral("MinGW Makefiles");
    }
#endif
    return QString();
}

QStringList configureArguments(const Project &p, const BuildSettings &s, const QString &root)
{
    const QString generator = effectiveGenerator(s);
    QStringList args{"-S", root, "-B", buildDir(root, s.folder())};
    if (!generator.isEmpty())
        args << "-G" << generator;
    if (s.forWindows()) {
        args << "-DCMAKE_TOOLCHAIN_FILE=" + QDir(root).filePath(kToolchainPath);
    } else if (!isVisualStudio(generator)) {
        // Only for languages in use, otherwise CMake warns about an unused variable.
        if (p.useCxx && !s.cxxCompiler.isEmpty())
            args << "-DCMAKE_CXX_COMPILER=" + s.cxxCompiler;
        if (p.useC && !s.cCompiler.isEmpty())
            args << "-DCMAKE_C_COMPILER=" + s.cCompiler;
    }
    if (!isMultiConfig(generator))
        args << "-DCMAKE_BUILD_TYPE=" + s.buildType;
    args << switchArguments(p);
    args << QProcess::splitCommand(s.extraArgs); // last, so it has the final say
    return args;
}

QStringList buildArguments(const BuildSettings &s, const QString &root)
{
    const int jobs = s.jobs > 0 ? s.jobs : qMax(1, QThread::idealThreadCount());
    return {"--build", buildDir(root, s.folder()), "--config", s.buildType, "--parallel",
            QString::number(jobs)};
}

QString packageFolder(const BuildSettings &s, const QString &root)
{
    return buildDir(root, s.folder()) + "/packages";
}

QStringList packageArguments(const BuildSettings &s, const QString &root)
{
    return {"--config", buildDir(root, s.folder()) + "/CPackConfig.cmake", "-C", s.buildType,
            "-B", packageFolder(s, root)};
}

QStringList cleanArguments(const BuildSettings &s, const QString &root)
{
    return {"--build", buildDir(root, s.folder()), "--config", s.buildType, "--target", "clean"};
}

CacheState cacheState(const Project &p, const BuildSettings &s, const QString &root)
{
    const QString cachePath = buildDir(root, s.folder()) + "/CMakeCache.txt";
    if (!QFileInfo::exists(cachePath))
        return CacheState::Missing;
    const QString cache = QString::fromUtf8(readAll(cachePath));
    const QString home = cacheValue(cache, "CMAKE_HOME_DIRECTORY");
    if (!home.isEmpty() && !samePath(home, root))
        return CacheState::Conflict; // the project folder was moved or copied

    const QString generator = effectiveGenerator(s);
    if (!generator.isEmpty() && generator != cacheValue(cache, "CMAKE_GENERATOR"))
        return CacheState::Conflict;
    const auto differs = [&](bool used, const QString &wanted, const QString &variable) {
        const QString cached = cacheValue(cache, variable);
        return used && !wanted.isEmpty() && !cached.isEmpty() && !samePath(wanted, cached);
    };
    if (!s.forWindows() && !isVisualStudio(generator)
        && (differs(p.useCxx, s.cxxCompiler, "CMAKE_CXX_COMPILER")
            || differs(p.useC, s.cCompiler, "CMAKE_C_COMPILER")))
        return CacheState::Conflict;

    const QJsonObject stamp = readJson(stampPath(root, s.folder()));
    if (stamp.isEmpty())
        return CacheState::Outdated;
    const QJsonObject now = stampFor(p, s);
    // CMake cannot switch these in place, and going back to "default" would silently
    // keep the old choice.
    for (const char *key : {"generator", "cxx", "c"})
        if (!stamp.value(key).toString().isEmpty() && stamp.value(key) != now.value(key))
            return CacheState::Conflict;
    QJsonObject expected = now;
    expected.insert("succeeded", true);
    return stamp == expected ? CacheState::Current : CacheState::Outdated;
}

bool writeStamp(const Project &p, const BuildSettings &s, const QString &root, bool succeeded)
{
    QJsonObject stamp = stampFor(p, s);
    stamp.insert("succeeded", succeeded);
    QFile file(stampPath(root, s.folder()));
    return QDir().mkpath(buildDir(root, s.folder())) && file.open(QIODevice::WriteOnly)
           && file.write(QJsonDocument(stamp).toJson()) > 0;
}

bool clearCache(const QString &root, QString *error, const QString &folder)
{
    const QString dir = buildDir(root, folder);
    const QString cache = dir + "/CMakeCache.txt";
    const QFileInfo files(dir + "/CMakeFiles");
    bool ok = !QFileInfo::exists(cache) || QFile::remove(cache);
    if (ok && files.isDir() && !files.isSymLink())
        ok = QDir(files.filePath()).removeRecursively();
    QFile::remove(stampPath(root, folder));
    if (!ok && error)
        *error = QStringLiteral("Some files in the build folder could not be deleted. Close "
                                "programs using it and try again.");
    return ok;
}

bool requestTargetInfo(const QString &root, const QString &folder)
{
    const QString queries = buildDir(root, folder) + "/.cmake/api/v1/query";
    QFile query(queries + "/codemodel-v2");
    return QDir().mkpath(queries) && query.open(QIODevice::WriteOnly);
}

QString findProgram(const QString &root, const QString &targetName, const QString &buildType,
                    const QString &folder)
{
    const QDir reply(buildDir(root, folder) + "/.cmake/api/v1/reply");
    const QStringList indexes = reply.entryList({"index-*.json"}, QDir::Files, QDir::Name);
    if (indexes.isEmpty())
        return {};
    const QString model = readJson(reply.filePath(indexes.last()))
                              .value("reply").toObject()
                              .value("codemodel-v2").toObject()
                              .value("jsonFile").toString();
    const QJsonArray configurations
        = readJson(reply.filePath(model)).value("configurations").toArray();
    QJsonArray targets = configurations.at(0).toObject().value("targets").toArray();
    for (const QJsonValue &c : configurations)
        if (c.toObject().value("name").toString() == buildType)
            targets = c.toObject().value("targets").toArray();

    // Prefer the target with our name; a hand-written file may call it something else.
    QString fallback;
    int programs = 0;
    for (const QJsonValue &value : std::as_const(targets)) {
        const QJsonObject target
            = readJson(reply.filePath(value.toObject().value("jsonFile").toString()));
        if (target.value("type").toString() != "EXECUTABLE")
            continue;
        const QString artifact
            = target.value("artifacts").toArray().at(0).toObject().value("path").toString();
        if (artifact.isEmpty())
            continue;
        const QString path = QDir::cleanPath(QDir(buildDir(root, folder)).absoluteFilePath(artifact));
        if (target.value("name").toString() == targetName)
            return path;
        ++programs;
        fallback = path;
    }
    // Guessing between several programs would start the wrong one.
    return programs == 1 ? fallback : QString();
}

QStringList explainErrors(const QString &output)
{
    struct Rule {
        const char *pattern;
        const char *advice;
    };
    static const Rule rules[] = {
        {"undefined reference to [`']main'|LNK1561",
         "There is no main() function. A program needs exactly one."},
        {"multiple definition of [`']main'",
         "Two files both define main(). Untick one on the Files page."},
        {"undefined reference to|unresolved external symbol",
         "A function is declared but its code was not found. Check that the file containing "
         "it is ticked on the Files page. If it is in one of your libraries, tick that library "
         "under \"Uses these libraries\" on the Targets page. If it is in an outside library, "
         "add that on the Libraries page."},
        {"fatal error: .*No such file or directory|C1083",
         "An #include could not be found. Add the folder holding that header under "
         "\"Include folders\" on the Files page. If it belongs to one of your libraries, link "
         "that library on the Targets page. For an outside library, add it on the Libraries "
         "page."},
        {"Could NOT find|Could not find a package configuration file|not found in the pkg-config|"
         "Package .* not found|were not found:",
         "A library was not found. Install it (with its development files), or on the Libraries "
         "page choose to download it instead. If it is installed somewhere unusual, add "
         "-DCMAKE_PREFIX_PATH=<folder> under extra CMake options on the Build page."},
        {"Failed to clone repository|Failed to checkout|[Cc]ould not resolve host|error: downloading|"
         "status_code: [1-9]",
         "A download failed. Check the internet connection, and the address and version on the "
         "Libraries page."},
        {"works only for enabled languages",
         "A library needs the C language too. Tick C on the Project page."},
        {"target .* was not found|links to target .* but the target was not found",
         "A name under \"Link these\" is wrong. Press \"Look up\" on the Libraries page."},
        {"No CMAKE_C(XX)?_COMPILER could be found|compiler .* is not able to compile",
         "CMake found no working compiler. Install one, or pick another on the Build page."},
        {"was not declared in this scope|use of undeclared identifier|C2065",
         "A name is used before the compiler knows it. You may be missing an #include, or "
         "need a newer C++ standard on the Project page."},
    };
    QStringList advice;
    bool mainExplained = false;
    for (const Rule &rule : rules) {
        const QRegularExpression re(QString::fromLatin1(rule.pattern));
        if (!re.match(output).hasMatch())
            continue;
        const bool undefined = QString(rule.pattern).startsWith("undefined reference to|");
        if (undefined && mainExplained)
            continue;
        mainExplained |= QString(rule.pattern).contains("main");
        advice << QString::fromLatin1(rule.advice);
    }
    return advice;
}

} // namespace cmb
