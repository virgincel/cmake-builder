#include "gui/GuidePage.h"
#include "core/Guide.h"

#include <QFontDatabase>
#include <QHeaderView>
#include <QLineEdit>
#include <QSplitter>
#include <QTextBrowser>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace gui {
namespace {

QString paragraph(const QString &text)
{
    return "<p>" + text.toHtmlEscaped().replace('\n', "<br>") + "</p>";
}

QString html(const cmb::GuideTopic &topic)
{
    QString out = "<h2>" + topic.title.toHtmlEscaped() + "</h2>";
    if (topic.part > cmb::kCurrentPart)
        out += "<p><i>Not in the app.</i></p>";
    out += "<h3>What it is</h3>" + paragraph(topic.what);
    out += "<h3>How to use it here</h3>" + paragraph(topic.how);
    if (!topic.code.isEmpty()) {
        const QString mono = QFontDatabase::systemFont(QFontDatabase::FixedFont).family();
        out += "<h3>In CMake</h3><pre style=\"font-family:'" + mono + "'\">"
               + topic.code.toHtmlEscaped() + "</pre>";
    }
    return out;
}

} // namespace

GuidePage::GuidePage(QWidget *parent) : QWidget(parent)
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    m_search = new QLineEdit;
    m_search->setObjectName("guideSearch");
    m_search->setPlaceholderText("Search, for example: library, include, Windows");
    m_search->setClearButtonEnabled(true);
    layout->addWidget(m_search);

    auto *splitter = new QSplitter(this);
    m_tree = new QTreeWidget;
    m_tree->setObjectName("guideTree");
    m_tree->setHeaderHidden(true);
    m_view = new QTextBrowser;
    m_view->setObjectName("guideView");
    splitter->addWidget(m_tree);
    splitter->addWidget(m_view);
    splitter->setStretchFactor(0, 2);
    splitter->setStretchFactor(1, 3);
    splitter->setSizes({320, 520});
    layout->addWidget(splitter, 1);

    QTreeWidgetItem *category = nullptr;
    for (const cmb::GuideTopic &topic : cmb::guideTopics()) {
        if (!category || category->text(0) != topic.category) {
            // Categories may be listed in several places; reuse an existing heading.
            const auto same = m_tree->findItems(topic.category, Qt::MatchExactly);
            category = same.isEmpty() ? new QTreeWidgetItem(m_tree, {topic.category})
                                      : same.first();
            category->setExpanded(true);
        }
        QString label = topic.title;
        if (topic.part > cmb::kCurrentPart)
            label += QStringLiteral("  (not in the app)");
        auto *item = new QTreeWidgetItem(category, {label});
        item->setData(0, Qt::UserRole, topic.id);
    }

    connect(m_tree, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem *item) {
        if (!item)
            return;
        const QString id = item->data(0, Qt::UserRole).toString();
        for (const cmb::GuideTopic &topic : cmb::guideTopics())
            if (topic.id == id)
                m_view->setHtml(html(topic));
    });
    connect(m_search, &QLineEdit::textChanged, this, &GuidePage::filter);
    showTopic("cmake");
}

void GuidePage::showTopic(const QString &id)
{
    m_search->clear();
    for (int c = 0; c < m_tree->topLevelItemCount(); ++c) {
        QTreeWidgetItem *category = m_tree->topLevelItem(c);
        for (int i = 0; i < category->childCount(); ++i) {
            if (category->child(i)->data(0, Qt::UserRole).toString() == id) {
                m_tree->setCurrentItem(category->child(i));
                m_tree->scrollToItem(category->child(i));
                return;
            }
        }
    }
}

void GuidePage::filter(const QString &text)
{
    for (int c = 0; c < m_tree->topLevelItemCount(); ++c) {
        QTreeWidgetItem *category = m_tree->topLevelItem(c);
        bool any = false;
        for (int i = 0; i < category->childCount(); ++i) {
            QTreeWidgetItem *item = category->child(i);
            const QString id = item->data(0, Qt::UserRole).toString();
            bool match = text.isEmpty();
            for (const cmb::GuideTopic &t : cmb::guideTopics())
                if (!match && t.id == id)
                    match = QString(t.title + ' ' + t.what + ' ' + t.how + ' ' + t.code)
                                .contains(text, Qt::CaseInsensitive);
            item->setHidden(!match);
            any |= match;
        }
        category->setHidden(!any);
    }
}

} // namespace gui
