#pragma once

#include <QWidget>

class QLineEdit;
class QTextBrowser;
class QTreeWidget;

namespace gui {

// Searchable list of CMake features with a plain-English explanation of each.
class GuidePage : public QWidget {
    Q_OBJECT
public:
    explicit GuidePage(QWidget *parent = nullptr);
    void showTopic(const QString &id);

private:
    void filter(const QString &text);

    QLineEdit *m_search;
    QTreeWidget *m_tree;
    QTextBrowser *m_view;
};

} // namespace gui
