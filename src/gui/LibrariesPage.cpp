#include "gui/LibrariesPage.h"
#include "core/CMakeFileWriter.h"
#include "core/Presets.h"
#include "core/Scanner.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QScrollBar>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace gui {
namespace {

QStringList words(const QString &text)
{
    return text.split(' ', Qt::SkipEmptyParts);
}

QStringList lines(const QPlainTextEdit *edit)
{
    QStringList out;
    for (const QString &line : edit->toPlainText().split('\n'))
        if (!line.trimmed().isEmpty())
            out << QDir::fromNativeSeparators(line.trimmed());
    return out;
}

} // namespace

LibraryDialog::LibraryDialog(QWidget *parent) : QDialog(parent)
{
    setWindowTitle("Add a library");
    resize(640, 520);
    auto *layout = new QVBoxLayout(this);
    auto *search = new QLineEdit;
    search->setObjectName("librarySearch");
    search->setPlaceholderText("Search, for example: vulkan, llvm, json");
    search->setClearButtonEnabled(true);
    layout->addWidget(search);
    m_list = new QListWidget;
    m_list->setObjectName("libraryChoices");
    layout->addWidget(m_list);
    layout->addWidget(hint("\"Use the installed copy\" needs the library on this computer. "
                           "\"Download it\" fetches its source code when CMake configures.",
                           this));

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
    m_use = buttons->addButton("Use the installed copy", QDialogButtonBox::ActionRole);
    m_download = buttons->addButton("Download it", QDialogButtonBox::ActionRole);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(m_use, &QPushButton::clicked, this, [this] { choose(false); });
    connect(m_download, &QPushButton::clicked, this, [this] { choose(true); });
    connect(m_list, &QListWidget::currentRowChanged, this, &LibraryDialog::updateButtons);
    connect(m_list, &QListWidget::itemDoubleClicked, this,
            [this] { choose(!m_use->isEnabled()); });
    connect(search, &QLineEdit::textChanged, this, &LibraryDialog::filter);

    const QStringList prefixes = cmb::searchPrefixes();
    const QStringList packages = cmb::findCMakePackages(prefixes);
    QStringList listed;
    for (const cmb::CatalogEntry &entry : cmb::libraryCatalog()) {
        Choice choice{entry.installed, entry.download};
        const bool installed = cmb::isInstalled(entry, prefixes, packages);
        QString text = entry.title + "  —  " + entry.about;
        if (installed) {
            text += "  (installed)";
            listed << entry.installed.name;
        } else if (!entry.installed.name.isEmpty()) {
            text += "  (not found here)";
        }
        addChoice(text, choice);
    }
    for (const QString &name : packages) {
        if (listed.contains(name))
            continue;
        Choice choice;
        choice.installed.name = name;
        addChoice(name + "  —  installed package", choice);
    }
    for (const QString &module : cmb::findPkgConfigModules()) {
        Choice choice;
        choice.installed.kind = cmb::DependencyKind::PkgConfig;
        choice.installed.name = module;
        addChoice(module + "  —  installed (pkg-config)", choice);
    }
    updateButtons();
}

void LibraryDialog::addChoice(const QString &text, const Choice &choice)
{
    auto *item = new QListWidgetItem(text, m_list);
    item->setData(Qt::UserRole, m_choices.size());
    m_choices << choice;
}

void LibraryDialog::filter(const QString &text)
{
    for (int i = 0; i < m_list->count(); ++i)
        m_list->item(i)->setHidden(!m_list->item(i)->text().contains(text, Qt::CaseInsensitive));
    if (m_list->currentItem() && m_list->currentItem()->isHidden())
        m_list->setCurrentRow(-1);
    updateButtons();
}

void LibraryDialog::updateButtons()
{
    const QListWidgetItem *item = m_list->currentItem();
    const Choice choice = item ? m_choices.at(item->data(Qt::UserRole).toInt()) : Choice();
    m_use->setEnabled(!choice.installed.name.isEmpty());
    m_download->setEnabled(!choice.download.name.isEmpty());
}

void LibraryDialog::choose(bool download)
{
    const QListWidgetItem *item = m_list->currentItem();
    if (!item)
        return;
    const Choice &choice = m_choices.at(item->data(Qt::UserRole).toInt());
    m_chosen = download ? choice.download : choice.installed;
    if (!m_chosen.name.isEmpty())
        accept();
}

