#pragma once

#include <QPlainTextEdit>

class MarkdownHighlighter;

class MarkdownEditor : public QPlainTextEdit {
    Q_OBJECT

public:
    explicit MarkdownEditor(QWidget* parent = nullptr);
    void attachDocument(QTextDocument* document);
    MarkdownHighlighter* highlighter() const;
    enum class Format {
        Heading1, Heading2, Heading3, Bold, Italic, Strike, InlineCode, CodeBlock,
        Quote, BulletList, OrderedList, TaskList, Link, Image, Table, Rule
    };
    void applyFormat(Format format);
    int topSourcePosition() const;
    void scrollToSourcePosition(int position);

protected:
    void changeEvent(QEvent* event) override;

private:
    MarkdownHighlighter* m_highlighter = nullptr;
};
