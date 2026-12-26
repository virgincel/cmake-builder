#pragma once

#include <QToolButton>
#include <QWidget>

#include <functional>

class QFormLayout;
class QLabel;

namespace gui {

using ShowTopic = std::function<void(const QString &)>;

// The small "?" button that jumps to a feature guide topic.
QToolButton *helpButton(const QString &topic, const ShowTopic &show, QWidget *parent);

// A form row made of a field followed by its "?" button.
void addHelpRow(QFormLayout *form, const QString &label, QWidget *field, const QString &topic,
                const ShowTopic &show);

// Grey explanatory text under a heading or field.
QLabel *hint(const QString &text, QWidget *parent = nullptr);

} // namespace gui