LibrariesPage::LibrariesPage(cmb::Project *project, const int *currentTarget,
                             const cmb::BuildSettings *build, const ShowTopic &show,
                             QWidget *parent)
    : QWidget(parent), m_project(project), m_currentTarget(currentTarget), m_build(build)
{
    chooseLibrary = [this](cmb::Dependency *out) {
        LibraryDialog dialog(this);
        if (dialog.exec() != QDialog::Accepted)
            return false;
        *out = dialog.chosen();
        return true;
    };

    auto *content = new QWidget;
    auto *layout = new QVBoxLayout(content);

    auto *listBox = new QGroupBox("Outside libraries (made by other people)", content);
    auto *listLayout = new QVBoxLayout(listBox);
    m_list = new QListWidget;
    m_list->setObjectName("dependencyList");
    m_list->setMaximumHeight(75);
    listLayout->addWidget(m_list);
    auto *row = new QHBoxLayout;
    auto *addButton = new QPushButton("Add library…");
    addButton->setObjectName("addDependency");
    m_remove = new QPushButton("Remove");
    m_remove->setObjectName("removeDependency");
    row->addWidget(addButton);
    row->addWidget(m_remove);
    row->addStretch();
    row->addWidget(helpButton("findPackage", show, listBox));
    listLayout->addLayout(row);
    // Two rows, so the buttons fit a narrow window.
    auto *otherRow = new QHBoxLayout;
    auto *addDownload = new QPushButton("Download from an address");
    addDownload->setObjectName("addDownload");
    auto *addManual = new QPushButton("Add files by hand");
    addManual->setObjectName("addManual");
    otherRow->addWidget(addDownload);
    otherRow->addWidget(addManual);
    otherRow->addStretch();
    listLayout->addLayout(otherRow);
    layout->addWidget(listBox);

    m_note = new QLabel;
    m_note->setObjectName("libraryNote");
    m_note->setWordWrap(true);
    layout->addWidget(m_note);

    m_usersBox = new QGroupBox("Who uses it", content);
    auto *usersLayout = new QVBoxLayout(m_usersBox);
    m_users = new QTreeWidget;
    m_users->setObjectName("userList");
    m_users->setColumnCount(2);
    m_users->setHeaderHidden(true);
    m_users->setRootIsDecorated(false);
    m_users->setSelectionMode(QAbstractItemView::NoSelection);
    m_users->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_users->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_users->header()->setStretchLastSection(false);
    m_users->setMaximumHeight(60);
    usersLayout->addWidget(m_users);
    layout->addWidget(m_usersBox);

    m_settingsBox = new QGroupBox("Details", content);
    m_form = new QFormLayout(m_settingsBox);
    m_form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    m_form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    const auto line = [](const char *name, const QString &placeholder) {
        auto *edit = new QLineEdit;
        edit->setObjectName(name);
        edit->setPlaceholderText(placeholder);
        return edit;
    };
    m_name = line("depName", "Name");
    m_version = line("depVersion", "Optional: the oldest version that will do");
    m_components = line("depComponents", "Optional parts, separated by spaces");
    m_url = line("depUrl", "https://github.com/…/….git or a .tar.gz / .zip");
    m_tag = line("depTag", "Version tag, branch or commit");
    m_targets = line("depTargets", "For example: fmt::fmt");
    addHelpRow(m_form, "Name", m_name, "findPackage", show);
    m_system = new QComboBox;
    m_system->setObjectName("depSystem");
    m_system->addItems({"Every system", "Windows only", "Linux only"}); // order of cmb::System
    addHelpRow(m_form, "Use on", m_system, "platforms", show);
    addHelpRow(m_form, "Download from", m_url, "fetchContent", show);
    addHelpRow(m_form, "Version to download", m_tag, "fetchContent", show);
    addHelpRow(m_form, "Oldest version", m_version, "findPackage", show);
    addHelpRow(m_form, "Components", m_components, "findPackage", show);
    addHelpRow(m_form, "Link these", m_targets, "linkNames", show);

    auto *found = new QWidget;
    auto *foundLayout = new QVBoxLayout(found);
    foundLayout->setContentsMargins(0, 0, 0, 0);
    m_lookUpButton = new QPushButton("Look up what it offers");
    m_lookUpButton->setObjectName("lookUp");
    m_foundList = new QListWidget;
    m_foundList->setObjectName("foundTargets");
    m_foundList->setMaximumHeight(110);
    foundLayout->addWidget(m_lookUpButton, 0, Qt::AlignLeft);
    foundLayout->addWidget(m_foundList);
    m_form->addRow("", found);

    const auto pathRow = [&](QPlainTextEdit *&edit, const char *name, const QString &placeholder,
                             const QString &button, bool folder) {
        auto *widget = new QWidget;
        auto *box = new QVBoxLayout(widget);
        box->setContentsMargins(0, 0, 0, 0);
        edit = new QPlainTextEdit;
        edit->setObjectName(name);
        edit->setPlaceholderText(placeholder);
        edit->setMaximumHeight(60);
        edit->setTabChangesFocus(true);
        auto *browse = new QPushButton(button);
        box->addWidget(edit);
        box->addWidget(browse, 0, Qt::AlignLeft);
        connect(browse, &QPushButton::clicked, this, [this, edit, folder] {
            const QString path = folder
                ? QFileDialog::getExistingDirectory(this, "Choose the header folder", m_root)
                : QFileDialog::getOpenFileName(this, "Choose the library file", m_root);
            // Inside the project it is stored relative, so it works on other computers.
            if (!path.isEmpty())
                edit->appendPlainText(cmb::toProjectPath(m_root, path));
        });
        return widget;
    };
    m_includeRow = pathRow(m_includes, "depIncludes", "Folders holding its headers, one per line",
                           "Choose folder…", true);
    m_libraryRow = pathRow(m_libraries, "depLibraries",
                           "Library files or system library names, one per line", "Choose file…",
                           false);
    addHelpRow(m_form, "Header folders", m_includeRow, "manualLibrary", show);
    addHelpRow(m_form, "Library files", m_libraryRow, "manualLibrary", show);
    layout->addWidget(m_settingsBox);
    layout->addStretch();

    auto *scroll = new QScrollArea(this);
    scroll->setWidget(content);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->addWidget(scroll);

    connect(addButton, &QPushButton::clicked, this, [this] {
        cmb::Dependency dependency;
        if (chooseLibrary(&dependency))
            add(dependency);
    });
    connect(addDownload, &QPushButton::clicked, this, [this] {
        cmb::Dependency dependency;
        dependency.kind = cmb::DependencyKind::Fetch;
        dependency.name = "download";
        add(dependency);
    });
    connect(addManual, &QPushButton::clicked, this, [this] {
        cmb::Dependency dependency;
        dependency.kind = cmb::DependencyKind::Manual;
        dependency.name = "external";
        add(dependency);
    });
    connect(m_remove, &QPushButton::clicked, this, &LibrariesPage::remove);
    connect(m_lookUpButton, &QPushButton::clicked, this, &LibrariesPage::lookUp);
    connect(m_list, &QListWidget::currentRowChanged, this, [this](int index) {
        if (m_loading)
            return;
        m_selected = index;
        loadSelected();
    });
    for (QLineEdit *edit : {m_name, m_version, m_components, m_url, m_tag, m_targets})
        connect(edit, &QLineEdit::textChanged, this, &LibrariesPage::store);
    connect(m_includes, &QPlainTextEdit::textChanged, this, &LibrariesPage::store);
    connect(m_system, &QComboBox::currentIndexChanged, this, &LibrariesPage::store);
    connect(m_libraries, &QPlainTextEdit::textChanged, this, &LibrariesPage::store);
    connect(m_users, &QTreeWidget::itemChanged, this, &LibrariesPage::storeUsers);
    connect(m_foundList, &QListWidget::itemChanged, this, &LibrariesPage::storeFound);
}

