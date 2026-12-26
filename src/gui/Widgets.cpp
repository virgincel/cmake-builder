#include "gui/Widgets.h"

#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>

namespace gui {

QToolButton *helpButton(const QString &topic, const ShowTopic &show, QWidget *parent)
{
    auto *button = new QToolButton(parent);
    button->setText("?");
    button->setToolTip("What is this?");
    button->setAccessibleName("Help");
    QObject::connect(button, &QToolButton::clicked, button, [topic, show] { show(topic); });
    return button;
}

void addHelpRow(QFormLayout *form, const QString &label, QWidget *field, const QString &topic,
                const ShowTopic &show)
{
    auto *row = new QHBoxLayout;
    row->addWidget(field, 1);
    row->addWidget(helpButton(topic, show, field->parentWidget()));
    form->addRow(label, row);
}

QLabel *hint(const QString &text, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    label->setWordWrap(true);
    label->setForegroundRole(QPalette::PlaceholderText);
    return label;
}

} // namespace gui
