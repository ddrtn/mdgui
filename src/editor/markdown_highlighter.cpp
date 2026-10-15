#include "markdown_highlighter.h"
#include "document/markdown_math.h"

#include <QColor>
#include <QFont>
#include <QRegularExpression>
#include <QVector>

namespace {
bool isEscaped(const QString& text, int position)
{
    int slashes = 0;
    for (int i = position - 1; i >= 0 && text.at(i) == QLatin1Char('\\'); --i) {
        ++slashes;
    }
    return slashes % 2 != 0;
}
} // namespace

MarkdownHighlighter::MarkdownHighlighter(QTextDocument* document)
    : QSyntaxHighlighter(document)
{
}

void MarkdownHighlighter::setDarkTheme(bool dark)
{
    if (m_dark != dark) {
        m_dark = dark;
        rehighlight();
    }
}

QTextCharFormat MarkdownHighlighter::formatFor(Kind kind) const
{
    QTextCharFormat result;
    result.setProperty(KindProperty, static_cast<int>(kind));
    switch (kind) {
    case Heading:
        result.setForeground(QColor(m_dark ? "#93c5fd" : "#1756a9"));
        result.setFontWeight(QFont::Bold);
        break;
    case Strong:
        result.setFontWeight(QFont::Bold);
        break;
    case Emphasis:
        result.setFontItalic(true);
        break;
    case Strike:
        result.setFontStrikeOut(true);
        break;
    case Link:
        result.setForeground(QColor(m_dark ? "#7dd3fc" : "#006b8c"));
        result.setFontUnderline(true);
        break;
    case Marker:
        result.setForeground(QColor(m_dark ? "#c4b5fd" : "#7042a1"));
        break;
    case Code:
        result.setForeground(QColor(m_dark ? "#86efac" : "#206238"));
        result.setBackground(QColor(m_dark ? "#25322b" : "#edf5ee"));
        break;
    case Fence:
        result.setForeground(QColor(m_dark ? "#fcd34d" : "#895800"));
        result.setBackground(QColor(m_dark ? "#25322b" : "#edf5ee"));
        break;
    case Math:
        result.setForeground(QColor(m_dark ? "#f9a8d4" : "#973374"));
        result.setBackground(QColor(m_dark ? "#302333" : "#f8edf5"));
        break;
    }
    return result;
}

