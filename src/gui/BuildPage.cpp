#include "gui/BuildPage.h"

#include <QComboBox>
#include <QDir>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFormLayout>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QSpinBox>
#include <QStandardPaths>
#include <QTextCursor>
#include <QVBoxLayout>

namespace gui {

BuildPage::BuildPage(cmb::BuildSettings *settings, const ShowTopic &show, QWidget *parent)
    : QWidget(parent), m_settings(settings)
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    auto *form = new QFormLayout;
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    layout->addLayout(form);

    m_buildType = new QComboBox;
    m_buildType->setObjectName("buildType");
    m_buildType->addItem("Debug: for finding mistakes", "Debug");
    m_buildType->addItem("Release: fastest program", "Release");
    m_buildType->addItem("Release with debug information", "RelWithDebInfo");
    m_buildType->addItem("Smallest program", "MinSizeRel");
    m_buildFor = new QComboBox;
    m_buildFor->setObjectName("buildFor");
    m_compiler = new QComboBox;
    m_compiler->setObjectName("compiler");
    m_generator = new QComboBox;
    m_generator->setObjectName("generator");
    m_program = new QComboBox;
    m_program->setObjectName("program");
    m_jobs = new QSpinBox;
    m_jobs->setObjectName("jobs");
    m_jobs->setRange(0, 256);
    m_jobs->setSpecialValueText("Automatic");
    m_runArgs = new QLineEdit;
    m_runArgs->setObjectName("runArgs");
    m_runArgs->setPlaceholderText("Optional, for example: --level 2 \"my file.txt\"");
    m_extraArgs = new QLineEdit;
    m_extraArgs->setObjectName("extraArgs");
    m_extraArgs->setPlaceholderText("Optional, for example: -DMY_OPTION=ON");

    addHelpRow(form, "Build for", m_buildFor, "toolchain", show);
    addHelpRow(form, "Build type", m_buildType, "buildType", show);
    addHelpRow(form, "Compiler", m_compiler, "generators", show);
    addHelpRow(form, "Generator", m_generator, "generators", show);
    addHelpRow(form, "Files at once", m_jobs, "configure", show);
    addHelpRow(form, "Program to run", m_program, "multipleTargets", show);
    addHelpRow(form, "Program arguments", m_runArgs, "run", show);
    addHelpRow(form, "Extra CMake options", m_extraArgs, "extraArgs", show);

    m_output = new QPlainTextEdit;
    m_output->setObjectName("output");
    m_output->setReadOnly(true);
    m_output->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    m_output->setPlaceholderText("Press Build to see what happens here.");
    m_output->setMaximumBlockCount(20000); // a runaway program must not fill the memory
    layout->addWidget(m_output, 1);
    m_input = new QLineEdit;
    m_input->setObjectName("programInput");
    m_input->setPlaceholderText("If your program asks for input, type here and press Enter");
    m_input->setEnabled(false);
    layout->addWidget(m_input);

    for (QComboBox *box : {m_buildFor, m_buildType, m_compiler, m_generator})
        connect(box, &QComboBox::currentIndexChanged, this, &BuildPage::store);
    connect(m_program, &QComboBox::currentIndexChanged, this, [this] {
        if (m_loading)
            return;
        m_settings->runTarget = m_program->currentData().toInt();
        emit changed();
    });
    connect(m_jobs, &QSpinBox::valueChanged, this, &BuildPage::store);
    connect(m_runArgs, &QLineEdit::textChanged, this, &BuildPage::store);
    connect(m_extraArgs, &QLineEdit::textChanged, this, &BuildPage::store);
    connect(m_input, &QLineEdit::returnPressed, this, [this] {
        const QString line = m_input->text();
        m_input->clear();
        append(line + '\n');
        emit inputEntered(line);
    });
}

