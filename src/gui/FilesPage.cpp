#include "gui/FilesPage.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QScrollBar>
#include <QSplitter>
#include <QVBoxLayout>

namespace gui {
namespace {

QString systemNote(cmb::System system)
{
    return system == cmb::System::Windows ? QStringLiteral("  (Windows only)")
           : system == cmb::System::Linux ? QStringLiteral("  (Linux only)")
                                          : QString();
}

} // namespace

FilesPage::FilesPage(cmb::Project *project, int *current, const ShowTopic &show, QWidget *parent)
    : QWidget(parent), m_project(project), m_current(current)
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);

    m_targetRow = new QWidget;
    auto *targetLayout = new QHBoxLayout(m_targetRow);
    targetLayout->setContentsMargins(0, 0, 0, 0);
    targetLayout->addWidget(new QLabel("Files of:"));
    m_target = new QComboBox;
    m_target->setObjectName("fileTarget");
    targetLayout->addWidget(m_target, 1);
    targetLayout->addWidget(helpButton("multipleTargets", show, m_targetRow));
    layout->addWidget(m_targetRow);
    connect(m_target, &QComboBox::currentIndexChanged, this, [this](int index) {
        if (m_loading || index < 0)
            return;
        *m_current = index;
        load();
        emit targetSelected();
    });

    auto *modeRow = new QHBoxLayout;
    m_mode = new QComboBox;
    m_mode->setObjectName("mode");
    m_mode->addItems({"Automatic: find all my source files (recommended)",
                      "Manual: I pick each file"});
    modeRow->addWidget(m_mode, 1);
    modeRow->addWidget(helpButton("sources", show, this));
    layout->addLayout(modeRow);
    m_auto = new QCheckBox("Pick up new files without generating again");
    m_auto->setObjectName("autoUpdate");
    layout->addWidget(m_auto);
    m_modeHint = hint(QString(), this);
    layout->addWidget(m_modeHint);

    auto *splitter = new QSplitter(Qt::Vertical, this);
    layout->addWidget(splitter, 1);

    const auto buttons = [](QVBoxLayout *box, std::initializer_list<QPushButton *> list) {
        auto *row = new QHBoxLayout;
        for (QPushButton *button : list)
            row->addWidget(button);
        row->addStretch();
        box->addLayout(row);
    };

    m_folderBox = new QGroupBox("Folders to search (\".\" means the whole project)");
    auto *folderLayout = new QVBoxLayout(m_folderBox);
    m_folders = new QListWidget;
    m_folders->setObjectName("folders");
    m_folders->setMinimumHeight(40);
    folderLayout->addWidget(m_folders);
    auto *addSource = new QPushButton("Add folder…");
    auto *removeSource = new QPushButton("Remove");
    buttons(folderLayout, {addSource, removeSource});
    splitter->addWidget(m_folderBox);

    auto *fileBox = new QGroupBox("Files");
    auto *fileLayout = new QVBoxLayout(fileBox);
    m_summary = new QLabel;
    m_summary->setWordWrap(true);
    // Room for two lines: a splitter does not allow for wrapped text by itself.
    m_summary->setMinimumHeight(2 * m_summary->fontMetrics().lineSpacing());
    fileLayout->addWidget(m_summary);
    m_files = new QListWidget;
    m_files->setObjectName("files");
    m_files->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_files->setMinimumHeight(60);
    fileLayout->addWidget(m_files);
    m_addFiles = new QPushButton("Add files…");
    m_removeFiles = new QPushButton("Remove selected");
    auto *rescan = new QPushButton("Search again");
    m_starter = new QPushButton("Create a starter file");
    buttons(fileLayout, {m_addFiles, m_removeFiles, rescan, m_starter});
    auto *systemRow = new QHBoxLayout;
    systemRow->addWidget(new QLabel("Build the selected files or folders on:"));
    m_system = new QComboBox;
    m_system->setObjectName("onlyOn");
    // The first entry is what the box shows at rest; choosing another one applies it.
    m_system->addItems({"Choose…", "Every system", "Windows only", "Linux only"});
    systemRow->addWidget(m_system, 1);
    systemRow->addWidget(helpButton("platforms", show, fileBox));
    fileLayout->addLayout(systemRow);
    splitter->addWidget(fileBox);

    auto *includeBox = new QGroupBox("Include folders (where #include looks)");
    auto *includeLayout = new QVBoxLayout(includeBox);
    m_includes = new QListWidget;
    m_includes->setObjectName("includes");
    m_includes->setMinimumHeight(40);
    includeLayout->addWidget(m_includes);
    auto *addInclude = new QPushButton("Add folder…");
    auto *removeInclude = new QPushButton("Remove");
    auto *includeRow = new QHBoxLayout;
    includeRow->addWidget(addInclude);
    includeRow->addWidget(removeInclude);
    includeRow->addStretch();
    includeRow->addWidget(helpButton("includes", show, includeBox));
    includeLayout->addLayout(includeRow);
    splitter->addWidget(includeBox);
    splitter->setStretchFactor(0, 1);
    splitter->setStretchFactor(1, 4);
    splitter->setStretchFactor(2, 1);

    connect(m_mode, &QComboBox::currentIndexChanged, this, &FilesPage::storeMode);
    connect(m_auto, &QCheckBox::toggled, this, &FilesPage::storeMode);
    connect(m_files, &QListWidget::itemChanged, this, &FilesPage::itemToggled);
    connect(addSource, &QPushButton::clicked, this,
            [this] { addFolder(target().sourceFolders); });
    connect(removeSource, &QPushButton::clicked, this,
            [this] { removeSelected(m_folders, target().sourceFolders); });
    connect(addInclude, &QPushButton::clicked, this,
            [this] { addFolder(target().includeDirs); });
    connect(removeInclude, &QPushButton::clicked, this,
            [this] { removeSelected(m_includes, target().includeDirs); });
    connect(m_addFiles, &QPushButton::clicked, this, &FilesPage::addFiles);
    connect(m_removeFiles, &QPushButton::clicked, this,
            [this] { removeSelected(m_files, target().manualFiles); });
    connect(rescan, &QPushButton::clicked, this, &FilesPage::changed);
    connect(m_starter, &QPushButton::clicked, this, &FilesPage::starterRequested);
    connect(m_system, &QComboBox::activated, this, &FilesPage::setSystem);
    // Only one of the two lists has a selection, so it is clear what the choice applies to.
    m_folders->setSelectionMode(QAbstractItemView::ExtendedSelection);
    connect(m_folders, &QListWidget::itemSelectionChanged, this, [this] {
        if (!m_folders->selectedItems().isEmpty())
            m_files->clearSelection();
    });
    connect(m_files, &QListWidget::itemSelectionChanged, this, [this] {
        if (!m_files->selectedItems().isEmpty())
            m_folders->clearSelection();
    });
}

