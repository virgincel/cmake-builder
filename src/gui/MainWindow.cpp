#include "gui/MainWindow.h"

#include "core/CMakeFileWriter.h"
#include "core/Generator.h"
#include "core/Presets.h"
#include "gui/BuildPage.h"
#include "gui/CMakeHighlighter.h"
#include "gui/FilesPage.h"
#include "gui/GuidePage.h"
#include "gui/LibrariesPage.h"
#include "gui/ProjectPage.h"
#include "gui/TargetsPage.h"
#include "gui/Widgets.h"

#include <QAction>
#include <QApplication>
#include <QCloseEvent>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QListWidget>
#include <QMenuBar>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollBar>
#include <QStandardPaths>
#include <QSplitter>
#include <QStackedWidget>
#include <QStatusBar>
#include <QStyle>
#include <QToolBar>
#include <QVBoxLayout>

namespace gui {

MainWindow::MainWindow(QWidget *parent) : QMainWindow(parent)
{
    m_openAction = m_stopAction = nullptr;
    const ShowTopic show = [this](const QString &id) { showTopic(id); };

    askOverwrite = [this](const QString &path) {
        const QString name = QFileInfo(path).fileName();
        QMessageBox box(QMessageBox::Warning, "Replace " + name + '?',
                        "This folder already has a " + name + " that was written or changed "
                        "by hand:\n\n" + QDir::toNativeSeparators(path)
                            + "\n\nReplacing it loses those changes unless you keep a backup.",
                        QMessageBox::NoButton, this);
        auto *backup = box.addButton("Back up and replace", QMessageBox::AcceptRole);
        auto *replace = box.addButton("Replace without backup", QMessageBox::DestructiveRole);
        auto *stop = box.addButton("Stop", QMessageBox::RejectRole);
        box.setDefaultButton(backup);
        box.setEscapeButton(stop);
        box.exec();
        if (box.clickedButton() == backup)
            return OverwriteChoice::BackupAndReplace;
        if (box.clickedButton() == replace)
            return OverwriteChoice::Replace;
        return OverwriteChoice::Cancel;
    };

    askClearCache = [this] {
        return QMessageBox::question(
                   this, "Start the build folder over?",
                   "The build folder was set up with a different compiler, generator or "
                   "location.\n\nClear CMake's saved settings inside the build folder and continue? "
                   "Your source files are not touched.",
                   QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Yes)
               == QMessageBox::Yes;
    };

    askImport = [this] {
        QMessageBox box(QMessageBox::Question, "Read the CMakeLists.txt?",
                        "This folder has a CMakeLists.txt. Should the app read it and fill in "
                        "the settings from it?\n\nNothing is changed on disk until you press "
                        "Generate.",
                        QMessageBox::NoButton, this);
        auto *yes = box.addButton("Read it", QMessageBox::AcceptRole);
        box.addButton("Do not read it", QMessageBox::RejectRole);
        box.setDefaultButton(yes);
        box.exec();
        return box.clickedButton() == yes;
    };

    showImportReport = [this](const cmb::ImportResult &result) {
        QString text;
        if (!result.ok) {
            text = result.error + "\n\nThe file was left unchanged.";
        } else {
            text = "The settings were read from CMakeLists.txt. Check the preview before you "
                   "generate. Comments and layout of the old file are not all carried over, so "
                   "keep the backup the app offers.\n";
            if (!result.notes.isEmpty())
                text += "\nPlease note:\n• " + result.notes.join("\n• ") + '\n';
            if (!result.kept.isEmpty())
                text += "\nThese have no setting here. They are copied into the new file as they "
                        "are (see the Project page):\n• "
                        + result.kept.join("\n• ") + '\n';
        }
        QDialog dialog(this);
        dialog.setWindowTitle(result.ok ? "CMakeLists.txt was read" : "Could not read it");
        auto *layout = new QVBoxLayout(&dialog);
        auto *view = new QPlainTextEdit(text);
        view->setReadOnly(true);
        layout->addWidget(view);
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok);
        connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        layout->addWidget(buttons);
        dialog.resize(560, 380);
        dialog.exec();
    };

