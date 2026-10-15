#include "markdown_fences.h"

#include <QRegularExpression>

namespace {
struct MappedLine {
    QString text;
    QList<qsizetype> offsets;

    qsizetype originalOffset(qsizetype offset) const
    {
        if (offsets.isEmpty()) {
            return offset;
        }
        if (offset < offsets.size()) {
            return offsets.at(offset);
        }
        return offsets.last() + offset - (offsets.size() - 1);
    }
};

MappedLine prefixTabs(const QString& source, qsizetype end);

struct QuoteStart {
    qsizetype offset = 0;
    int column = 0;
    int padding = 0;
};

struct QuotePrefix {
    QuoteStart end;
    int depth = 0;
};

QuotePrefix scanQuotes(const QString& source, int maxDepth, QuoteStart origin = {})
{
    qsizetype cursor = origin.offset;
    int column = origin.column;
    int depth = 0;
    int padding = origin.padding;
    while (maxDepth < 0 || depth < maxDepth) {
        qsizetype marker = cursor;
        int markerColumn = column;
        int indent = padding;
        while (marker < source.size() && (source.at(marker) == QLatin1Char(' ')
                                         || source.at(marker) == QLatin1Char('\t'))) {
            const int width = source.at(marker) == QLatin1Char('\t') ? 4 - markerColumn % 4 : 1;
            ++marker;
            indent += width;
            markerColumn += width;
        }
        if (indent > 3 || marker == source.size() || source.at(marker) != QLatin1Char('>')) {
            break;
        }
        cursor = marker + 1;
        column = markerColumn + 1;
        padding = 0;
        if (cursor < source.size() && (source.at(cursor) == QLatin1Char(' ')
                                      || source.at(cursor) == QLatin1Char('\t'))) {
            // A quote consumes one column, not the whole tab stop. Remaining
            // columns count toward the next quote or the fenced code margin.
            const int width = source.at(cursor) == QLatin1Char('\t') ? 4 - column % 4 : 1;
            ++cursor;
            column += width;
            padding = width - 1;
        }
        ++depth;
    }
    return {{cursor, column, padding}, depth};
}

MappedLine quoteTabs(const QString& source, int maxDepth, int codeIndent = 0,
                     QChar delimiter = {}, qsizetype minimum = 0, QuoteStart origin = {})
{
    const auto prefix = scanQuotes(source, maxDepth, origin);
    qsizetype cursor = prefix.end.offset;
    int column = prefix.end.column;
    int padding = prefix.end.padding;
    const int depth = prefix.depth;
    if (depth == 0) {
        return {source, {}};
    }
    bool closing = false;
    if (minimum > 0) {
        qsizetype start = cursor;
        int closingColumn = column;
        int closingIndent = padding;
        while (start < source.size() && (source.at(start) == QLatin1Char(' ')
                                        || source.at(start) == QLatin1Char('\t'))) {
            const int width = source.at(start) == QLatin1Char('\t') ? 4 - closingColumn % 4 : 1;
            ++start;
            closingColumn += width;
            closingIndent += width;
        }
        if (closingIndent <= 3 && start < source.size() && source.at(start) == delimiter) {
            const QString run = source.mid(start).trimmed();
            closing = run.size() >= minimum && run.count(delimiter) == run.size();
        }
    }
    // Opening lines scan through the code margin to find a fence. In a body,
    // stop at the removable margin unless this is a valid closing delimiter.
    // Short/wrong/indented delimiters and following literal tabs stay intact.
    while (cursor < source.size() && (maxDepth < 0 || closing || padding < codeIndent)
           && (source.at(cursor) == QLatin1Char(' ') || source.at(cursor) == QLatin1Char('\t'))) {
        const int width = source.at(cursor) == QLatin1Char('\t') ? 4 - column % 4 : 1;
        ++cursor;
        column += width;
        padding += width;
    }
    const QString remainder = source.mid(cursor);
    if (maxDepth < 0 && !remainder.startsWith(QStringLiteral("```"))
        && !remainder.startsWith(QStringLiteral("~~~"))) {
        // A single list marker may follow the initial quote chain. Map both
        // prefixes together so tabs keep their global four-column stops.
        static const QRegularExpression listFence(QStringLiteral(
            "^(?:[-+*]|[0-9]{1,9}[.)])[ \\t]+(?=(?:`{3,}|~{3,}))"));
        const auto item = listFence.match(remainder);
        if (!item.hasMatch()) {
            return {source, {}};
        }
        cursor += item.capturedLength();
    }
    return prefixTabs(source, cursor);
}

MappedLine prefixTabs(const QString& source, qsizetype end)
{
    if (!source.left(end).contains(QLatin1Char('\t'))) {
        return {source, {}};
    }
    MappedLine result;
    result.offsets.append(0);
    for (qsizetype cursor = 0; cursor < end; ++cursor) {
        if (source.at(cursor) == QLatin1Char('\t')) {
            const int width = 4 - static_cast<int>(result.text.size() % 4);
            for (int i = 0; i < width; ++i) {
                result.text += QLatin1Char(' ');
                result.offsets.append(i + 1 == width ? cursor + 1 : cursor);
            }
        } else {
            result.text += source.at(cursor);
            result.offsets.append(cursor + 1);
        }
    }
    result.text += source.mid(end);
    return result;
}

MappedLine openingLine(const QString& source)
{
    // A list may sit between two quote chains. Retain the global tab column
    // while finding its marker, then scan the inner quotes from that point.
    const auto outer = scanQuotes(source, -1);
    auto markerOrigin = outer.end;
    if (outer.depth > 0) {
        while (markerOrigin.offset < source.size()
               && (source.at(markerOrigin.offset) == QLatin1Char(' ')
                   || source.at(markerOrigin.offset) == QLatin1Char('\t'))) {
            const int width = source.at(markerOrigin.offset) == QLatin1Char('\t')
                ? 4 - markerOrigin.column % 4 : 1;
            ++markerOrigin.offset;
            markerOrigin.column += width;
            markerOrigin.padding += width;
        }
    }
    static const QRegularExpression rootList(
        QStringLiteral("^(?:[-+*]|[0-9]{1,9}[.)])([ \\t]+)(?=>)"));
    const auto root = rootList.match(source.mid(markerOrigin.offset));
    if (root.hasMatch() && markerOrigin.padding <= 3) {
        QuoteStart start{markerOrigin.offset + root.capturedLength(), markerOrigin.column, 0};
        for (const QChar character : root.captured()) {
            start.column += character == QLatin1Char('\t') ? 4 - start.column % 4 : 1;
        }
        if (start.column - markerOrigin.column - root.capturedStart(1) <= 4) {
            return quoteTabs(source, -1, 0, {}, 0, start);
        }
    }
    auto result = quoteTabs(source, -1);
    if (!result.offsets.isEmpty()) {
        return result;
    }
    // One tab after an unindented list marker, optionally inside an initial
    // space-only quote chain. A quote after the list remains a separate profile.
    static const QRegularExpression marker(
        QStringLiteral("^(?: {0,3}> ?)*(?:[-+*]|[0-9]{1,9}[.)])\\t(?= {0,3}(?:`{3,}|~{3,}))"));
    const auto match = marker.match(source);
    return match.hasMatch() ? prefixTabs(source, match.capturedLength()) : result;
}

MappedLine listContinuation(const QString& source, int columns)
{
    qsizetype cursor = 0;
    int column = 0;
    // Stop at the code margin: any following tab belongs to literal code.
    while (cursor < source.size() && column < columns) {
        if (source.at(cursor) == QLatin1Char(' ')) {
            ++column;
        } else if (source.at(cursor) == QLatin1Char('\t')) {
            column += 4 - column % 4;
        } else {
            break;
        }
        ++cursor;
    }
    return prefixTabs(source, cursor);
}

MappedLine listQuoteContinuation(const QString& source, int columns, int depth,
                                int codeIndent, QChar delimiter, qsizetype minimum, int outerDepth)
{
    const auto outer = scanQuotes(source, outerDepth);
    if (outer.depth != outerDepth) {
        return {source, {}};
    }
    auto start = outer.end;
    const int target = start.column - start.padding + columns;
    while (start.offset < source.size() && start.column < target) {
        const QChar character = source.at(start.offset);
        if (character != QLatin1Char(' ') && character != QLatin1Char('\t')) {
            return {source, {}};
        }
        start.column += character == QLatin1Char('\t') ? 4 - start.column % 4 : 1;
        ++start.offset;
    }
    if (start.column < target) {
        return {source, {}};
    }
    // A tab can also cover part of the following quote's optional indent.
    start.padding = start.column - target;
    return quoteTabs(source, depth - outerDepth, codeIndent, delimiter, minimum, start);
}
} // namespace

