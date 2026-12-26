#pragma once

#include "core/Project.h"
#include "gui/Widgets.h"

#include <QWidget>

class QCheckBox;
class QComboBox;
class QGroupBox;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QTableWidget;

namespace gui {

class ProjectPage : public QWidget {
    Q_OBJECT
public:
    ProjectPage(cmb::Project *project, const ShowTopic &show, QWidget *parent = nullptr);
    void load(); // fill the widgets from the project

signals:
    void changed();

private:
    void store(); // copy the widgets into the project
    void loadOptions();
    void storeOptions();

    cmb::Project *m_project;
    QTableWidget *m_options;
    QPushButton *m_removeOption;
    QCheckBox *m_package;
    QPlainTextEdit *m_packageFolders, *m_packageFiles;
    QGroupBox *m_kept; // only shown for imported projects
    QPlainTextEdit *m_keptBefore, *m_keptSetup, *m_keptAfter;
    // Stays true until load() so signals fired while building the page do nothing.
    bool m_loading = true;
    QLineEdit *m_name, *m_version, *m_description, *m_minimum;
    QComboBox *m_cStandard, *m_cxxStandard;
    QCheckBox *m_useC, *m_useCxx, *m_required, *m_extensions, *m_compileCommands, *m_comments, *m_presets;
};

} // namespace gui
