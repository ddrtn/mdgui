#include "document_links.h"
#include "markdown_fences.h"
#include "markdown_math.h"

#include <QCryptographicHash>
#include <QDir>
#include <QHash>
#include <QRegularExpression>
#include <QSet>
#include <QTextBlock>
#include <QTextDocument>
#include <QTextFragment>
#include <QTextImageFormat>
#include <algorithm>
#include <limits>

namespace {
struct Candidate {
    qsizetype start;
    qsizetype length;
    QString label;
    bool html = false;
    qsizetype tagStart = -1;
    qsizetype tagLength = 0;
};

bool escaped(const QString& text, qsizetype offset)
{
    qsizetype count = 0;
    while (offset > 0 && text[--offset] == QLatin1Char('\\')) { ++count; }
    return count % 2 != 0;
}

struct Destination { qsizetype start = -1; qsizetype end = -1; qsizetype after = -1; };

qsizetype lineStart(const QString& source, qsizetype position)
{
    return position == 0 ? 0 : source.lastIndexOf(QLatin1Char('\n'), position - 1) + 1;
}

Destination destination(const QString& text, qsizetype offset)
{
    if (offset >= text.size()) { return {}; }
    if (text[offset] == QLatin1Char('<')) {
        const auto start = ++offset;
        while (offset < text.size()) {
            if (text[offset] == QLatin1Char('\n') || text[offset] == QLatin1Char('\r')
                || (text[offset] == QLatin1Char('<') && !escaped(text, offset))) { return {}; }
            if (text[offset] == QLatin1Char('>') && !escaped(text, offset)) {
                return {start, offset, offset + 1};
            }
            ++offset;
        }
        return {};
    }
    const auto start = offset;
    int depth = 0;
    while (offset < text.size()) {
        const QChar c = text[offset];
        if (c.isSpace() || c.unicode() < 0x20) { break; }
        if (!escaped(text, offset)) {
            if (c == QLatin1Char('<') || c == QLatin1Char('>')) { return {}; }
            if (c == QLatin1Char('(')) { ++depth; }
            if (c == QLatin1Char(')') && --depth < 0) { break; }
        }
        ++offset;
    }
    return offset > start && depth <= 0 ? Destination{start, offset, offset} : Destination{};
}

qsizetype whitespace(const QString& source, qsizetype position)
{
    while (position < source.size() && source[position].isSpace()) { ++position; }
    return position;
}

bool inlineEnd(const QString& text, qsizetype after)
{
    auto end = whitespace(text, after);
    if (end < text.size() && text[end] == QLatin1Char(')')) { return true; }
    if (end == after || end >= text.size()) { return false; }
    const QChar opener = text[end++];
    const QChar closer = opener == QLatin1Char('(') ? QLatin1Char(')') : opener;
    if (opener != QLatin1Char('\'') && opener != QLatin1Char('"')
        && opener != QLatin1Char('(')) { return false; }
    while (end < text.size()) {
        if (text[end] == closer && !escaped(text, end)) {
            end = whitespace(text, end + 1);
            return end < text.size() && text[end] == QLatin1Char(')');
        }
        ++end;
    }
    return false;
}
} // namespace

