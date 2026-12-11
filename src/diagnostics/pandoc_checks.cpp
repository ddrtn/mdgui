#include "pandoc_checks.h"
#include <QCryptographicHash>
#include <QObject>
#include <QRegularExpression>

QList<ToolSpec> PandocChecks::requests(const QString& program)
{
    return {{QObject::tr("Pandoc: входные форматы"), program, {"--list-input-formats"}, ToolCheck::Readers},
        {QObject::tr("Pandoc: выходные форматы"), program, {"--list-output-formats"}, ToolCheck::Writers},
        {QObject::tr("Pandoc: опции"), program, {"--help"}, ToolCheck::Options},
        {QObject::tr("Pandoc: LaTeX на встроенном образце"), program,
            {"--from=gfm", "--to=latex", "--standalone"}, ToolCheck::Latex,
            QByteArray("![MDGUI probe](mdgui-diagnostic.png)\n"), 128 * 1024}};
}
QString PandocChecks::summary(const QList<ToolResult>& results)
{
    bool haveChecks = false;
    for (const auto& result : results) {
        const auto check = result.tool.check;
        haveChecks |= check == ToolCheck::Readers || check == ToolCheck::Writers
            || check == ToolCheck::Options || check == ToolCheck::Latex;
    }
    if (!haveChecks) { return {}; }
    QString text = QObject::tr("\nВозможности выбранного Pandoc (без компиляции PDF):\n");
    bool awaiting = false;
    const auto find = [&](ToolCheck kind) -> const ToolResult* {
        for (const auto& result : results) { if (result.tool.check == kind) { return &result; } }
        return nullptr;
    };
    const auto tokens = [](const QString& output) {
        QStringList lines;
        for (const auto& line : output.split('\n')) { lines.append(line.trimmed()); }
        return lines;
    };
    for (const auto kind : {ToolCheck::Readers, ToolCheck::Writers, ToolCheck::Options, ToolCheck::Latex}) {
        const auto* result = find(kind);
        if (!result) { awaiting = true; continue; }
        if (!result->success) {
            text += QObject::tr("%1: не подтверждено (%2).\n").arg(result->tool.name, result->status);
            continue;
        }
        if (kind == ToolCheck::Readers || kind == ToolCheck::Writers) {
            const auto formats = tokens(result->output);
            const QStringList wanted = kind == ToolCheck::Readers ? QStringList{"gfm", "json"}
                : QStringList{"html", "html5", "odt", "epub3", "fb2", "latex", "typst", "json"};
            for (const auto& format : wanted) {
                text += QString("%1 %2: %3\n").arg(kind == ToolCheck::Readers ? QObject::tr("Вход") : QObject::tr("Выход"),
                    format, formats.contains(format) ? QObject::tr("заявлен") : QObject::tr("не заявлен"));
            }
        } else if (kind == ToolCheck::Options) {
            for (const auto* option : {"--standalone", "--embed-resources", "--lua-filter", "--pdf-engine",
                     "--resource-path", "--metadata-file", "--include-in-header", "--mathml", "--epub-subdirectory"}) {
                const bool present = QRegularExpression(QRegularExpression::escape(QString::fromLatin1(option))
                    + "(?=[=\\s\\[]|$)").match(result->output).hasMatch();
                text += QString("%1: %2\n").arg(QString::fromLatin1(option), present
                    ? QObject::tr("заявлена в справке") : QObject::tr("не подтверждена справкой (возможен скрытый алиас)"));
            }
        } else {
            const auto& latex = result->output;
            const bool image = latex.contains("\\includegraphics");
            const auto document = latex.indexOf("\\begin{document}");
            const bool used = document >= 0 && latex.mid(document).contains("\\pandocbounded");
            const bool defined = QRegularExpression(
                "(?m)^\\s*\\\\(?:newcommand|renewcommand|providecommand)\\*?\\s*\\{?\\\\pandocbounded(?:\\}|\\[)").match(latex).hasMatch();
            if (!image || document < 0) {
                text += QObject::tr("LaTeX: ожидаемая структура образца не найдена; совместимость не подтверждена.\n");
            } else if (used && !defined) {
                text += QObject::tr("LaTeX: возможный конфликт шаблонов — используется \\pandocbounded, стандартное определение не найдено. Проверьте пользовательский data-dir; нестандартное определение макроса требует отдельной проверки.\n");
            } else {
                text += QObject::tr("LaTeX: образец подготовлен, конфликт \\pandocbounded не обнаружен. Компиляция PDF не проверялась.\n");
            }
            text += QObject::tr("SHA-256 подготовленного LaTeX: %1\n").arg(QString::fromLatin1(
                QCryptographicHash::hash(latex.toUtf8(), QCryptographicHash::Sha256).toHex()));
        }
    }
    if (awaiting) { text += QObject::tr("Ожидаются остальные результаты проверки.\n"); }
    return text;
}
