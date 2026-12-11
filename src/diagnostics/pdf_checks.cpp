#include "pdf_checks.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QObject>

namespace {
QString engine(const QString& program)
{
    auto name = QFileInfo(program).fileName().toLower();
    if (name.endsWith(".exe")) { name.chop(4); }
    return name;
}
}
ToolSpec PdfChecks::pipelineRequest(const QString& pandoc, const QString& pdfEngine)
{
    return {QObject::tr("Pandoc → PDF: штатный экспорт встроенного образца"), pandoc, {},
        ToolCheck::PandocPdf, {}, 128 * 1024, 15000, pdfEngine};
}
QString PdfChecks::pipelineSource()
{
    return QStringLiteral("# MDGUI PDF pipeline sample\n\nПроверка экспорта через Pandoc.\n\n"
        "| Column | Value |\n| --- | --- |\n| Sample | 42 |\n\n"
        "Inline math: $a^2+b^2=c^2$.\n\n```cpp\nint value = 42;\n```\n\n"
        "![MDGUI sample image](mdgui-diagnostic.png)\n");
}
QString PdfChecks::preparePipeline(const QString& directory)
{
    QImage image(48, 24, QImage::Format_RGB32);
    image.fill(QColor(40, 100, 190));
    QFile file(QDir(directory).filePath("mdgui-diagnostic.png"));
    if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly) || !image.save(&file, "PNG") || !file.flush()) {
        return QObject::tr("Не удалось записать изображение встроенного образца.");
    }
    return {};
}
ToolSpec PdfChecks::request(const QString& program)
{
    const QStringList arguments = engine(program) == "xelatex"
        ? QStringList{"-no-shell-escape", "-halt-on-error", "-interaction=nonstopmode", "-output-directory=.", "sample.tex"}
        : QStringList{"compile", "--root", ".", "sample.typ", "sample.pdf"};
    return {QObject::tr("PDF: компиляция встроенного образца A4"), program, arguments,
        ToolCheck::Pdf, {}, 128 * 1024, 15000};
}
QString PdfChecks::prepare(const QString& program, const QString& directory)
{
    const auto name = engine(program);
    if (name != "xelatex" && name != "typst") {
        return QObject::tr("Проба PDF поддерживает только XeLaTeX и Typst.");
    }
    const QByteArray source = name == "xelatex"
        ? QByteArray("\\documentclass[a4paper]{article}\n\\usepackage{fontspec}\n\\begin{document}\n"
                     "MDGUI PDF diagnostic sample.\\par\nBuilt-in text and math: $a^2+b^2=c^2$.\n\\end{document}\n")
        : QByteArray("#set page(paper: \"a4\")\nMDGUI PDF diagnostic sample.\n\nBuilt-in text and math: $a^2+b^2=c^2$.\n");
    QFile file(QDir(directory).filePath(name == "xelatex" ? "sample.tex" : "sample.typ"));
    if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly) || file.write(source) != source.size() || !file.flush()) {
        return QObject::tr("Не удалось записать встроенный образец PDF.");
    }
    return {};
}
QString PdfChecks::readArtifact(const QString& directory, QByteArray* artifact)
{
    artifact->clear();
    const auto path = QDir(directory).filePath("sample.pdf");
    const QFileInfo info(path);
    constexpr qint64 limit = 2 * 1024 * 1024;
    if (!info.isFile() || info.isSymLink()) { return QObject::tr("Движок не создал обычный файл sample.pdf."); }
    if (info.size() > limit) { return QObject::tr("PDF образца превысил 2 МиБ."); }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) { return QObject::tr("Не удалось прочитать PDF образца."); }
    const auto data = file.read(limit + 1);
    if (file.error() != QFileDevice::NoError || data.size() > limit || data.size() != info.size()) {
        return QObject::tr("Не удалось полностью прочитать PDF образца в пределах 2 МиБ.");
    }
    if (!data.startsWith("%PDF-") || !data.trimmed().endsWith("%%EOF")) {
        return QObject::tr("Файл образца не имеет заголовка PDF или завершающего маркера EOF.");
    }
    *artifact = data;
    return {};
}
QString PdfChecks::summary(const QList<ToolResult>& results)
{
    for (const auto& result : results) {
        if (result.tool.check != ToolCheck::Pdf) { continue; }
        if (!result.success) { return QObject::tr("\nPDF: создание встроенного образца не подтверждено — %1\n").arg(result.status); }
        return QObject::tr("\nPDF: движок создал файл встроенного образца A4 (%1 байт). Проверены заголовок и EOF; "
            "полный разбор PDF, читаемость и экспорт вашего документа не проверялись.\nSHA-256 PDF: %2\n")
            .arg(result.artifact.size()).arg(QString::fromLatin1(QCryptographicHash::hash(result.artifact, QCryptographicHash::Sha256).toHex()));
    }
    return {};
}
QString PdfChecks::pipelineSummary(const QList<ToolResult>& results)
{
    for (const auto& result : results) {
        if (result.tool.check != ToolCheck::PandocPdf) { continue; }
        QString text = QObject::tr("\nСвязка Pandoc → PDF; стандартный профиль A4, DejaVu Serif / DejaVu Sans Mono.\n"
            "PDF-движок: %1\n").arg(result.tool.pdfEngine.isEmpty() ? QObject::tr("не найден") : result.tool.pdfEngine);
        if (!result.success) {
            return text + QObject::tr("Экспорт встроенного образца не подтверждён — %1\n").arg(result.status);
        }
        return text + QObject::tr("Штатный экспорт образца выполнен (%1 байт); проверены заголовок и EOF. "
            "Читаемость, другие документы и пользовательские профили требуют отдельной проверки.\nSHA-256 PDF связки: %2\n")
            .arg(result.artifact.size()).arg(QString::fromLatin1(QCryptographicHash::hash(result.artifact, QCryptographicHash::Sha256).toHex()));
    }
    return {};
}
