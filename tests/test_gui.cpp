#include "core/Build.h"
#include "core/Packages.h"
#include "gui/LibrariesPage.h"
#include "gui/MainWindow.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QStandardPaths>
#include <QSignalSpy>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTreeWidget>
#include <QtTest>

namespace {

QByteArray read(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

// Set CMB_SCREENSHOTS to a folder to save pictures of each page.
void shot(gui::MainWindow &window, const QString &name)
{
    const QString folder = qEnvironmentVariable("CMB_SCREENSHOTS");
    if (folder.isEmpty())
        return;
    QCoreApplication::processEvents();
    window.grab().save(QDir(folder).filePath(name + ".png"));
}

} // namespace

class GuiTest : public QObject {
    Q_OBJECT
private slots:
    void windowsProgramAndPresets()
    {
        if (!cmb::canCrossBuildWindows() || QStandardPaths::findExecutable("wine").isEmpty())
            QSKIP("Needs MinGW and Wine");
        QTemporaryDir dir;
        const QString root = dir.filePath("game");
        QDir().mkpath(root);
        gui::MainWindow window;
        window.show();
        QStringList asked;
        auto answer = gui::OverwriteChoice::Cancel;
        window.askOverwrite = [&](const QString &path) {
            asked << QFileInfo(path).fileName();
            return answer;
        };
        QVERIFY(window.openFolder(root));
        QVERIFY(window.createStarterFile());

        // Someone else's presets file is protected, and stopping writes nothing at all.
        QFile own(root + "/CMakePresets.json");
        QVERIFY(own.open(QIODevice::WriteOnly));
        own.write("{\"version\": 3}");
        own.close();
        window.findChild<QCheckBox *>("presets")->setChecked(true);
        QVERIFY(!window.generate());
        QCOMPARE(asked, QStringList{"CMakePresets.json"});
        QVERIFY(!QFile::exists(root + "/CMakeLists.txt"));
        answer = gui::OverwriteChoice::BackupAndReplace;
        QVERIFY(window.generate());
        QCOMPARE(read(root + "/CMakePresets.json.bak"), "{\"version\": 3}");
        QVERIFY(read(root + "/CMakePresets.json").contains("windows-release"));
        QVERIFY(QFile::exists(root + "/cmake/windows-mingw.cmake"));
        asked.clear();
        QVERIFY(window.generate()); // our own files need no question
        QVERIFY(asked.isEmpty());

        auto *buildFor = window.findChild<QComboBox *>("buildFor");
        buildFor->setCurrentIndex(buildFor->findData("windows"));
        QVERIFY(!window.findChild<QComboBox *>("compiler")->isEnabled());
        QSignalSpy finished(window.runner(), &cmb::ProcessRunner::finished);
        QVERIFY(window.buildAndRun());
        QVERIFY(finished.wait(180000));
        auto *log = window.findChild<QPlainTextEdit *>("output");
        QVERIFY2(finished.last().at(0).toBool(), qPrintable(log->toPlainText()));
        QVERIFY(log->toPlainText().contains("Hello, world!"));
        QVERIFY(log->toPlainText().contains("with Wine"));
        QVERIFY2(!log->toPlainText().contains("MESA"), qPrintable(log->toPlainText()));
        QVERIFY(QFile::exists(root + "/build-windows/game.exe"));
        shot(window, "22-windows-run");

        cmb::Dependency threads;
        threads.name = "Threads";
        auto *libraries = window.findChild<gui::LibrariesPage *>();
        QSignalSpy looked(libraries, &gui::LibrariesPage::lookupFinished);
        libraries->add(threads);
        QVERIFY(looked.wait(60000));
        QVERIFY(looked.first().at(0).toBool());

        // Stop ends a program that Wine is running.
        QFile main(root + "/src/main.cpp");
        QVERIFY(main.open(QIODevice::WriteOnly));
        main.write("#include <cstdio>\n#include <windows.h>\nint main() { std::puts(\"looping\"); "
                   "std::fflush(stdout); for (;;) Sleep(50); }\n");
        main.close();
        finished.clear();
        QVERIFY(window.buildAndRun());
        QTRY_VERIFY_WITH_TIMEOUT(log->toPlainText().contains("looping"), 180000);
        window.stop();
        QVERIFY(finished.wait(15000));
        QTest::qWait(1000);
        QProcess list;
        list.start("pgrep", {"-f", "game\\.exe"});
        QVERIFY(list.waitForFinished());
        QCOMPARE(list.readAllStandardOutput(), QByteArray());
        QVERIFY(window.saveProject());
    }