    // Actions
    auto *open = new QAction(style()->standardIcon(QStyle::SP_DirOpenIcon),
                             "Open or create project…", this);
    open->setShortcut(QKeySequence::Open);
    m_saveAction = new QAction(style()->standardIcon(QStyle::SP_DialogSaveButton),
                               "Save settings", this);
    m_saveAction->setShortcut(QKeySequence::Save);
    m_generateAction = new QAction(style()->standardIcon(QStyle::SP_DialogApplyButton),
                                   "Generate CMakeLists.txt", this);
    m_generateAction->setShortcut(QKeySequence("Ctrl+G"));
    m_importAction = new QAction("Read CMakeLists.txt again…", this);
    m_importAction->setObjectName("import");
    connect(m_importAction, &QAction::triggered, this, [this] {
        if (askImport())
            importCMakeLists();
    });
    connect(open, &QAction::triggered, this, &MainWindow::chooseFolder);
    connect(m_saveAction, &QAction::triggered, this, [this] { saveProject(); });
    connect(m_generateAction, &QAction::triggered, this, [this] { generate(); });

    QMenu *file = menuBar()->addMenu("&File");
    file->addAction(open);
    file->addAction(m_saveAction);
    file->addAction(m_generateAction);
    file->addAction(m_importAction);
    file->addSeparator();
    file->addAction("Quit", QKeySequence::Quit, this, &QWidget::close);
    m_openAction = open;

    QMenu *buildMenu = menuBar()->addMenu("&Build");
    QToolBar *buildBar = addToolBar("Build");
    buildBar->setMovable(false);
    buildBar->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    const auto buildAction = [&](QStyle::StandardPixmap icon, const QString &text,
                                 const QString &keys, const QString &tip, auto method) {
        auto *action = new QAction(style()->standardIcon(icon), text, this);
        action->setObjectName(text);
        action->setShortcut(QKeySequence(keys));
        action->setToolTip(tip);
        connect(action, &QAction::triggered, this, method);
        buildMenu->addAction(action);
        buildBar->addAction(action);
        m_buildActions << action;
    };
    buildAction(QStyle::SP_FileDialogDetailedView, "Configure", "Ctrl+Shift+C",
                "Let CMake prepare the build folder", &MainWindow::configure);
    buildAction(QStyle::SP_ArrowRight, "Build", "Ctrl+B",
                "Compile using the CMakeLists.txt on disk", &MainWindow::build);
    buildAction(QStyle::SP_MediaPlay, "Build and Run", "F5", "Compile, then start your program",
                &MainWindow::buildAndRun);
    buildAction(QStyle::SP_DialogApplyButton, "Generate + Build", "Ctrl+Shift+B",
                "Write CMakeLists.txt, then compile", &MainWindow::generateAndBuild);
    buildAction(QStyle::SP_DriveFDIcon, "Make package", QString(),
                "Build, then put the program into one archive to give to others",
                &MainWindow::makePackage);
    buildAction(QStyle::SP_DialogResetButton, "Clean", QString(),
                "Delete compiled files so everything is built again", &MainWindow::clean);
    m_stopAction = new QAction(style()->standardIcon(QStyle::SP_MediaStop), "Stop", this);
    m_stopAction->setObjectName("Stop");
    m_stopAction->setShortcut(QKeySequence("Shift+F5"));
    connect(m_stopAction, &QAction::triggered, this, &MainWindow::stop);
    buildMenu->addAction(m_stopAction);
    buildBar->addAction(m_stopAction);

    QMenu *help = menuBar()->addMenu("&Help");
    help->addAction("Feature guide", QKeySequence::HelpContents, this,
                    [this] { goTo(GuideTab); });
    help->addAction("About Qt", qApp, &QApplication::aboutQt);

    QToolBar *bar = addToolBar("Main");
    bar->setMovable(false);
    bar->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    bar->addAction(open);
    bar->addAction(m_saveAction);
    bar->addAction(m_generateAction);
    // File actions on the first row, build actions on the second.
    insertToolBar(buildBar, bar);
    insertToolBarBreak(buildBar);

    // Navigation and pages
    m_nav = new QListWidget;
    m_nav->setObjectName("nav");
    m_nav->addItems({"Start", "1. Project", "2. Targets", "3. Libraries", "4. Files", "5. Build",
                    "Feature guide"});
    m_nav->setFixedWidth(150);
    m_nav->setSpacing(4);

