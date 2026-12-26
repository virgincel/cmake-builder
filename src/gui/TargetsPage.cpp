#include "gui/TargetsPage.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace gui {
namespace {

// One definition per line, without the -D some people type out of habit.
QStringList definitionLines(const QPlainTextEdit *edit)
{
    QStringList definitions;
    const QStringList lines = edit->toPlainText().split('\n');
    for (const QString &line : lines) {
        QString definition = line.trimmed();
        if (definition.startsWith("-D") || definition.startsWith("/D"))
            definition.remove(0, 2);
        if (!definition.isEmpty())
            definitions << definition;
    }
    return definitions;
}

QStringList commandList(const QPlainTextEdit *edit)
{
    QStringList commands;
    const QStringList lines = edit->toPlainText().split('\n');
    for (const QString &line : lines)
        if (!line.trimmed().isEmpty())
            commands << line.trimmed();
    return commands;
}

} // namespace

TargetsPage::TargetsPage(cmb::Project *project, int *current, const ShowTopic &show,
                         QWidget *parent)
    : QWidget(parent), m_project(project), m_current(current)
{
    auto *content = new QWidget;
    auto *layout = new QVBoxLayout(content);

    auto *listBox = new QGroupBox("What this project builds", content);
    auto *listLayout = new QVBoxLayout(listBox);
    m_list = new QListWidget;
    m_list->setObjectName("targetList");
    m_list->setMaximumHeight(110);
    listLayout->addWidget(m_list);
    auto *row = new QHBoxLayout;
    auto *addProgram = new QPushButton("Add program");
    addProgram->setObjectName("addProgram");
    auto *addLibrary = new QPushButton("Add library");
    addLibrary->setObjectName("addLibrary");
    m_remove = new QPushButton("Remove");
    m_remove->setObjectName("removeTarget");
    m_remove->setToolTip("Removes it from the project. Your files are not deleted, but a target that "
                         "searches the whole project will then include them.");
    row->addWidget(addProgram);
    row->addWidget(addLibrary);
    row->addWidget(m_remove);
    row->addStretch();
    row->addWidget(helpButton("multipleTargets", show, listBox));
    listLayout->addLayout(row);
    layout->addWidget(listBox);

    const auto group = [&](const QString &title) {
        auto *box = new QGroupBox(title, content);
        auto *form = new QFormLayout(box);
        form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        form->setRowWrapPolicy(QFormLayout::WrapLongRows);
        layout->addWidget(box);
        return form;
    };

    QFormLayout *about = group("Selected target");
    m_type = new QComboBox;
    m_type->setObjectName("type");
    m_type->addItems({"Program (something you can run)", "Static library", "Shared library",
                      "Header-only library"});
    m_name = new QLineEdit;
    m_name->setObjectName("output");
    m_name->setPlaceholderText("Name of the program or library");
    addHelpRow(about, "Type", m_type, "executable", show);
    addHelpRow(about, "Output name", m_name, "executable", show);
    m_inPackage = new QCheckBox("Include in the package");
    m_inPackage->setObjectName("inPackage");
    m_inPackage->setToolTip("Turn packaging on first, on the Project page");
    addHelpRow(about, "Sharing", m_inPackage, "install", show);

    QFormLayout *links = group("Uses these libraries");
    m_links = new QTreeWidget;
    m_links->setObjectName("linkList");
    m_links->setColumnCount(2);
    m_links->setHeaderHidden(true);
    m_links->setRootIsDecorated(false);
    m_links->setSelectionMode(QAbstractItemView::NoSelection);
    m_links->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_links->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_links->header()->setStretchLastSection(false);
    m_links->setMaximumHeight(110);
    addHelpRow(links, "Libraries", m_links, "linking", show);

    QFormLayout *compiler = group("Compiler settings (optional)");
    m_warnings = new QComboBox;
    m_warnings->setObjectName("warnings");
    m_warnings->addItems({"Normal", "More warnings (recommended)",
                          "More warnings, and stop on any warning"});
    m_definitions = new QPlainTextEdit;
    m_definitions->setObjectName("definitions");
    m_definitions->setPlaceholderText("One per line, for example:\nUSE_LOGGING\nMAX_PLAYERS=4");
    m_definitions->setMaximumHeight(80);
    m_definitions->setTabChangesFocus(true);
    m_flags = new QLineEdit;
    m_flags->setObjectName("flags");
    m_flags->setPlaceholderText("Optional, for example: -ffast-math");
    addHelpRow(compiler, "Warnings", m_warnings, "options", show);
    addHelpRow(compiler, "Definitions", m_definitions, "definitions", show);
    addHelpRow(compiler, "Extra compiler flags", m_flags, "options", show);

    QFormLayout *system = group("Only on Windows or Linux (optional)");
    m_system = new QComboBox;
    m_system->setObjectName("system");
    m_system->addItems({"Windows", "Linux"});
    const auto area = [](const QString &name, const QString &placeholder) {
        auto *edit = new QPlainTextEdit;
        edit->setObjectName(name);
        edit->setPlaceholderText(placeholder);
        edit->setMaximumHeight(60);
        edit->setTabChangesFocus(true);
        return edit;
    };
    m_systemLibraries = area("systemLibraries", "One per line, for example: ws2_32");
    m_systemDefinitions = area("systemDefinitions", "One per line");
    m_systemFlags = new QLineEdit;
    m_systemFlags->setObjectName("systemFlags");
    addHelpRow(system, "Settings for", m_system, "platforms", show);
    addHelpRow(system, "System libraries", m_systemLibraries, "platforms", show);
    addHelpRow(system, "Definitions", m_systemDefinitions, "definitions", show);
    addHelpRow(system, "Compiler flags", m_systemFlags, "options", show);
    QFormLayout *commands = group("Your own commands (optional)");
    m_beforeBuild = area("beforeBuild", "One command per line");
    m_afterBuild = area("afterBuild", "One command per line, for example:\n"
                                      "cmake -E copy_directory assets build/assets");
    addHelpRow(commands, "Before building", m_beforeBuild, "customCommands", show);
    addHelpRow(commands, "After building", m_afterBuild, "customCommands", show);
    layout->addStretch();

    auto *scroll = new QScrollArea(this);
    scroll->setWidget(content);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->addWidget(scroll);

    connect(m_list, &QListWidget::currentRowChanged, this, [this](int index) {
        if (m_loading || index < 0)
            return;
        *m_current = index;
        loadTarget();
        emit changed();
    });
    connect(addProgram, &QPushButton::clicked, this,
            [this] { add(cmb::TargetType::Executable); });
    connect(addLibrary, &QPushButton::clicked, this,
            [this] { add(cmb::TargetType::StaticLibrary); });
    connect(m_remove, &QPushButton::clicked, this, &TargetsPage::remove);
    connect(m_type, &QComboBox::currentIndexChanged, this, &TargetsPage::store);
    connect(m_warnings, &QComboBox::currentIndexChanged, this, &TargetsPage::store);
    connect(m_name, &QLineEdit::textChanged, this, &TargetsPage::store);
    connect(m_flags, &QLineEdit::textChanged, this, &TargetsPage::store);
    connect(m_definitions, &QPlainTextEdit::textChanged, this, &TargetsPage::store);
    connect(m_links, &QTreeWidget::itemChanged, this, &TargetsPage::storeLinks);
    connect(m_system, &QComboBox::currentIndexChanged, this, [this] {
        if (m_loading)
            return;
        m_loading = true;
        loadSystem();
        m_loading = false;
    });
    connect(m_systemLibraries, &QPlainTextEdit::textChanged, this, &TargetsPage::storeSystem);
    connect(m_systemDefinitions, &QPlainTextEdit::textChanged, this, &TargetsPage::storeSystem);
    connect(m_systemFlags, &QLineEdit::textChanged, this, &TargetsPage::storeSystem);
    connect(m_inPackage, &QCheckBox::toggled, this, &TargetsPage::store);
    connect(m_beforeBuild, &QPlainTextEdit::textChanged, this, &TargetsPage::store);
    connect(m_afterBuild, &QPlainTextEdit::textChanged, this, &TargetsPage::store);
}

