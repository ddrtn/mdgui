#include "text_search.h"

#include <QObject>
#include <QTextCursor>
#include <QTextDocument>

namespace {
bool wordAt(const QString& source, int offset)
{
    if (offset < 0 || offset >= source.size()) { return false; }
    char32_t code = source[offset].unicode();
    if (source[offset].isLowSurrogate() && offset > 0 && source[offset - 1].isHighSurrogate()) {
        code = QChar::surrogateToUcs4(source[offset - 1], source[offset]);
    } else if (source[offset].isHighSurrogate() && offset + 1 < source.size()
               && source[offset + 1].isLowSurrogate()) {
        code = QChar::surrogateToUcs4(source[offset], source[offset + 1]);
    }
    const auto category = QChar::category(code);
    return code == '_' || QChar::isLetterOrNumber(code) || category == QChar::Mark_NonSpacing
        || category == QChar::Mark_SpacingCombining || category == QChar::Mark_Enclosing;
}
} // namespace

QString TextSearch::source(const QTextDocument& document)
{
    QString text = document.toRawText();
    text.replace(QChar::ParagraphSeparator, QLatin1Char('\n'));
    return text;
}

bool TextSearch::matchesAt(const QString& source, const Query& query, int start)
{
    if (query.text.isEmpty() || start < 0 || start > source.size() - query.text.size()) { return false; }
    const auto mode = query.caseSensitive ? Qt::CaseSensitive : Qt::CaseInsensitive;
    if (source.mid(start, query.text.size()).compare(query.text, mode) != 0) { return false; }
    return !query.wholeWords || (!wordAt(source, start - 1)
        && !wordAt(source, start + static_cast<int>(query.text.size())));
}

std::optional<TextSearch::Match> TextSearch::find(const QString& source, const Query& query, int origin,
                                                bool backwards, bool wrap)
{
    if (query.text.isEmpty() || query.text.size() > source.size()) { return {}; }
    const int length = static_cast<int>(query.text.size()), size = static_cast<int>(source.size());
    origin = qBound(0, origin, size);
    const auto mode = query.caseSensitive ? Qt::CaseSensitive : Qt::CaseInsensitive;
    const auto scan = [&](int from, int limit) -> std::optional<Match> {
        while (from >= 0 && from <= size - length) {
            const int found = static_cast<int>(backwards ? source.lastIndexOf(query.text, from, mode)
                                                        : source.indexOf(query.text, from, mode));
            if (found < 0 || (backwards ? found < limit : found >= limit)) { return {}; }
            if (matchesAt(source, query, found)) { return Match{found, length}; }
            from = backwards ? found - 1 : found + 1;
        }
        return {};
    };
    if (backwards) {
        if (auto match = scan(origin - length, 0)) { return match; }
        return wrap ? scan(size - length, qMax(0, origin - length + 1)) : std::optional<Match>();
    }
    if (origin <= size - length) { if (auto match = scan(origin, size)) { return match; } }
    return wrap ? scan(0, origin) : std::optional<Match>();
}

TextSearch::Matches TextSearch::all(const QString& source, const Query& query, int maximum,
                                   const std::function<bool()>& cancelled)
{
    Matches result;
    if (query.text.isEmpty()) { return result; }
    int from = 0;
    for (;;) {
        if (cancelled && cancelled()) { result.complete = false; result.cancelled = true; break; }
        const auto match = find(source, query, from, false, false);
        if (!match) { break; }
        if (result.items.size() >= maximum) { result.complete = false; break; }
        result.items.append(*match);
        from = match->start + match->length;
    }
    return result;
}

TextSearch::Replaced TextSearch::replaceAll(QTextDocument& document, const Query& query,
                                           const QString& replacement, int maximum)
{
    const QString text = source(document);
    const auto matches = all(text, query, maximum);
    if (!matches.complete) { return {0, QObject::tr("Слишком много совпадений. Уточните поиск; текст не изменён.")}; }
    QList<Match> changes;
    for (const auto& match : matches.items) {
        if (text.mid(match.start, match.length) != replacement) { changes.append(match); }
    }
    if (changes.isEmpty()) { return {}; }
    QTextCursor cursor(&document);
    cursor.beginEditBlock();
    for (auto it = changes.crbegin(); it != changes.crend(); ++it) {
        cursor.setPosition(it->start); cursor.setPosition(it->start + it->length, QTextCursor::KeepAnchor);
        cursor.insertText(replacement);
    }
    cursor.endEditBlock();
    return {static_cast<int>(changes.size()), {}};
}
