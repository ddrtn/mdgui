#include "markdown_editor.h"
#include "markdown_highlighter.h"

#include <QEvent>
#include <QFontDatabase>
#include <QFontMetricsF>
#include <QRegularExpression>
#include <QScrollBar>
#include <QTextBlock>
#include <QTextLayout>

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

int MarkdownEditor::topSourcePosition() const
{
    return cursorForPosition(QPoint(0, 1)).position();
}

void MarkdownEditor::scrollToSourcePosition(int position)
{
    const auto block = document()->findBlock(qBound(0, position, document()->characterCount() - 1));
    if (!block.isValid()) { return; }
    // Request the block layout without moving the editing cursor or selection.
    blockBoundingRect(block);
    const auto line = block.layout()->lineForTextPosition(position - block.position());
    verticalScrollBar()->setValue(block.firstLineNumber() + (line.isValid() ? line.lineNumber() : 0));
}

void MarkdownEditor::applyFormat(Format format)
{
    if (isReadOnly()) {
        return;
    }
    auto cursor = textCursor();
    const bool selected = cursor.hasSelection();
    const bool backwards = cursor.anchor() > cursor.position();
    QString body = cursor.selectedText();
    body.replace(QChar::ParagraphSeparator, QLatin1Char('\n'));
    QString replacement;
    int innerStart = 0;
    int innerLength = 0;
    const bool lines = format <= Format::Heading3
        || (format >= Format::Quote && format <= Format::TaskList);
    cursor.beginEditBlock();
    if (lines) {
        const int start = cursor.selectionStart();
        const int end = cursor.selectionEnd();
        const auto first = document()->findBlock(start);
        // A selection ending at the next line's start excludes that line.
        const auto last = document()->findBlock(end > start ? end - 1 : end);
        cursor.setPosition(first.position());
        cursor.setPosition(last.position() + last.length() - 1, QTextCursor::KeepAnchor);
        body = cursor.selectedText();
        body.replace(QChar::ParagraphSeparator, QLatin1Char('\n'));
        auto blocks = body.split(QLatin1Char('\n'));
        const int level = static_cast<int>(format) + 1;
        for (qsizetype i = 0; i < blocks.size(); ++i) {
            QString prefix;
            if (format <= Format::Heading3) {
                blocks[i].remove(QRegularExpression(QStringLiteral("^#{1,6}[ \\t]+")));
                prefix = QString(level, QLatin1Char('#')) + QLatin1Char(' ');
            } else if (format == Format::Quote) {
                prefix = QStringLiteral("> ");
            } else if (format == Format::BulletList) {
                prefix = QStringLiteral("- ");
            } else if (format == Format::OrderedList) {
                prefix = QStringLiteral("%1. ").arg(i + 1);
            } else {
                prefix = QStringLiteral("- [ ] ");
            }
            blocks[i].prepend(prefix);
            if (i == 0) {
                innerStart = static_cast<int>(prefix.size());
            }
        }
        replacement = blocks.join(QLatin1Char('\n'));
        innerLength = selected ? static_cast<int>(replacement.size()) : 0;
        if (selected) {
            innerStart = 0;
        } else {
            innerStart += qMin(start - first.position(),
                               static_cast<int>(blocks.first().size()) - innerStart);
        }
    } else {
        if (!selected) {
            body = format == Format::CodeBlock || format == Format::InlineCode
                ? tr("код") : tr("текст");
        }
        QString left;
        QString right;
        switch (format) {
        case Format::Bold: left = right = QStringLiteral("**"); break;
        case Format::Italic: left = right = QStringLiteral("*"); break;
        case Format::Strike: left = right = QStringLiteral("~~"); break;
        case Format::InlineCode:
        case Format::CodeBlock: {
            int width = format == Format::CodeBlock ? 3 : 1;
            auto runs = QRegularExpression(QStringLiteral("`+")).globalMatch(body);
            while (runs.hasNext()) {
                width = qMax(width, static_cast<int>(runs.next().capturedLength()) + 1);
            }
            const QString fence(width, QLatin1Char('`'));
            if (format == Format::CodeBlock) {
                left = fence + QLatin1Char('\n');
                right = (body.endsWith(QLatin1Char('\n')) ? QString() : QStringLiteral("\n"))
                    + fence;
            } else {
                const bool padding = body.startsWith(QLatin1Char('`'))
                    || body.endsWith(QLatin1Char('`'))
                    || (body.startsWith(QLatin1Char(' ')) && body.endsWith(QLatin1Char(' '))
                        && !body.trimmed().isEmpty());
                left = fence + (padding ? QStringLiteral(" ") : QString());
                right = (padding ? QStringLiteral(" ") : QString()) + fence;
            }
            break;
        }
        case Format::Link:
            left = QStringLiteral("["); right = QStringLiteral("](https://)"); break;
        case Format::Image:
            left = QStringLiteral("!["); right = QStringLiteral("](image.png)"); break;
        case Format::Table: {
            const auto rows = selected ? body.split(QLatin1Char('\n')) : QStringList{tr("текст")};
            replacement = tr("| Колонка 1 | Колонка 2 |\n| --- | --- |\n");
            for (QString row : rows) {
                row.replace("\\", "\\\\");
                row.replace("|", "\\|");
                replacement += "| " + row + " |  |\n";
            }
            replacement.chop(1);
            break;
        }
        case Format::Rule:
            replacement = selected ? body + QStringLiteral("\n\n---") : QStringLiteral("---");
            break;
        default: break;
        }
        if (replacement.isEmpty()) {
            replacement = left + body + right;
            innerStart = static_cast<int>(left.size());
            innerLength = static_cast<int>(body.size());
        } else {
            innerLength = static_cast<int>(replacement.size());
        }
        if (format == Format::CodeBlock || format == Format::Table || format == Format::Rule) {
            // Blank boundaries avoid a rule becoming a setext heading and keep
            // inserted block markup separate from neighbouring prose.
            if (cursor.selectionStart() > 0) {
                replacement.prepend(QStringLiteral("\n\n"));
                innerStart += 2;
            }
            if (cursor.selectionEnd() < document()->characterCount() - 1) {
                replacement.append(QStringLiteral("\n\n"));
            }
        }
    }
    const int insertion = cursor.selectionStart();
    cursor.insertText(replacement);
    cursor.endEditBlock();
    const int first = insertion + innerStart;
    const int last = first + innerLength;
    cursor.setPosition(backwards && selected ? last : first);
    cursor.setPosition(backwards && selected ? first : last, QTextCursor::KeepAnchor);
    setTextCursor(cursor);
    setFocus();
}

void MarkdownEditor::changeEvent(QEvent* event)
{
    QPlainTextEdit::changeEvent(event);
    if (m_highlighter && event->type() == QEvent::PaletteChange) {
        m_highlighter->setDarkTheme(palette().color(QPalette::Base).lightness() < 128);
    }
}