void FilesPage::storeMode()
{
    if (m_loading)
        return;
    cmb::Target &t = target();
    const auto mode = m_mode->currentIndex() == 1 ? cmb::SourceMode::Manual
                      : m_auto->isChecked()       ? cmb::SourceMode::Glob
                                                  : cmb::SourceMode::ScanList;
    // Switching to manual starts from what was being built, not from nothing.
    if (mode == cmb::SourceMode::Manual && t.manualFiles.isEmpty()) {
        const cmb::FileSet set = cmb::resolveTarget(*m_project, *m_current, m_root);
        t.manualFiles = set.sources + set.headers;
        // Folders do not exist in manual mode, so their choice moves to the files.
        for (const QString &file : std::as_const(t.manualFiles))
            if (t.systemOf(file) != cmb::System::Any)
                t.onlyOn.insert(file, t.systemOf(file));
    }
    t.sourceMode = mode;
    updateMode();
    emit changed();
}

void FilesPage::load()
{
    m_loading = true;
    m_target->clear();
    for (const cmb::Target &each : std::as_const(m_project->targets))
        m_target->addItem(each.name);
    m_target->setCurrentIndex(*m_current);
    m_targetRow->setVisible(m_project->targets.size() > 1);
    const cmb::Target &t = target();
    m_mode->setCurrentIndex(t.sourceMode == cmb::SourceMode::Manual ? 1 : 0);
    m_auto->setChecked(t.sourceMode != cmb::SourceMode::ScanList);
    m_folders->clear();
    for (const QString &folder : t.sourceFolders) {
        auto *item = new QListWidgetItem(folder + systemNote(t.onlyOn.value(folder)), m_folders);
        item->setData(Qt::UserRole, folder);
    }
    m_includes->clear();
    m_includes->addItems(t.includeDirs);
    m_loading = false;
    updateMode();
}

void FilesPage::updateMode()
{
    const auto mode = target().sourceMode;
    const bool manual = mode == cmb::SourceMode::Manual;
    m_folderBox->setVisible(!manual);
    m_auto->setVisible(!manual);
    m_addFiles->setVisible(manual);
    m_removeFiles->setVisible(manual);
    switch (mode) {
    case cmb::SourceMode::ScanList:
        m_modeHint->setText("Every file found is written into CMakeLists.txt. After adding or "
                            "removing files, press Generate again.");
        break;
    case cmb::SourceMode::Glob:
        m_modeHint->setText("Add, delete or rename files and just build. Generate again only "
                            "after changing settings here. Any stray source file in these "
                            "folders gets built too.");
        break;
    case cmb::SourceMode::Manual:
        m_modeHint->setText("Only the files below are built.");
        break;
    }
}

