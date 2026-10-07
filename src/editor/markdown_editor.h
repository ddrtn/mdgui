#pragma once

#include <QPlainTextEdit>

class MarkdownHighlighter;

class MarkdownEditor : public QPlainTextEdit {
    Q_OBJECT

public:
    explicit MarkdownEditor(QWidget* parent = nullptr);
    void attachDocument(QTextDocument* document);
    MarkdownHighlighter* highlighter() const;

protected:
    void changeEvent(QEvent* event) override;

private:
    MarkdownHighlighter* m_highlighter = nullptr;
};
