#include "code_tokens.h"

#include <QHash>
#include <QRegularExpression>
#include <QSet>

namespace CodeTokens {
QString canonicalLanguage(const QString& language)
{
    const QString name = language.trimmed().section(QLatin1Char(' '), 0, 0).toLower();
    static const QHash<QString, QString> aliases{
        {"c++", "cpp"}, {"cxx", "cpp"}, {"h", "c"}, {"hpp", "cpp"},
        {"py", "python"}, {"python3", "python"}, {"js", "javascript"},
        {"ts", "typescript"}, {"jsx", "javascript"}, {"tsx", "typescript"},
        {"sh", "bash"}, {"shell", "bash"}, {"console", "bash"}, {"yml", "yaml"},
        {"cs", "csharp"}, {"c#", "csharp"}, {"rs", "rust"}, {"html", "xml"}};
    return aliases.value(name, name);
}

QVector<Span> highlightLine(const QString& text, const QString& language, State& state)
{
    static const QHash<QString, QSet<QString>> keywords = [] {
        QHash<QString, QSet<QString>> result;
        const auto add = [&result](const QStringList& languages, const QString& words) {
            const auto list = words.split(QLatin1Char(' '), Qt::SkipEmptyParts);
            const QSet<QString> set(list.begin(), list.end());
            for (const auto& name : languages) {
                result.insert(name, set);
            }
        };
        add({"c", "cpp"}, "alignas alignof auto bool break case catch char class concept const constexpr consteval constinit continue decltype default delete do double else enum explicit extern false float for friend if inline int long namespace new noexcept nullptr operator private protected public register requires return short signed sizeof static struct switch template this throw true try typedef typename union unsigned using virtual void volatile wchar_t while override final include define endif ifdef ifndef");
        add({"python"}, "and as assert async await break class continue def del elif else except False finally for from global if import in is lambda None nonlocal not or pass raise return True try while with yield");
        add({"javascript", "typescript"}, "abstract as async await boolean break case catch class const continue debugger declare default delete do else enum export extends false finally for from function if implements import in instanceof interface let namespace new null number of private protected public readonly return static string super switch this throw true try type typeof undefined var void while with yield");
        add({"java", "csharp"}, "abstract async await boolean bool break byte case catch char class const continue decimal default delegate do double else enum event extends final finally float for foreach if implements import in int interface internal is long namespace native new null object override package private protected public readonly return sealed short static string struct super switch synchronized this throw throws true false try using var virtual void volatile while");
        add({"rust"}, "as async await break const continue crate dyn else enum extern false fn for if impl in let loop match mod move mut pub ref return self Self static struct super trait true type unsafe use where while");
        add({"go"}, "break case chan const continue default defer else fallthrough for func go goto if import interface map package range return select struct switch type var true false nil");
        add({"bash"}, "if then else elif fi for while until do done case esac in function select local export readonly return break continue true false");
        add({"sql"}, "SELECT FROM WHERE AND OR NOT NULL TRUE FALSE INSERT INTO VALUES UPDATE SET DELETE CREATE TABLE DROP ALTER JOIN LEFT RIGHT INNER OUTER ON AS DISTINCT GROUP BY ORDER HAVING LIMIT OFFSET UNION ALL EXISTS CASE WHEN THEN ELSE END PRIMARY KEY REFERENCES BEGIN COMMIT ROLLBACK INDEX WITH ASC DESC");
        add({"json", "yaml"}, "true false null yes no");
        add({"xml", "css"}, "important inherit initial unset none auto");
        return result;
    }();
    QVector<Span> spans;
    const QString name = canonicalLanguage(language);
    if (!keywords.contains(name)) {
        state = {};
        return spans;
    }
    const bool hashComments = name == "python" || name == "bash" || name == "yaml";
    const bool slashComments = name == "c" || name == "cpp" || name == "javascript"
        || name == "typescript" || name == "java" || name == "csharp" || name == "rust" || name == "go";
    const bool blockComments = slashComments || name == "sql" || name == "css";
    const bool markup = name == "xml";
    const int length = static_cast<int>(text.size());
    const auto add = [&spans](int start, int end, Kind kind) {
        if (end > start) {
            spans.append({start, end - start, kind});
        }
    };
    int i = 0;
    while (i < length) {
        if (!state.terminator.isEmpty()) {
            int end = static_cast<int>(text.indexOf(state.terminator, i));
            // Escaped quotes do not terminate continued strings/templates.
            while (end >= 0 && !state.comment) {
                int slashes = 0;
                for (int j = end - 1; j >= 0 && text.at(j) == QLatin1Char('\\'); --j) {
                    ++slashes;
                }
                if (slashes % 2 == 0) {
                    break;
                }
                end = static_cast<int>(text.indexOf(state.terminator, end + 1));
            }
            const Kind kind = state.comment ? Comment : String;
            if (end < 0) {
                add(i, length, kind);
                break;
            }
            end += static_cast<int>(state.terminator.size());
            add(i, end, kind);
            state = {};
            i = end;
            continue;
        }
        const QChar c = text.at(i);
        if ((hashComments && c == QLatin1Char('#'))
            || (slashComments && text.mid(i, 2) == "//")
            || (name == "sql" && text.mid(i, 2) == "--")) {
            add(i, length, Comment);
            break;
        }
        if ((blockComments && text.mid(i, 2) == "/*")
            || (markup && text.mid(i, 4) == "<!--")) {
            const int start = i;
            const int openingLength = markup ? 4 : 2;
            state = {markup ? QStringLiteral("-->") : QStringLiteral("*/"), true};
            const int end = static_cast<int>(text.indexOf(state.terminator, i + openingLength));
            i = end < 0 ? length : end + static_cast<int>(state.terminator.size());
            add(start, i, Comment);
            if (end >= 0) {
                state = {};
            }
            continue;
        }
        if (name == "python" && (text.mid(i, 3) == "\"\"\"" || text.mid(i, 3) == "'''")) {
            const int start = i;
            state = {text.mid(i, 3), false};
            const int end = static_cast<int>(text.indexOf(state.terminator, i + 3));
            i = end < 0 ? length : end + 3;
            add(start, i, String);
            if (end >= 0) {
                state = {};
            }
            continue;
        }
        if (name == "cpp" && text.mid(i, 2) == "R\"") {
            static const QRegularExpression raw(QStringLiteral("^R\"([^ ()\\\\\\t]{0,16})\\("));
            const auto match = raw.match(text.mid(i));
            if (match.hasMatch()) {
                const int start = i;
                state = {QLatin1Char(')') + match.captured(1) + QLatin1Char('"'), false};
                const int end = static_cast<int>(text.indexOf(state.terminator, i + match.capturedLength()));
                i = end < 0 ? length : end + static_cast<int>(state.terminator.size());
                add(start, i, String);
                if (end >= 0) {
                    state = {};
                }
                continue;
            }
        }
        if (c == QLatin1Char('"') || c == QLatin1Char('\'')
            || ((name == "javascript" || name == "typescript" || name == "bash" || name == "go")
                && c == QLatin1Char('`'))) {
            const int start = i++;
            bool closed = false;
            while (i < length) {
                if (text.at(i) == QLatin1Char('\\') && !(name == "sql")) {
                    i = qMin(length, i + 2);
                } else if (text.at(i++) == c) {
                    if (name == "sql" && i < length && text.at(i) == c) {
                        ++i;
                    } else {
                        closed = true;
                        break;
                    }
                }
            }
            add(start, i, String);
            if (!closed && (c == QLatin1Char('`') || name == "bash" || name == "sql")) {
                state = {QString(c), false};
            }
            continue;
        }
        if (markup && c == QLatin1Char('<')) {
            const int start = i++;
            if (i < length && (text.at(i) == QLatin1Char('/') || text.at(i) == QLatin1Char('?'))) {
                ++i;
            }
            while (i < length && (text.at(i).isLetterOrNumber() || QStringLiteral("_:-!").contains(text.at(i)))) {
                ++i;
            }
            add(start, i, Tag);
            continue;
        }
        if ((name == "c" || name == "cpp") && c == QLatin1Char('#')
            && text.left(i).trimmed().isEmpty()) {
            const int start = i++;
            while (i < length && (text.at(i).isLetter() || text.at(i).isSpace())) {
                ++i;
            }
            add(start, i, Directive);
            continue;
        }
        if (c.isDigit()) {
            const int start = i++;
            while (i < length && (text.at(i).isLetterOrNumber()
                   || text.at(i) == QLatin1Char('.') || text.at(i) == QLatin1Char('_'))) {
                ++i;
            }
            add(start, i, Number);
            continue;
        }
        if (c.isLetter() || c == QLatin1Char('_') || c == QLatin1Char('$')) {
            const int start = i++;
            while (i < length && (text.at(i).isLetterOrNumber()
                   || text.at(i) == QLatin1Char('_') || text.at(i) == QLatin1Char('$'))) {
                ++i;
            }
            const QString word = text.mid(start, i - start);
            if (keywords.value(name).contains(name == "sql" ? word.toUpper() : word)) {
                add(start, i, Keyword);
            }
            continue;
        }
        ++i;
    }
    return spans;
}
} // namespace CodeTokens