QString DocumentLinks::decoded(const QString& source, bool markdownEscapes)
{
    static const QRegularExpression entity(QStringLiteral(
        "&(?:#[0-9]+|#[xX][0-9A-Fa-f]+|[A-Za-z][A-Za-z0-9]*);"));
    static const QHash<QString, QChar> punctuation{
        {"&amp;", '&'}, {"&lt;", '<'}, {"&gt;", '>'}, {"&quot;", '"'}, {"&apos;", '\''},
        {"&semi;", ';'}, {"&colon;", ':'}, {"&sol;", '/'}, {"&bsol;", '\\'},
        {"&lpar;", '('}, {"&rpar;", ')'}, {"&num;", '#'}, {"&percnt;", '%'},
        {"&quest;", '?'}, {"&equals;", '='}, {"&commat;", '@'}, {"&lowbar;", '_'}};
    QString result;
    for (qsizetype i = 0; i < source.size(); ++i) {
        if (markdownEscapes && source[i] == QLatin1Char('\\') && i + 1 < source.size()
            && QStringLiteral("!\"#$%&'()*+,-./:;<=>?@[\\]^_`{|}~").contains(source[i + 1])) {
            result += source[++i];
            continue;
        }
        if (source[i] == QLatin1Char('&')) {
            const auto match = entity.match(source, i);
            if (match.hasMatch() && match.capturedStart() == i) {
                const QString token = match.captured();
                QString value;
                if (punctuation.contains(token)) { value = punctuation.value(token); }
                else if (token.startsWith("&#")) {
                    const bool hex = token.mid(2, 1).compare("x", Qt::CaseInsensitive) == 0;
                    bool valid = false;
                    uint number = token.mid(hex ? 3 : 2, token.size() - (hex ? 4 : 3))
                                      .toUInt(&valid, hex ? 16 : 10);
                    if (!valid || number == 0 || number > 0x10ffff
                        || (number >= 0xd800 && number <= 0xdfff)) { number = 0xfffd; }
                    const char32_t codepoint = static_cast<char32_t>(number);
                    value = QString::fromUcs4(&codepoint, 1);
                } else {
                    QTextDocument document;
                    document.setLayoutEnabled(false);
                    document.setHtml(QStringLiteral("<pre>") + token + QStringLiteral("</pre>"));
                    value = document.toRawText();
                    if (value == token || value.size() > 4
                        || (value != ";" && value.endsWith(QLatin1Char(';')))) { value = token; }
                }
                result += value;
                i += token.size() - 1;
                continue;
            }
        }
        result += source[i];
    }
    return result;
}

QString DocumentLinks::encoded(QUrl url, const QString& relativePath)
{
    if (QDir::isAbsolutePath(relativePath)) {
        const QUrl absolute = QUrl::fromLocalFile(relativePath);
        url.setScheme(absolute.scheme());
        url.setAuthority(absolute.authority());
        url.setPath(absolute.path());
    } else {
        const auto first = relativePath.section(QLatin1Char('/'), 0, 0);
        url.setPath(first.contains(QLatin1Char(':')) ? "./" + relativePath : relativePath);
    }
    const bool hasQuery = url.hasQuery(), hasFragment = url.hasFragment();
    QString query = url.query(QUrl::FullyEncoded);
    QString fragment = url.fragment(QUrl::FullyEncoded);
    url.setQuery(QString());
    url.setFragment(QString());
    QString result = QString::fromUtf8(url.toEncoded(QUrl::FullyEncoded));
    result.replace(QLatin1Char('&'), QStringLiteral("%26"));
    // Literal ampersands in paths/fragments must not become Markdown entities.
    // Query separators remain separators; disambiguate entity-like key names.
    static const QRegularExpression key(QStringLiteral("&([A-Za-z])(?=[A-Za-z0-9]*;)"));
    auto matches = key.globalMatch(query);
    QList<QPair<qsizetype, QString>> replacements;
    while (matches.hasNext()) {
        const auto match = matches.next();
        replacements.append({match.capturedStart(1), "%" + QString::number(match.captured(1)[0].unicode(), 16)});
    }
    for (auto it = replacements.crbegin(); it != replacements.crend(); ++it) {
        query.replace(it->first, 1, it->second);
    }
    if (hasQuery) { result += '?' + query; }
    fragment.replace(QLatin1Char('&'), QStringLiteral("%26"));
    if (hasFragment) { result += '#' + fragment; }
    result.replace(QLatin1Char('('), QStringLiteral("%28"));
    result.replace(QLatin1Char(')'), QStringLiteral("%29"));
    result.replace(QLatin1Char('\''), QStringLiteral("%27"));
    result.replace(QLatin1Char('"'), QStringLiteral("%22"));
    return result;
}