namespace MarkdownFences {
QList<Block> parse(const QString& source)
{
    static const QRegularExpression quotes(QStringLiteral("^(?: {0,3}>[ \\t]?)*"));
    static const QRegularExpression list(
        QStringLiteral("^( *)([-+*]|[0-9]{1,9}[.)])([ \\t]+)"));
    static const QRegularExpression fence(QStringLiteral("^( *)(`{3,}|~{3,})([^\\n]*)$"));
    QList<Block> blocks;
    QChar character;
    qsizetype length = 0;
    int quoteDepth = 0;
    int listIndent = 0;
    int bodyIndent = 0;
    int quoteListStart = -1;
    int quoteListWidth = 0;
    bool quoteTabProfile = false;
    bool listTabProfile = false;
    bool quoteListTabProfile = false;
    bool listQuoteProfile = false;
    int listOuterDepth = 0;
    qsizetype position = 0;
    while (position < source.size()) {
        const qsizetype newline = source.indexOf(QLatin1Char('\n'), position);
        const qsizetype end = newline < 0 ? source.size() : newline + 1;
        QString originalLine = source.mid(position, (newline < 0 ? end : newline) - position);
        if (originalLine.endsWith(QLatin1Char('\r'))) {
            originalLine.chop(1);
        }
        auto mapped = length == 0 ? openingLine(originalLine)
            : listQuoteProfile ? listQuoteContinuation(originalLine, listIndent, quoteDepth,
                                                       bodyIndent, character, length, listOuterDepth)
            : listTabProfile ? listContinuation(originalLine, bodyIndent)
                             : quoteTabs(originalLine, quoteTabProfile ? quoteDepth : 0,
                                         bodyIndent, character, length);
        QString line = mapped.text;
        int quoteLength = static_cast<int>(quotes.match(line).capturedLength());
        int depth = static_cast<int>(line.left(quoteLength).count(QLatin1Char('>')));
        int parentStart = quoteListStart;
        bool missingOuterQuote = false;
        if (length > 0 && listQuoteProfile) {
            const auto outer = scanQuotes(line, listOuterDepth);
            missingOuterQuote = outer.depth != listOuterDepth;
            parentStart = static_cast<int>(outer.end.offset);
            const int innerStart = parentStart + listIndent;
            const int innerLength =
                static_cast<int>(quotes.match(line.mid(innerStart)).capturedLength());
            quoteLength = innerStart + innerLength;
            depth = outer.depth
                + static_cast<int>(line.mid(innerStart, innerLength).count(QLatin1Char('>')));
        }
        int activeQuoteLength = 0;
        if (length > 0 && depth >= quoteDepth) {
            // Strip only the known containers. Extra '>' in code must not hide
            // the parent list margin from the continuation boundary check.
            for (int count = 0; count < quoteDepth; ++count) {
                activeQuoteLength = static_cast<int>(
                    line.indexOf(QLatin1Char('>'), activeQuoteLength)) + 1;
                if (activeQuoteLength < line.size()
                    && (line.at(activeQuoteLength) == QLatin1Char(' ')
                        || line.at(activeQuoteLength) == QLatin1Char('\t'))) {
                    ++activeQuoteLength;
                }
            }
        }
        const bool leftQuotedList = length > 0 && quoteListStart >= 0
            && line.mid(parentStart, quoteListWidth)
                != QString(quoteListWidth, QLatin1Char(' '));
        const bool leftTabbedList = length > 0 && listTabProfile && !line.trimmed().isEmpty()
            && !line.startsWith(QString(listIndent, QLatin1Char(' ')));
        const QString quotedContinuation = line.mid(activeQuoteLength);
        const bool leftQuotedTabbedList = length > 0 && quoteListTabProfile
            && !quotedContinuation.trimmed().isEmpty()
            && !quotedContinuation.startsWith(QString(listIndent, QLatin1Char(' ')));
        if (length > 0
            && (missingOuterQuote || depth < quoteDepth || leftQuotedList
                || leftTabbedList || leftQuotedTabbedList)) {
            blocks.last().end = position;
            length = 0;
            mapped = openingLine(originalLine);
            line = mapped.text;
            quoteLength = static_cast<int>(quotes.match(line).capturedLength());
            depth = static_cast<int>(line.left(quoteLength).count(QLatin1Char('>')));
        }
        if (length > 0) {
            quoteLength = activeQuoteLength;
            depth = quoteDepth;
        }
        QString content = line.mid(quoteLength);
        int offset = quoteLength;
        int markerStart = -1;
        int markerLength = 0;
        bool quotedList = false;
        const int outerDepth = depth;
        const auto item = list.match(content);
        // More than four columns after a marker introduce indented code,
        // with spaces as well as tab-mapped prefixes. Leave the whole source.
        const bool excessivePadding = item.capturedLength(3) > 4;
        if (item.hasMatch() && !excessivePadding && length == 0
            && item.capturedLength(1) <= listIndent + 3) {
            listIndent = static_cast<int>(item.capturedLength());
            markerStart = offset;
            markerLength = listIndent;
            offset += listIndent;
            content = content.mid(listIndent);
            // A quote can follow an inline list marker, with outer quotes too.
            // Keep outer quotes and the parent list margin separate from the
            // inner quote chain; tabs may contribute to any of those margins.
            const auto inner = quotes.match(content);
            if ((item.capturedLength(1) == 0 || (depth > 0 && item.capturedLength(1) <= 3))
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
                    && match.capturedLength(1) <= (quoteListStart >= 0 ? 3 : listIndent + 3)) {
                    blocks.last().end = end;
                    blocks.last().closed = true;
                    length = 0;
                    delimiter = true;
                }
            } else if (match.capturedLength(1) <= (quotedList ? 3 : listIndent + 3)
                       && (run.at(0) != QLatin1Char('`') || !info.contains(QLatin1Char('`')))) {
                character = run.at(0);
                length = run.size();
                quoteDepth = depth;
                quoteListStart = quotedList ? markerStart : -1;
                quoteListWidth = markerLength;
                listQuoteProfile = quotedList;
                listOuterDepth = quotedList ? outerDepth : 0;
                quoteListTabProfile = markerStart >= 0 && quoteDepth > 0 && !quotedList
                    && !mapped.offsets.isEmpty();
                quoteTabProfile = quoteDepth > 0 && (markerStart < 0 || quoteListTabProfile);
                listTabProfile = markerStart == 0 && quoteDepth == 0 && !mapped.offsets.isEmpty();
                const int fenceIndent = static_cast<int>(match.capturedLength(1));
                bodyIndent = fenceIndent + offset - quoteLength;
                Block block;
                block.start = position;
                block.end = source.size();
                block.infoStart = position + mapped.originalOffset(offset + match.capturedEnd(2));
                block.infoEnd = position + originalLine.size();
                block.prefix = originalLine.left(mapped.originalOffset(offset + fenceIndent));
                block.continuationPrefix = block.prefix;
                if (markerStart >= 0) {
                    // A tab may span the optional quote space and list margin.
                    // Build the caption prefix in columns, not source offsets.
                    block.continuationPrefix = line.left(offset + fenceIndent);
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