LibrariesPage::~LibrariesPage() { stopLookup(); }

cmb::Dependency *LibrariesPage::selected()
{
    if (m_selected < 0 || m_selected >= m_project->dependencies.size())
        return nullptr;
    return &m_project->dependencies[m_selected];
}

QString LibrariesPage::listText(const cmb::Dependency &d) const
{
    static const char *kinds[] = {"installed", "installed, pkg-config", "downloaded", "by hand"};
    return d.name + "  (" + kinds[static_cast<int>(d.kind)] + ')';
}

void LibrariesPage::reset()
{
    stopLookup();
    m_found.clear();
    m_selected = -1;
}

void LibrariesPage::load()
{
    m_loading = true;
    m_list->clear();
    for (const cmb::Dependency &d : std::as_const(m_project->dependencies))
        m_list->addItem(listText(d));
    if (!selected())
        m_selected = m_project->dependencies.size() - 1;
    m_list->setCurrentRow(m_selected);
    m_loading = false;
    loadSelected();
}

void LibrariesPage::setRowShown(QWidget *field, bool shown)
{
    // A row is either the field itself or a layout holding it and its "?" button.
    for (int row = 0; row < m_form->rowCount(); ++row) {
        QLayoutItem *item = m_form->itemAt(row, QFormLayout::FieldRole);
        if (!item)
            item = m_form->itemAt(row, QFormLayout::SpanningRole);
        if (!item)
            continue;
        QLayout *layout = item->layout();
        if (item->widget() != field && !(layout && layout->indexOf(field) >= 0))
            continue;
        if (layout)
            for (int i = 0; i < layout->count(); ++i)
                layout->itemAt(i)->widget()->setVisible(shown);
        else
            field->setVisible(shown);
        if (QLayoutItem *label = m_form->itemAt(row, QFormLayout::LabelRole))
            label->widget()->setVisible(shown);
    }
}