QString TargetsPage::listText(const cmb::Target &target) const
{
    static const char *kinds[] = {"program", "static library", "shared library",
                                  "header-only library"};
    return target.name + "  (" + kinds[static_cast<int>(target.type)] + ')';
}

void TargetsPage::load()
{
    m_loading = true;
    m_list->clear();
    for (const cmb::Target &each : std::as_const(m_project->targets))
        m_list->addItem(listText(each));
    m_list->setCurrentRow(*m_current);
    m_remove->setEnabled(m_project->targets.size() > 1);
    m_loading = false;
    loadTarget();
}

void TargetsPage::loadTarget()
{
    m_loading = true;
    const cmb::Target &t = target();
    m_type->setCurrentIndex(static_cast<int>(t.type));
    m_name->setText(t.name);
    m_warnings->setCurrentIndex(static_cast<int>(t.warnings));
    m_definitions->setPlainText(t.definitions.join('\n'));
    m_flags->setText(t.compileFlags);
    // A header-only library compiles nothing, so these would do nothing.
    const bool compiles = t.type != cmb::TargetType::HeaderOnly;
    m_warnings->setEnabled(compiles);
    m_flags->setEnabled(compiles);
    m_inPackage->setChecked(t.inPackage);
    m_inPackage->setEnabled(m_project->package);
    m_beforeBuild->setPlainText(t.beforeBuild.join('\n'));
    m_afterBuild->setPlainText(t.afterBuild.join('\n'));
    m_beforeBuild->setEnabled(compiles);
    m_afterBuild->setEnabled(compiles);
    loadLinks();
    m_systemFlags->setEnabled(compiles);
    loadSystem();
    m_loading = false;
}

