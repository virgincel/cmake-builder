#include "gui/CMakeHighlighter.h"

#include <QGuiApplication>
#include <QPalette>
#include <QRegularExpression>

namespace gui {

void CMakeHighlighter::highlightBlock(const QString &text)
{
    const bool dark = QGuiApplication::palette().color(QPalette::Base).lightness() < 128;
    const auto paint = [&](const QRegularExpression &re, const QColor &color) {
        auto it = re.globalMatch(text);
        while (it.hasNext()) {
            const auto match = it.next();
            setFormat(match.capturedStart(), match.capturedLength(), color);
        }
    };
    static const QRegularExpression command(QStringLiteral("^\\s*[A-Za-z_]+(?=\\()"));
    static const QRegularExpression keyword(QStringLiteral("\\b[A-Z][A-Z_]{2,}\\b"));
    static const QRegularExpression string(QStringLiteral("\"(?:\\\\.|[^\"\\\\])*\""));
    static const QRegularExpression comment(QStringLiteral("^\\s*#.*$"));
    paint(command, dark ? QColor(0x7a, 0xb8, 0xff) : QColor(0x00, 0x55, 0xaa));
    paint(keyword, dark ? QColor(0xd7, 0x9c, 0xff) : QColor(0x7a, 0x1f, 0xa2));
    paint(string, dark ? QColor(0xe5, 0xb5, 0x67) : QColor(0x8a, 0x53, 0x00));
    paint(comment, dark ? QColor(0x86, 0xb3, 0x86) : QColor(0x3d, 0x7a, 0x3d));
}

} // namespace gui