void LibrariesPage::loadSelected()
{
    const cmb::Dependency *d = selected();
    m_remove->setEnabled(d);
    m_usersBox->setVisible(d);
    m_settingsBox->setVisible(d);
    if (!d) {
        m_note->setText("No outside libraries yet. Press \"Add library…\" to pick one.");
        return;
    }
    m_loading = true;
    m_name->setText(d->name);
    m_system->setCurrentIndex(static_cast<int>(d->system));
    m_version->setText(d->version);
    m_components->setText(d->components.join(' '));
    m_url->setText(d->url);
    m_tag->setText(d->tag);
    m_targets->setText(d->targets.join(' '));
    m_includes->setPlainText(d->includeDirs.join('\n'));
    m_libraries->setPlainText(d->libraries.join('\n'));
    m_loading = false;

    const bool package = d->kind == cmb::DependencyKind::Package;
    const bool fetch = d->kind == cmb::DependencyKind::Fetch;
    const bool pkg = d->kind == cmb::DependencyKind::PkgConfig;
    const bool manual = d->kind == cmb::DependencyKind::Manual;
    setRowShown(m_url, fetch);
    setRowShown(m_tag, fetch);
    setRowShown(m_version, package || pkg);
    setRowShown(m_components, package);
    setRowShown(m_targets, package || fetch);
    setRowShown(m_foundList->parentWidget(), package);
    setRowShown(m_includeRow, manual || !d->includeDirs.isEmpty());
    setRowShown(m_libraryRow, manual || !d->libraries.isEmpty());

    if (fetch)
        m_note->setText("<b>This downloads from the internet.</b> The first Configure or Build "
                        "fetches the source code into the build folder, which can take several "
                        "minutes. Git addresses need git to be installed.");
    else if (manual)
        m_note->setText("Point to the headers and the library file you already have. Files inside "
                        "your project folder keep working on other computers.");
    else
        m_note->setText("This library must be installed, including its development files, on "
                        "every computer that builds your project.");
    loadUsers();
    loadFound();
}

void LibrariesPage::loadUsers()
{
    const cmb::Dependency *d = selected();
    if (!d)
        return;
    const bool was = m_loading;
    m_loading = true;
    m_users->clear();
    for (const cmb::Target &target : std::as_const(m_project->targets)) {
        const int use = target.useIndex(d->id);
        auto *item = new QTreeWidgetItem(m_users, {target.name});
        item->setData(0, Qt::UserRole, target.id);
        item->setCheckState(0, use < 0 ? Qt::Unchecked : Qt::Checked);
        if (target.type == cmb::TargetType::Executable
            || target.type == cmb::TargetType::HeaderOnly)
            continue; // no choice to make
        auto *scope = new QComboBox;
        scope->addItems({"Private", "Pass it on (public)"});
        scope->setCurrentIndex(use >= 0 && target.uses.at(use).passOn ? 1 : 0);
        scope->setEnabled(use >= 0);
        m_users->setItemWidget(item, 1, scope);
        connect(scope, &QComboBox::currentIndexChanged, this, &LibrariesPage::storeUsers);
    }
    m_loading = was;
}