cmb::SystemSettings &TargetsPage::systemSettings()
{
    return m_system->currentIndex() == 0 ? target().onWindows : target().onLinux;
}

void TargetsPage::loadSystem()
{
    // Marked, so that settings for the system not shown are not forgotten.
    m_system->setItemText(0, target().onWindows.isEmpty() ? "Windows" : "Windows (has settings)");
    m_system->setItemText(1, target().onLinux.isEmpty() ? "Linux" : "Linux (has settings)");
    const cmb::SystemSettings &s = systemSettings();
    m_systemLibraries->setPlainText(s.libraries.join('\n'));
    m_systemDefinitions->setPlainText(s.definitions.join('\n'));
    m_systemFlags->setText(s.compileFlags);
}

void TargetsPage::storeSystem()
{
    if (m_loading)
        return;
    cmb::SystemSettings &s = systemSettings();
    s.libraries.clear();
    const QStringList lines = m_systemLibraries->toPlainText().split('\n');
    for (const QString &line : lines)
        if (!line.trimmed().isEmpty())
            s.libraries << line.trimmed();
    s.definitions = definitionLines(m_systemDefinitions);
    s.compileFlags = m_systemFlags->text();
    emit changed();
}

void TargetsPage::loadLinks()
{
    m_links->clear();
    const cmb::Target &t = target();
    for (const cmb::Target &other : std::as_const(m_project->targets)) {
        const int link = t.linkIndex(other.id);
        // Programs cannot be linked; one already ticked stays visible so it can be unticked.
        if (other.id == t.id || (other.type == cmb::TargetType::Executable && link < 0))
            continue;
        auto *item = new QTreeWidgetItem(m_links, {other.name});
        item->setData(0, Qt::UserRole, other.id);
        item->setCheckState(0, link < 0 ? Qt::Unchecked : Qt::Checked);
        if (t.type == cmb::TargetType::Executable || t.type == cmb::TargetType::HeaderOnly)
            continue; // no choice to make
        auto *scope = new QComboBox;
        scope->addItems({"Private", "Pass it on (public)"});
        scope->setCurrentIndex(link >= 0 && t.links.at(link).passOn ? 1 : 0);
        scope->setEnabled(link >= 0);
        m_links->setItemWidget(item, 1, scope);
        connect(scope, &QComboBox::currentIndexChanged, this, &TargetsPage::storeLinks);
    }
    // Outside libraries, added on the Libraries page, come after the project's own.
    for (const cmb::Dependency &d : std::as_const(m_project->dependencies)) {
        const int use = t.useIndex(d.id);
        auto *item = new QTreeWidgetItem(m_links, {d.name + "  (outside)"});
        item->setData(0, Qt::UserRole, d.id);
        item->setData(0, Qt::UserRole + 1, true);
        item->setCheckState(0, use < 0 ? Qt::Unchecked : Qt::Checked);
        if (t.type == cmb::TargetType::Executable || t.type == cmb::TargetType::HeaderOnly)
            continue;
        auto *scope = new QComboBox;
        scope->addItems({"Private", "Pass it on (public)"});
        scope->setCurrentIndex(use >= 0 && t.uses.at(use).passOn ? 1 : 0);
        scope->setEnabled(use >= 0);
        m_links->setItemWidget(item, 1, scope);
        connect(scope, &QComboBox::currentIndexChanged, this, &TargetsPage::storeLinks);
    }
    if (m_links->topLevelItemCount() == 0) {
        auto *item = new QTreeWidgetItem(m_links, {"No libraries yet. Press \"Add library\", or see the Libraries page."});
        item->setFlags(Qt::NoItemFlags);
        item->setFirstColumnSpanned(true);
    }
}

