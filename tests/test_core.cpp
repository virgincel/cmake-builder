#include "core/Build.h"
#include "core/CMakeFileWriter.h"
#include "core/Generator.h"
#include "core/Guide.h"
#include "core/Importer.h"
#include "core/Packages.h"
#include "core/Presets.h"
#include "core/ProcessRunner.h"
#include "core/Project.h"
#include "core/Validator.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonDocument>
#include <QProcess>
#include <QSet>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

using namespace cmb;

namespace {

void write(const QString &path, const QString &text = QString())
{
    QDir().mkpath(QFileInfo(path).path());
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(text.toUtf8());
}

bool run(const QString &program, const QStringList &args, QString *output)
{
    QProcess process;
    process.setProcessChannelMode(QProcess::MergedChannels);
    process.start(program, args);
    if (!process.waitForFinished(180000))
        return false;
    *output = QString::fromLocal8Bit(process.readAll());
    return process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0;
}

// Generates CMakeLists.txt and then configures and builds it with the real CMake.
void buildWithCMake(const Project &project, const QString &root)
{
    const QList<FileSet> files = resolveAll(project, root);
    const QString text = generateCMakeLists(project, files);
    write(root + "/CMakeLists.txt", text);
    QString out;
    QVERIFY2(run("cmake", {"-S", root, "-B", root + "/build"}, &out),
             qPrintable(out + "\n----\n" + text));
    QVERIFY2(!out.contains("CMake Warning"), qPrintable(out));
    QVERIFY2(run("cmake", {"--build", root + "/build", "--config", "Debug"}, &out),
             qPrintable(out + "\n----\n" + text));
}

const char *kMain = "int main() { return 0; }\n";

const CatalogEntry *catalogEntry(const QString &title)
{
    for (const CatalogEntry &entry : libraryCatalog())
        if (entry.title == title)
            return &entry;
    return nullptr;
}

// Adds a library and lets the first target use it.
void use(Project &p, const Dependency &d)
{
    p.targets[0].uses.append({p.dependencies[p.addDependency(d)].id, false});
}

// Runs the steps and returns everything they printed.
bool runSteps(const QList<Step> &steps, QString *output)
{
    ProcessRunner runner;
    bool success = false, done = false;
    QObject::connect(&runner, &ProcessRunner::output, [&](const QString &t) { *output += t; });
    QObject::connect(&runner, &ProcessRunner::finished, [&](bool ok) {
        success = ok;
        done = true;
    });
    runner.start(steps);
    if (!QTest::qWaitFor([&] { return done; }, 120000))
        return false;
    return success;
}

} // namespace

class CoreTest : public QObject {
    Q_OBJECT
private slots:
    void escaping()
    {
        QCOMPARE(cmakeArg("src/main.cpp"), "src/main.cpp");
        QCOMPARE(cmakeArg("my file.cpp"), "\"my file.cpp\"");
        QCOMPARE(cmakeArg("a \"b\" $c \\"), "\"a \\\"b\\\" \\$c \\\\\"");
        QCOMPARE(cmakeArg(""), "\"\"");
        QCOMPARE(sanitizeName(" My Cool Game! "), "My_Cool_Game_");
    }

    void scannerSkipsBuildFolders()
    {
        QTemporaryDir dir;
        write(dir.filePath("src/a.cpp"));
        write(dir.filePath("src/a.h"));
        write(dir.filePath("builder/b.cpp"));
        write(dir.filePath("build/x.cpp"));
        write(dir.filePath("cmake-build-debug/x.cpp"));
        write(dir.filePath(".git/x.cpp"));
        write(dir.filePath("odd-output/CMakeCache.txt"));
        write(dir.filePath("odd-output/x.cpp"));
        write(dir.filePath("notes.txt"));
        QCOMPARE(scanFolders(dir.path(), {"."}).files,
                 (QStringList{"builder/b.cpp", "src/a.cpp", "src/a.h"}));
        QCOMPARE(scanFolders(dir.path(), {"src", "."}).files.size(), 3); // no duplicates
    }

    void mainDetectionIgnoresComments()
    {
        QTemporaryDir dir;
        write(dir.filePath("a.cpp"), "// int main()\n/*\nint main() {}\n*/\nvoid f() {}\n");
        write(dir.filePath("b.cpp"), "const char *s = \"src/*\";\n"
                                     "int main(int argc, char **argv) { return 0; }\n/* end */\n");
        Target target;
        QCOMPARE(resolveFiles(target, dir.path()).mainFiles, QStringList{"b.cpp"});
    }

    void projectFileRoundTrip()
    {
        QTemporaryDir dir;
        Project p;
        p.name = "Game";
        p.useC = true;
        p.cxxStandard = 20;
        p.targets[0].name = "game";
        p.targets[0].type = TargetType::SharedLibrary;
        p.targets[0].sourceMode = SourceMode::Glob;
        p.targets[0].sourceFolders = {"src"};
        p.targets[0].excludedFiles = {"src/old.cpp"};
        p.targets[0].includeDirs = {"include"};
        QVERIFY(p.save(dir.filePath("p.json")));
        Project loaded;
        QVERIFY(Project::load(dir.filePath("p.json"), &loaded));
        QCOMPARE(loaded.toJson(), p.toJson());

        write(dir.filePath("bad.json"), "{ nope");
        QString error;
        QVERIFY(!Project::load(dir.filePath("bad.json"), &loaded, &error));
        QVERIFY(!error.isEmpty());
    }

