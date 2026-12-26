#pragma once

#include "core/Project.h"
#include "gui/Widgets.h"

#include <QWidget>

class QCheckBox;
class QComboBox;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QTreeWidget;

namespace gui {

// The programs and libraries of the project, and the settings of the selected one.
class TargetsPage : public QWidget {
    Q_OBJECT
public:
    TargetsPage(cmb::Project *project, int *current, const ShowTopic &show,
                QWidget *parent = nullptr);
    void load(); // fill the widgets from the project

signals:
    void changed();        // a setting changed
    void targetsChanged(); // a target was added, removed or selected: search files again

private:
    cmb::Target &target() { return m_project->targets[*m_current]; }
    void add(cmb::TargetType type);
    void remove();
    void loadTarget(); // the settings of the selected target
    void loadLinks();
    void store();
    void storeLinks();
    void loadSystem(); // the Windows-only or Linux-only settings
    void storeSystem();
    cmb::SystemSettings &systemSettings();
    QString listText(const cmb::Target &target) const;

    cmb::Project *m_project;
    int *m_current;
    // Stays true until load() so signals fired while building the page do nothing.
    bool m_loading = true;
    QListWidget *m_list;
    QPushButton *m_remove;
    QLineEdit *m_name, *m_flags;
    QComboBox *m_type, *m_warnings, *m_system;
    QPlainTextEdit *m_definitions, *m_systemLibraries, *m_systemDefinitions;
    QLineEdit *m_systemFlags;
    QTreeWidget *m_links;
    QCheckBox *m_inPackage;
    QPlainTextEdit *m_beforeBuild, *m_afterBuild;
};

} // namespace gui
