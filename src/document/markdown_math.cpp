#include "markdown_math.h"
#include "markdown_fences.h"

#include <QVector>

namespace {
bool escaped(const QString& source, qsizetype position)
{
    qsizetype count = 0;
    while (position > 0 && source.at(--position) == QLatin1Char('\\')) {
        ++count;
    }
    return count % 2;
}
} // namespace

namespace MarkdownMath {
namespace {
QList<Expression> parseExpressions(const QString& source, bool excludeLinkTargets, bool applyLimits)
{
    if (!source.contains(QLatin1Char('$'))) { return {}; }
    QVector<bool> code(source.size(), false);
    for (const auto& block : MarkdownFences::parse(source)) {
        for (qsizetype i = block.start; i < block.end; ++i) {
            code[i] = true;
        }
    }
    bool displayLine = false;
    for (qsizetype start = 0; start < source.size();) {
        qsizetype end = source.indexOf(QLatin1Char('\n'), start);
        if (end < 0) { end = source.size(); }
        const QString line = source.mid(start, end - start);
        if (!displayLine && (line.startsWith(QStringLiteral("    ")) || line.startsWith(QLatin1Char('\t')))) {
            for (qsizetype i = start; i < end; ++i) { code[i] = true; }
        }
        if (!code[start] && line.trimmed().startsWith(QStringLiteral("$$"))
            && line.count(QStringLiteral("$$")) % 2) { displayLine = !displayLine; }
        if (line.trimmed().isEmpty()) { displayLine = false; }
        start = end + 1;
    }
    for (qsizetype i = 0; i < source.size(); ++i) {
        if (code[i]) { continue; }
        if (source.at(i) == QLatin1Char('`') && !escaped(source, i)) {
            qsizetype end = i + 1;
            while (end < source.size() && source.at(end) == QLatin1Char('`')) { ++end; }
            const QString run = source.mid(i, end - i);
            qsizetype close = end;
            while ((close = source.indexOf(run, close)) >= 0) {
                const qsizetype after = close + run.size();
                if (!code[close] && source.at(close - 1) != QLatin1Char('`')
                    && (after == source.size() || source.at(after) != QLatin1Char('`'))) {
                    for (qsizetype j = i; j < after; ++j) { code[j] = true; }
                    end = after;
                    break;
                }
                close = after;
            }
            i = end - 1;
        } else if (excludeLinkTargets && ((source.at(i) == QLatin1Char('(') && i > 0
                    && source.at(i - 1) == QLatin1Char(']'))
                   || (source.at(i) == QLatin1Char('<') && source.mid(i, 5) == QStringLiteral("<http")))) {
            const QChar closing = source.at(i) == QLatin1Char('(') ? QLatin1Char(')') : QLatin1Char('>');
            qsizetype end = i + 1;
            while (end < source.size() && source.at(end) != QLatin1Char('\n')) {
                if (source.at(end) == closing && !escaped(source, end)) { ++end; break; }
                ++end;
            }
            for (qsizetype j = i; j < end; ++j) { code[j] = true; }
            i = end - 1;
        }
    }
    QList<Expression> result;
    for (qsizetype i = 0; i < source.size(); ++i) {
        if (code[i] || source.at(i) != QLatin1Char('$') || escaped(source, i)) { continue; }
        const bool display = i + 1 < source.size() && source.at(i + 1) == QLatin1Char('$');
        const qsizetype delimiter = display ? 2 : 1;
        const qsizetype begin = i + delimiter;
        if (!display && (begin == source.size() || source.at(begin).isSpace())) { continue; }
        qsizetype close = begin;
        bool found = false;
        for (; close < source.size(); ++close) {
            if (code[close] || (!display && source.at(close) == QLatin1Char('\n'))) { break; }
            if (applyLimits && close - begin > MaximumLength) { break; }
            if (source.at(close) != QLatin1Char('$') || escaped(source, close)) { continue; }
            if (display) {
                found = close + 1 < source.size() && source.at(close + 1) == QLatin1Char('$');
            } else {
                found = close > begin && !source.at(close - 1).isSpace()
                    && (close + 1 == source.size() || (!source.at(close + 1).isDigit()
                        && source.at(close + 1) != QLatin1Char('$')));
            }
            if (found) { break; }
            if (!display) { break; }
        }
        if (found) {
            result.append({i, close + delimiter - i, source.mid(begin, close - begin), display, true});
            i = close + delimiter - 1;
        } else if (display) {
            // Do not swallow later paragraphs while the closing delimiter is being typed.
            qsizetype end = source.indexOf(QStringLiteral("\n\n"), begin);
            if (end < 0) { end = source.size(); }
            end = qMin(end, close);
            result.append({i, end - i, source.mid(begin, end - begin), true, false});
            i = qMax(i + 1, end - 1);
        }
        // One overflow item is enough for a diagnostic; do not annotate an
        // unbounded number of replacements in a deliberately dense document.
        if (applyLimits && result.size() > MaximumExpressions) { return result; }
    }
    return result;
}
} // namespace

QList<Expression> parse(const QString& source) { return parseExpressions(source, true, true); }
QList<Expression> sourceExpressions(const QString& source)
{
    return parseExpressions(source, false, false);
}
} // namespace MarkdownMath