    auto *welcome = new QWidget;
    auto *welcomeLayout = new QVBoxLayout(welcome);
    welcomeLayout->addStretch();
    auto *title = new QLabel("<h1>CMake Builder</h1>");
    title->setAlignment(Qt::AlignCenter);
    welcomeLayout->addWidget(title);
    auto *intro = new QLabel("Make a CMakeLists.txt without writing CMake.\n\n"
                             "1. Choose your project folder (it may be empty).\n"
                             "2. Check the Project, Targets and Files pages.\n"
                             "3. Press Generate + Build, then Build and Run.");
    intro->setAlignment(Qt::AlignCenter);
    intro->setWordWrap(true);
    welcomeLayout->addWidget(intro);
    auto *start = new QPushButton("Choose a project folder…");
    connect(start, &QPushButton::clicked, this, &MainWindow::chooseFolder);
    welcomeLayout->addWidget(start, 0, Qt::AlignCenter);
    auto *learn = new QPushButton("What is CMake?");
    learn->setFlat(true);
    connect(learn, &QPushButton::clicked, this, [this] { showTopic("cmake"); });
    welcomeLayout->addWidget(learn, 0, Qt::AlignCenter);
    welcomeLayout->addStretch();

    m_projectPage = new ProjectPage(&m_project, show);
    m_targetsPage = new TargetsPage(&m_project, &m_current, show);
    m_filesPage = new FilesPage(&m_project, &m_current, show);
    m_buildPage = new BuildPage(&m_build, show);
    m_librariesPage = new LibrariesPage(&m_project, &m_current, &m_build, show);
    m_guidePage = new GuidePage;
    m_pages = new QStackedWidget;
    m_pages->addWidget(welcome);
    m_pages->addWidget(m_projectPage);
    m_pages->addWidget(m_targetsPage);
    m_pages->addWidget(m_librariesPage);
    m_pages->addWidget(m_filesPage);
    m_pages->addWidget(m_buildPage);
    m_pages->addWidget(m_guidePage);

    // Preview and problems
    auto *side = new QSplitter(Qt::Vertical);
    auto *previewBox = new QWidget;
    auto *previewLayout = new QVBoxLayout(previewBox);
    previewLayout->setContentsMargins(0, 0, 0, 0);
    previewLayout->addWidget(new QLabel("<b>Preview of CMakeLists.txt</b>"));
    m_previewView = new QPlainTextEdit;
    m_previewView->setObjectName("preview");
    m_previewView->setReadOnly(true);
    m_previewView->setLineWrapMode(QPlainTextEdit::NoWrap);
    m_previewView->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    new CMakeHighlighter(m_previewView->document());
    previewLayout->addWidget(m_previewView);
    side->addWidget(previewBox);
    auto *problemBox = new QWidget;
    auto *problemLayout = new QVBoxLayout(problemBox);
    problemLayout->setContentsMargins(0, 0, 0, 0);
    problemLayout->addWidget(new QLabel("<b>Problems</b> (double-click for help)"));
    m_problems = new QListWidget;
    m_problems->setObjectName("problems");
    m_problems->setWordWrap(true);
    m_problems->setResizeMode(QListView::Adjust);
    problemLayout->addWidget(m_problems);
    side->addWidget(problemBox);
    side->setStretchFactor(0, 4);
    side->setStretchFactor(1, 1);
    side->setSizes({500, 140});
    m_side = side;

    auto *splitter = new QSplitter;
    splitter->addWidget(m_pages);
    splitter->addWidget(m_side);
    splitter->setStretchFactor(0, 1);
    splitter->setStretchFactor(1, 1);
    splitter->setChildrenCollapsible(false);

    auto *central = new QWidget;
    auto *layout = new QHBoxLayout(central);
    layout->addWidget(m_nav);
    layout->addWidget(splitter, 1);
    setCentralWidget(central);
    resize(1180, 760);
    splitter->setSizes({500, 500});

    connect(m_nav, &QListWidget::currentRowChanged, this, &MainWindow::goTo);
    connect(m_projectPage, &ProjectPage::changed, this, [this] { refresh(false); });
    connect(m_targetsPage, &TargetsPage::changed, this, [this] { refresh(false); });
    connect(m_targetsPage, &TargetsPage::targetsChanged, this, [this] {
        refresh(true);
        m_filesPage->load();
    });
    connect(m_librariesPage, &LibrariesPage::changed, this, [this] { refresh(false); });
    connect(m_filesPage, &FilesPage::targetSelected, this, [this] { refresh(false); });
    connect(m_filesPage, &FilesPage::changed, this, [this] { refresh(true); });
    connect(m_filesPage, &FilesPage::starterRequested, this, [this] { createStarterFile(); });
    connect(m_buildPage, &BuildPage::changed, this, &MainWindow::saveBuildSettings);
    connect(m_buildPage, &BuildPage::inputEntered, &m_runner, &cmb::ProcessRunner::sendInput);
    connect(&m_runner, &cmb::ProcessRunner::output, this, [this](const QString &text) {
        if (!m_runningProgram)
            m_log = (m_log + text).right(200000);
        m_buildPage->append(text);
    });
    connect(&m_runner, &cmb::ProcessRunner::finished, this, &MainWindow::jobFinished);
    connect(m_problems, &QListWidget::itemActivated, this, [this](QListWidgetItem *item) {
        const QString topic = item->data(Qt::UserRole).toString();
        if (!topic.isEmpty())
            showTopic(topic);
    });

