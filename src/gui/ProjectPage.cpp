#include "gui/ProjectPage.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFontDatabase>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QPushButton>
#include <QTableWidget>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QScrollArea>
#include <QVBoxLayout>

namespace gui {
namespace {

QStringList filledLines(const QPlainTextEdit *edit)
{
    QStringList lines;
    const QStringList all = edit->toPlainText().split('\n');
    for (const QString &line : all)
        if (!line.trimmed().isEmpty())
            lines << line.trimmed();
    return lines;
}

// "assets/" would copy what is inside the folder instead of the folder itself.
QStringList pathLines(const QPlainTextEdit *edit)
{
    QStringList paths;
    for (const QString &line : filledLines(edit))
        paths << QDir::cleanPath(QDir::fromNativeSeparators(line));
    return paths;
}

} // namespace

ProjectPage::ProjectPage(cmb::Project *project, const ShowTopic &show, QWidget *parent)
    : QWidget(parent), m_project(project)
{
    auto *content = new QWidget;
    auto *layout = new QVBoxLayout(content);

    const auto group = [&](const QString &title) {
        auto *box = new QGroupBox(title, content);
        auto *form = new QFormLayout(box);
        form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        form->setRowWrapPolicy(QFormLayout::WrapLongRows);
        layout->addWidget(box);
        return form;
    };
    const auto edit = [&](const QString &objectName, const QString &placeholder) {
        auto *line = new QLineEdit;
        line->setObjectName(objectName);
        line->setPlaceholderText(placeholder);
        connect(line, &QLineEdit::textChanged, this, &ProjectPage::store);
        return line;
    };
    const auto check = [&](const QString &objectName, const QString &text, const QString &tip) {
        auto *box = new QCheckBox(text);
        box->setObjectName(objectName);
        box->setToolTip(tip);
        connect(box, &QCheckBox::toggled, this, &ProjectPage::store);
        return box;
    };
    const auto combo = [&](const QString &objectName) {
        auto *box = new QComboBox;
        box->setObjectName(objectName);
        connect(box, &QComboBox::currentIndexChanged, this, &ProjectPage::store);
        return box;
    };

    QFormLayout *about = group("About your project");
    m_name = edit("name", "MyProject");
    m_version = edit("version", "1.0.0");
    m_description = edit("description", "Optional: one sentence about it");
    addHelpRow(about, "Project name", m_name, "project", show);
    addHelpRow(about, "Version", m_version, "project", show);
    addHelpRow(about, "Description", m_description, "project", show);

    QFormLayout *language = group("Languages");
    m_useCxx = check("useCxx", "My project has C++ code", "Files ending .cpp, .cc or .cxx");
    m_cxxStandard = combo("cxxStandard");
    for (int v : {98, 11, 14, 17, 20, 23, 26})
        m_cxxStandard->addItem(QStringLiteral("C++%1").arg(v, 2, 10, QChar('0')), v);
    m_useC = check("useC", "My project has C code", "Files ending .c");
    m_cStandard = combo("cStandard");
    for (int v : {90, 99, 11, 17, 23})
        m_cStandard->addItem(QStringLiteral("C%1").arg(v), v);
    language->addRow(m_useCxx);
    addHelpRow(language, "C++ standard", m_cxxStandard, "standard", show);
    language->addRow(m_useC);
    addHelpRow(language, "C standard", m_cStandard, "standard", show);

    QFormLayout *switches = group("On/off switches (optional)");
    switches->addRow(hint("Choices made when building, such as SHOW_FPS."));
    m_options = new QTableWidget(0, 4);
    m_options->setObjectName("switches");
    m_options->setHorizontalHeaderLabels({"Name", "What it is for", "On", "#ifdef"});
    m_options->verticalHeader()->hide();
    m_options->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_options->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_options->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    m_options->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    m_options->setMinimumHeight(110);
    switches->addRow(m_options);
    auto *buttons = new QHBoxLayout;
    auto *addOption = new QPushButton("Add switch");
    addOption->setObjectName("addSwitch");
    m_removeOption = new QPushButton("Remove");
    m_removeOption->setObjectName("removeSwitch");
    buttons->addWidget(addOption);
    buttons->addWidget(m_removeOption);
    buttons->addStretch();
    buttons->addWidget(helpButton("switches", show, switches->parentWidget()));
    switches->addRow(buttons);
    connect(m_options, &QTableWidget::itemChanged, this, &ProjectPage::storeOptions);
    connect(addOption, &QPushButton::clicked, this, [this] {
        QStringList taken;
        for (const cmb::Option &option : std::as_const(m_project->options))
            taken << option.name;
        QString name = "MY_SWITCH";
        for (int n = 2; taken.contains(name); ++n)
            name = QStringLiteral("MY_SWITCH%1").arg(n);
        m_project->options.append({name, QString(), false, true});
        loadOptions();
        m_options->setCurrentCell(m_options->rowCount() - 1, 0);
        emit changed();
    });
    connect(m_removeOption, &QPushButton::clicked, this, [this] {
        const int row = m_options->currentRow();
        if (row < 0 || row >= m_project->options.size())
            return;
        m_project->options.removeAt(row);
        loadOptions();
        emit changed();
    });

    QFormLayout *sharing = group("Give your program to others (optional)");
    m_package = check("package", "Let this project be packaged",
                      "Adds the lines needed to put your program into one archive file");
    addHelpRow(sharing, "Packaging", m_package, "install", show);
    const auto list = [&](const QString &objectName, const QString &placeholder) {
        auto *text = new QPlainTextEdit;
        text->setObjectName(objectName);
        text->setPlaceholderText(placeholder);
        text->setMaximumHeight(60);
        text->setTabChangesFocus(true);
        connect(text, &QPlainTextEdit::textChanged, this, &ProjectPage::store);
        return text;
    };
    m_packageFolders = list("packageFolders", "Folders your program reads, one per line: assets");
    m_packageFiles = list("packageFiles", "Single files, one per line: README.md");
    addHelpRow(sharing, "Also include folders", m_packageFolders, "install", show);
    addHelpRow(sharing, "Also include files", m_packageFiles, "install", show);

    QFormLayout *advanced = group("Extra settings (the defaults are fine)");
    m_minimum = edit("minimum", "3.16");
    addHelpRow(advanced, "Minimum CMake", m_minimum, "minimum", show);
    m_required = check("required", "Require this standard",
                       "Stop with an error if the compiler is too old");
    m_extensions = check("extensions", "Allow compiler extensions",
                         "Features outside the official language, such as GNU extensions");
    m_compileCommands = check("compileCommands", "Help code editors (compile_commands.json)",
                              "Better autocomplete in many editors");
    m_comments = check("comments", "Explain each line with comments",
                       "Adds plain-English comments to CMakeLists.txt");
    advanced->addRow(m_required);
    advanced->addRow(m_extensions);
    advanced->addRow(m_compileCommands);
    advanced->addRow(m_comments);
    m_presets = check("presets", "Write CMakePresets.json",
                      "Named Debug and Release settings that code editors can use");
    addHelpRow(advanced, "Presets", m_presets, "presets", show);

    QFormLayout *kept = group("Kept from your CMakeLists.txt");
    m_kept = qobject_cast<QGroupBox *>(kept->parentWidget());
    kept->addRow(hint("CMake code with no matching setting here. It is copied into the new "
                      "file as it is, so leave it alone unless you know what it does."));
    const auto code = [&](const QString &objectName, const QString &label) {
        auto *text = new QPlainTextEdit;
        text->setObjectName(objectName);
        text->setLineWrapMode(QPlainTextEdit::NoWrap);
        text->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
        text->setMinimumHeight(110);
        connect(text, &QPlainTextEdit::textChanged, this, &ProjectPage::store);
        addHelpRow(kept, label, text, "import", show);
        return text;
    };
    m_keptBefore = code("keptBefore", "Before the libraries");
    m_keptSetup = code("keptSetup", "Before the targets");
    m_keptAfter = code("keptAfter", "After the targets");
    layout->addStretch();

    auto *scroll = new QScrollArea(this);
    scroll->setWidget(content);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->addWidget(scroll);
}

void ProjectPage::load()
{
    m_loading = true;
    const cmb::Project &p = *m_project;
    m_name->setText(p.name);
    m_version->setText(p.version);
    m_description->setText(p.description);
    m_useC->setChecked(p.useC);
    m_useCxx->setChecked(p.useCxx);
    m_cStandard->setCurrentIndex(qMax(0, m_cStandard->findData(p.cStandard)));
    m_cxxStandard->setCurrentIndex(qMax(0, m_cxxStandard->findData(p.cxxStandard)));
    m_minimum->setText(p.minimumCMake);
    m_required->setChecked(p.requireStandard);
    m_extensions->setChecked(p.compilerExtensions);
    m_compileCommands->setChecked(p.exportCompileCommands);
    m_comments->setChecked(p.addComments);
    m_presets->setChecked(p.writePresets);
    loadOptions();
    m_package->setChecked(p.package);
    m_packageFolders->setPlainText(p.packageFolders.join('\n'));
    m_packageFiles->setPlainText(p.packageFiles.join('\n'));
    m_packageFolders->setEnabled(p.package);
    m_packageFiles->setEnabled(p.package);
    m_keptBefore->setPlainText(p.keptBefore);
    m_keptSetup->setPlainText(p.keptSetup);
    m_keptAfter->setPlainText(p.keptAfter);
    m_kept->setVisible(!(p.keptBefore + p.keptSetup + p.keptAfter).isEmpty());
    m_cStandard->setEnabled(p.useC);
    m_cxxStandard->setEnabled(p.useCxx);
    m_loading = false;
}

void ProjectPage::store()
{
    if (m_loading)
        return;
    cmb::Project &p = *m_project;
    // The first target's name follows the project name until the user makes them differ.
    const bool follow = p.targets.first().name == p.name;
    p.name = m_name->text();
    if (follow)
        p.targets.first().name = p.name;
    p.version = m_version->text().trimmed();
    p.description = m_description->text();
    p.useC = m_useC->isChecked();
    p.useCxx = m_useCxx->isChecked();
    p.cStandard = m_cStandard->currentData().toInt();
    p.cxxStandard = m_cxxStandard->currentData().toInt();
    p.minimumCMake = m_minimum->text().trimmed();
    p.requireStandard = m_required->isChecked();
    p.compilerExtensions = m_extensions->isChecked();
    p.exportCompileCommands = m_compileCommands->isChecked();
    p.addComments = m_comments->isChecked();
    p.writePresets = m_presets->isChecked();
    p.package = m_package->isChecked();
    p.packageFolders = pathLines(m_packageFolders);
    p.packageFiles = pathLines(m_packageFiles);
    m_packageFolders->setEnabled(p.package);
    m_packageFiles->setEnabled(p.package);
    p.keptBefore = m_keptBefore->toPlainText();
    p.keptSetup = m_keptSetup->toPlainText();
    p.keptAfter = m_keptAfter->toPlainText();
    m_cStandard->setEnabled(p.useC);
    m_cxxStandard->setEnabled(p.useCxx);
    emit changed();
}

void ProjectPage::loadOptions()
{
    const bool loading = m_loading;
    m_loading = true;
    m_options->setRowCount(m_project->options.size());
    for (int row = 0; row < m_project->options.size(); ++row) {
        const cmb::Option &option = m_project->options.at(row);
        m_options->setItem(row, 0, new QTableWidgetItem(option.name));
        m_options->setItem(row, 1, new QTableWidgetItem(option.description));
        int column = 2;
        for (const bool ticked : {option.on, option.define}) {
            auto *item = new QTableWidgetItem;
            item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
            item->setCheckState(ticked ? Qt::Checked : Qt::Unchecked);
            m_options->setItem(row, column++, item);
        }
    }
    m_removeOption->setEnabled(!m_project->options.isEmpty());
    m_loading = loading;
}

void ProjectPage::storeOptions()
{
    if (m_loading)
        return;
    for (int row = 0; row < m_project->options.size(); ++row) {
        cmb::Option &option = m_project->options[row];
        option.name = m_options->item(row, 0)->text().trimmed();
        option.description = m_options->item(row, 1)->text();
        option.on = m_options->item(row, 2)->checkState() == Qt::Checked;
        option.define = m_options->item(row, 3)->checkState() == Qt::Checked;
    }
    emit changed();
}

} // namespace gui