void TargetsPage::add(cmb::TargetType type)
{
    *m_current = m_project->addTarget(type);
    load();
    emit targetsChanged();
}

void TargetsPage::remove()
{
    if (!m_project->removeTarget(*m_current))
        return;
    *m_current = qMin(*m_current, static_cast<int>(m_project->targets.size()) - 1);
    load();
    emit targetsChanged();
}

void TargetsPage::store()
{
    if (m_loading)
        return;
    cmb::Target &t = target();
    const auto type = static_cast<cmb::TargetType>(m_type->currentIndex());
    const bool typeChanged = type != t.type;
    t.type = type;
    t.name = m_name->text();
    t.warnings = static_cast<cmb::Warnings>(m_warnings->currentIndex());
    t.compileFlags = m_flags->text();
    t.definitions = definitionLines(m_definitions);
    t.inPackage = m_inPackage->isChecked();
    t.beforeBuild = commandList(m_beforeBuild);
    t.afterBuild = commandList(m_afterBuild);
    m_list->item(*m_current)->setText(listText(t));
    if (typeChanged)
        loadTarget();
    emit changed();
}

void TargetsPage::storeLinks()
{
    if (m_loading)
        return;
    cmb::Target &t = target();
    t.links.clear();
    t.uses.clear();
    for (int i = 0; i < m_links->topLevelItemCount(); ++i) {
        QTreeWidgetItem *item = m_links->topLevelItem(i);
        auto *scope = qobject_cast<QComboBox *>(m_links->itemWidget(item, 1));
        const bool ticked = item->checkState(0) == Qt::Checked;
        if (scope)
            scope->setEnabled(ticked);
        if (ticked) {
            const cmb::Link link{item->data(0, Qt::UserRole).toInt(),
                                 scope && scope->currentIndex() == 1};
            (item->data(0, Qt::UserRole + 1).toBool() ? t.uses : t.links).append(link);
        }
    }
    emit changed();
}

} // namespace gui
