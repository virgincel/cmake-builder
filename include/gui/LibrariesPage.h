#pragma once

#include "core/Build.h"
#include "core/Packages.h"
#include "core/Project.h"
#include "gui/Widgets.h"

#include <QDialog>
#include <QProcess>
#include <QTemporaryDir>
#include <QWidget>

#include <functional>
#include <memory>

class QComboBox;
class QFormLayout;
class QGroupBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QTreeWidget;

namespace gui {

// The list to pick a library from: well-known ones first, then everything found installed.
class LibraryDialog : public QDialog {
    Q_OBJECT
public:
    explicit LibraryDialog(QWidget *parent = nullptr);
    cmb::Dependency chosen() const { return m_chosen; }

private:
    struct Choice {
        cmb::Dependency installed, download; // empty name = not possible
    };
    void addChoice(const QString &text, const Choice &choice);
    void filter(const QString &text);
    void updateButtons();
    void choose(bool download);

    QList<Choice> m_choices;
    cmb::Dependency m_chosen;
    QListWidget *m_list;
    QPushButton *m_use, *m_download;
};

// Outside libraries: add them, say how they are found, and who uses them.
class LibrariesPage : public QWidget {
    Q_OBJECT
public:
    LibrariesPage(cmb::Project *project, const int *currentTarget,
                  const cmb::BuildSettings *build, const ShowTopic &show,
                  QWidget *parent = nullptr);
    ~LibrariesPage() override;
    void setRoot(const QString &root) { m_root = root; }
    void load();
    void reset(); // another project was opened
    // Adds the library, lets the current target use it and looks up its names if needed.
    void add(const cmb::Dependency &dependency);
    bool isLookingUp() const { return m_lookup != nullptr; }

    // Tests replace this to choose without a dialog.
    std::function<bool(cmb::Dependency *)> chooseLibrary;

signals:
    void changed();
    void lookupFinished(bool found);

private:
    cmb::Dependency *selected();
    void loadSelected();
    void loadUsers();
    void loadFound();
    void store();
    void storeUsers();
    void storeFound();
    void remove();
    void lookUp();
    void stopLookup();
    void setRowShown(QWidget *field, bool shown);
    QString listText(const cmb::Dependency &d) const;

    QString m_root;
    cmb::Project *m_project;
    const int *m_currentTarget;
    const cmb::BuildSettings *m_build;
    bool m_loading = true;
    int m_selected = -1; // position in the project's dependencies

    QProcess *m_lookup = nullptr;
    std::unique_ptr<QTemporaryDir> m_lookupDir;
    int m_lookupId = 0;                        // Dependency::id being looked up
    QHash<QString, QStringList> m_found;       // package name -> targets it offers

    QListWidget *m_list, *m_foundList;
    QPushButton *m_remove, *m_lookUpButton;
    QGroupBox *m_usersBox, *m_settingsBox;
    QTreeWidget *m_users;
    QFormLayout *m_form;
    QLabel *m_note;
    QComboBox *m_system;
    QLineEdit *m_name, *m_version, *m_components, *m_url, *m_tag, *m_targets;
    QPlainTextEdit *m_includes, *m_libraries;
    QWidget *m_includeRow, *m_libraryRow;
};

} // namespace gui
