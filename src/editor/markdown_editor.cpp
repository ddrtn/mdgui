#include "markdown_editor.h"
#include "markdown_highlighter.h"

#include <QEvent>
#include <QFontDatabase>
#include <QFontMetricsF>

MarkdownEditor::MarkdownEditor(QWidget* parent) : QPlainTextEdit(parent)
{
    setObjectName(QStringLiteral("markdownEditor"));
    setAccessibleName(tr("Редактор Markdown"));
    setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    setTabStopDistance(QFontMetricsF(font()).horizontalAdvance(QLatin1Char(' ')) * 4);
    setLineWrapMode(QPlainTextEdit::WidgetWidth);
    setPlaceholderText(tr("Начните писать Markdown или откройте файл…"));
}

void MarkdownEditor::attachDocument(QTextDocument* document)
{
    delete m_highlighter;
    m_highlighter = nullptr;
    setDocument(document);
    document->setDefaultFont(font());
    m_highlighter = new MarkdownHighlighter(document);
    m_highlighter->setDarkTheme(palette().color(QPalette::Base).lightness() < 128);
}

MarkdownHighlighter* MarkdownEditor::highlighter() const { return m_highlighter; }

void MarkdownEditor::changeEvent(QEvent* event)
{
    QPlainTextEdit::changeEvent(event);
    if (m_highlighter && event->type() == QEvent::PaletteChange) {
        m_highlighter->setDarkTheme(palette().color(QPalette::Base).lightness() < 128);
    }
}