    m_nav->setCurrentRow(Welcome);
    goTo(Welcome);
    refresh(false);
}

void MainWindow::goTo(int page)
{
    if (page < 0)
        return;
    // The project pages need an open folder.
    if (m_root.isEmpty() && page != Welcome && page != GuideTab) {
        statusBar()->showMessage("Choose a project folder first.", 4000);
        page = Welcome;
    }
    // These list the targets or libraries, which may have been edited on another page.
    if (page == TargetsTab && !m_root.isEmpty())
        m_targetsPage->load();
    if (page == LibrariesTab && !m_root.isEmpty())
        m_librariesPage->load();
    if (page == FilesTab && !m_root.isEmpty()) {
        m_filesPage->load();
        m_filesPage->showFiles(m_files.at(m_current));
    }
    m_nav->setCurrentRow(page);
    m_pages->setCurrentIndex(page);
    m_side->setVisible(page == ProjectTab || page == TargetsTab || page == LibrariesTab
                       || page == FilesTab);
}

void MainWindow::showTopic(const QString &id)
{
    m_guidePage->showTopic(id);
    goTo(GuideTab);
}

void MainWindow::chooseFolder()
{
    const QString folder = QFileDialog::getExistingDirectory(
        this, "Choose your project folder (you can create a new one)",
        m_root.isEmpty() ? QDir::homePath() : m_root);
    if (!folder.isEmpty())
        openFolder(folder);
}

bool MainWindow::openFolder(const QString &folder)
{
    if (m_runner.isRunning()) {
        statusBar()->showMessage("Press Stop before opening another project.", 5000);
        return false;
    }
    if (!maybeSave())
        return false;
    const QDir dir(folder);
    if (!dir.exists()) {
        QMessageBox::warning(this, "Cannot open", "That folder does not exist.");
        return false;
    }
    // Searching all of these would take minutes and is never what the user wants.
    if (dir.isRoot() || dir.canonicalPath() == QDir(QDir::homePath()).canonicalPath()) {
        QMessageBox::warning(this, "Choose a project folder",
                             "Pick a folder that holds just one project, not your whole home "
                             "folder or drive.");
        return false;
    }

    const QString root = dir.absolutePath();
    const QString projectFile = QDir(root).filePath(cmb::kProjectFileName);
    cmb::Project loaded;
    const bool existing = QFileInfo::exists(projectFile);
    if (existing) {
        QString error;
        if (!cmb::Project::load(projectFile, &loaded, &error)) {
            QMessageBox::critical(this, "Cannot open project",
                                  QStringLiteral("%1 could not be read. It was left unchanged."
                                                 "\n\n%2").arg(cmb::kProjectFileName, error));
            return false;
        }
    } else {
        loaded = cmb::Project::defaultsForFolder(root);
    }

    m_root = root;
    m_project = loaded;
    m_current = 0;
    m_savedState = QJsonDocument(loaded.toJson()).toJson(); // nothing changed yet
    m_filesPage->setRoot(root);
    m_librariesPage->reset();
    m_librariesPage->setRoot(root);
    QFile userFile(QDir(root).filePath(cmb::kUserFileName));
    m_build = userFile.open(QIODevice::ReadOnly)
                  ? cmb::BuildSettings::fromJson(
                        QJsonDocument::fromJson(userFile.readAll()).object())
                  : cmb::BuildSettings();
    m_buildPage->load();
    m_buildPage->clearOutput();
    m_projectPage->load();
    refresh(true);
    m_targetsPage->load();
    m_librariesPage->load();
    m_filesPage->load();
    m_filesPage->showFiles(m_files.at(m_current));
    goTo(ProjectTab);

    const QString cmakeLists = QDir(root).filePath("CMakeLists.txt");
    if (!existing && QFileInfo::exists(cmakeLists) && askImport() && importCMakeLists())
        return true;
    if (cmb::inspectExisting(cmakeLists, m_preview) == cmb::ExistingFile::Foreign)
        statusBar()->showMessage("This folder has a hand-written CMakeLists.txt. It will not be "
                                 "replaced without asking you.", 15000);
    else
        statusBar()->showMessage(existing ? "Project opened." : "New project settings created.",
                                 4000);
    return true;
}