void LibrariesPage::loadFound()
{
    const cmb::Dependency *d = selected();
    if (!d)
        return;
    const bool was = m_loading;
    m_loading = true;
    const int scroll = m_foundList->verticalScrollBar()->value();
    m_foundList->clear();
    const bool busy = m_lookup && m_lookupId == d->id;
    m_lookUpButton->setEnabled(!m_lookup);
    m_lookUpButton->setText(busy ? "Looking…" : "Look up what it offers");
    for (const QString &target : m_found.value(d->name)) {
        auto *item = new QListWidgetItem(target, m_foundList);
        item->setCheckState(d->targets.contains(target) ? Qt::Checked : Qt::Unchecked);
    }
    m_foundList->setVisible(m_foundList->count() > 0);
    m_foundList->verticalScrollBar()->setValue(scroll);
    m_loading = was;
}

void LibrariesPage::store()
{
    cmb::Dependency *d = selected();
    if (m_loading || !d)
        return;
    d->name = m_name->text().trimmed();
    d->system = static_cast<cmb::System>(m_system->currentIndex());
    d->version = m_version->text().trimmed();
    d->components = words(m_components->text());
    d->url = QDir::fromNativeSeparators(m_url->text().trimmed());
    d->tag = m_tag->text().trimmed();
    d->targets = words(m_targets->text());
    d->includeDirs = lines(m_includes);
    d->libraries = lines(m_libraries);
    m_list->item(m_selected)->setText(listText(*d));
    emit changed();
}

void LibrariesPage::storeUsers()
{
    const cmb::Dependency *d = selected();
    if (m_loading || !d)
        return;
    for (int i = 0; i < m_users->topLevelItemCount(); ++i) {
        QTreeWidgetItem *item = m_users->topLevelItem(i);
        const int index = m_project->indexOfTarget(item->data(0, Qt::UserRole).toInt());
        if (index < 0)
            continue;
        cmb::Target &target = m_project->targets[index];
        auto *scope = qobject_cast<QComboBox *>(m_users->itemWidget(item, 1));
        const bool ticked = item->checkState(0) == Qt::Checked;
        if (scope)
            scope->setEnabled(ticked);
        const cmb::Link link{d->id, scope && scope->currentIndex() == 1};
        const int use = target.useIndex(d->id);
        if (ticked && use < 0)
            target.uses.append(link);
        else if (ticked)
            target.uses[use] = link;
        else if (use >= 0)
            target.uses.removeAt(use);
    }
    emit changed();
}

void LibrariesPage::storeFound()
{
    cmb::Dependency *d = selected();
    if (m_loading || !d)
        return;
    // Keeps names typed by hand that the look-up did not list.
    for (int i = 0; i < m_foundList->count(); ++i) {
        const QListWidgetItem *item = m_foundList->item(i);
        if (item->checkState() != Qt::Checked)
            d->targets.removeAll(item->text());
        else if (!d->targets.contains(item->text()))
            d->targets << item->text();
    }
    m_loading = true;
    m_targets->setText(d->targets.join(' '));
    m_loading = false;
    emit changed();
}

void LibrariesPage::add(const cmb::Dependency &dependency)
{
    int index = -1;
    // The same library twice would only confuse: select the one already there.
    for (int i = 0; i < m_project->dependencies.size(); ++i) {
        const cmb::Dependency &other = m_project->dependencies.at(i);
        if (other.kind == dependency.kind && other.name == dependency.name
            && other.url == dependency.url)
            index = i;
    }
    if (index < 0)
        index = m_project->addDependency(dependency);
    cmb::Target &target = m_project->targets[*m_currentTarget];
    const int id = m_project->dependencies.at(index).id;
    if (target.useIndex(id) < 0)
        target.uses.append({id, false});
    m_selected = index;
    load();
    emit changed();

    const cmb::Dependency &d = m_project->dependencies.at(index);
    if (d.kind == cmb::DependencyKind::Package && d.targets.isEmpty() && d.libraries.isEmpty())
        lookUp();
}