QList<DocumentLinks::Link> DocumentLinks::relativeLinks(const QString& source)
{
    if (source.size() > std::numeric_limits<int>::max()) { return {}; }
    const auto fences = MarkdownFences::parse(source);
    const auto expressions = MarkdownMath::sourceExpressions(source);
    QList<QPair<qsizetype, qsizetype>> excluded;
    for (const auto& block : fences) { excluded.append({block.start, block.end}); }
    std::sort(excluded.begin(), excluded.end());
    qsizetype exclusion = 0;
    QList<Candidate> candidates;
    static const QRegularExpression attribute(QStringLiteral(
        "\\s+([A-Za-z_:][A-Za-z0-9_.:-]*)(?:\\s*=\\s*(?:"
        "\"([^\"]*)\"|'([^']*)'|([^\\s\"'=<>`]+)))?"),
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression htmlTag(QStringLiteral(
        "^<(?:img|a)(?:\\s+[A-Za-z_:][A-Za-z0-9_.:-]*(?:\\s*=\\s*(?:"
        "[^\\s\"'=<>`]+|'[^']*'|\"[^\"]*\"))?)*\\s*/?>$"),
        QRegularExpression::CaseInsensitiveOption);
    for (qsizetype i = 0; i < source.size(); ++i) {
        while (exclusion < excluded.size() && i >= excluded[exclusion].second) { ++exclusion; }
        if (exclusion < excluded.size() && i >= excluded[exclusion].first) {
            i = excluded[exclusion].second - 1;
            continue;
        }
        if (escaped(source, i)) { continue; }
        if (source[i] == QLatin1Char('<') && i + 1 < source.size() && source[i + 1].isLetter()) {
            auto end = i + 1;
            QChar quote;
            for (; end < source.size(); ++end) {
                if (!quote.isNull()) { if (source[end] == quote) { quote = {}; } }
                else if (source[end] == QLatin1Char('"') || source[end] == QLatin1Char('\'')) {
                    quote = source[end];
                } else if (source[end] == QLatin1Char('>')) { break; }
            }
            if (end == source.size()) { continue; }
            const QString tag = source.mid(i, end - i + 1);
            if (!htmlTag.match(tag).hasMatch() || tag.contains(QLatin1Char('`'))
                || tag.contains(QStringLiteral("<!--")) || tag.contains(QStringLiteral("-->"))) { continue; }
            const bool image = tag.startsWith(QStringLiteral("<img"), Qt::CaseInsensitive);
            bool imageSource = false;
            auto matches = attribute.globalMatch(tag);
            while (matches.hasNext()) {
                const auto match = matches.next();
                const auto name = match.captured(1).toLower();
                if (image ? name != "src" || imageSource : name != "href") { continue; }
                for (int group = 2; group <= 4; ++group) {
                    if (match.capturedStart(group) >= 0) {
                        candidates.append({i + match.capturedStart(group), match.capturedLength(group), {}, true,
                                           image ? i : -1, image ? tag.size() : 0});
                        imageSource = true;
                        break;
                    }
                }
            }
            if (image && !imageSource) { candidates.append({i, 0, {}, true, i, tag.size()}); }
            i = end;
            continue;
        }
        if (source[i] != QLatin1Char(']')) { continue; }
        if (i + 1 >= source.size()) { continue; }
        if (source[i + 1] == QLatin1Char(':')) {
            if (i == 0) { continue; }
            auto open = source.lastIndexOf(QLatin1Char('['), i - 1);
            while (open >= 0 && escaped(source, open)) {
                open = source.lastIndexOf(QLatin1Char('['), open - 1);
            }
            if (open < 0 || source.mid(open + 1, 1) == "^") { continue; }
            const auto d = destination(source, whitespace(source, i + 2));
            if (d.start >= 0) {
                candidates.append({d.start, d.end - d.start, source.mid(open + 1, i - open - 1)});
            }
        } else if (source[i + 1] == QLatin1Char('(')) {
            const auto d = destination(source, whitespace(source, i + 2));
            if (d.start >= 0 && inlineEnd(source, d.after)) {
                candidates.append({d.start, d.end - d.start, {}});
            }
        }
    }
    std::sort(candidates.begin(), candidates.end(), [](const auto& a, const auto& b) {
        return a.start < b.start;
    });
    QList<QPair<qsizetype, qsizetype>> htmlBlocks;
    static const QRegularExpression htmlPrefix(QStringLiteral("^(?:[ \\t]*>[ \\t]?)*[ \\t]*(?:(?:[-+*]|[0-9]+[.)])[ \\t]+)?$"));
    static const QRegularExpression quote(QStringLiteral("^(?:[ \\t]*>[ \\t]?)*"));
    static const QRegularExpression item(QStringLiteral("(?:[-+*]|[0-9]+[.)])[ \\t]+$"));
    for (const auto& c : candidates) {
        if (c.tagStart < 0) { continue; }
        const auto start = lineStart(source, c.tagStart);
        const QString before = source.mid(start, c.tagStart - start);
        if (!htmlPrefix.match(before).hasMatch()) { continue; }
        QString previous = start == 0 ? QString() : source.mid(lineStart(source, start - 1),
            start - lineStart(source, start - 1) - 1);
        const bool newQuote = before.contains(QLatin1Char('>')) && !previous.trimmed().startsWith(QLatin1Char('>'));
        previous.remove(quote);
        const bool newBlock = start == 0 || previous.trimmed().isEmpty()
            || previous.trimmed().startsWith(QLatin1Char('#')) || newQuote || item.match(before).hasMatch();
        if (!newBlock) { continue; }
        QString indentation = before;
        indentation.remove(quote);
        const int minimumIndent = static_cast<int>(indentation.size());
        auto end = source.indexOf(QLatin1Char('\n'), c.tagStart + c.tagLength);
        if (end < 0) { end = source.size(); }
        while (end < source.size()) {
            const auto next = end + 1;
            auto after = source.indexOf(QLatin1Char('\n'), next);
            if (after < 0) { after = source.size(); }
            QString line = source.mid(next, after - next);
            if (before.contains(QLatin1Char('>')) && !line.trimmed().startsWith(QLatin1Char('>'))) { break; }
            line.remove(quote);
            if (line.trimmed().isEmpty()) { break; }
            int indent = 0;
            for (const auto character : line) {
                if (!character.isSpace()) { break; }
                indent += character == QLatin1Char('\t') ? 4 - indent % 4 : 1;
            }
            if (minimumIndent > 0 && indent < minimumIndent) { break; }
            end = after;
        }
        htmlBlocks.append({start, end});
    }
    QList<MarkdownMath::Expression> math;
    for (const auto& expression : expressions) {
        const bool insideUrl = std::any_of(candidates.cbegin(), candidates.cend(), [&](const auto& c) {
            return expression.start >= c.start && expression.start < c.start + c.length;
        });
        if (!insideUrl) { math.append(expression); }
    }
    QList<Candidate> filtered;
    qsizetype candidateEnd = 0;
    for (const auto& candidate : candidates) {
        const bool htmlText = !candidate.html && std::any_of(htmlBlocks.cbegin(), htmlBlocks.cend(), [&](const auto& b) {
            return candidate.start >= b.first && candidate.start < b.second;
        });
        const bool insideMath = std::any_of(math.cbegin(), math.cend(), [&](const auto& expression) {
            return candidate.start < expression.start + expression.length
                && candidate.start + candidate.length > expression.start;
        });
        if (candidate.start < candidateEnd
            || insideMath || htmlText || source.mid(candidate.start, candidate.length).contains(QLatin1Char('`'))) { continue; }
        filtered.append(candidate);
        candidateEnd = candidate.start + candidate.length;
    }
    candidates = filtered;
    const QString prefix = QStringLiteral("MDGUISAVEAS") + QString::fromLatin1(
        QCryptographicHash::hash(source.toUtf8(), QCryptographicHash::Sha256).toHex());
    QString probe = source;
    // Math is interpreted by our renderer, not by QTextDocument's Markdown parser.
    for (const auto& block : math) {
        for (qsizetype i = block.start; i < block.start + block.length; ++i) {
            if (probe[i] != QLatin1Char('\n')) { probe[i] = QLatin1Char('x'); }
        }
    }
    const QString masked = probe;
    const auto annotated = [&](bool imageLinks) {
        QString result = masked;
        for (qsizetype i = candidates.size(); i-- > 0;) {
            const auto& c = candidates[i];
            const QString token = prefix + QString::number(i) + "END";
            if (c.tagStart >= 0) {
                result.replace(c.tagStart, c.tagLength, imageLinks
                    ? QStringLiteral("<a href=\"") + token + QStringLiteral("\">MDGUIHTML</a>")
                    : QStringLiteral("MDGUIHTML"));
            } else { result.replace(c.start, c.length, token); }
        }
        return result;
    };
    probe = annotated(false);
    QString suffix;
    if (!fences.isEmpty() && !fences.last().closed) {
        const auto& fence = fences.last();
        static const QRegularExpression run(QStringLiteral("(`{3,}|~{3,})"));
        const auto match = run.match(source.mid(fence.start, fence.infoStart - fence.start));
        suffix += '\n' + fence.continuationPrefix + match.captured(1) + '\n';
    }
    suffix += QStringLiteral("\n\n-->\n\n");
    for (const auto& candidate : candidates) {
        if (!candidate.label.isEmpty()) {
            suffix += QStringLiteral("\n[MDGUIPROBE][") + candidate.label + QStringLiteral("]\n");
        }
    }
    QTextDocument document;
    document.setUndoRedoEnabled(false);
    document.setLayoutEnabled(false);
    QHash<QString, bool> recognized;
    QSet<QString> htmlImages;
    for (qsizetype i = 0; i < candidates.size(); ++i) {
        if (candidates[i].tagStart >= 0) { htmlImages.insert(prefix + QString::number(i) + "END"); }
    }
    const auto inspect = [&](const QString& text, bool imagesOnly) {
        document.setMarkdown(text + suffix, QTextDocument::MarkdownDialectGitHub);
        for (auto block = document.begin(); block.isValid(); block = block.next()) {
            for (auto it = block.begin(); !it.atEnd(); ++it) {
                const auto format = it.fragment().charFormat();
                if (imagesOnly) {
                    if (htmlImages.contains(format.anchorHref())) { recognized[format.anchorHref()] = true; }
                    continue;
                }
                if (format.isImageFormat()) { recognized[format.toImageFormat().name()] = true; }
                if (format.isAnchor() && !recognized.contains(format.anchorHref())) {
                    recognized[format.anchorHref()] = false;
                }
            }
        }
    };
    inspect(probe, false);
    if (!htmlImages.isEmpty()) {
        // Qt drops some raw HTML images. A second view validates only img src;
        // it must not change which ordinary Markdown links were recognized.
        inspect(annotated(true), true);
    }
    QList<Link> links;
    qsizetype previousEnd = 0;
    for (qsizetype i = 0; i < candidates.size(); ++i) {
        const auto& c = candidates[i];
        const auto token = recognized.constFind(prefix + QString::number(i) + "END");
        if (token == recognized.cend() || c.start < previousEnd) { continue; }
        const QString raw = source.mid(c.start, c.length);
        const auto url = QUrl::fromEncoded(decoded(raw, !c.html).toUtf8());
        if (!url.isValid() || !url.isRelative() || !url.authority().isEmpty()
            || url.path().isEmpty() || QDir::isAbsolutePath(url.path())) { continue; }
        links.append({static_cast<int>(c.start), static_cast<int>(c.length), url, *token || c.tagStart >= 0});
        previousEnd = c.start + c.length;
    }
    return links;
}