    void beginnerFlow()
    {
        QTemporaryDir dir;
        const QString root = dir.filePath("My Game");
        QDir().mkpath(root);
        const QString cmakeLists = root + "/CMakeLists.txt";

        gui::MainWindow window;
        window.show();
        shot(window, "1-start");
        int asked = 0;
        auto answer = gui::OverwriteChoice::Cancel;
        window.askOverwrite = [&](const QString &) {
            ++asked;
            return answer;
        };

        QVERIFY(window.openFolder(root));
        auto *preview = window.findChild<QPlainTextEdit *>("preview");
        QCOMPARE(window.findChild<QLineEdit *>("name")->text(), "My_Game");

        // An empty folder gets a starter file on request.
        QVERIFY(window.createStarterFile());
        QVERIFY(QFile::exists(root + "/src/main.cpp"));
        // New projects pick up new files by default, so none are listed by name.
        auto *autoUpdate = window.findChild<QCheckBox *>("autoUpdate");
        QVERIFY(autoUpdate->isChecked());
        QVERIFY(preview->toPlainText().contains("GLOB_RECURSE"));
        autoUpdate->setChecked(false);
        QVERIFY(!preview->toPlainText().contains("GLOB_RECURSE"));
        QVERIFY(preview->toPlainText().contains("src/main.cpp"));

        // The output name follows the project name; edits show up in the preview.
        window.findChild<QLineEdit *>("name")->setText("Rocket");
        QVERIFY(preview->toPlainText().contains("add_executable(Rocket"));
        window.findChild<QComboBox *>("cxxStandard")->setCurrentIndex(4);
        QVERIFY(preview->toPlainText().contains("set(CMAKE_CXX_STANDARD 20)"));
        QVERIFY(window.isWindowModified());
        shot(window, "2-project");

        QVERIFY(window.generate());
        QCOMPARE(asked, 0);
        QVERIFY(read(cmakeLists).contains("add_executable(Rocket"));
        QVERIFY(QFile::exists(root + "/cmakebuilder.json"));
        QVERIFY(!window.isWindowModified());

        // Regenerating our own untouched file needs no question.
        window.findChild<QComboBox *>("cxxStandard")->setCurrentIndex(3);
        QVERIFY(window.generate());
        QCOMPARE(asked, 0);

        // A hand edit is protected: stop, then back up and replace.
        QFile file(cmakeLists);
        QVERIFY(file.open(QIODevice::Append));
        file.write("# mine\n");
        file.close();
        const QByteArray edited = read(cmakeLists);
        QVERIFY(!window.generate());
        QCOMPARE(asked, 1);
        QCOMPARE(read(cmakeLists), edited);
        answer = gui::OverwriteChoice::BackupAndReplace;
        QVERIFY(window.generate());
        QCOMPARE(read(cmakeLists + ".bak"), edited);
        QVERIFY(!read(cmakeLists).contains("# mine"));

        // Unticking a file on the Files page removes it from the output.
        auto *nav = window.findChild<QListWidget *>("nav");
        QFile extra(root + "/src/extra.cpp");
        QVERIFY(extra.open(QIODevice::WriteOnly));
        extra.close();
        QVERIFY(window.generate());
        nav->setCurrentRow(4);
        auto *files = window.findChild<QListWidget *>("files");
        const auto found = files->findItems("src/extra.cpp", Qt::MatchExactly);
        QCOMPARE(found.size(), 1);
        found.first()->setCheckState(Qt::Unchecked);
        QTRY_VERIFY(!preview->toPlainText().contains("extra.cpp"));
        shot(window, "3-files");

        // Manual mode starts from the files that were being built.
        window.findChild<QComboBox *>("mode")->setCurrentIndex(1);
        QCOMPARE(files->count(), 1);
        window.findChild<QComboBox *>("mode")->setCurrentIndex(0);
        QVERIFY(!preview->toPlainText().contains("GLOB_RECURSE")); // box stayed unticked

        window.findChild<QLineEdit *>("name")->setText("bad name");
        shot(window, "4-problems");
        window.showTopic("headerOnly");
        QVERIFY(window.findChild<QTreeWidget *>("guideTree")->currentItem()->text(0)
                    .startsWith("Header-only"));
        shot(window, "5-guide");

        // Leave clean so closing does not open a dialog.
        window.findChild<QLineEdit *>("name")->setText("Rocket");
        QVERIFY(window.saveProject());

        // ----- Build page ---------------------------------------------------
        QVERIFY(extra.remove());
        auto *log = window.findChild<QPlainTextEdit *>("output");
        QSignalSpy done(window.runner(), &cmb::ProcessRunner::finished);
        QVERIFY(window.generateAndBuild());
        QVERIFY(done.wait(120000));
        QVERIFY2(done.takeFirst().at(0).toBool(), qPrintable(log->toPlainText()));

        QVERIFY(window.buildAndRun());
        QVERIFY(done.wait(120000));
        QVERIFY2(done.takeFirst().at(0).toBool(), qPrintable(log->toPlainText()));
        QVERIFY2(log->toPlainText().contains("Hello, world!"), qPrintable(log->toPlainText()));
        shot(window, "6-build");

        // A new compile error is reported with a plain-English hint.
        QFile broken(root + "/src/main.cpp");
        QVERIFY(broken.open(QIODevice::WriteOnly));
        broken.write("#include \"missing.h\"\nint main() {}\n");
        broken.close();
        QVERIFY(window.build());
        QVERIFY(done.wait(120000));
        QVERIFY(!done.takeFirst().at(0).toBool());
        QVERIFY2(log->toPlainText().contains("Hint:"), qPrintable(log->toPlainText()));
        shot(window, "7-error");

        // Input typed in the app reaches the program, and Stop ends a stuck one.
        QVERIFY(broken.open(QIODevice::WriteOnly));
        broken.write("#include <iostream>\n#include <string>\nint main() {\n"
                     " std::string s; while (std::cin >> s) std::cout << \"echo \" << s << std::endl; }\n");
        broken.close();
        QVERIFY(window.buildAndRun());
        auto *input = window.findChild<QLineEdit *>("programInput");
        QTRY_VERIFY_WITH_TIMEOUT(log->toPlainText().contains("=== Run"), 120000);
        input->setText("abc");
        QTest::keyClick(input, Qt::Key_Return);
        QTRY_VERIFY2(log->toPlainText().contains("echo abc"), qPrintable(log->toPlainText()));
        window.stop();
        QTRY_VERIFY(!window.runner()->isRunning());
        QVERIFY(!log->toPlainText().contains("It did not work")); // Stop is not a failure
        done.clear();

        // Changing compiler asks before clearing the build folder.
        auto *compiler = window.findChild<QComboBox *>("compiler");
        if (compiler->count() > 2) {
            bool allow = false;
            int questions = 0;
            window.askClearCache = [&] {
                ++questions;
                return allow;
            };
            allow = true; // leaving "Default" may or may not need a question
            compiler->setCurrentIndex(1);
            QVERIFY(window.configure());
            QVERIFY(done.wait(120000));
            allow = false;
            questions = 0;
            compiler->setCurrentIndex(2);
            QVERIFY(!window.configure());
            QCOMPARE(questions, 1);
            allow = true;
            QVERIFY(window.configure());
            QVERIFY(done.wait(120000));
            QVERIFY2(done.last().at(0).toBool(), qPrintable(log->toPlainText()));
            QVERIFY(QFile::exists(root + "/cmakebuilder.user.json"));
        }

        // ----- Several targets ----------------------------------------------
        nav->setCurrentRow(2);
        auto *targets = window.findChild<QListWidget *>("targetList");
        QCOMPARE(targets->count(), 1);
        window.findChild<QPushButton *>("addLibrary")->click();
        QCOMPARE(targets->count(), 2);
        window.findChild<QLineEdit *>("output")->setText("engine_typed");
        QVERIFY(targets->item(1)->text().startsWith("engine_typed"));
        window.findChild<QLineEdit *>("output")->setText("mylib");
        QVERIFY(window.createStarterFile());
        QVERIFY(QFile::exists(root + "/mylib/mylib.cpp"));
        QVERIFY(QFile::exists(root + "/mylib/mylib.h"));

        // Link the program to the library and use it.
        targets->setCurrentRow(0);
        auto *links = window.findChild<QTreeWidget *>("linkList");
        links->topLevelItem(0)->setCheckState(0, Qt::Checked);
        QVERIFY(preview->toPlainText().contains("target_link_libraries(Rocket"));
        window.findChild<QPlainTextEdit *>("definitions")->setPlainText("-DBONUS=40\n\n");
        window.findChild<QComboBox *>("warnings")->setCurrentIndex(1);
        QVERIFY(preview->toPlainText().contains("BONUS=40"));
        QVERIFY(preview->toPlainText().contains("-Wall"));

        window.findChild<QPushButton *>("addProgram")->click();
        QVERIFY(window.createStarterFile());
        QVERIFY(QFile::exists(root + "/tool/main.cpp"));
        targets->setCurrentRow(0);
        shot(window, "8-targets");

        QVERIFY(broken.open(QIODevice::WriteOnly));
        broken.write("#include <iostream>\n#include \"mylib.h\"\n"
                     "int main() { std::cout << mylib_add(BONUS, 2) << std::endl; }\n");
        broken.close();
        nav->setCurrentRow(4);
        auto *fileTarget = window.findChild<QComboBox *>("fileTarget");
        QCOMPARE(fileTarget->count(), 3);
        QCOMPARE(files->count(), 1); // only the program's own file
        fileTarget->setCurrentIndex(1);
        QCOMPARE(files->count(), 2);
        shot(window, "9-files-library");

        done.clear();
        QVERIFY(window.generateAndBuild());
        QVERIFY(done.wait(120000));
        QVERIFY2(done.takeFirst().at(0).toBool(), qPrintable(log->toPlainText()));
        auto *program = window.findChild<QComboBox *>("program");
        QCOMPARE(program->count(), 2);
        QVERIFY(window.buildAndRun());
        QVERIFY(done.wait(120000));
        QVERIFY2(log->toPlainText().contains("42"), qPrintable(log->toPlainText()));
        done.clear();
        program->setCurrentIndex(1);
        QVERIFY(window.buildAndRun());
        QVERIFY(done.wait(120000));
        QVERIFY2(log->toPlainText().contains("Run tool"), qPrintable(log->toPlainText()));
        QVERIFY2(log->toPlainText().contains("Hello, world!"), qPrintable(log->toPlainText()));
        shot(window, "10-run-choice");

        // Removing the library also removes the link to it.
        nav->setCurrentRow(2);
        targets->setCurrentRow(1);
        window.findChild<QPushButton *>("removeTarget")->click();
        QCOMPARE(targets->count(), 2);
        QVERIFY(!preview->toPlainText().contains("target_link_libraries"));
        QVERIFY(window.saveProject());

        // Reopening restores the settings.
        gui::MainWindow again;
        QVERIFY(again.openFolder(root));
        QCOMPARE(again.findChild<QLineEdit *>("name")->text(), "Rocket");
        QVERIFY(!again.isWindowModified());
    }

