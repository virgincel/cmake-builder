#pragma once

#include <QSyntaxHighlighter>

namespace gui {

// Colours commands, keywords, strings and comments in the preview.
class CMakeHighlighter : public QSyntaxHighlighter {
public:
    using QSyntaxHighlighter::QSyntaxHighlighter;

protected:
    void highlightBlock(const QString &text) override;
};

} // namespace gui
