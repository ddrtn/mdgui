#include "document_index.h"
#include "markdown_fences.h"
#include "markdown_math.h"

#include <QCryptographicHash>
#include <QRegularExpression>
#include <QTextBlock>
#include <QTextDocument>
#include <algorithm>

DocumentIndex DocumentIndex::build(const QString& source)
{
    DocumentIndex result;
    result.source = source;
    for (int start = 0; start < source.size();) {
        const int newline = static_cast<int>(source.indexOf(QLatin1Char('\n'), start));
        const int end = newline < 0 ? static_cast<int>(source.size()) : newline + 1;
        result.blocks.append({start, end});
        start = end;
    }
    if (result.blocks.isEmpty() || source.endsWith(QLatin1Char('\n'))) {
        result.blocks.append({static_cast<int>(source.size()), static_cast<int>(source.size())});
    }
    // Only syntax is imported here: no resource base URL, layout, Mermaid or TeX
    // renderer. Tokens identify the original ranges; Qt decides which candidates
    // really are headings, including headings nested in lists and quotations.
    QString syntax = source;
    QList<Block> excluded;
    for (const auto& fence : MarkdownFences::parse(source)) {
        excluded.append({static_cast<int>(fence.start), static_cast<int>(fence.end)});
    }
    for (const auto& math : MarkdownMath::sourceExpressions(source)) {
        if (!math.display) { continue; }
        excluded.append({static_cast<int>(math.start), static_cast<int>(math.start + math.length)});
        for (qsizetype i = math.start; i < math.start + math.length; ++i) {
            if (syntax[i] != QLatin1Char('\n') && syntax[i] != QLatin1Char('\r')) {
                syntax[i] = i == math.start ? QChar(0x2026) : QLatin1Char(' ');
            }
        }
    }
    std::sort(excluded.begin(), excluded.end(), [](const Block& a, const Block& b) {
        return a.start < b.start;
    });
    const auto blocked = [&](int position) {
        const auto it = std::upper_bound(excluded.cbegin(), excluded.cend(), position,
            [](int value, const Block& range) { return value < range.start; });
        return it != excluded.cbegin() && position < (it - 1)->end;
    };
    const QString prefix = QStringLiteral("MDGUIOUTLINE")
        + QString::fromLatin1(QCryptographicHash::hash(source.toUtf8(), QCryptographicHash::Sha256)
                                 .toHex()) + QLatin1Char('Q');
    struct Candidate { int insertion; int start; int end; QString token; };
    QList<Candidate> candidates;
    static const QRegularExpression containers(QStringLiteral(
        "^(?:[ \\t]*>[ \\t]?)*(?:[ \\t]*(?:[-+*]|[0-9]{1,9}[.)])[ \\t]+)?[ \\t]*"));
    static const QRegularExpression atx(QStringLiteral("^#{1,6}(?:[ \\t]+|$)"));
    static const QRegularExpression setext(QStringLiteral("^(?:=+|-+)[ \\t]*$"));
    static const QRegularExpression definition(QStringLiteral("^\\[[^\\]]+\\]:"));
    for (int line = 0; line < result.blocks.size(); ++line) {
        const auto range = result.blocks[line];
        if (blocked(range.start)) { continue; }
        QString text = source.mid(range.start, range.end - range.start);
        if (text.endsWith(QLatin1Char('\n'))) { text.chop(1); }
        if (text.endsWith(QLatin1Char('\r'))) { text.chop(1); }
        const int margin = static_cast<int>(containers.match(text).capturedLength());
        const QString content = text.mid(margin);
        const auto heading = atx.match(content);
        if (heading.hasMatch()) {
            candidates.append({range.start + margin + static_cast<int>(heading.capturedLength()),
                               range.start, range.end,
                               prefix + QString::number(candidates.size()) + QStringLiteral("END")});
        } else if (line > 0 && setext.match(content).hasMatch()) {
            const auto previous = result.blocks[line - 1];
            if (blocked(previous.start)) { continue; }
            const QString before = source.mid(previous.start, previous.end - previous.start);
            const int beforeMargin = static_cast<int>(containers.match(before).capturedLength());
            const QString title = before.mid(beforeMargin).trimmed();
            if (title.isEmpty() || definition.match(title).hasMatch()
                || setext.match(title).hasMatch() || atx.match(title).hasMatch()) { continue; }
            int first = line - 1;
            // A Setext heading can span several paragraph lines.
            while (first > 0 && !blocked(result.blocks[first - 1].start)) {
                const auto preceding = result.blocks[first - 1];
                const QString precedingLine = source.mid(preceding.start,
                    preceding.end - preceding.start);
                const QString precedingText = precedingLine.mid(
                    containers.match(precedingLine).capturedLength()).trimmed();
                if (precedingText.isEmpty() || atx.match(precedingText).hasMatch()
                    || setext.match(precedingText).hasMatch()
                    || definition.match(precedingText).hasMatch()) { break; }
                --first;
            }
            candidates.append({previous.start + beforeMargin, result.blocks[first].start, range.end,
                               prefix + QString::number(candidates.size()) + QStringLiteral("END")});
        }
    }
    for (auto it = candidates.crbegin(); it != candidates.crend(); ++it) {
        const bool emptyAtx = it->insertion == source.size()
            || source[it->insertion] == QLatin1Char('\n')
            || source[it->insertion] == QLatin1Char('\r');
        // A bare '#' needs a separating space; it was a valid empty heading.
        const bool needsSpace = emptyAtx && it->insertion > 0
            && source[it->insertion - 1] == QLatin1Char('#');
        syntax.insert(it->insertion, (needsSpace ? QStringLiteral(" ") : QString())
                                        + it->token + QLatin1Char(' '));
    }
    QTextDocument parsed;
    parsed.setLayoutEnabled(false);
    parsed.setUndoRedoEnabled(false);
    auto features = QTextDocument::MarkdownFeatures(QTextDocument::MarkdownDialectGitHub);
    features.setFlag(QTextDocument::MarkdownNoHTML);
    parsed.setMarkdown(syntax, features);
    static const QRegularExpression marker(QStringLiteral("MDGUIOUTLINE[0-9a-f]{64}Q([0-9]+)END ?"));
    for (auto block = parsed.begin(); block.isValid(); block = block.next()) {
        const int level = block.blockFormat().headingLevel();
        if (level == 0) { continue; }
        QString title = block.text();
        const auto match = marker.match(title);
        if (!match.hasMatch() || !match.captured().startsWith(prefix)) { continue; }
        const int candidate = match.captured(1).toInt();
        if (candidate < 0 || candidate >= candidates.size()) { continue; }
        const bool beginsAtMarker = title.left(match.capturedStart()).trimmed().isEmpty();
        title.remove(marker);
        title.replace(QChar::LineSeparator, QLatin1Char(' '));
        if (title.trimmed().isEmpty()) { continue; } // Qt omits/coalesces empty headings.
        const auto& origin = candidates[candidate];
        const int start = beginsAtMarker
            ? (origin.insertion == 0 ? 0
                : static_cast<int>(source.lastIndexOf(QLatin1Char('\n'), origin.insertion - 1)) + 1)
            : origin.start;
        result.headings.append({start, origin.end, level, title.simplified(), -1});
    }
    return result;
}

void DocumentIndex::bindPreview(const QTextDocument& document)
{
    for (auto& heading : headings) { heading.previewPosition = -1; }
    int next = 0;
    for (auto block = document.begin(); block.isValid() && next < headings.size(); block = block.next()) {
        const int level = block.blockFormat().headingLevel();
        if (level == 0 || block.text().trimmed().isEmpty()) { continue; }
        // Both imports use the same Markdown dialect. Repeated titles are paired
        // by occurrence, not by slug; rendered inline math may change the title.
        if (headings[next].level != level) { continue; }
        headings[next++].previewPosition = block.position();
    }
}

int DocumentIndex::sectionAt(int sourcePosition) const
{
    const auto it = std::upper_bound(headings.cbegin(), headings.cend(), sourcePosition,
        [](int position, const Heading& heading) { return position < heading.start; });
    return it == headings.cbegin() ? -1 : static_cast<int>(it - headings.cbegin() - 1);
}