void LibrariesPage::remove()
{
    if (!selected())
        return;
    if (m_lookup && m_lookupId == selected()->id)
        stopLookup();
    m_project->removeDependency(m_selected);
    m_selected = qMin(m_selected, static_cast<int>(m_project->dependencies.size()) - 1);
    load();
    emit changed();
}

void LibrariesPage::stopLookup()
{
    if (!m_lookup)
        return;
    m_lookup->disconnect(this);
    m_lookup->kill();
    m_lookup->waitForFinished(2000);
    m_lookup->deleteLater();
    m_lookup = nullptr;
    m_lookupDir.reset();
}

void LibrariesPage::lookUp()
{
    const cmb::Dependency *d = selected();
    if (!d || m_lookup || d->name.isEmpty())
        return;
    // The name goes into CMake code that is run, so nothing but a name is let through.
    static const QRegularExpression plainName(QStringLiteral("^[A-Za-z0-9_.+-]+$"));
    if (!plainName.match(d->name).hasMatch()) {
        m_note->setText("The name may only use letters, numbers and _ . + - (no spaces).");
        return;
    }
    m_lookupDir = std::make_unique<QTemporaryDir>();
    const QString root = m_lookupDir->path();
    QFile file(root + "/CMakeLists.txt");
    if (!file.open(QIODevice::WriteOnly) || file.write(cmb::probeScript(*d).toUtf8()) < 0) {
        m_note->setText("Could not look it up: no temporary folder.");
        return;
    }
    file.close();

    // A Windows look-up reads the toolchain file, which must be beside the probe.
    if (m_build->forWindows()) {
        QFile own(QDir(m_root).filePath(cmb::kToolchainPath));
        const QString toolchain = own.open(QIODevice::ReadOnly)
                                      ? QString::fromUtf8(own.readAll())
                                      : cmb::windowsToolchainText();
        QString error;
        const QString target = QDir(root).filePath(cmb::kToolchainPath);
        if (!QDir(root).mkpath("cmake") || !cmb::writeTextFile(target, toolchain, &error)) {
            m_note->setText("Could not look it up: no temporary folder.");
            return;
        }
    }

    // Same compiler and extra options as the real build, so the same things are found.
    cmb::Project languages;
    languages.useC = true;
    const QString name = d->name;
    m_lookupId = d->id;
    m_lookup = new QProcess(this);
    m_lookup->setProcessChannelMode(QProcess::MergedChannels);
    const auto done = [this, name](bool ran) {
        QProcess *process = m_lookup;
        if (!process)
            return;
        m_lookup = nullptr;
        const QString output = QString::fromLocal8Bit(process->readAll());
        const cmb::PackageInfo info = cmb::parseProbe(output, name);
        process->deleteLater();
        m_lookupDir.reset();
        const int index = m_project->indexOfDependency(m_lookupId);
        const bool found = ran && info.found;
        if (found && index >= 0) {
            m_found.insert(name, info.targets);
            cmb::applyInfo(info, &m_project->dependencies[index]);
        }
        load();
        if (index >= 0 && index == m_selected) {
            if (!found)
                m_note->setText("<b>CMake could not load \"" + name.toHtmlEscaped()
                                + "\".</b> Check that it is installed with its development "
                                  "files. Some packages need \"Components\" filled in first.");
            else if (m_project->dependencies.at(index).targets.isEmpty()
                     && m_project->dependencies.at(index).libraries.isEmpty())
                m_note->setText(info.targets.isEmpty()
                                    ? "CMake found it, but it names nothing to link. Its "
                                      "documentation says what to write."
                                    : "Found it. Tick the names to link below.");
        }
        emit changed();
        emit lookupFinished(found);
    };
    connect(m_lookup, &QProcess::finished, this, [done](int code, QProcess::ExitStatus status) {
        done(status == QProcess::NormalExit && code == 0);
    });
    connect(m_lookup, &QProcess::errorOccurred, this, [done](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            done(false);
    });
    // A package that hangs must not block the button for ever.
    QTimer::singleShot(60000, m_lookup, &QProcess::kill);
    m_lookup->start("cmake", cmb::configureArguments(languages, *m_build, root));
    loadFound();
}

} // namespace gui