    void switchesCommandsAndPackage()
    {
        QTemporaryDir dir;
        const QString root = dir.filePath("share");
        QDir().mkpath(root + "/assets");
        QFile asset(root + "/assets/level.txt");
        QVERIFY(asset.open(QIODevice::WriteOnly));
        asset.close();

        gui::MainWindow window;
        window.show();
        QVERIFY(window.openFolder(root));
        QVERIFY(window.createStarterFile());
        auto *preview = window.findChild<QPlainTextEdit *>("preview");

        window.findChild<QPushButton *>("addSwitch")->click();
        auto *switches = window.findChild<QTableWidget *>("switches");
        switches->item(0, 0)->setText("SHOW_FPS");
        switches->item(0, 1)->setText("Show frames per second");
        switches->item(0, 2)->setCheckState(Qt::Checked);
        QVERIFY(preview->toPlainText().contains(
            "option(SHOW_FPS \"Show frames per second\" ON)"));

        // Without packaging, the button explains what to do and starts nothing.
        QVERIFY(window.generate());
        QVERIFY(!window.makePackage());
        auto *log = window.findChild<QPlainTextEdit *>("output");
        QVERIFY(log->toPlainText().contains("Packaging is off"));

        auto *nav = window.findChild<QListWidget *>("nav");
        nav->setCurrentRow(1);
        QVERIFY(!window.findChild<QPlainTextEdit *>("packageFolders")->isEnabled());
        window.findChild<QCheckBox *>("package")->setChecked(true);
        window.findChild<QPlainTextEdit *>("packageFolders")->setPlainText("assets/\n\n");
        QVERIFY(preview->toPlainText().contains("install(DIRECTORY assets"));
        QCoreApplication::processEvents();
        for (QScrollArea *area : window.findChildren<QScrollArea *>())
            if (area->isAncestorOf(switches))
                area->ensureWidgetVisible(window.findChild<QPlainTextEdit *>("packageFiles"));
        shot(window, "24-switches-and-packaging");

        nav->setCurrentRow(2);
        QVERIFY(window.findChild<QCheckBox *>("inPackage")->isEnabled());
        auto *after = window.findChild<QPlainTextEdit *>("afterBuild");
        after->setPlainText("cmake -E touch after.txt");
        QVERIFY(preview->toPlainText().contains("POST_BUILD"));
        QCoreApplication::processEvents();
        for (QScrollArea *area : window.findChildren<QScrollArea *>())
            if (area->isAncestorOf(after))
                area->verticalScrollBar()->setValue(area->verticalScrollBar()->maximum());
        shot(window, "25-commands");

        QVERIFY(window.generate());
        QSignalSpy finished(window.runner(), &cmb::ProcessRunner::finished);
        QVERIFY(window.makePackage());
        QVERIFY(finished.wait(180000));
        QVERIFY2(finished.last().at(0).toBool(), qPrintable(log->toPlainText()));
        QVERIFY(log->toPlainText().contains("The package is in"));
        QVERIFY(QFile::exists(root + "/after.txt"));
        QCOMPARE(QDir(root + "/build/packages").entryList({"*.tar.gz"}, QDir::Files).size(), 1);
        shot(window, "26-package-made");

        // The switches and packaging survive saving and opening again.
        QVERIFY(window.saveProject());
        gui::MainWindow again;
        QVERIFY(again.openFolder(root));
        QCOMPARE(again.findChild<QTableWidget *>("switches")->item(0, 0)->text(), "SHOW_FPS");
        QVERIFY(again.findChild<QCheckBox *>("package")->isChecked());
        QVERIFY(!again.isWindowModified());

        window.findChild<QPushButton *>("removeSwitch")->click(); // nothing selected: no crash
        switches->setCurrentCell(0, 0);
        window.findChild<QPushButton *>("removeSwitch")->click();
        QVERIFY(!preview->toPlainText().contains("SHOW_FPS"));

        window.showTopic("switches");
        shot(window, "27-guide-switches");
    }