void MarkdownHighlighter::highlightBlock(const QString& text)
{
    setCurrentBlockState(-1);
    const int length = static_cast<int>(text.size());
    static const QRegularExpression openingFence(QStringLiteral("^ {0,3}(`{3,}|~{3,})(.*)$"));
    static const QRegularExpression closingFence(QStringLiteral("^ {0,3}([`~]+)[ \\t]*$"));
    const int previous = previousBlockState();
    if (previous == 1) {
        qsizetype close = 0;
        while ((close = text.indexOf(QStringLiteral("$$"), close)) >= 0) {
            if (!isEscaped(text, static_cast<int>(close))) { break; }
            close += 2;
        }
        setFormat(0, close < 0 ? length : static_cast<int>(close + 2), formatFor(Math));
        if (close < 0) { setCurrentBlockState(1); }
        return;
    }
    if (previous >= 6) {
        const int fenceLength = previous / 2;
        const QChar character = previous % 2 == 1 ? QLatin1Char('~') : QLatin1Char('`');
        const auto match = closingFence.match(text);
        bool closes = match.hasMatch() && match.capturedLength(1) >= fenceLength;
        if (closes) {
            for (const auto c : match.captured(1)) {
                closes = closes && c == character;
            }
        }
        setFormat(0, length, formatFor(closes ? Fence : Code));
        if (!closes) {
            setCurrentBlockState(previous);
        }
        return;
    }
    const auto opening = openingFence.match(text);
    if (opening.hasMatch()) {
        const QString run = opening.captured(1);
        const bool valid = run.at(0) == QLatin1Char('~')
                           || !opening.captured(2).contains(QLatin1Char('`'));
        if (valid) {
            setFormat(0, length, formatFor(Fence));
            setCurrentBlockState(static_cast<int>(run.size()) * 2
                                 + (run.at(0) == QLatin1Char('~') ? 1 : 0));
            return;
        }
    }

    QVector<bool> protectedPositions(length, false);
    for (int i = 0; i < length; ++i) {
        if (text.at(i) != QLatin1Char('`') || isEscaped(text, i)) {
            continue;
        }
        int runEnd = i + 1;
        while (runEnd < length && text.at(runEnd) == QLatin1Char('`')) {
            ++runEnd;
        }
        const int runLength = runEnd - i;
        int end = -1;
        for (int j = runEnd; j < length;) {
            if (text.at(j) != QLatin1Char('`')) {
                ++j;
                continue;
            }
            int jEnd = j + 1;
            while (jEnd < length && text.at(jEnd) == QLatin1Char('`')) {
                ++jEnd;
            }
            if (jEnd - j == runLength) {
                end = jEnd;
                break;
            }
            j = jEnd;
        }
        if (end >= 0) {
            for (int j = i; j < end; ++j) {
                protectedPositions[j] = true;
            }
            setFormat(i, end - i, formatFor(Code));
            i = end - 1;
        } else {
            i = runEnd - 1;
        }
    }

    const auto apply = [this, &protectedPositions](int start, int count, Kind kind) {
        const QTextCharFormat style = formatFor(kind);
        for (int i = start; i < start + count; ++i) {
            if (!protectedPositions.at(i)) {
                QTextCharFormat combined = format(i);
                combined.merge(style);
                setFormat(i, 1, combined);
            }
        }
    };
    const auto applyMatches = [&text, &apply](const QRegularExpression& expression, Kind kind,
                                            int capture = 0) {
        auto matches = expression.globalMatch(text);
        while (matches.hasNext()) {
            const auto match = matches.next();
            const int start = static_cast<int>(match.capturedStart(capture));
            const int count = static_cast<int>(match.capturedLength(capture));
            if (start >= 0 && !isEscaped(text, start)) {
                apply(start, count, kind);
            }
        }
    };

    static const QRegularExpression heading(QStringLiteral("^ {0,3}#{1,6}(?:[ \\t]+.*|$)"));
    static const QRegularExpression setext(QStringLiteral("^ {0,3}(?:=+|-+)[ \\t]*$"));
    static const QRegularExpression quote(QStringLiteral("^ {0,3}(?:>[ \\t]*)+"));
    static const QRegularExpression list(QStringLiteral("^\\s*(?:[-+*]|[0-9]{1,9}[.)])[ \\t]+"));
    static const QRegularExpression task(QStringLiteral("^\\s*[-+*][ \\t]+(\\[[ xX]\\])"));
    static const QRegularExpression rule(QStringLiteral("^ {0,3}(?:(?:\\*[ \\t]*){3,}|(?:-[ \\t]*){3,}|(?:_[ \\t]*){3,})$"));
    static const QRegularExpression table(QStringLiteral("(?<!\\\\)\\|"));
    static const QRegularExpression link(QStringLiteral("!?\\[[^\\]\\n]*\\]\\([^\\)\\n]*\\)|\\[[^\\]\\n]+\\]\\[[^\\]\\n]*\\]|<https?://[^>]+>"));
    static const QRegularExpression strong(QStringLiteral("\\*\\*(?=\\S).+?(?<=\\S)\\*\\*|(?<!\\w)__(?=\\S).+?(?<=\\S)__(?!\\w)"));
    static const QRegularExpression emphasis(QStringLiteral("(?<!\\*)\\*(?!\\*)(?=\\S).+?(?<=\\S)\\*(?!\\*)|(?<![\\w_])_(?!_)(?=\\S).+?(?<=\\S)_(?![\\w_])"));
    static const QRegularExpression strike(QStringLiteral("~~(?=\\S).+?(?<=\\S)~~"));
    applyMatches(heading, Heading);
    applyMatches(setext, Heading);
    applyMatches(quote, Marker);
    applyMatches(list, Marker);
    applyMatches(task, Marker, 1);
    applyMatches(rule, Marker);
    if (text.contains(QLatin1Char('|'))) {
        applyMatches(table, Marker);
    }
    applyMatches(link, Link);
    applyMatches(strong, Strong);
    applyMatches(emphasis, Emphasis);
    applyMatches(strike, Strike);
    for (const auto& expression : MarkdownMath::parse(text)) {
        setFormat(static_cast<int>(expression.start), static_cast<int>(expression.length), formatFor(Math));
        if (expression.display && !expression.closed) { setCurrentBlockState(1); }
    }
}
