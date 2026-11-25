#include "document/markdown_math.h"
#include "preview/math_renderer.h"

#include <QApplication>
#include <QBuffer>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPageSize>
#include <QPainter>
#include <QPdfWriter>
#include <QSaveFile>
#include <QStringDecoder>
#include <QtMath>
#include <cstdio>

namespace {
bool save(const QString& path, const QByteArray& bytes)
{
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
}

QByteArray formulaPdf(const MathVectorResult& formula, QSize& pagePoints)
{
    // Qt uses integer PostScript page sizes. Round the transparent canvas up;
    // the caller accounts for the extra bottom padding in the inline descent.
    pagePoints = {qCeil(formula.size.width() * 0.75), qCeil(formula.size.height() * 0.75)};
    QByteArray bytes;
    QBuffer buffer(&bytes);
    if (!buffer.open(QIODevice::WriteOnly)) { return {}; }
    {
        QPdfWriter writer(&buffer);
        writer.setCreator(QStringLiteral("MDGUI vector formula prototype"));
        writer.setResolution(96);
        if (!writer.setPageSize(QPageSize(pagePoints, QStringLiteral("Formula"), QPageSize::ExactMatch))
            || !writer.setPageMargins(QMarginsF(), QPageLayout::Point)) { return {}; }
        QPainter painter(&writer);
        if (!painter.isActive()) { return {}; }
        painter.drawPicture(QPointF(), formula.picture);
        if (!painter.end()) { return {}; }
    }
    return bytes;
}
} // namespace

// Optional, isolated acceptance prototype. It never changes the source document
// or the application's normal export pipeline and never executes source TeX.
int main(int argc, char** argv)
{
    QApplication app(argc, argv);
    if (app.arguments().size() != 3) {
        std::fputs("Usage: mdgui_vector_math SOURCE.md NEW_OUTPUT_DIRECTORY\n", stderr);
        return 2;
    }
    const QString sourcePath = QFileInfo(app.arguments()[1]).absoluteFilePath();
    const QString directory = QFileInfo(app.arguments()[2]).absoluteFilePath();
    QFile source(sourcePath);
    if (!source.open(QIODevice::ReadOnly) || source.size() > 1024 * 1024) { return 2; }
    const auto bytes = source.readAll();
    QStringDecoder decoder(QStringDecoder::Utf8);
    const QString text = decoder(bytes);
    if (decoder.hasError()) { return 2; }
    const auto expressions = MarkdownMath::parse(text);
    if (expressions.isEmpty() || expressions.size() > 16) { return 2; }
    if (QFileInfo::exists(directory) || QFileInfo(directory).isSymLink()
        || !QDir().mkdir(directory)) {
        std::fputs("Output must be a new directory; existing results are preserved\n", stderr);
        return 2;
    }
    QJsonArray results;
    bool success = true;
    // The proof contains fixed application-owned TeX, numbers and generated
    // basenames only. The user's formula source remains data in the JSON report.
    QString proof = QStringLiteral("\\documentclass[12pt]{article}\n"
        "\\usepackage[a4paper,margin=25mm]{geometry}\n\\usepackage{graphicx}\n"
        "\\usepackage{fontspec}\n\\setmainfont{DejaVu Sans}\n"
        "\\pagestyle{empty}\n\\setlength{\\parindent}{0pt}\n\\begin{document}\n");
    for (qsizetype index = 0; index < expressions.size(); ++index) {
        const auto& expression = expressions[index];
        const QString name = QStringLiteral("formula-%1").arg(index + 1, 2, 10, QLatin1Char('0'));
        const auto raster = MathRenderer::render(expression.tex, expression.display, 24,
                                                Qt::black, 4, 640);
        const auto vector = MathRenderer::renderVector(expression.tex, expression.display, 24,
                                                      Qt::black, 640);
        QSize pagePoints;
        QByteArray pdf;
        QImage replay(raster.image.size(), QImage::Format_ARGB32_Premultiplied);
        if (vector.error.isEmpty() && !vector.picture.isNull() && !replay.isNull()) {
            replay.fill(Qt::transparent);
            QPainter painter(&replay);
            painter.setRenderHint(QPainter::Antialiasing);
            painter.setRenderHint(QPainter::TextAntialiasing);
            painter.scale(4, 4);
            painter.drawPicture(QPointF(), vector.picture);
            painter.end();
            pdf = formulaPdf(vector, pagePoints);
        }
        const bool ok = expression.closed && raster.error.isEmpty() && vector.error.isEmpty()
            && raster.size == vector.size && raster.descent == vector.descent && !pdf.isEmpty()
            && raster.image.save(QDir(directory).filePath(name + QStringLiteral(".png")))
            && replay.save(QDir(directory).filePath(name + QStringLiteral("-vector.png")))
            && save(QDir(directory).filePath(name + QStringLiteral(".pdf")), pdf);
        const qreal pdfDescent = vector.descent * 0.75
            + pagePoints.height() - vector.size.height() * 0.75;
        const QString error = expression.closed ? raster.error
            : QStringLiteral("Формула: не закрыт разделитель Markdown.");
        results.append(QJsonObject{{"name", name}, {"tex", expression.tex},
            {"display", expression.display}, {"success", ok}, {"error", error},
            {"vectorError", vector.error}, {"pictureBytes", int(vector.picture.size())},
            {"pdfWidthPt", pagePoints.width()}, {"pdfHeightPt", pagePoints.height()},
            {"pdfDescentPt", pdfDescent},
            {"width", raster.size.width()}, {"height", raster.size.height()},
            {"descent", raster.descent}});
        success &= ok;
        proof += QStringLiteral("VectorBefore%1 \\raisebox{-%2pt}{\\includegraphics{%3.pdf}} "
            "VectorAfter%1\\par\\medskip\n")
            .arg(index + 1).arg(pdfDescent, 0, 'f', 6).arg(name);
    }
    const auto report = QJsonDocument(QJsonObject{
        {"sourceSha256", QString::fromLatin1(QCryptographicHash::hash(bytes,
            QCryptographicHash::Sha256).toHex())}, {"formulas", results},
        {"qtVersion", QString::fromLatin1(qVersion())}, {"fontPixels", 24}, {"rasterScale", 4},
        {"complete", true}, {"success", success}}).toJson();
    if (!save(QDir(directory).filePath(QStringLiteral("vector-report.json")), report)
        || !save(QDir(directory).filePath(QStringLiteral("proof.tex")),
                 (proof + QStringLiteral("\\end{document}\n")).toUtf8())) { return 3; }
    return success ? 0 : 1;
}