    void importingAnExistingFile()
    {
        QTemporaryDir dir;
        const QString root = dir.filePath("old");
        QDir().mkpath(root);
        const auto write = [&](const QString &name, const QByteArray &text) {
            QFile file(root + '/' + name);
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(text);
        };
        write("main.cpp", "int main() {}\n");
        const QByteArray original = "cmake_minimum_required(VERSION 3.16)\nproject(Old CXX)\n"
                                    "add_executable(old main.cpp)\n"
                                    "install(TARGETS old DESTINATION bin)\n";
        write("CMakeLists.txt", original);

        gui::MainWindow window;
        window.show();
        window.askImport = [] { return true; };
        QStringList kept;
        window.showImportReport = [&](const cmb::ImportResult &result) { kept = result.kept; };
        window.askOverwrite = [](const QString &) { return gui::OverwriteChoice::BackupAndReplace; };
        QVERIFY(window.openFolder(root));
        QCOMPARE(window.findChild<QLineEdit *>("name")->text(), "Old");
        QCOMPARE(kept, QStringList{"CMakeLists.txt line 4: install()"});
        QVERIFY(window.isWindowModified());
        QCOMPARE(read(root + "/CMakeLists.txt"), original); // reading writes nothing
        QVERIFY(!QFile::exists(root + "/cmakebuilder.json"));
        auto *after = window.findChild<QPlainTextEdit *>("keptAfter");
        QVERIFY(after->isVisible());
        QCoreApplication::processEvents(); // lay the page out before scrolling it
        for (QScrollArea *area : window.findChildren<QScrollArea *>())
            if (area->isAncestorOf(after))
                area->verticalScrollBar()->setValue(area->verticalScrollBar()->maximum());
        shot(window, "23-imported");
        after->appendPlainText("message(STATUS done)");
        auto *preview = window.findChild<QPlainTextEdit *>("preview");
        QVERIFY(preview->toPlainText().contains("message(STATUS done)"));

        QVERIFY(window.generate());
        QCOMPARE(read(root + "/CMakeLists.txt.bak"), original);
        QSignalSpy done(window.runner(), &cmb::ProcessRunner::finished);
        QVERIFY(window.build());
        QVERIFY(done.wait(120000));
        QVERIFY2(done.last().at(0).toBool(),
                 qPrintable(window.findChild<QPlainTextEdit *>("output")->toPlainText()));

        // A file that cannot be read changes nothing.
        write("CMakeLists.txt", "project(Broken\n");
        bool ok = true;
        window.showImportReport = [&](const cmb::ImportResult &result) { ok = result.ok; };
        QVERIFY(!window.importCMakeLists());
        QVERIFY(!ok);
        QCOMPARE(window.findChild<QLineEdit *>("name")->text(), "Old");
    }

