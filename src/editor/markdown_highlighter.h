#pragma once

#include <QSyntaxHighlighter>
#include <QTextCharFormat>

class MarkdownHighlighter : public QSyntaxHighlighter {
    Q_OBJECT

public:
    enum Kind { Heading = 1, Strong, Emphasis, Strike, Link, Marker, Code, Fence, Math };
    static constexpr int KindProperty = QTextFormat::UserProperty + 1;

    explicit MarkdownHighlighter(QTextDocument* document);
    void setDarkTheme(bool dark);

protected:
    void highlightBlock(const QString& text) override;

private:
    QTextCharFormat formatFor(Kind kind) const;
    bool m_dark = false;
};
