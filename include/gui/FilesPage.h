#pragma once

#include "core/Project.h"
#include "core/Scanner.h"
#include "gui/Widgets.h"

#include <QWidget>

class QCheckBox;
class QComboBox;
class QGroupBox;
class QLabel;
class QListWidget;
class QListWidgetItem;
class QPushButton;

namespace gui {

class FilesPage : public QWidget {
    Q_OBJECT
public:
    FilesPage(cmb::Project *project, int *current, const ShowTopic &show,
              QWidget *parent = nullptr);
    void setRoot(const QString &root) { m_root = root; }
    void load();                             // widgets from project
    void showFiles(const cmb::FileSet &set); // fill the file list

signals:
    void changed();           // settings changed, so files must be searched again
    void starterRequested();  // "create a starter main file"
    void targetSelected();    // another target was picked in the box at the top

private:
    cmb::Target &target() { return m_project->targets[*m_current]; }
    void storeMode(); // copy the two file-choosing controls into the project
    void updateMode();
    void itemToggled(QListWidgetItem *item);
    void addFolder(QStringList &list);
    void removeSelected(QListWidget *widget, QStringList &list);
    void addFiles();
    void setSystem(); // apply "Build on" to the selected folders and files

    cmb::Project *m_project;
    int *m_current; // position of the target being edited, shared with the Targets page
    QWidget *m_targetRow;
    QComboBox *m_target;
    QString m_root;
    bool m_loading = false;
    QComboBox *m_mode, *m_system;
    QCheckBox *m_auto;
    QLabel *m_modeHint, *m_summary;
    QGroupBox *m_folderBox;
    QListWidget *m_folders, *m_files, *m_includes;
    QPushButton *m_addFiles, *m_removeFiles, *m_starter;
};

} // namespace gui