void FilesPage::showFiles(const cmb::FileSet &set)
{
    m_loading = true;
    const cmb::Target &t = target();
    const bool manual = t.sourceMode == cmb::SourceMode::Manual;
    const int scroll = m_files->verticalScrollBar()->value();
    m_files->clear();
    for (const QString &file : set.found) {
        auto *item = new QListWidgetItem(file + systemNote(t.systemOf(file)), m_files);
        item->setData(Qt::UserRole, file);
        if (!manual) {
            item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
            item->setCheckState(t.excludedFiles.contains(file) ? Qt::Unchecked : Qt::Checked);
        }
        if (set.missing.contains(file)) {
            item->setText(file + "  (missing)");
            item->setForeground(Qt::red);
        }
    }
    const QString count = QStringLiteral("%1 source file(s) and %2 header(s) will be used.")
                              .arg(set.sources.size())
                              .arg(set.headers.size());
    m_summary->setText(manual ? count : count + " Untick a file to leave it out.");
    m_starter->setVisible(set.sources.isEmpty() && t.type != cmb::TargetType::HeaderOnly);
    m_files->doItemsLayout(); // the scroll bar needs its new range first
    m_files->verticalScrollBar()->setValue(scroll);
    m_loading = false;
}

void FilesPage::itemToggled(QListWidgetItem *item)
{
    if (m_loading || target().sourceMode == cmb::SourceMode::Manual)
        return;
    const QString file = item->data(Qt::UserRole).toString();
    QStringList &excluded = target().excludedFiles;
    if (item->checkState() == Qt::Unchecked) {
        if (!excluded.contains(file))
            excluded << file;
    } else {
        excluded.removeAll(file);
    }
    // The list is rebuilt in response, so wait until Qt has finished with this item.
    QMetaObject::invokeMethod(this, &FilesPage::changed, Qt::QueuedConnection);
}

void FilesPage::addFolder(QStringList &list)
{
    const QString picked = QFileDialog::getExistingDirectory(this, "Choose a folder", m_root);
    if (picked.isEmpty())
        return;
    const QString path = cmb::toProjectPath(m_root, picked);
    if (list.contains(path))
        return;
    list << path;
    load();
    emit changed();
}

void FilesPage::removeSelected(QListWidget *widget, QStringList &list)
{
    const auto selected = widget->selectedItems();
    if (selected.isEmpty())
        return;
    for (QListWidgetItem *item : selected) {
        const QVariant file = item->data(Qt::UserRole); // set on file rows only
        const QString path = file.isValid() ? file.toString() : item->text();
        list.removeAll(path);
        if (widget != m_includes)
            target().onlyOn.remove(path);
    }
    load();
    emit changed();
}

void FilesPage::setSystem()
{
    const int choice = m_system->currentIndex();
    m_system->setCurrentIndex(0);
    if (choice == 0)
        return;
    const auto system = static_cast<cmb::System>(choice - 1);
    cmb::Target &t = target();
    QStringList folders, files;
    for (const QListWidgetItem *item : m_folders->selectedItems())
        folders << item->data(Qt::UserRole).toString();
    for (const QListWidgetItem *item : m_files->selectedItems())
        files << item->data(Qt::UserRole).toString();
    folders.removeAll("."); // the whole project cannot belong to one system
    for (const QString &path : folders + files) {
        t.onlyOn.remove(path);
        if (system != cmb::System::Any)
            t.onlyOn.insert(path, system);
    }
    // A file cannot be freed from its folder's choice; say so instead of doing nothing.
    bool stuck = false;
    for (const QString &file : std::as_const(files))
        stuck |= system == cmb::System::Any && t.systemOf(file) != cmb::System::Any;
    if (folders.isEmpty() && files.isEmpty())
        m_modeHint->setText("Select files or folders first. The whole project (\".\") cannot "
                            "be limited to one system.");
    else if (stuck)
        m_modeHint->setText("That file follows its folder. Change the folder instead.");
    else
        updateMode();
    if (folders.isEmpty() && files.isEmpty())
        return;
    if (!folders.isEmpty())
        load();
    emit changed();
}

void FilesPage::addFiles()
{
    const QStringList picked = QFileDialog::getOpenFileNames(
        this, "Choose source files", m_root,
        "C and C++ files (*.c *.cpp *.cc *.cxx *.h *.hpp *.hh *.hxx *.inl *.ipp *.tpp)");
    bool added = false;
    for (const QString &file : picked) {
        const QString path = cmb::toProjectPath(m_root, file);
        if (!target().manualFiles.contains(path)) {
            target().manualFiles << path;
            added = true;
        }
    }
    if (added)
        emit changed();
}

} // namespace gui
