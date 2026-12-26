#pragma once

#include "core/Build.h"
#include "core/Project.h"
#include "gui/Widgets.h"

#include <QWidget>

class QComboBox;
class QLineEdit;
class QPlainTextEdit;
class QSpinBox;

namespace gui {

// Build choices on top, everything CMake and your program print underneath.
class BuildPage : public QWidget {
    Q_OBJECT
public:
    BuildPage(cmb::BuildSettings *settings, const ShowTopic &show, QWidget *parent = nullptr);
    void load();
    void append(const QString &text);
    void clearOutput();
    void setRunning(bool running);
    void setPrograms(const cmb::Project &project); // fill "Program to run"

signals:
    void changed();
    void inputEntered(const QString &line);

private:
    void detectTools(); // once, the first time a project is loaded
    void store();

    cmb::BuildSettings *m_settings;
    bool m_loading = true;
    bool m_detected = false;
    QList<cmb::Compiler> m_compilers;
    QComboBox *m_buildType, *m_compiler, *m_generator, *m_program, *m_buildFor;
    QSpinBox *m_jobs;
    QLineEdit *m_runArgs, *m_extraArgs, *m_input;
    QPlainTextEdit *m_output;
};

} // namespace gui