    void existingFileStates()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath("CMakeLists.txt");
        const QString first = withHeader("project(a)\n");
        const QString second = withHeader("project(b)\n");
        QCOMPARE(inspectExisting(path, first), ExistingFile::None);
        write(path, first);
        QCOMPARE(inspectExisting(path, first), ExistingFile::Identical);
        QCOMPARE(inspectExisting(path, second), ExistingFile::OursUnmodified);
        write(path, QString(first).replace("\n", "\r\n"));
        QCOMPARE(inspectExisting(path, second), ExistingFile::OursUnmodified);
        write(path, first + "# my edit\n");
        QCOMPARE(inspectExisting(path, second), ExistingFile::Foreign);
        write(path, "project(handwritten)\n");
        QCOMPARE(inspectExisting(path, second), ExistingFile::Foreign);
    }

    void backupsAreNeverOverwritten()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath("CMakeLists.txt");
        QString backup, error;
        write(path, "one");
        QVERIFY(backupFile(path, &backup, &error));
        QCOMPARE(backup, path + ".bak");
        write(path, "two");
        QVERIFY(backupFile(path, &backup, &error));
        QCOMPARE(backup, path + ".bak1");
        QFile first(path + ".bak");
        QVERIFY(first.open(QIODevice::ReadOnly));
        QCOMPARE(first.readAll(), QByteArray("one"));
    }

    void minimumVersionIsRaised()
    {
        Project p;
        QCOMPARE(requiredCMakeVersion(p), "3.16");
        p.cxxStandard = 23;
        QCOMPARE(requiredCMakeVersion(p), "3.20");
        p.minimumCMake = "3.28";
        QCOMPARE(requiredCMakeVersion(p), "3.28");
    }

    // What the app writes must read back into settings that write the same thing again.
    void importsOwnOutput_data()
    {
        QTest::addColumn<bool>("glob");
        QTest::addColumn<bool>("comments");
        QTest::newRow("search") << true << true;
        QTest::newRow("listed") << false << false;
    }

    void importsOwnOutput()
    {
        QFETCH(bool, glob);
        QFETCH(bool, comments);
        QTemporaryDir dir;
        write(dir.filePath("app/main.cpp"), kMain);
        write(dir.filePath("app/win.cpp"), "void w() {}\n");
        write(dir.filePath("core/core.cpp"), "int core() { return 1; }\n");
        write(dir.filePath("core/core.h"));
        write(dir.filePath("util/util.cpp"), "int util() { return 1; }\n");
        write(dir.filePath("head/head.h"));
        write(dir.filePath("libs/libx.a"));

        Project p;
        p.name = "Game";
        p.description = "A \"quoted\" game";
        p.addComments = comments;
        p.cxxStandard = 20;
        Target &app = p.targets[0];
        app.name = "game";
        app.sourceFolders = {"app"};
        app.onlyOn.insert("app/win.cpp", System::Windows);
        app.definitions = {"LEVEL=2"};
        app.warnings = Warnings::Strict;
        app.compileFlags = "-funroll-loops";
        app.onWindows.libraries = {"ws2_32"};
        app.onLinux.definitions = {"ON_LINUX"};
        const int core = p.addTarget(TargetType::SharedLibrary);
        p.targets[core].name = "core";
        p.targets[core].sourceFolders = {"core"};
        p.targets[core].includeDirs = {"core"};
        const int util = p.addTarget(TargetType::StaticLibrary);
        p.targets[util].name = "util";
        p.targets[util].sourceFolders = {"util"};
        p.targets[util].includeDirs = {"util"};
        const int head = p.addTarget(TargetType::HeaderOnly);
        p.targets[head].name = "head";
        p.targets[head].sourceMode = SourceMode::Manual;
        p.targets[head].includeDirs = {"head"};
        p.targets[core].links = {{p.targets[util].id, false}};
        p.targets[0].links = {{p.targets[core].id, false}, {p.targets[head].id, false}};
        if (!glob)
            for (Target &t : p.targets)
                if (t.type != TargetType::HeaderOnly)
                    t.sourceMode = SourceMode::ScanList;
        use(p, catalogEntry("zlib")->installed);
        use(p, catalogEntry("fmt")->download);
        use(p, catalogEntry("SQLite")->installed);
        use(p, catalogEntry("LLVM")->installed);
        Dependency manual;
        manual.kind = DependencyKind::Manual;
        manual.name = "libx";
        manual.libraries = {"libs/libx.a"};
        use(p, manual);
        p.keptBefore = "option(EXTRA \"More\" OFF)";
        p.keptSetup = "message(STATUS \"found\")";
        p.keptAfter = "# mine\nif(EXTRA)\n  message(STATUS \"extra\")\nendif()";

        const QString first = generateCMakeLists(p, resolveAll(p, dir.path()));
        write(dir.filePath("CMakeLists.txt"), first);
        const ImportResult result = importCMakeLists(dir.path());
        QVERIFY2(result.ok, qPrintable(result.error));
        const QString second = generateCMakeLists(result.project,
                                                  resolveAll(result.project, dir.path()));
        // Listed files come back as hand-picked ones, which are written the same way.
        QCOMPARE(second, first);
    }

    void importsHandWrittenProject()
    {
        QTemporaryDir dir;
        write(dir.filePath("src/main.cpp"),
              "#include \"maths.h\"\n#include <cstdio>\n"
              "int main() { std::printf(\"%d %s\", add(1, 2), GREETING); return 0; }\n");
        write(dir.filePath("maths/maths.h"), "int add(int, int);\n");
        write(dir.filePath("maths/maths.cpp"), "int add(int a, int b) { return a + b; }\n");
        write(dir.filePath("maths/CMakeLists.txt"),
              "add_library(maths maths.cpp)\n"
              "target_include_directories(maths PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})\n");
        write(dir.filePath("CMakeLists.txt"), R"(# A small game
cmake_minimum_required(VERSION 3.16...3.30)
project(Demo VERSION 2.1 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
option(LOUD "Shout" OFF)
add_compile_definitions(GREETING="hello")
add_subdirectory(maths)
set(APP_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/src/main.cpp)
add_executable(${PROJECT_NAME} ${APP_SOURCES})
target_link_libraries(${PROJECT_NAME} maths m)
find_package(Threads REQUIRED)
if(UNIX AND NOT APPLE)
  target_link_libraries(${PROJECT_NAME} dl) # for plugins
else()
  message(STATUS "other")
endif()
if(LOUD)
  target_compile_definitions(Demo PRIVATE LOUD)
endif()
# Copy it somewhere
install(TARGETS ${PROJECT_NAME} DESTINATION bin)
message(STATUS "${APP_SOURCES}")
)");
        const ImportResult result = importCMakeLists(dir.path());
        QVERIFY2(result.ok, qPrintable(result.error));
        const Project &p = result.project;
        QCOMPARE(p.name, "Demo");
        QCOMPARE(p.version, "2.1");
        QCOMPARE(p.targets.size(), 2);
        QCOMPARE(p.targets.at(0).name, "maths");
        QCOMPARE(p.targets.at(0).type, TargetType::StaticLibrary);
        QCOMPARE(p.targets.at(0).manualFiles, QStringList{"maths/maths.cpp"});
        QCOMPARE(p.targets.at(0).includeDirs, QStringList{"maths"});
        const Target &demo = p.targets.at(1);
        QCOMPARE(demo.manualFiles, QStringList{"src/main.cpp"});
        QCOMPARE(demo.definitions, QStringList{"GREETING=\"hello\""});
        QCOMPARE(demo.links.size(), 1);
        QCOMPARE(demo.uses.size(), 1); // m
        // Unused library, unknown blocks and commands are all still there.
        QVERIFY(p.keptAfter.contains("find_package(Threads REQUIRED)")); // where it was
        QCOMPARE(p.options.size(), 1); // a setting now, which the kept if(LOUD) still reads
        QCOMPARE(p.options.first().name, "LOUD");
        QVERIFY(!p.options.first().define);
        QVERIFY(p.keptBefore.contains("set(APP_SOURCES")); // message() still reads it
        QVERIFY(p.keptSetup.isEmpty()); // the unused library stays where it was
        QVERIFY(p.keptAfter.contains("message(STATUS \"other\")"));
        QVERIFY(p.keptAfter.contains("if(LOUD)"));
        QVERIFY(p.keptAfter.contains("# Copy it somewhere\ninstall("));
        QVERIFY(demo.onLinux.libraries.isEmpty()); // that block was kept whole

        QString error;
        QVERIFY(p.save(dir.filePath("p.json"), &error));
        Project loaded;
        QVERIFY(Project::load(dir.filePath("p.json"), &loaded, &error));
        QCOMPARE(loaded.toJson(), p.toJson());
        buildWithCMake(p, dir.path());
    }

    void importKeepsOrderAroundLibraries()
    {
        QTemporaryDir dir;
        write(dir.filePath("a.cpp"), kMain);
        write(dir.filePath("CMakeLists.txt"),
              "cmake_minimum_required(VERSION 3.21)\nproject(Q LANGUAGES CXX)\n"
              "option(EARLY \"\" ON)\nfind_package(Qt6 REQUIRED COMPONENTS Core)\n"
              "qt_standard_project_setup()\nadd_executable(a a.cpp)\n"
              "target_link_libraries(a Qt6::Core)\n");
        const ImportResult result = importCMakeLists(dir.path());
        QVERIFY2(result.ok, qPrintable(result.error));
        QVERIFY(result.project.keptBefore.isEmpty());
        QCOMPARE(result.project.options.size(), 1); // switches are written first
        QCOMPARE(result.project.options.first().name, "EARLY");
        QCOMPARE(result.project.keptSetup, "qt_standard_project_setup()");
        buildWithCMake(result.project, dir.path());
    }

    void importKeepsTargetsApart()
    {
        QTemporaryDir dir;
        write(dir.filePath("a.cpp"), kMain);
        write(dir.filePath("b.cpp"), kMain);
        write(dir.filePath("CMakeLists.txt"),
              "cmake_minimum_required(VERSION 3.16)\nproject(Q VERSION 3 LANGUAGES CXX)\n"
              "find_package(Qt6 REQUIRED COMPONENTS Core Network)\n"
              "add_executable(a a.cpp)\ntarget_link_libraries(a PRIVATE Qt6::Core)\n"
              "add_executable(b b.cpp)\ntarget_link_libraries(b PRIVATE Qt6::Network)\n"
              "target_compile_definitions(b PRIVATE V=\"${PROJECT_VERSION}\")\n");
        const ImportResult result = importCMakeLists(dir.path());
        QVERIFY2(result.ok, qPrintable(result.error));
        const Project &p = result.project;
        QVERIFY(p.keptAfter.contains("V=\"${PROJECT_VERSION}\""));
        const QList<FileSet> files = resolveAll(p, dir.path());
        QVERIFY(!hasErrors(validate(p, files, dir.path())));
        const QString text = generateCMakeLists(p, files);
        QCOMPARE(text.count("find_package(Qt6"), 1);
        QCOMPARE(text.count("PRIVATE Qt6::Core"), 1);
        QCOMPARE(text.count("PRIVATE Qt6::Network"), 1);
    }

    void importLeavesUnreadFoldersAlone()
    {
        QTemporaryDir dir;
        write(dir.filePath("main.cpp"), "int f();\nint main() { return f(); }\n");
        write(dir.filePath("lib/f.cpp"), "int f() { return 0; }\n");
        write(dir.filePath("lib/CMakeLists.txt"),
              "add_library(f STATIC f.cpp)\ninstall(TARGETS f DESTINATION lib)\n");
        write(dir.filePath("CMakeLists.txt"),
              "cmake_minimum_required(VERSION 3.16)\nproject(Sub CXX)\n"
              "add_subdirectory(lib)\nadd_executable(app main.cpp)\n"
              "target_link_libraries(app PRIVATE f)\n");
        const ImportResult result = importCMakeLists(dir.path());
        QVERIFY2(result.ok, qPrintable(result.error));
        QCOMPARE(result.project.targets.size(), 1);
        QCOMPARE(result.project.keptBefore, "add_subdirectory(lib)");
        QCOMPARE(result.project.keptAfter, "target_link_libraries(app PRIVATE f)");
        QVERIFY(!result.notes.isEmpty());
        buildWithCMake(result.project, dir.path());
    }

    void importReadsFolderSearches()
    {
        QTemporaryDir dir;
        write(dir.filePath("src/main.cpp"), kMain);
        write(dir.filePath("src/old/unused.cpp"), "#error old\n");
        write(dir.filePath("CMakeLists.txt"),
              "cmake_minimum_required(VERSION 3.16)\nproject(G CXX)\n"
              "file(GLOB_RECURSE SRC CONFIGURE_DEPENDS src/*.cpp)\n"
              "list(FILTER SRC EXCLUDE REGEX \"/old/\")\n"
              "add_executable(g ${SRC})\n"
              "if(WIN32)\n  target_compile_definitions(g PRIVATE W)\n"
              "else()\n  target_compile_definitions(g PRIVATE L)\nendif()\n");
        const ImportResult result = importCMakeLists(dir.path());
        QVERIFY2(result.ok, qPrintable(result.error));
        const Target &t = result.project.targets.first();
        QCOMPARE(t.sourceMode, SourceMode::Glob);
        QCOMPARE(t.sourceFolders, QStringList{"src"});
        QCOMPARE(t.excludedFiles, QStringList{"src/old/unused.cpp"});
        QCOMPARE(t.onWindows.definitions, QStringList{"W"});
        QCOMPARE(t.onLinux.definitions, QStringList{"L"});
        QVERIFY(result.project.keptBefore.isEmpty() && result.project.keptAfter.isEmpty());
        buildWithCMake(result.project, dir.path());
    }

    void importKeepsQuotesInsideAnArgumentTogether()
    {
        QTemporaryDir dir;
        write(dir.filePath("main.cpp"), "#include <cstdio>\nint main() { std::puts(VER); }\n");
        write(dir.filePath("CMakeLists.txt"),
              "cmake_minimum_required(VERSION 3.16)\nproject(q CXX)\n"
              "add_executable(q main.cpp)\nadd_compile_definitions(VER=\"1 2\")\n");
        const ImportResult result = importCMakeLists(dir.path());
        QVERIFY2(result.ok, qPrintable(result.error));
        QCOMPARE(result.project.targets.first().definitions, QStringList{"VER=\"1 2\""});
        buildWithCMake(result.project, dir.path());
    }

    void importRefusesWhatItCannotRead()
    {
        QTemporaryDir dir;
        QVERIFY(!importCMakeLists(dir.path()).ok); // nothing there
        for (const char *text : {"project(A\n", "add_executable(a \"x.cpp)\n", "#[[ open\n",
                                 "project(A)\nmessage(hi)\n", "foreach(x a)\nadd_library(l)\n",
                                 "set(A x)\nset(A ${A} ${A})\nadd_subdirectory(.)\n"}) {
            write(dir.filePath("CMakeLists.txt"), text);
            const ImportResult result = importCMakeLists(dir.path());
            QVERIFY2(!result.ok, text);
            QVERIFY2(!result.error.isEmpty(), text);
        }
    }

    void validation()
    {
        QTemporaryDir dir;
        Project p;
        p.name = "bad name";
        p.version = "one";
        p.targets[0].name = "test";
        QVERIFY(hasErrors(validate(p, resolveAll(p, dir.path()), dir.path())));

        p = Project();
        p.targets[0].name = "app";
        write(dir.filePath("a.cpp"), kMain);
        QVERIFY(validate(p, resolveAll(p, dir.path()), dir.path()).isEmpty());
        write(dir.filePath("b.cpp"), kMain);
        const auto issues = validate(p, resolveAll(p, dir.path()), dir.path());
        QCOMPARE(issues.size(), 1);
        QCOMPARE(issues.first().severity, Severity::Warning);
    }

    void buildCommands()
    {
        Project p;
        BuildSettings s;
        s.generator = "Ninja";
        s.buildType = "Release";
        s.cxxCompiler = "/usr/bin/clang++";
        s.cCompiler = "/usr/bin/clang";
        s.extraArgs = "-DA=1 -DB=\"two words\"";
        const QStringList single = configureArguments(p, s, "/p");
        QVERIFY(single.contains("-DCMAKE_BUILD_TYPE=Release"));
        QVERIFY(single.contains("-DCMAKE_CXX_COMPILER=/usr/bin/clang++"));
        QVERIFY(!single.join(' ').contains("CMAKE_C_COMPILER")); // C is not used
        QVERIFY(single.contains("-DB=two words"));

        s.generator = "Ninja Multi-Config";
        QVERIFY(!configureArguments(p, s, "/p").join(' ').contains("BUILD_TYPE"));
        QVERIFY(buildArguments(s, "/p").contains("Release"));
        s.generator = "Visual Studio 17 2022";
        QVERIFY(!configureArguments(p, s, "/p").join(' ').contains("COMPILER"));

        QCOMPARE(BuildSettings::fromJson(s.toJson()).toJson(), s.toJson());
    }

    void errorHints()
    {
        QVERIFY(explainErrors("all good").isEmpty());
        const QStringList noMain = explainErrors("x.o: undefined reference to `main'");
        QCOMPARE(noMain.size(), 1);
        QVERIFY(noMain.first().contains("main()"));
        QVERIFY(explainErrors("a.cpp:1:10: fatal error: no.h: No such file or directory")
                    .first().contains("Include"));
    }

    void configuresBuildsAndRuns_data()
    {
        QTest::addColumn<QString>("generator");
        QTest::addColumn<QString>("compiler");
        const QStringList generators = findGenerators();
        QTest::newRow("default") << QString() << QString();
        for (const char *name : {"Ninja", "Ninja Multi-Config", "Unix Makefiles"})
            if (generators.contains(name))
                QTest::newRow(name) << QString(name) << QString();
        for (const Compiler &compiler : findCompilers())
            QTest::newRow(qPrintable(compiler.label)) << QString() << compiler.cxx;
    }

    void configuresBuildsAndRuns()
    {
        QFETCH(QString, generator);
        QFETCH(QString, compiler);
        QTemporaryDir dir(QDir::tempPath() + "/cmb run XXXXXX");
        const QString root = dir.path();
        write(root + "/main.cpp",
              "#include <cstdio>\nint main(int c, char **v) { std::printf(\"got %s\\n\", v[1]); }\n");
        Project p = Project::defaultsForFolder(root);
        p.name = p.targets[0].name = "app";
        write(root + "/CMakeLists.txt",
              generateCMakeLists(p, resolveAll(p, root)));
        BuildSettings s;
        s.generator = generator;
        s.cxxCompiler = compiler;

        QCOMPARE(cacheState(p, s, root), CacheState::Missing);
        QVERIFY(requestTargetInfo(root));
        QString out;
        QVERIFY2(runSteps({{"Configure", "cmake", configureArguments(p, s, root), root, {}, {}},
                           {"Build", "cmake", buildArguments(s, root), root, {}, {}}},
                          &out),
                 qPrintable(out));
        QVERIFY(writeStamp(p, s, root, true));
        QCOMPARE(cacheState(p, s, root), CacheState::Current);

        const QString program = findProgram(root, "app", s.buildType);
        QVERIFY2(QFileInfo(program).isExecutable(), qPrintable(program));
        out.clear();
        QVERIFY(runSteps({{"Run", program, {"hello world"}, root, {}, {}}}, &out));
        QVERIFY2(out.contains("got hello world"), qPrintable(out));
    }

    void changedSettingsAndCacheClearing()
    {
        QTemporaryDir dir;
        const QString root = dir.path();
        write(root + "/main.cpp", kMain);
        Project p = Project::defaultsForFolder(root);
        write(root + "/CMakeLists.txt",
              generateCMakeLists(p, resolveAll(p, root)));
        BuildSettings s;
        QString out;
        QVERIFY(runSteps({{"Configure", "cmake", configureArguments(p, s, root), root, {}, {}}},
                         &out));
        QCOMPARE(cacheState(p, s, root), CacheState::Outdated); // not configured by us
        QVERIFY(writeStamp(p, s, root, false));
        QCOMPARE(cacheState(p, s, root), CacheState::Outdated); // the last attempt failed
        QVERIFY(writeStamp(p, s, root, true));
        s.buildType = "Release";
        QCOMPARE(cacheState(p, s, root), CacheState::Outdated);
        s.generator = "Ninja Multi-Config";
        QCOMPARE(cacheState(p, s, root), CacheState::Conflict);

        write(root + "/build/keep-me.txt", "mine");
        QString error;
        QVERIFY2(clearCache(root, &error), qPrintable(error));
        QVERIFY(!QFileInfo::exists(root + "/build/CMakeCache.txt"));
        QVERIFY(!QFileInfo::exists(root + "/build/CMakeFiles"));
        QVERIFY(QFileInfo::exists(root + "/build/keep-me.txt"));
        QCOMPARE(cacheState(p, s, root), CacheState::Missing);
    }

#ifdef Q_OS_UNIX
    // Stopping must also end what the command started, as cmake starts compilers.
    void stopKillsChildProcesses()
    {
        QTemporaryDir dir;
        ProcessRunner runner;
        QString out;
        int finished = 0;
        connect(&runner, &ProcessRunner::output, [&](const QString &t) { out += t; });
        connect(&runner, &ProcessRunner::finished, [&](bool ok) { finished += ok ? 100 : 1; });
        runner.start({{"wait", "sh", {"-c", "sleep 60 & echo child $!; wait"}, dir.path(), {}, {}},
                      {"never", "sh", {"-c", "echo second"}, dir.path(), {}, {}}});
        const QRegularExpression re("child (\\d+)\n");
        QTRY_VERIFY(re.match(out).hasMatch());
        const QString child = re.match(out).captured(1);
        runner.stop();
        QTRY_COMPARE(finished, 1);
        QVERIFY(!out.contains("=== never"));
        // Gone, or a zombie waiting to be collected.
        QTRY_VERIFY([&] {
            QFile stat("/proc/" + child + "/stat");
            return !stat.open(QIODevice::ReadOnly) || stat.readAll().contains(") Z ");
        }());
    }
#endif

#ifdef Q_OS_UNIX
    void driverChatterIsLeftOutOfOutput()
    {
        QTemporaryDir dir;
        ProcessRunner runner;
        QString out;
        connect(&runner, &ProcessRunner::output, [&](const QString &t) { out += t; });
        QSignalSpy finished(&runner, &ProcessRunner::finished);
        runner.start({{"say", "sh",
                       {"-c", "echo 'pci id for fd 3: 10de:2504, driver (null)'; "
                              "echo 'MESA-EGL: warning: pci id for fd 4: 10de:2504, x'; echo kept"},
                       dir.path(), {}, {}}});
        QVERIFY(finished.wait(10000));
        QCOMPARE(out, "\n=== say ===\nkept\n");
    }
#endif

    void guideTopicsAreConsistent()
    {
        QSet<QString> ids;
        for (const GuideTopic &topic : guideTopics()) {
            QVERIFY2(!ids.contains(topic.id), qPrintable(topic.id));
            ids << topic.id;
        }
        // Topics that help buttons and problems point at.
        for (const char *id : {"cmake", "project", "standard", "minimum", "compileCommands",
                               "multipleTargets", "linking", "definitions", "options", "executable", "staticLib", "headerOnly", "sources", "includes", "configure",
                               "run", "buildType", "generators", "extraArgs",
                               "findPackage", "pkgConfig", "fetchContent", "manualLibrary",
                               "linkNames", "platforms", "toolchain", "presets", "switches", "customCommands",
                               "install", "import"})
            QVERIFY2(ids.contains(id), id);
    }

    // ----- switches, own commands and packaging -----------------------------

    void extrasAreSavedImportedAndWork_data()
    {
        QTest::addColumn<bool>("comments");
        QTest::addColumn<int>("library"); // TargetType
        QTest::newRow("shared") << true << int(TargetType::SharedLibrary);
        QTest::newRow("static") << false << int(TargetType::StaticLibrary);
    }

    void extrasAreSavedImportedAndWork()
    {
        QFETCH(bool, comments);
        QFETCH(int, library);
        QTemporaryDir dir;
        write(dir.filePath("app/main.cpp"),
              "#include <cstdio>\nint core();\nint main() {\n#ifdef LOUD\n"
              "std::puts(\"LOUD\");\n#endif\nstd::printf(\"core %d\\n\", core()); }\n");
        write(dir.filePath("core/core.cpp"), "int core() { return 7; }\n");
        write(dir.filePath("core/core.h"), "int core();\n");
        write(dir.filePath("my assets/level.txt"), "level");
        write(dir.filePath("read me.txt"), "hi");

        Project p;
        p.name = "Game";
        p.addComments = comments;
        Target &app = p.targets[0];
        app.name = "game";
        app.sourceFolders = {"app"};
        app.beforeBuild = {"cmake -E touch before.txt"};
        app.afterBuild = {"cmake -E copy $<TARGET_FILE:game> \"copied program\"",
                          "cmake -E echo \"say \"\"\"hi\"\"\" for ${PROJECT_NAME}\""};
        const int core = p.addTarget(TargetType(library));
        p.targets[core].name = "core";
        p.targets[core].sourceFolders = {"core"};
        p.targets[core].includeDirs = {"core"};
        p.targets[0].links = {{p.targets[core].id, false}};
        p.options = {{"LOUD", "Shout \"a lot\"", true, true}, {"QUIET", "", false, false}};
        p.package = true;
        p.packageFolders = {"my assets"};
        p.packageFiles = {"read me.txt"};
        QCOMPARE(Project::fromJson(p.toJson()).toJson(), p.toJson());
        QVERIFY(validate(p, resolveAll(p, dir.path()), dir.path()).isEmpty());

        const QString first = generateCMakeLists(p, resolveAll(p, dir.path()));
        write(dir.filePath("CMakeLists.txt"), first);
        const ImportResult result = importCMakeLists(dir.path());
        QVERIFY2(result.ok, qPrintable(result.error));
        QVERIFY2(result.kept.isEmpty(), qPrintable(result.kept.join('\n') + '\n' + first));
        QCOMPARE(generateCMakeLists(result.project, resolveAll(result.project, dir.path())), first);
        QCOMPARE(result.project.options.size(), 2);
        QCOMPARE(result.project.targets.last().afterBuild, p.targets.first().afterBuild);
        QCOMPARE(result.project.packageFolders, p.packageFolders);

        buildWithCMake(p, dir.path());
        QVERIFY(QFile::exists(dir.filePath("before.txt")));
        QVERIFY(QFile::exists(dir.filePath("copied program")));

        // The package holds the program, what it needs and the extra files, and it runs.
        BuildSettings settings;
        QString out;
        QVERIFY2(run("cpack", packageArguments(settings, dir.path()), &out), qPrintable(out));
        const QStringList archives = QDir(packageFolder(settings, dir.path()))
                                         .entryList({"*.tar.gz"}, QDir::Files);
        QCOMPARE(archives.size(), 1);
        QTemporaryDir unpacked;
        QVERIFY(run("cmake", {"-E", "chdir", unpacked.path(), "cmake", "-E", "tar", "xzf",
                              packageFolder(settings, dir.path()) + '/' + archives.first()}, &out));
        const QString top = unpacked.filePath(archives.first().chopped(7));
        QVERIFY2(QFile::exists(top + "/bin/my assets/level.txt"), qPrintable(top));
        QVERIFY(QFile::exists(top + "/bin/read me.txt"));
        QVERIFY(!QFile::exists(top + "/include/core.h")); // a program needs no headers
        // Without the build folder nothing but the package itself can supply the library.
        QVERIFY(QDir(dir.filePath("build")).removeRecursively());
        QVERIFY2(run(top + "/bin/game", {}, &out), qPrintable(out));
        QCOMPARE(out, "LOUD\ncore 7\n");
    }

    void windowsPackageRuns()
    {
        const QString wine = QStandardPaths::findExecutable("wine");
        if (!canCrossBuildWindows() || wine.isEmpty())
            QSKIP("Needs MinGW and Wine");
        QTemporaryDir dir;
        write(dir.filePath("app/main.cpp"),
              "#include <cstdio>\nint core();\nint main() { std::printf(\"core %d\", core()); }\n");
        write(dir.filePath("core/core.cpp"), "int core() { return 7; }\n");
        write(dir.filePath("core/core.h"), "int core();\n");
        write(dir.filePath(kToolchainPath), windowsToolchainText());
        Project p;
        p.targets[0].name = "game";
        p.targets[0].sourceFolders = {"app"};
        const int core = p.addTarget(TargetType::SharedLibrary);
        p.targets[core].sourceFolders = {"core"};
        p.targets[core].includeDirs = {"core"};
        p.targets[0].links = {{p.targets[core].id, false}};
        p.package = true;
        write(dir.filePath("CMakeLists.txt"), generateCMakeLists(p, resolveAll(p, dir.path())));
        BuildSettings settings;
        settings.buildFor = "windows";
        QString out;
        QVERIFY2(run("cmake", configureArguments(p, settings, dir.path()), &out), qPrintable(out));
        QVERIFY2(run("cmake", buildArguments(settings, dir.path()), &out), qPrintable(out));
        QVERIFY2(run("cpack", packageArguments(settings, dir.path()), &out), qPrintable(out));
        const QString packages = packageFolder(settings, dir.path());
        const QStringList zips = QDir(packages).entryList({"*.zip"}, QDir::Files);
        QCOMPARE(zips.size(), 1);
        QTemporaryDir unpacked;
        QVERIFY(run("cmake", {"-E", "chdir", unpacked.path(), "cmake", "-E", "tar", "xf",
                              packages + '/' + zips.first()}, &out));
        // Wine's own chatter goes to the same stream, so only look for the program's line.
        QVERIFY2(run(wine, {unpacked.filePath(zips.first().chopped(4) + "/bin/game.exe")}, &out),
                 qPrintable(out));
        QVERIFY2(out.contains("core 7"), qPrintable(out));
    }

    void switchesFollowTheSettingDespiteTheCache()
    {
        QTemporaryDir dir;
        write(dir.filePath("main.cpp"), "#include <cstdio>\nint main() {\n#ifdef LOUD\n"
                                        "std::puts(\"LOUD\");\n#endif\n}\n");
        Project p;
        p.targets[0].name = "MyProject";
        p.options = {{"LOUD", "Shout", false, true}};
        write(dir.filePath("CMakeLists.txt"), generateCMakeLists(p, resolveAll(p, dir.path())));
        BuildSettings settings;
        QString out;
        QVERIFY2(run("cmake", configureArguments(p, settings, dir.path()), &out), qPrintable(out));
        QVERIFY(QDir().mkpath(dir.filePath("build")));
        writeStamp(p, settings, dir.path(), true);
        QCOMPARE(cacheState(p, settings, dir.path()), CacheState::Current);
        p.options[0].on = true;
        QCOMPARE(cacheState(p, settings, dir.path()), CacheState::Outdated);
        QVERIFY2(run("cmake", configureArguments(p, settings, dir.path()), &out), qPrintable(out));
        QVERIFY(run("cmake", {"--build", dir.filePath("build")}, &out));
        QVERIFY2(run(dir.filePath("build/MyProject"), {}, &out), qPrintable(out));
        QCOMPARE(out, "LOUD\n");
    }

    void librariesAreInstalledWithHeaders()
    {
        QTemporaryDir dir;
        write(dir.filePath("include/m.h"), "int m();\n");
        write(dir.filePath("include/notes.txt"), "private");
        write(dir.filePath("src/m.cpp"), "int m() { return 1; }\n");
        Project p;
        p.targets[0].name = "m";
        p.targets[0].type = TargetType::StaticLibrary;
        p.targets[0].sourceFolders = {"src"};
        p.targets[0].includeDirs = {"include"};
        p.package = true;
        buildWithCMake(p, dir.path());
        QString out;
        QVERIFY2(run("cmake", {"--install", dir.filePath("build"), "--prefix",
                               dir.filePath("out")}, &out), qPrintable(out));
        QVERIFY(QFile::exists(dir.filePath("out/include/m.h")));
        QVERIFY(!QFile::exists(dir.filePath("out/include/notes.txt")));
        QVERIFY(!QDir(dir.filePath("out")).entryList({"lib*"}, QDir::Dirs).isEmpty());
        const ImportResult result = importCMakeLists(dir.path());
        QVERIFY(result.ok && result.kept.isEmpty() && result.project.package);
    }

    void editedExtrasStayAsWritten()
    {
        QTemporaryDir dir;
        write(dir.filePath("main.cpp"), kMain);
        Project p;
        p.targets[0].name = "MyProject";
        p.package = true;
        QString text = generateCMakeLists(p, resolveAll(p, dir.path()));
        text.replace("set(CPACK_GENERATOR TGZ)", "set(CPACK_GENERATOR TXZ)");
        text += "option(CMAKE_THING \"x\" ON)\n"
                "add_custom_command(TARGET MyProject POST_BUILD COMMAND cmake -E true)\n"
                "add_custom_target(docs COMMAND cmake -E true)\n";
        write(dir.filePath("CMakeLists.txt"), text);
        const ImportResult result = importCMakeLists(dir.path());
        QVERIFY2(result.ok, qPrintable(result.error));
        QVERIFY(!result.project.package);
        QVERIFY(result.project.options.isEmpty());
        QVERIFY(result.project.targets.first().afterBuild.isEmpty());
        for (const char *part : {"CPACK_GENERATOR TXZ", "include(CPack)", "CMAKE_THING",
                                 "POST_BUILD", "add_custom_target(docs"})
            QVERIFY2((result.project.keptBefore + result.project.keptAfter).contains(part), part);
        buildWithCMake(result.project, dir.path());
    }

    void extrasAreChecked()
    {
        QTemporaryDir dir;
        write(dir.filePath("main.cpp"), kMain);
        const auto problems = [&](const Project &p) {
            QStringList messages;
            for (const Issue &issue : validate(p, resolveAll(p, dir.path()), dir.path()))
                messages << issue.message;
            return messages.join('\n');
        };
        Project p;
        p.targets[0].name = "app";
        p.options = {{"1bad", "", false, true}, {"CMAKE_X", "", false, true},
                     {"A", "", false, true}, {"a", "", false, true}};
        p.targets[0].afterBuild = {"echo a && echo b"};
        p.package = true;
        p.packageFolders = {"nothing", "."};
        p.packageFiles = {"../outside.txt"};
        const QString all = problems(p);
        for (const char *part : {"1bad", "CMAKE_X", "Two switches", "&&", "\"nothing\"",
                                 "inside the project can be packaged: .", "../outside.txt"})
            QVERIFY2(all.contains(part), qPrintable(all));
    }

    // ----- end to end with real CMake ---------------------------------------

    void platformSettingsAreSaved()
    {
        Project p;
        p.writePresets = true;
        Target &t = p.targets[0];
        t.onWindows = {{"ws2_32"}, {"WIN=1"}, "-mwindows"};
        t.onLinux = {{"m"}, {}, {}};
        t.sourceFolders = {".", "win"};
        t.onlyOn = {{"win", System::Windows}, {"a.cpp", System::Linux}};
        Dependency d;
        d.name = "x";
        d.system = System::Linux;
        p.addDependency(d);
        const Project back = Project::fromJson(p.toJson());
        QCOMPARE(back.toJson(), p.toJson());
        QCOMPARE(back.targets[0].systemOf("win/deep/b.cpp"), System::Windows);
        QCOMPARE(back.targets[0].systemOf("windy.cpp"), System::Any);
        QCOMPARE(back.targets[0].systemOf("a.cpp"), System::Linux);

        // A search folder inside a Windows-only one must not be built everywhere.
        QTemporaryDir dir;
        write(dir.filePath("win/net/a.cpp"));
        Project nested;
        nested.targets[0].sourceMode = SourceMode::Glob;
        nested.targets[0].sourceFolders = {"win", "win/net"};
        nested.targets[0].onlyOn = {{"win", System::Windows}};
        const QString text = generateCMakeLists(nested, resolveAll(nested, dir.path()));
        QVERIFY2(!text.contains("PROJECT_SOURCES"), qPrintable(text));
        QVERIFY2(text.contains("PROJECT_WINDOWS_SOURCES"), qPrintable(text));
    }

    void platformPartsBuild_data()
    {
        QTest::addColumn<int>("mode");
        QTest::addColumn<bool>("windows");
        for (const bool windows : {false, true}) {
            const QString where = windows ? "windows " : "linux ";
            QTest::newRow(qPrintable(where + "scan")) << int(SourceMode::ScanList) << windows;
            QTest::newRow(qPrintable(where + "glob")) << int(SourceMode::Glob) << windows;
            QTest::newRow(qPrintable(where + "manual")) << int(SourceMode::Manual) << windows;
        }
    }

    // Each system has a folder and a file that would not compile on the other one.
    void platformPartsBuild()
    {
        QFETCH(int, mode);
        QFETCH(bool, windows);
        if (windows && !canCrossBuildWindows())
            QSKIP("MinGW is not installed");
        QTemporaryDir dir(QDir::tempPath() + "/cmb platform XXXXXX");
        const QString root = dir.path();
        write(root + "/src/main.cpp",
              "#include <cstdio>\nconst char *os(); int extra();\n"
              "int main() { std::printf(\"%s %d\\n\", os(), extra()); }\n");
        write(root + "/win/os.cpp", "#include <winsock2.h>\nconst char *os() { WSADATA d; "
                                    "WSAStartup(MAKEWORD(2, 2), &d); return \"windows\"; }\n"
                                    "#ifndef ON_WIN\n#error no definition\n#endif\n");
        write(root + "/nix/os.cpp", "#include <unistd.h>\nconst char *os() { return \"linux\"; }\n"
                                    "#ifndef ON_NIX\n#error no definition\n#endif\n");
        write(root + "/src/extra_win.cpp", "#include <windows.h>\nint extra() { return 1; }\n");
        write(root + "/src/extra_nix.cpp", "#include <unistd.h>\nint extra() { return 2; }\n");

        Project p;
        p.name = p.targets[0].name = "app";
        Target &t = p.targets[0];
        t.sourceMode = static_cast<SourceMode>(mode);
        t.sourceFolders = {"src", "win", "nix"};
        t.onlyOn = {{"src/extra_win.cpp", System::Windows}, {"src/extra_nix.cpp", System::Linux}};
        if (t.sourceMode == SourceMode::Manual) {
            t.manualFiles = {"src/main.cpp", "win/os.cpp", "nix/os.cpp", "src/extra_win.cpp",
                             "src/extra_nix.cpp"};
            t.onlyOn.insert("win/os.cpp", System::Windows);
            t.onlyOn.insert("nix/os.cpp", System::Linux);
        } else {
            t.onlyOn.insert("win", System::Windows);
            t.onlyOn.insert("nix", System::Linux);
        }
        t.onWindows = {{"ws2_32"}, {"ON_WIN"}, {}};
        t.onLinux = {{"m"}, {"ON_NIX"}, "-pthread"};
        Dependency d;
        d.kind = DependencyKind::Manual;
        d.name = "winmm";
        d.libraries = {"winmm"};
        d.system = System::Windows;
        use(p, d);

        const QList<FileSet> files = resolveAll(p, root);
        QVERIFY(validate(p, files, root).isEmpty());
        write(root + "/CMakeLists.txt", generateCMakeLists(p, files));
        BuildSettings s;
        if (windows) {
            s.buildFor = "windows";
            write(root + '/' + kToolchainPath, windowsToolchainText());
        }
        QString out;
        QVERIFY(requestTargetInfo(root, s.folder()));
        QVERIFY2(runSteps({{"Configure", "cmake", configureArguments(p, s, root), root, {}, {}},
                           {"Build", "cmake", buildArguments(s, root), root, {}, {}}},
                          &out),
                 qPrintable(out));
        QVERIFY2(!out.contains("CMake Warning"), qPrintable(out));
        QVERIFY(writeStamp(p, s, root, true));
        QCOMPARE(cacheState(p, s, root), CacheState::Current);
        const QString program = findProgram(root, "app", s.buildType, s.folder());
        QCOMPARE(program.endsWith(".exe"), windows);
        QVERIFY(program.startsWith(root + '/' + s.folder() + '/'));

        const QString wine = QStandardPaths::findExecutable("wine");
        if (windows && wine.isEmpty())
            QSKIP("Built, but Wine is not installed to run it");
        out.clear();
        const Step run = windows ? Step{"Run", wine, {program}, root, {}, {}, {"WINEDEBUG=-all"}}
                                 : Step{"Run", program, {}, root, {}, {}};
        QVERIFY2(runSteps({run}, &out), qPrintable(out));
        QVERIFY2(out.contains(windows ? "windows 1" : "linux 2"), qPrintable(out));

        // A file added to a system's folder is picked up there only.
        if (t.sourceMode == SourceMode::Glob) {
            write(root + '/' + (windows ? "nix" : "win") + "/broken.cpp", "#error wrong system\n");
            write(root + '/' + (windows ? "win" : "nix") + "/new.cpp", "#error noticed\n");
            out.clear();
            QVERIFY(!runSteps({{"Build", "cmake", buildArguments(s, root), root, {}, {}}}, &out));
            QVERIFY2(out.contains("noticed") && !out.contains("wrong system"), qPrintable(out));
        }
    }

    // A header-only library, a system-limited downloaded-style library and two targets.
    void platformPartsOfLibrariesConfigure()
    {
        QTemporaryDir dir;
        const QString root = dir.path();
        write(root + "/main.cpp", kMain);
        write(root + "/inc/a.h");
        Project p = Project::defaultsForFolder(root);
        const int lib = p.addTarget(TargetType::HeaderOnly);
        p.targets[lib].onWindows = {{"ws2_32"}, {"W"}, "-ignored"};
        p.targets[lib].onLinux = {{"m"}, {"L"}, {}};
        p.targets[0].links.append({p.targets[lib].id, false});
        Dependency d;
        d.name = "NoSuchWindowsPackage";
        d.targets = {"No::Such"};
        d.system = System::Windows;
        use(p, d);
        buildWithCMake(p, root);
    }

    void presetsWorkWithCMake()
    {
        QTemporaryDir dir;
        const QString root = dir.path();
        write(root + "/main.cpp", kMain);
        Project p = Project::defaultsForFolder(root);
        write(root + "/CMakeLists.txt", generateCMakeLists(p, resolveAll(p, root)));
        write(root + '/' + kToolchainPath, windowsToolchainText());
        const QString path = root + '/' + kPresetsFileName;
        write(path, presetsText());
        QCOMPARE(inspectExisting(path, presetsText()), ExistingFile::Identical);
        QVERIFY(isUntouchedGeneratedText(presetsText()));
        QString edited = presetsText();
        edited.replace("\"Release\"", "\"MinSizeRel\"");
        QVERIFY(!isUntouchedGeneratedText(edited));
        QVERIFY(!isUntouchedGeneratedText("{\"version\": 3}"));

        QStringList names{"release"};
        if (canCrossBuildWindows())
            names << "windows-release";
        for (const QString &name : names) {
            const auto cmake = [&](const QStringList &args) {
                QProcess process;
                process.setWorkingDirectory(root);
                process.setProcessChannelMode(QProcess::MergedChannels);
                process.start("cmake", args);
                const bool ok = process.waitForFinished(180000) && process.exitCode() == 0;
                if (!ok)
                    qWarning().noquote() << process.readAll();
                return ok;
            };
            QVERIFY(cmake({"--preset", name}));
            QVERIFY(cmake({"--build", "--preset", name}));
            QVERIFY(QFileInfo(root + "/build/" + name).isDir());
        }
    }

    void buildsProgramWithAwkwardNames()
    {
        QTemporaryDir dir(QDir::tempPath() + "/cmb test XXXXXX"); // space in the path
        const QString root = dir.path();
        write(root + "/src/main.cpp",
              "#include \"util.h\"\nint main() { return twice(0) + c_part(); }\n");
        write(root + "/include/util.h",
              "#pragma once\nint twice(int);\nextern \"C\" int c_part(void);\n");
        write(root + "/src/my utils (v2).cpp", "int twice(int x) { return 2 * x; }\n");
        write(root + "/src/cost$.c", "int c_part(void) { return 0; }\n");
        Project p = Project::defaultsForFolder(root);
        QVERIFY(p.useC && p.useCxx);
        p.targets[0].sourceMode = SourceMode::ScanList; // the names are written out
        p.name = p.targets[0].name = "app";
        p.description = "Quotes \" and $dollars; here";
        buildWithCMake(p, root);
        QString out;
        const QString debug = root + "/build/Debug/app.exe"; // Visual Studio layout
        QVERIFY2(run(QFileInfo::exists(debug) ? debug : root + "/build/app", {}, &out),
                 qPrintable(out));
    }

    void buildsEveryTypeAndMode_data()
    {
        QTest::addColumn<int>("type");
        QTest::addColumn<int>("mode");
        const char *types[] = {"program", "static", "shared", "header-only"};
        const char *modes[] = {"scan", "glob", "manual"};
        for (int t = 0; t < 4; ++t)
            for (int m = 0; m < 3; ++m)
                QTest::addRow("%s, %s", types[t], modes[m]) << t << m;
    }

    void buildsEveryTypeAndMode()
    {
        QFETCH(int, type);
        QFETCH(int, mode);
        QTemporaryDir dir;
        const QString root = dir.path();
        const auto targetType = static_cast<TargetType>(type);
        write(root + "/include/lib.h", "#pragma once\ninline int one() { return 1; }\n");
        write(root + "/src/code.cpp", targetType == TargetType::Executable
                                          ? kMain
                                          : "int answer() { return 42; }\n");
        // Would break the build if it were not left out.
        write(root + "/src/excluded.cpp", "#error excluded file was compiled\n");
        write(root + "/build/stale.cpp", "#error build folder was searched\n");

        Project p = Project::defaultsForFolder(root);
        p.name = p.targets[0].name = "thing";
        p.targets[0].type = targetType;
        p.targets[0].sourceMode = static_cast<SourceMode>(mode);
        p.targets[0].excludedFiles = {"src/excluded.cpp"};
        p.targets[0].manualFiles = {"src/code.cpp", "include/lib.h"};
        buildWithCMake(p, root);
    }

    // The point of the "pick up new files" option: build again, no regenerating.
    void newFilesAreBuiltWithoutRegenerating()
    {
        QTemporaryDir dir;
        const QString root = dir.path();
        write(root + "/src/main.cpp", kMain);
        Project p = Project::defaultsForFolder(root);
        QCOMPARE(p.targets[0].sourceMode, SourceMode::Glob);
        p.name = p.targets[0].name = "app";
        buildWithCMake(p, root);

        // A new folder and an extension the project did not use before.
        write(root + "/src/extra/added.cc", "int added() { return 0; }\n");
        write(root + "/src/main.cpp", "int added();\nint main() { return added(); }\n");
        QString out;
        QVERIFY2(run("cmake", {"--build", root + "/build"}, &out), qPrintable(out));

        // Removing a file is noticed too.
        QVERIFY(QFile::remove(root + "/src/extra/added.cc"));
        write(root + "/src/main.cpp", kMain);
        QVERIFY2(run("cmake", {"--build", root + "/build"}, &out), qPrintable(out));
    }

    void globKeepsFoldersOutsideTheProject()
    {
        QTemporaryDir dir;
        const QString root = dir.filePath("app");
        write(root + "/src/main.cpp", "int shared();\nint main() { return shared(); }\n");
        write(dir.filePath("shared/shared.cpp"), "int shared() { return 0; }\n");
        write(dir.filePath("shared/.cache/bad.cpp"), "#error hidden folder was searched\n");
        Project p = Project::defaultsForFolder(root);
        p.name = p.targets[0].name = "app";
        p.targets[0].sourceMode = SourceMode::Glob;
        p.targets[0].sourceFolders = {"src", "../shared"};
        buildWithCMake(p, root);
    }

    void globWarnsAboutFoldersItWouldSkip()
    {
        QTemporaryDir dir;
        write(dir.filePath("build_tools/a.cpp"), kMain);
        Project p;
        p.targets[0].name = "app";
        p.targets[0].sourceFolders = {"build_tools"};
        QVERIFY(!hasErrors(validate(p, resolveAll(p, dir.path()), dir.path())));
        p.targets[0].sourceMode = SourceMode::Glob;
        QVERIFY(hasErrors(validate(p, resolveAll(p, dir.path()), dir.path())));
    }

    // A program using a shared library that contains a static one, plus a header-only
    // library, a second program, definitions, flags and strict warnings.
    void buildsAndRunsLinkedTargets_data()
    {
        QTest::addColumn<int>("mode");
        QTest::addRow("scan") << int(SourceMode::ScanList);
        QTest::addRow("glob") << int(SourceMode::Glob);
    }

    void buildsAndRunsLinkedTargets()
    {
        QFETCH(int, mode);
        QTemporaryDir dir(QDir::tempPath() + "/cmb link XXXXXX");
        const QString root = dir.path();
        write(root + "/src/main.cpp",
              "#include <cstdio>\n#include \"engine.h\"\n#include \"text.h\"\n"
              "int main() { std::printf(\"%d %s %s\\n\", engine() + FROM_HEADER_LIB, text(), "
              "GREETING); }\n");
        write(root + "/engine/engine.h", "#pragma once\nint engine();\n");
        write(root + "/engine/engine.cpp", "#include \"math_.h\"\nint engine() { return twice(20); }\n");
        write(root + "/math/math_.h", "#pragma once\nint twice(int);\n");
        write(root + "/math/math_.cpp", "#include \"math_.h\"\nint twice(int x) { return 2 * x; }\n");
        write(root + "/text/text.h", "#pragma once\ninline const char *text() { return \"hi\"; }\n");
        write(root + "/tool/main.cpp", "int main() { return 0; }\n");

        Project p = Project::defaultsForFolder(root);
        p.name = p.targets[0].name = "app";
        p.targets[0].sourceMode = static_cast<SourceMode>(mode);
        const auto library = [&p](const QString &name, TargetType type) {
            const int i = p.addTarget(type);
            p.targets[i].name = name;
            p.targets[i].sourceFolders = p.targets[i].includeDirs = QStringList{name};
            return i;
        };
        const int engine = library("engine", TargetType::SharedLibrary);
        const int math = library("math", TargetType::StaticLibrary);
        const int text = library("text", TargetType::HeaderOnly);
        const int tool = p.addTarget(TargetType::Executable);
        QCOMPARE(p.targets[tool].name, "tool");
        p.targets[0].links = {{p.targets[engine].id, false}, {p.targets[text].id, false}};
        p.targets[0].definitions = {"GREETING=\"big $ world\""};
        p.targets[0].warnings = Warnings::Strict;
        p.targets[0].compileFlags = "-fno-common";
        p.targets[engine].links = {{p.targets[math].id, false}};
        p.targets[text].definitions = {"FROM_HEADER_LIB=2"};

        const QList<FileSet> files = resolveAll(p, root);
        QCOMPARE(files[0].sources, QStringList{"src/main.cpp"}); // the rest is claimed
        QCOMPARE(files[tool].sources, QStringList{"tool/main.cpp"});
        const auto issues = validate(p, files, root);
        QVERIFY2(issues.isEmpty(),
                 issues.isEmpty() ? "" : qPrintable(issues.first().message));

        buildWithCMake(p, root);
        QVERIFY(requestTargetInfo(root));
        QString out;
        QVERIFY2(run("cmake", {"-S", root, "-B", root + "/build"}, &out), qPrintable(out));
        const QString program = findProgram(root, "app", "Debug");
        QVERIFY2(QFileInfo(program).isExecutable(), qPrintable(program));
        QVERIFY(findProgram(root, "nothing", "Debug").isEmpty()); // two programs: no guessing
        out.clear();
        QVERIFY2(run(program, {}, &out), qPrintable(out));
        QCOMPARE(out.trimmed(), "42 hi big $ world");

        // A file added to a library must not end up in the program as well.
        if (static_cast<SourceMode>(mode) == SourceMode::Glob) {
            write(root + "/math/more.cpp", "int more() { return 1; }\n");
            QVERIFY2(run("cmake", {"--build", root + "/build"}, &out), qPrintable(out));
            QFile commands(root + "/build/compile_commands.json");
            QVERIFY(commands.open(QIODevice::ReadOnly));
            int compiled = 0;
            const QJsonArray entries = QJsonDocument::fromJson(commands.readAll()).array();
            for (const QJsonValue &entry : entries)
                compiled += entry.toObject().value("file").toString().endsWith("math/more.cpp");
            QCOMPARE(compiled, 1); // in the library only
            QVERIFY(QFile::remove(root + "/math/more.cpp"));
        }
    }

    void linkProblemsAreReported()
    {
        QTemporaryDir dir;
        write(dir.filePath("main.cpp"), kMain);
        write(dir.filePath("a/a.cpp"), "int a() { return 0; }\n");
        write(dir.filePath("b/b.cpp"), "int b() { return 0; }\n");
        Project p = Project::defaultsForFolder(dir.path());
        p.targets[0].name = "app";
        p.addTarget(TargetType::StaticLibrary);
        p.addTarget(TargetType::StaticLibrary);
        p.targets[1].sourceFolders = p.targets[1].includeDirs = QStringList{"a"};
        p.targets[2].sourceFolders = p.targets[2].includeDirs = QStringList{"b"};
        const auto check = [&] { return validate(p, resolveAll(p, dir.path()), dir.path()); };
        QVERIFY(check().isEmpty());

        p.targets[1].links = {{p.targets[2].id, false}};
        p.targets[2].links = {{p.targets[1].id, false}};
        QVERIFY(hasErrors(check())); // goes round in a circle
        p.targets[2].links = {{p.targets[0].id, false}};
        QVERIFY(hasErrors(check())); // links to a program
        p.targets[2].links.clear();
        p.targets[2].name = p.targets[1].name.toUpper();
        QVERIFY(hasErrors(check())); // same name
        p.targets[2].name = "other";
        p.targets[2].definitions = {"1BAD"};
        QVERIFY(hasErrors(check()));

        // Removing a library removes the links to it.
        QVERIFY(p.removeTarget(2));
        QVERIFY(p.targets[1].links.isEmpty());
        QVERIFY(p.removeTarget(1));
        QVERIFY(!p.removeTarget(0));
    }

    void severalTargetsAreSavedAndOldFilesLoad()
    {
        Project p;
        p.targets[0].name = "app";
        const int lib = p.addTarget(TargetType::SharedLibrary);
        p.targets[0].links = {{p.targets[lib].id, true}};
        p.targets[lib].definitions = {"A=1"};
        p.targets[lib].warnings = Warnings::More;
        p.targets[lib].compileFlags = "-O1";
        QCOMPARE(Project::fromJson(p.toJson()).toJson(), p.toJson());

        const QByteArray old = R"({"formatVersion":1,"name":"Old","targets":[
            {"name":"old","type":"static","sourceMode":"glob"}]})";
        const Project loaded = Project::fromJson(QJsonDocument::fromJson(old).object());
        QCOMPARE(loaded.targets.size(), 1);
        QCOMPARE(loaded.targets[0].type, TargetType::StaticLibrary);
        QVERIFY(loaded.targets[0].links.isEmpty());
    }

    void buildsNewerStandards()
    {
        QTemporaryDir dir;
        write(dir.filePath("m.c"), "int main(void) { return 0; }\n");
        Project p = Project::defaultsForFolder(dir.path());
        QVERIFY(p.useC && !p.useCxx);
        p.name = p.targets[0].name = "c23app";
        p.cStandard = 23;
        buildWithCMake(p, dir.path());
    }

    // ----- outside libraries ----------------------------------------------

    void dependenciesAreSaved()
    {
        Project p;
        p.targets[0].name = "app";
        Dependency d = catalogEntry("fmt")->download;
        d.components = {"a"};
        d.version = "1.2";
        use(p, d);
        use(p, catalogEntry("zlib")->installed);
        QCOMPARE(p.dependencies[1].id, 2);
        QCOMPARE(Project::fromJson(p.toJson()).toJson(), p.toJson());
        p.removeDependency(0);
        QCOMPARE(p.targets[0].uses.size(), 1);
        QCOMPARE(p.targets[0].uses.first().target, 2);
    }

    void onlyUsedLibrariesAreWritten()
    {
        QTemporaryDir dir;
        write(dir.filePath("main.cpp"), kMain);
        Project p = Project::defaultsForFolder(dir.path());
        p.targets[0].name = "app";
        p.addDependency(catalogEntry("fmt")->download);
        const QList<FileSet> files = resolveAll(p, dir.path());
        QVERIFY(!generateCMakeLists(p, files).contains("FetchContent"));
        const auto issues = validate(p, files, dir.path());
        QCOMPARE(issues.size(), 1);
        QCOMPARE(issues.first().severity, Severity::Warning);

        p.targets[0].uses = {{p.dependencies[0].id, false}};
        QVERIFY(generateCMakeLists(p, files).contains("GIT_TAG 12.1.0"));
        p.dependencies[0].tag.clear();
        QVERIFY(hasErrors(validate(p, files, dir.path())));
        p.dependencies[0] = Dependency(); // no name, nothing to link
        p.dependencies[0].id = p.targets[0].uses[0].target;
        QVERIFY(hasErrors(validate(p, files, dir.path())));
    }

    void findsInstalledPackages()
    {
        QTemporaryDir dir;
        write(dir.filePath("lib/cmake/Foo/FooConfig.cmake"));
        write(dir.filePath("lib/cmake/Foo/FooConfigVersion.cmake"));
        write(dir.filePath("lib64/cmake/bar-2/bar-config.cmake"));
        write(dir.filePath("share/baz/cmake/bazConfig.cmake"));
        write(dir.filePath("lib/cmake/QtThing/QtThingPrivateConfig.cmake"));
        QCOMPARE(findCMakePackages({dir.path()}), (QStringList{"bar", "baz", "Foo"}));
    }

    void readsWhatAPackageOffers()
    {
        const PackageInfo info = parseProbe("CMB_TARGET=a::one\nCMB_TARGET=a::two\n"
                                            "CMB_USUAL=a::a\nCMB_FOUND\n", "a");
        QVERIFY(info.found);
        QCOMPARE(info.targets, (QStringList{"a::a", "a::one", "a::two"}));
        QCOMPARE(info.suggested, QStringList{"a::a"});

        Dependency d;
        d.name = "Old";
        applyInfo(parseProbe("CMB_HAS=libraries\nCMB_HAS=includes\nCMB_FOUND", "Old"), &d);
        QCOMPARE(d.libraries, QStringList{"${Old_LIBRARIES}"});
        QCOMPARE(d.includeDirs, QStringList{"${Old_INCLUDE_DIRS}"});
    }

    // Ready-made entries against the real libraries, where they are installed.
    void buildsWithInstalledLibraries_data()
    {
        QTest::addColumn<QString>("title");
        QTest::addColumn<QString>("code");
        QTest::newRow("fmt") << "fmt"
                             << "#include <fmt/format.h>\nint main() { fmt::print(\"{}\", 1); }\n";
        QTest::newRow("SDL3") << "SDL3"
                              << "#include <SDL3/SDL.h>\nint main() { return !SDL_GetVersion(); }\n";
        QTest::newRow("zlib") << "zlib"
                              << "#include <zlib.h>\nint main() { return !zlibVersion(); }\n";
        QTest::newRow("SQLite") << "SQLite"
                                << "#include <sqlite3.h>\nint main() { return !sqlite3_libversion(); }\n";
        QTest::newRow("libcurl") << "libcurl"
                                 << "#include <curl/curl.h>\nint main() { return !curl_version(); }\n";
        QTest::newRow("OpenSSL") << "OpenSSL"
                                 << "#include <openssl/ssl.h>\nint main() { return !SSL_CTX_new(TLS_method()); }\n";
        QTest::newRow("Threads") << "Threads"
                                 << "#include <thread>\nint main() { std::thread([]{}).join(); }\n";
        QTest::newRow("LLVM") << "LLVM"
                              << "#include <llvm/IR/LLVMContext.h>\nint main() { llvm::LLVMContext c; }\n";
    }

    void buildsWithInstalledLibraries()
    {
        QFETCH(QString, title);
        QFETCH(QString, code);
        const CatalogEntry *entry = catalogEntry(title);
        QVERIFY(entry);
        const QStringList prefixes = searchPrefixes();
        if (!isInstalled(*entry, prefixes, findCMakePackages(prefixes)))
            QSKIP("not installed on this computer");
        QTemporaryDir dir;
        write(dir.filePath("main.cpp"), code);
        Project p = Project::defaultsForFolder(dir.path());
        p.name = p.targets[0].name = "app";
        use(p, entry->installed);
        QVERIFY(validate(p, resolveAll(p, dir.path()), dir.path()).isEmpty());
        buildWithCMake(p, dir.path());
    }

    void buildsWithPkgConfig()
    {
        if (!findPkgConfigModules().contains("zlib"))
            QSKIP("pkg-config or zlib is missing");
        QTemporaryDir dir;
        write(dir.filePath("main.cpp"), "#include <zlib.h>\nint main() { return !zlibVersion(); }\n");
        Project p = Project::defaultsForFolder(dir.path());
        p.name = p.targets[0].name = "app";
        Dependency d;
        d.kind = DependencyKind::PkgConfig;
        d.name = "zlib";
        d.version = "1.0";
        use(p, d);
        buildWithCMake(p, dir.path());
    }

    void buildsWithALibraryAddedByHand()
    {
        QTemporaryDir outside;
        QString out;
        write(outside.filePath("h.cpp"), "int hand() { return 0; }\n");
        write(outside.filePath("CMakeLists.txt"),
              "cmake_minimum_required(VERSION 3.16)\nproject(h CXX)\nadd_library(hand STATIC h.cpp)\n");
        QVERIFY(run("cmake", {"-S", outside.path(), "-B", outside.filePath("b")}, &out));
        QVERIFY(run("cmake", {"--build", outside.filePath("b")}, &out));

        QTemporaryDir dir(QDir::tempPath() + "/cmb hand XXXXXX");
        write(dir.filePath("src/main.cpp"), "#include <hand.h>\nint main() { return hand(); }\n");
        write(dir.filePath("vendor/my inc/hand.h"), "int hand();\n");
        QVERIFY(QFile::copy(outside.filePath("b/libhand.a"), dir.filePath("vendor/libhand.a")));
        Project p = Project::defaultsForFolder(dir.path());
        p.name = p.targets[0].name = "app";
        Dependency d;
        d.kind = DependencyKind::Manual;
        d.name = "hand";
        d.includeDirs = {"vendor/my inc"};
        d.libraries = {"vendor/libhand.a", "m"};
        use(p, d);
        QVERIFY(validate(p, resolveAll(p, dir.path()), dir.path()).isEmpty());
        buildWithCMake(p, dir.path());
    }

    // FetchContent without the internet: a git repository and an archive made here.
    void buildsWithDownloadedLibraries_data()
    {
        QTest::addColumn<bool>("archive");
        QTest::newRow("git") << false;
        QTest::newRow("archive") << true;
    }

    void buildsWithDownloadedLibraries()
    {
        QFETCH(bool, archive);
        QTemporaryDir remote;
        const QString source = remote.filePath("greet");
        write(source + "/CMakeLists.txt",
              "cmake_minimum_required(VERSION 3.16)\nproject(greet CXX)\n"
              "add_library(greet STATIC greet.cpp)\nadd_library(greet::greet ALIAS greet)\n"
              "target_include_directories(greet PUBLIC .)\n");
        write(source + "/greet.h", "int greet();\n");
        write(source + "/greet.cpp", "int greet() { return 0; }\n");
        QString out;
        Dependency d;
        d.kind = DependencyKind::Fetch;
        d.name = "greet";
        d.targets = {"greet::greet"};
        if (archive) {
            d.url = remote.filePath("greet.tar.gz");
            QProcess tar;
            tar.setWorkingDirectory(remote.path());
            tar.start("cmake", {"-E", "tar", "czf", d.url, "greet"});
            QVERIFY(tar.waitForFinished() && tar.exitCode() == 0);
        } else {
            if (QStandardPaths::findExecutable("git").isEmpty())
                QSKIP("git is missing");
            const QStringList git{"-C", source, "-c", "user.name=t", "-c", "user.email=t@example.invalid",
                                  "-c", "commit.gpgsign=false", "-c", "tag.gpgsign=false"};
            QVERIFY(run("git", git + QStringList{"init", "-q"}, &out));
            QVERIFY(run("git", git + QStringList{"add", "."}, &out));
            QVERIFY2(run("git", git + QStringList{"commit", "-qm", "one"}, &out), qPrintable(out));
            QVERIFY(run("git", git + QStringList{"tag", "v1"}, &out));
            d.url = "file://" + source;
            d.tag = "v1";
        }

        QTemporaryDir dir;
        // A shared library holding downloaded static code must still link.
        write(dir.filePath("src/main.cpp"), "int wrap();\nint main() { return wrap(); }\n");
        write(dir.filePath("mylib/wrap.cpp"), "#include <greet.h>\nint wrap() { return greet(); }\n");
        Project p = Project::defaultsForFolder(dir.path());
        p.name = p.targets[0].name = "app";
        const int lib = p.addTarget(TargetType::SharedLibrary);
        p.targets[0].links = {{p.targets[lib].id, false}};
        p.targets[lib].uses = {{p.dependencies[p.addDependency(d)].id, false}};
        QVERIFY(validate(p, resolveAll(p, dir.path()), dir.path()).isEmpty());
        buildWithCMake(p, dir.path());
    }
};

QTEST_GUILESS_MAIN(CoreTest)
#include "test_core.moc"