void MainWindow::refresh(bool rescan)
{
    const bool open = !m_root.isEmpty();
    m_saveAction->setEnabled(open);
    m_problems->clear();
    updateActions();
    if (!open) {
        updateTitle();
        return;
    }
    if (rescan)
        m_files = cmb::resolveAll(m_project, m_root);
    // Redrawn even without a rescan: the starter button depends on the project type.
    m_filesPage->showFiles(m_files.at(m_current));
    m_buildPage->setPrograms(m_project);

    m_preview = cmb::generateCMakeLists(m_project, m_files);
    if (m_previewView->toPlainText() != m_preview) {
        const int scroll = m_previewView->verticalScrollBar()->value();
        m_previewView->setPlainText(m_preview);
        m_previewView->verticalScrollBar()->setValue(scroll);
    }

    m_issues = cmb::validate(m_project, m_files, m_root);
    for (const cmb::Issue &issue : std::as_const(m_issues)) {
        const bool error = issue.severity == cmb::Severity::Error;
        auto *item = new QListWidgetItem(
            style()->standardIcon(error ? QStyle::SP_MessageBoxCritical
                                        : QStyle::SP_MessageBoxWarning),
            (error ? "Error: " : "Warning: ") + issue.message, m_problems);
        item->setData(Qt::UserRole, issue.topic);
    }
    if (m_issues.isEmpty())
        m_problems->addItem("No problems found.");
    updateTitle();
}

bool MainWindow::isDirty() const
{
    return !m_root.isEmpty() && QJsonDocument(m_project.toJson()).toJson() != m_savedState;
}

void MainWindow::updateTitle()
{
    setWindowTitle(m_root.isEmpty() ? QStringLiteral("CMake Builder")
                                    : QStringLiteral("%1[*] - CMake Builder")
                                          .arg(QDir::toNativeSeparators(m_root)));
    setWindowModified(isDirty());
}

bool MainWindow::importCMakeLists()
{
    if (m_root.isEmpty() || m_runner.isRunning())
        return false;
    const cmb::ImportResult result = cmb::importCMakeLists(m_root);
    if (!result.ok) {
        showImportReport(result);
        return false;
    }
    cmb::Project imported = result.project;
    imported.writePresets = m_project.writePresets;
    m_project = imported;
    m_current = 0;
    m_librariesPage->reset(); // a look-up still running belongs to the old list
    m_projectPage->load();
    refresh(true);
    m_targetsPage->load();
    m_librariesPage->load();
    m_filesPage->load();
    m_filesPage->showFiles(m_files.at(m_current));
    goTo(ProjectTab);
    statusBar()->showMessage("CMakeLists.txt was read. Nothing has been written yet.", 15000);
    showImportReport(result);
    return true;
}

bool MainWindow::saveProject()
{
    if (m_root.isEmpty())
        return false;
    QString error;
    if (!m_project.save(QDir(m_root).filePath(cmb::kProjectFileName), &error)) {
        QMessageBox::critical(this, "Could not save", error);
        return false;
    }
    m_savedState = QJsonDocument(m_project.toJson()).toJson();
    updateTitle();
    statusBar()->showMessage("Settings saved.", 3000);
    return true;
}