void BuildPage::detectTools()
{
    if (m_detected)
        return;
    m_detected = true;
    m_buildFor->addItem("This computer", QString());
    if (cmb::canCrossBuildWindows())
        m_buildFor->addItem("Windows (.exe, using MinGW)", "windows");
    m_compilers = cmb::findCompilers();
    m_compiler->addItem("Default (let CMake choose)", QString());
    for (const cmb::Compiler &compiler : std::as_const(m_compilers))
        m_compiler->addItem(compiler.label, compiler.cxx);
    m_generator->addItem("Default", QString());
    for (const QString &name : cmb::findGenerators())
        m_generator->addItem(name, name);
}

void BuildPage::load()
{
    m_loading = true;
    detectTools();
    const cmb::BuildSettings &s = *m_settings;
    const auto select = [](QComboBox *box, const QString &value) {
        int index = box->findData(value);
        if (index < 0) { // saved on this computer earlier, but no longer detected
            box->addItem(value, value);
            index = box->count() - 1;
        }
        box->setCurrentIndex(index);
    };
    select(m_buildFor, s.buildFor);
    select(m_buildType, s.buildType);
    select(m_compiler, s.cxxCompiler);
    select(m_generator, s.generator);
    m_jobs->setValue(s.jobs);
    m_runArgs->setText(s.runArguments);
    m_extraArgs->setText(s.extraArgs);
    m_compiler->setEnabled(!s.forWindows() && !cmb::isVisualStudio(s.generator));
    m_loading = false;
}

void BuildPage::setPrograms(const cmb::Project &project)
{
    const bool loading = m_loading;
    m_loading = true;
    m_program->clear();
    for (const cmb::Target &target : project.targets)
        if (target.type == cmb::TargetType::Executable)
            m_program->addItem(target.name, target.id);
    m_program->setCurrentIndex(qMax(0, m_program->findData(m_settings->runTarget)));
    // Nothing to choose with fewer than two, or while a job is running.
    m_program->setEnabled(m_program->count() > 1 && !m_input->isEnabled());
    m_loading = loading;
}

void BuildPage::store()
{
    if (m_loading)
        return;
    cmb::BuildSettings &s = *m_settings;
    s.buildFor = m_buildFor->currentData().toString();
    s.buildType = m_buildType->currentData().toString();
    const QString cxx = m_compiler->currentData().toString();
    if (cxx != s.cxxCompiler) {
        s.cxxCompiler = cxx;
        s.cCompiler.clear();
        for (const cmb::Compiler &compiler : std::as_const(m_compilers))
            if (compiler.cxx == cxx)
                s.cCompiler = compiler.c;
    }
    s.generator = m_generator->currentData().toString();
    s.jobs = m_jobs->value();
    s.runArguments = m_runArgs->text();
    s.extraArgs = m_extraArgs->text();
    m_compiler->setEnabled(!s.forWindows() && !cmb::isVisualStudio(s.generator));
    emit changed();
}

void BuildPage::append(const QString &text)
{
    // insertText, not appendPlainText: output arrives in pieces that split lines.
    QTextCursor cursor(m_output->document());
    cursor.movePosition(QTextCursor::End);
    cursor.insertText(text);
    m_output->setTextCursor(cursor);
    m_output->ensureCursorVisible();
}

void BuildPage::clearOutput() { m_output->clear(); }

void BuildPage::setRunning(bool running)
{
    m_input->setEnabled(running);
    for (QWidget *w : {static_cast<QWidget *>(m_buildType), static_cast<QWidget *>(m_generator),
                       static_cast<QWidget *>(m_jobs), static_cast<QWidget *>(m_extraArgs),
                       static_cast<QWidget *>(m_runArgs),
                       static_cast<QWidget *>(m_buildFor)})
        w->setEnabled(!running);
    m_program->setEnabled(!running && m_program->count() > 1);
    m_compiler->setEnabled(!running && !m_settings->forWindows()
                           && !cmb::isVisualStudio(m_settings->generator));
}

} // namespace gui