    void outsideLibraries()
    {
        QTemporaryDir dir;
        const QString root = dir.filePath("libs");
        QDir().mkpath(root);
        gui::MainWindow window;
        window.show();
        QVERIFY(window.openFolder(root));
        QVERIFY(window.createStarterFile());
        auto *preview = window.findChild<QPlainTextEdit *>("preview");
        auto *nav = window.findChild<QListWidget *>("nav");
        nav->setCurrentRow(3);
        auto *page = window.findChild<gui::LibrariesPage *>();
        auto *list = window.findChild<QListWidget *>("dependencyList");
        QVERIFY(page->isVisible());

        // An installed package with no ready-made names: they are looked up.
        cmb::Dependency chosen;
        chosen.name = "fmt";
        page->chooseLibrary = [&](cmb::Dependency *out) {
            *out = chosen;
            return true;
        };
        const bool haveFmt = cmb::findCMakePackages(cmb::searchPrefixes()).contains("fmt");
        if (haveFmt) {
            QSignalSpy looked(page, &gui::LibrariesPage::lookupFinished);
            window.findChild<QPushButton *>("addDependency")->click();
            QVERIFY(looked.wait(60000));
            QVERIFY(looked.first().at(0).toBool());
            QCOMPARE(window.findChild<QLineEdit *>("depTargets")->text(), "fmt::fmt");
            QVERIFY(preview->toPlainText().contains("find_package(fmt REQUIRED)"));
            QVERIFY(preview->toPlainText().contains("PRIVATE fmt::fmt"));
            auto *found = window.findChild<QListWidget *>("foundTargets");
            QVERIFY(found->count() > 1);
            found->findItems("fmt::fmt", Qt::MatchExactly).first()->setCheckState(Qt::Unchecked);
            QVERIFY(!preview->toPlainText().contains("PRIVATE fmt::fmt"));
            found->findItems("fmt::fmt", Qt::MatchExactly).first()->setCheckState(Qt::Checked);
            // Adding it again does not list it twice.
            window.findChild<QPushButton *>("addDependency")->click();
            QCOMPARE(list->count(), 1);
            // Settings that do not apply to this kind are hidden.
            QVERIFY(!window.findChild<QLineEdit *>("depUrl")->isVisible());
            QVERIFY(window.findChild<QLineEdit *>("depComponents")->isVisible());
            shot(window, "11-libraries");

            // A package that is not there is reported, not silently accepted.
            chosen.name = "NoSuchPackageHere";
            window.findChild<QPushButton *>("addDependency")->click();
            QVERIFY(looked.wait(60000));
            QVERIFY(!looked.last().at(0).toBool());
            QVERIFY(window.findChild<QLabel *>("libraryNote")->text().contains("could not"));
            shot(window, "12-library-missing");
            window.findChild<QPushButton *>("removeDependency")->click();
            QCOMPARE(list->count(), 1);
        }

        const int before = list->count();
        window.findChild<QPushButton *>("addDownload")->click();
        QCOMPARE(list->count(), before + 1);
        window.findChild<QLineEdit *>("depName")->setText("fmtdl");
        window.findChild<QLineEdit *>("depUrl")->setText("https://example.invalid/fmt.git");
        window.findChild<QLineEdit *>("depTag")->setText("1.0");
        window.findChild<QLineEdit *>("depTargets")->setText("fmt::fmt");
        QVERIFY(preview->toPlainText().contains("FetchContent_MakeAvailable(fmtdl)"));
        QVERIFY(window.findChild<QLabel *>("libraryNote")->text().contains("downloads"));
        shot(window, "13-download");
        auto *users = window.findChild<QTreeWidget *>("userList");
        users->topLevelItem(0)->setCheckState(0, Qt::Unchecked);
        QVERIFY(!preview->toPlainText().contains("FetchContent"));

        // The Targets page lists it too.
        nav->setCurrentRow(2);
        auto *links = window.findChild<QTreeWidget *>("linkList");
        QCOMPARE(links->topLevelItemCount(), before + 1);
        links->topLevelItem(before)->setCheckState(0, Qt::Checked);
        QVERIFY(preview->toPlainText().contains("FetchContent"));
        shot(window, "14-target-uses");

        nav->setCurrentRow(3);
        window.findChild<QPushButton *>("addManual")->click();
        window.findChild<QPlainTextEdit *>("depLibraries")->setPlainText("m");
        QVERIFY(preview->toPlainText().contains("PRIVATE m"));
        shot(window, "15-by-hand");
        QVERIFY(window.saveProject());

        // ----- Per-system parts and presets ---------------------------------
        nav->setCurrentRow(2);
        auto *system = window.findChild<QComboBox *>("system");
        auto *systemLibraries = window.findChild<QPlainTextEdit *>("systemLibraries");
        systemLibraries->setPlainText("ws2_32");
        QVERIFY(preview->toPlainText().contains("if(WIN32)"));
        QVERIFY(preview->toPlainText().contains("ws2_32"));
        system->setCurrentIndex(1);
        QVERIFY(systemLibraries->toPlainText().isEmpty());
        QCOMPARE(system->itemText(0), "Windows (has settings)");
        system->setCurrentIndex(0);
        QCOMPARE(systemLibraries->toPlainText(), "ws2_32");
        for (QScrollArea *area : window.findChildren<QScrollArea *>())
            if (area->isAncestorOf(system))
                area->verticalScrollBar()->setValue(area->verticalScrollBar()->maximum());
        shot(window, "18-only-on");

        nav->setCurrentRow(4);
        auto *files = window.findChild<QListWidget *>("files");
        auto *onlyOn = window.findChild<QComboBox *>("onlyOn");
        QVERIFY(files->count() > 0);
        files->item(files->count() - 1)->setSelected(true);
        onlyOn->setCurrentIndex(3);
        emit onlyOn->activated(3);
        QVERIFY(preview->toPlainText().contains("CMAKE_SYSTEM_NAME STREQUAL \"Linux\""));
        QVERIFY(files->item(files->count() - 1)->text().endsWith("(Linux only)"));
        shot(window, "19-linux-only-file");
        files->item(files->count() - 1)->setSelected(true);
        emit onlyOn->activated(1); // the box is at rest, so nothing happens
        onlyOn->setCurrentIndex(1);
        emit onlyOn->activated(1);
        QVERIFY(!files->item(files->count() - 1)->text().contains("only"));

        nav->setCurrentRow(1);
        window.findChild<QCheckBox *>("presets")->setChecked(true);
        window.findChild<QLineEdit *>("name")->setText("Rocket");
        shot(window, "20-presets");
        nav->setCurrentRow(3);
        auto *depSystem = window.findChild<QComboBox *>("depSystem");
        depSystem->setCurrentIndex(1);
        users->topLevelItem(0)->setCheckState(0, Qt::Checked);
        QVERIFY(preview->toPlainText().contains("# Only on Windows."));
        shot(window, "21-library-system");

        gui::LibraryDialog dialog;
        dialog.show();
        auto *choices = dialog.findChild<QListWidget *>("libraryChoices");
        QVERIFY(choices->count() > static_cast<int>(cmb::libraryCatalog().size()));
        const QString folder = qEnvironmentVariable("CMB_SCREENSHOTS");
        if (!folder.isEmpty())
            dialog.grab().save(folder + "/16-dialog.png");
        dialog.findChild<QLineEdit *>("librarySearch")->setText("vulkan");
        int shown = 0;
        for (int i = 0; i < choices->count(); ++i)
            shown += !choices->item(i)->isHidden();
        QVERIFY(shown >= 1);
        if (!folder.isEmpty())
            dialog.grab().save(folder + "/17-dialog-search.png");
    }
};

QTEST_MAIN(GuiTest)
#include "test_gui.moc"
