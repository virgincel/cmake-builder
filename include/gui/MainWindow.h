#pragma once

#include "core/Build.h"
#include "core/Importer.h"
#include "core/ProcessRunner.h"
#include "core/Project.h"
#include "core/Scanner.h"
#include "core/Validator.h"

#include <QMainWindow>

#include <functional>

class QAction;
class QListWidget;
class QPlainTextEdit;
class QSplitter;
class QStackedWidget;

namespace gui {

class BuildPage;
class FilesPage;
class GuidePage;
class LibrariesPage;
class ProjectPage;
class TargetsPage;

enum class OverwriteChoice { BackupAndReplace, Replace, Cancel };

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);

    bool openFolder(const QString &folder);
    bool generate(); // writes CMakeLists.txt, asking first if that would lose edits
    bool saveProject();
    bool createStarterFile();
    // Replaces the settings with what the folder's CMakeLists.txt says. Writes nothing.
    bool importCMakeLists();

    // Each returns false if nothing was started. Progress appears on the Build page.
    bool configure();
    bool build();
    bool buildAndRun();
    bool generateAndBuild();
    bool makePackage(); // builds, then lets CPack put the result into an archive
    bool clean();
    void stop();
    cmb::ProcessRunner *runner() { return &m_runner; }
    void showTopic(const QString &id);

    // Tests replace this to answer the question without a dialog.
    std::function<OverwriteChoice(const QString &path)> askOverwrite;
    std::function<bool()> askClearCache; // true = clear the build folder's saved settings
    std::function<bool()> askImport;     // true = read the CMakeLists.txt that is there
    std::function<void(const cmb::ImportResult &)> showImportReport;

protected:
    void closeEvent(QCloseEvent *event) override;

private:
    enum Page { Welcome, ProjectTab, TargetsTab, LibrariesTab, FilesTab, BuildTab, GuideTab };
    enum class Goal { Configure, Build, Run, Package };

    void chooseFolder();
    bool startJob(Goal goal);
    void jobFinished(bool success);
    void saveBuildSettings();
    bool writeToolchain(QString *error);
    void updateActions();
    void refresh(bool rescan);
    void goTo(int page);
    bool maybeSave(); // false when the user cancels
    void updateTitle();
    bool isDirty() const;

    cmb::Project m_project;
    QList<cmb::FileSet> m_files; // one per target
    int m_current = 0;           // target being edited
    QList<cmb::Issue> m_issues;
    QString m_root;
    QString m_preview;
    QByteArray m_savedState;

    QListWidget *m_nav;
    QStackedWidget *m_pages;
    cmb::BuildSettings m_build;
    cmb::ProcessRunner m_runner;
    QString m_log;          // output of the current job, searched for known errors
    bool m_runningProgram = false;
    ProjectPage *m_projectPage;
    TargetsPage *m_targetsPage;
    BuildPage *m_buildPage;
    FilesPage *m_filesPage;
    GuidePage *m_guidePage;
    LibrariesPage *m_librariesPage;
    QWidget *m_side;
    QPlainTextEdit *m_previewView;
    QListWidget *m_problems;
    QAction *m_saveAction, *m_generateAction, *m_openAction, *m_stopAction, *m_importAction;
    QList<QAction *> m_buildActions;
};

} // namespace gui