bool MainWindow::maybeSave()
{
    if (!isDirty())
        return true;
    const auto answer = QMessageBox::question(
        this, "Save settings?", "Save the changes to this project's settings?",
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
    if (answer == QMessageBox::Save)
        return saveProject();
    return answer == QMessageBox::Discard;
}

void MainWindow::updateActions()
{
    const bool ready = !m_root.isEmpty() && !m_runner.isRunning();
    m_generateAction->setEnabled(ready);
    m_importAction->setEnabled(ready);
    for (QAction *action : std::as_const(m_buildActions))
        action->setEnabled(ready);
    if (m_openAction)
        m_openAction->setEnabled(!m_runner.isRunning());
    m_stopAction->setEnabled(m_runner.isRunning());
}

void MainWindow::saveBuildSettings()
{
    if (m_root.isEmpty())
        return;
    QString error;
    const QString json = QString::fromUtf8(QJsonDocument(m_build.toJson()).toJson());
    if (!cmb::writeTextFile(QDir(m_root).filePath(cmb::kUserFileName), json, &error))
        statusBar()->showMessage("Could not save the build settings: " + error, 8000);
}

bool MainWindow::configure() { return startJob(Goal::Configure); }
bool MainWindow::build() { return startJob(Goal::Build); }
bool MainWindow::buildAndRun() { return startJob(Goal::Run); }

bool MainWindow::generateAndBuild()
{
    return !m_runner.isRunning() && generate() && startJob(Goal::Build);
}

bool MainWindow::makePackage() { return startJob(Goal::Package); }

bool MainWindow::clean()
{
    if (m_root.isEmpty() || m_runner.isRunning())
        return false;
    goTo(BuildTab);
    m_buildPage->clearOutput();
    if (cmb::cacheState(m_project, m_build, m_root) == cmb::CacheState::Missing) {
        m_buildPage->append("There is nothing to clean: the project has not been built.\n");
        return false;
    }
    m_log.clear();
    m_runningProgram = false;
    m_runner.start({{"Clean", "cmake", cmb::cleanArguments(m_build, m_root), m_root, {}, {}}});
    m_buildPage->setRunning(m_runner.isRunning());
    updateActions();
    return true;
}

void MainWindow::stop() { m_runner.stop(); }

bool MainWindow::startJob(Goal goal)
{
    if (m_root.isEmpty() || m_runner.isRunning())
        return false;
    goTo(BuildTab);
    m_buildPage->clearOutput();
    m_log.clear();
    m_runningProgram = false;

    if (!QFileInfo::exists(QDir(m_root).filePath("CMakeLists.txt"))) {
        m_buildPage->append("There is no CMakeLists.txt yet. Press \"Generate + Build\".\n");
        return false;
    }
    if (cmb::inspectExisting(QDir(m_root).filePath("CMakeLists.txt"), m_preview)
        == cmb::ExistingFile::OursUnmodified)
        m_buildPage->append("Note: your settings have changed since CMakeLists.txt was written. "
                            "Press \"Generate + Build\" to use them.\n");

    if (goal == Goal::Package) {
        if (!m_project.package) {
            m_buildPage->append("Packaging is off. Tick \"Let this project be packaged\" on the "
                                "Project page, then press \"Generate + Build\".\n");
            return false;
        }
        if (m_build.buildType != "Release")
            m_buildPage->append("Tip: choose the Release build type for a copy you give away.\n");
    }

    for (const cmb::Dependency &d : std::as_const(m_project.dependencies))
        if (d.kind == cmb::DependencyKind::Fetch && m_project.isUsed(d.id))
            m_buildPage->append("Note: \"" + d.name + "\" is downloaded from " + d.url
                                + " if the build folder does not have it yet.\n");

    if (m_build.forWindows()) {
        QString error;
        if (!cmb::canCrossBuildWindows()) {
            m_buildPage->append("The MinGW compiler was not found. Set \"Build for\" to this "
                                "computer.\n");
            return false;
        }
        if (!writeToolchain(&error)) {
            m_buildPage->append(error + '\n');
            return false;
        }
        m_buildPage->append("Building a Windows program in the build-windows folder. Libraries "
                            "installed for Linux cannot be used for it.\n");
    }

    cmb::CacheState state = cmb::cacheState(m_project, m_build, m_root);
    if (state == cmb::CacheState::Conflict) {
        QString error;
        if (!askClearCache()) {
            m_buildPage->append("Stopped. The build folder was left as it was.\n");
            return false;
        }
        if (!cmb::clearCache(m_root, &error, m_build.folder())) {
            m_buildPage->append(error + '\n');
            return false;
        }
        state = cmb::CacheState::Missing;
    }

    // The job keeps its own copies, so edits made while it runs cannot change it.
    const cmb::Project project = m_project;
    const cmb::BuildSettings settings = m_build;
    const QString root = m_root;
    QList<cmb::Step> steps;
    if (goal == Goal::Configure || state != cmb::CacheState::Current) {
        steps.append({"Configure", "cmake", cmb::configureArguments(project, settings, root), root,
                      [project, settings, root](cmb::Step &) {
                          cmb::requestTargetInfo(root, settings.folder());
                          cmb::writeStamp(project, settings, root, false);
                          return true;
                      },
                      [project, settings, root](bool ok) {
                          cmb::writeStamp(project, settings, root, ok);
                      }});
    }
    if (goal != Goal::Configure)
        steps.append({"Build (" + settings.buildType + ")", "cmake",
                      cmb::buildArguments(settings, root), root,
                      [root, folder = settings.folder()](cmb::Step &) {
                          return cmb::requestTargetInfo(root, folder);
                      }, {}});
    if (goal == Goal::Run) {
        // Which program to start is only known once it has been configured and built.
        steps.append({"Run", QString(), {}, root,
                      [this, project, settings, root](cmb::Step &step) {
                          m_runningProgram = true;
                          // The chosen program, else the first one.
                          QString wanted;
                          for (const cmb::Target &t : project.targets)
                              if (t.type == cmb::TargetType::Executable
                                  && (wanted.isEmpty() || t.id == settings.runTarget))
                                  wanted = t.name;
                          step.program = cmb::findProgram(root, wanted, settings.buildType,
                                                          settings.folder());
                          if (step.program.isEmpty()) {
                              m_buildPage->append(
                                  wanted.isEmpty()
                                      ? "\nThe build worked, but there is no program to run: "
                                        "this project only builds libraries.\n"
                                      : "\nThe build worked, but the chosen program was not "
                                        "found. Press \"Generate + Build\" first.\n");
                              return false;
                          }
                          step.title = "Run " + QFileInfo(step.program).fileName();
                          step.arguments = QProcess::splitCommand(settings.runArguments);
                          if (settings.forWindows()) {
                              const QString wine = QStandardPaths::findExecutable("wine");
                              if (wine.isEmpty()) {
                                  m_buildPage->append("\nThe Windows program is ready: "
                                                      + step.program
                                                      + "\nWine is not installed, so it cannot "
                                                        "be started here.\n");
                                  return false;
                              }
                              step.title += " with Wine";
                              step.arguments.prepend(step.program);
                              step.program = wine;
                              // Keeps Wine's and the graphics driver's chatter out of the output.
                              step.environment
                                  = {"WINEDEBUG=-all", "EGL_LOG_LEVEL=fatal", "LIBGL_DEBUG=quiet"};
                          }
                          return true;
                      },
                      {}});
    }
    if (goal == Goal::Package) {
        const QString config = root + '/' + settings.folder() + "/CPackConfig.cmake";
        const QString output = cmb::packageFolder(settings, root);
        steps.append({"Make package", "cpack", cmb::packageArguments(settings, root), root,
                      [this, config](cmb::Step &) {
                          if (QFileInfo::exists(config))
                              return true;
                          m_buildPage->append("\nThe CMakeLists.txt on disk has no packaging. "
                                              "Press \"Generate + Build\" first.\n");
                          return false;
                      },
                      [this, output](bool ok) {
                          if (ok)
                              m_buildPage->append("\nThe package is in "
                                                  + QDir::toNativeSeparators(output) + '\n');
                      }});
    }
    saveBuildSettings();
    m_runner.start(steps);
    m_buildPage->setRunning(m_runner.isRunning());
    updateActions();
    return true;
}

void MainWindow::jobFinished(bool success)
{
    if (success) {
        m_buildPage->append("\nFinished successfully.\n");
    } else if (!m_runningProgram && !m_runner.wasStopped()) {
        const QStringList advice = cmb::explainErrors(m_log);
        m_buildPage->append("\nIt did not work. The messages above say why.\n");
        for (const QString &line : advice)
            m_buildPage->append("Hint: " + line + '\n');
    }
    m_buildPage->setRunning(false);
    updateActions();
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    if (maybeSave()) {
        m_runner.stop();
        event->accept();
    } else {
        event->ignore();
    }
}

bool MainWindow::generate()
{
    if (m_root.isEmpty())
        return false;
    refresh(true); // files may have changed on disk since the last look
    if (cmb::hasErrors(m_issues)) {
        QStringList errors;
        for (const cmb::Issue &issue : std::as_const(m_issues))
            if (issue.severity == cmb::Severity::Error)
                errors << "• " + issue.message;
        QMessageBox::warning(this, "Fix these first", errors.join("\n\n"));
        return false;
    }

    QList<QPair<QString, QString>> outputs{
        {QDir(m_root).filePath("CMakeLists.txt"), m_preview}};
    if (m_project.writePresets)
        outputs.append({QDir(m_root).filePath(cmb::kPresetsFileName), cmb::presetsText()});

    // Every question is asked before anything is written, so Stop changes nothing.
    QStringList keep, replace;
    for (const auto &[path, text] : std::as_const(outputs)) {
        if (cmb::inspectExisting(path, text) != cmb::ExistingFile::Foreign)
            continue;
        const OverwriteChoice choice = askOverwrite(path);
        if (choice == OverwriteChoice::Cancel) {
            statusBar()->showMessage("Stopped. Nothing was changed.", 5000);
            return false;
        }
        if (choice == OverwriteChoice::BackupAndReplace)
            keep << path;
    }

    QString error;
    QStringList backups;
    for (const QString &path : std::as_const(keep)) {
        QString backup;
        if (!cmb::backupFile(path, &backup, &error)) {
            QMessageBox::critical(this, "Backup failed",
                                  "Your file was not replaced.\n\n" + error);
            return false;
        }
        backups << QFileInfo(backup).fileName();
    }
    // The Windows presets point at the toolchain file.
    if (m_project.writePresets && !writeToolchain(&error)) {
        QMessageBox::critical(this, "Could not write the toolchain file", error);
        return false;
    }
    for (const auto &[path, text] : std::as_const(outputs)) {
        if (cmb::inspectExisting(path, text) != cmb::ExistingFile::Identical
            && !cmb::writeTextFile(path, text, &error)) {
            QMessageBox::critical(this, "Could not write " + QFileInfo(path).fileName(), error);
            return false;
        }
    }
    if (!saveProject())
        return false;
    statusBar()->showMessage(
        backups.isEmpty() ? QStringLiteral("CMakeLists.txt is ready.")
                          : "CMakeLists.txt is ready. Old files saved as " + backups.join(", ")
                                + '.',
        10000);
    return true;
}

bool MainWindow::writeToolchain(QString *error)
{
    const QString path = QDir(m_root).filePath(cmb::kToolchainPath);
    const QString text = cmb::windowsToolchainText();
    // A file the user edited is theirs: it is used as it is.
    const cmb::ExistingFile existing = cmb::inspectExisting(path, text);
    if (existing == cmb::ExistingFile::Identical || existing == cmb::ExistingFile::Foreign)
        return true;
    if (!QDir().mkpath(QFileInfo(path).path())) {
        *error = "The folder for " + path + " could not be created.";
        return false;
    }
    return cmb::writeTextFile(path, text, error);
}

bool MainWindow::createStarterFile()
{
    if (m_root.isEmpty())
        return false;
    cmb::Target &t = m_project.targets[m_current];
    const bool cOnly = m_project.useC && !m_project.useCxx;
    const bool program = t.type == cmb::TargetType::Executable;
    const QString ext = cOnly ? "c" : "cpp";
    // Place it where it will be found.
    QString folder = QDir(m_root).filePath("src");
    if (t.sourceMode != cmb::SourceMode::Manual && !t.sourceFolders.contains(".")
        && !t.sourceFolders.contains("src") && !t.sourceFolders.isEmpty())
        folder = QDir(m_root).absoluteFilePath(t.sourceFolders.first());

    // Names inside the code cannot have . + - in them.
    QString function = t.name;
    function.replace(QRegularExpression("[^A-Za-z0-9_]"), "_");
    function += "_add";
    QList<QPair<QString, QString>> files; // path, contents
    if (program) {
        files.append(
            {folder + "/main." + ext,
             cOnly ? QStringLiteral("#include <stdio.h>\n\nint main(void)\n{\n"
                                    "    puts(\"Hello, world!\");\n    return 0;\n}\n")
                   : QStringLiteral("#include <iostream>\n\nint main()\n{\n"
                                    "    std::cout << \"Hello, world!\\n\";\n}\n")});
    } else {
        // A library needs a header, so that whatever uses it knows what is inside.
        files.append({folder + '/' + t.name + ".h",
                      "#pragma once\n\nint " + function + "(int a, int b);\n"});
        files.append({folder + '/' + t.name + '.' + ext,
                      "#include \"" + t.name + ".h\"\n\nint " + function
                          + "(int a, int b)\n{\n    return a + b;\n}\n"});
    }

    for (const auto &[path, code] : std::as_const(files)) {
        if (QFileInfo::exists(path)) {
            statusBar()->showMessage("That file already exists, so it was left alone.", 5000);
        } else {
            QString error;
            if (!QDir().mkpath(folder) || !cmb::writeTextFile(path, code, &error)) {
                QMessageBox::critical(this, "Could not create the file", error);
                return false;
            }
        }
        const QString relative = cmb::toProjectPath(m_root, path);
        if (t.sourceMode == cmb::SourceMode::Manual && !t.manualFiles.contains(relative))
            t.manualFiles << relative;
        t.excludedFiles.removeAll(relative);
    }
    refresh(true);
    return true;
}

} // namespace gui
