#include "markdown_fences.h"

#include <QRegularExpression>

namespace MarkdownFences {
QList<Block> parse(const QString& source)
{
    static const QRegularExpression quotes(QStringLiteral("^(?: {0,3}>[ \\t]?)*"));
    static const QRegularExpression list(QStringLiteral("^( *)(?:[-+*]|[0-9]{1,9}[.)])[ \\t]+"));
    static const QRegularExpression fence(QStringLiteral("^( *)(`{3,}|~{3,})([^\\n]*)$"));
    QList<Block> blocks;
    QChar character;
    qsizetype length = 0;
    int quoteDepth = 0;
    int listIndent = 0;
    int bodyIndent = 0;
    int quoteListStart = -1;
    int quoteListWidth = 0;
    qsizetype position = 0;
    while (position < source.size()) {
        const qsizetype newline = source.indexOf(QLatin1Char('\n'), position);
        const qsizetype end = newline < 0 ? source.size() : newline + 1;
        QString line = source.mid(position, (newline < 0 ? end : newline) - position);
        if (line.endsWith(QLatin1Char('\r'))) {
            line.chop(1);
        }
        int quoteLength = static_cast<int>(quotes.match(line).capturedLength());
        int depth = static_cast<int>(line.left(quoteLength).count(QLatin1Char('>')));
        const bool leftQuotedList = length > 0 && quoteListStart >= 0
            && line.mid(quoteListStart, quoteListWidth)
                != QString(quoteListWidth, QLatin1Char(' '));
        if (length > 0 && (depth < quoteDepth || leftQuotedList)) {
            blocks.last().end = position;
            length = 0;
        }
        if (length > 0) {
            // Extra '>' characters inside code are literal, not new containers.
            int strip = 0;
            for (int count = 0; count < quoteDepth; ++count) {
                strip = static_cast<int>(line.indexOf(QLatin1Char('>'), strip)) + 1;
                if (strip < line.size() && (line.at(strip) == QLatin1Char(' ')
                                          || line.at(strip) == QLatin1Char('\t'))) {
                    ++strip;
                }
            }
            quoteLength = strip;
            depth = quoteDepth;
        }
        QString content = line.mid(quoteLength);
        int offset = quoteLength;
        int markerStart = -1;
        int markerLength = 0;
        bool quotedList = false;
        const auto item = list.match(content);
        if (item.hasMatch() && length == 0 && item.capturedLength(1) <= listIndent + 3) {
            listIndent = static_cast<int>(item.capturedLength());
            markerStart = offset;
            markerLength = listIndent;
            offset += listIndent;
            content = content.mid(listIndent);
            // A quote can follow an inline list marker, with outer quotes too.
            // Limit this profile to unindented, short space-only markers: the
            // existing quote scanner can then recognise every continuation.
            const auto inner = quotes.match(content);
            if (item.capturedLength(1) == 0 && markerLength <= 3
                && !item.captured().contains(QLatin1Char('\t')) && inner.capturedLength() > 0) {
                const int quoted = static_cast<int>(inner.capturedLength());
                depth += static_cast<int>(content.left(quoted).count(QLatin1Char('>')));
                offset += quoted;
                quoteLength = offset;
                content = content.mid(quoted);
                quotedList = true;
            }
        } else if (length == 0 && !content.trimmed().isEmpty()) {
            int indent = 0;
            while (indent < content.size() && content.at(indent) == QLatin1Char(' ')) {
                ++indent;
            }
            if (indent < listIndent) {
                listIndent = 0;
            }
        }
        const auto match = fence.match(content);
        bool delimiter = false;
        if (match.hasMatch() && (length == 0 || depth == quoteDepth)) {
            const QString run = match.captured(2);
            const QString info = match.captured(3).trimmed();
            if (length > 0) {
                if (run.at(0) == character && run.size() >= length && info.isEmpty()
                    && match.capturedLength(1) <= listIndent + 3) {
                    blocks.last().end = end;
                    blocks.last().closed = true;
                    length = 0;
                    delimiter = true;
                }
            } else if (match.capturedLength(1) <= listIndent + 3
                       && (run.at(0) != QLatin1Char('`') || !info.contains(QLatin1Char('`')))) {
                character = run.at(0);
                length = run.size();
                quoteDepth = depth;
                quoteListStart = quotedList ? markerStart : -1;
                quoteListWidth = markerLength;
                const int fenceIndent = static_cast<int>(match.capturedLength(1));
                bodyIndent = fenceIndent + offset - quoteLength;
                Block block;
                block.start = position;
                block.end = source.size();
                block.infoStart = position + offset + match.capturedEnd(2);
                block.infoEnd = position + line.size();
                block.prefix = line.left(offset + fenceIndent);
                block.continuationPrefix = block.prefix;
                if (markerStart >= 0) {
                    block.continuationPrefix.replace(markerStart, markerLength,
                                                     QString(markerLength, QLatin1Char(' ')));
                }
                block.language = info.section(QRegularExpression(QStringLiteral("\\s+")), 0, 0);
                blocks.append(block);
                delimiter = true;
            }
        }
        if (!delimiter && length > 0) {
            int strip = 0;
            while (strip < bodyIndent && strip < content.size()
                   && content.at(strip) == QLatin1Char(' ')) {
                ++strip;
            }
            blocks.last().source += content.mid(strip) + QLatin1Char('\n');
        }
        position = end;
    }
    return blocks;
}
QString diagnostic(const Block& block)
{
    if (!block.closed) {
        return QStringLiteral("Mermaid: незакрытое ограждение.");
    }
    if (block.source.trimmed().isEmpty()) {
        return QStringLiteral("Mermaid: пустая диаграмма.");
    }
    return {};
}
} // namespace MarkdownFences
