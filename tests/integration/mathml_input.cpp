#include "document/markdown_math.h"
#include "preview/math_renderer.h"

#include <QApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStringDecoder>
#include <QUuid>
#include <cstdio>

namespace {
bool save(const QString& path, const QByteArray& bytes)
{
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
}
} // namespace

// Data preparation only: native Markdown boundaries and bounded MicroTeX PNGs.
// Pandoc/reader acceptance is optional and never changes ExportService or GUI.
int main(int argc, char** argv)
{
    QApplication app(argc, argv);
    if (app.arguments().size() != 3) {
        std::fputs("Usage: mdgui_mathml_input SOURCE.md NEW_OUTPUT_DIRECTORY\n", stderr);
        return 2;
    }
    QFile source(QFileInfo(app.arguments()[1]).absoluteFilePath());
    const QString directory = QFileInfo(app.arguments()[2]).absoluteFilePath();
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
    QString prefix;
    do {
        prefix = QStringLiteral("MDGUIMATH") + QUuid::createUuid().toString(QUuid::Id128);
    } while (text.contains(prefix));
    QString prepared = text;
    QJsonArray formulas;
    bool success = true;
    for (qsizetype index = expressions.size(); index-- > 0;) {
        const auto& expression = expressions[index];
        const QString name = QStringLiteral("formula-%1").arg(index + 1, 2, 10, QLatin1Char('0'));
        const QString token = prefix + QString::number(index + 1) + QStringLiteral("END");
        const auto raster = MathRenderer::render(expression.tex, expression.display, 20,
                                                Qt::black, 4, 640);
        const QString error = expression.closed ? raster.error
            : QStringLiteral("Формула: не закрыт разделитель Markdown.");
        const bool ok = error.isEmpty()
            && raster.image.save(QDir(directory).filePath(name + QStringLiteral(".png")));
        success &= ok;
        formulas.prepend(QJsonObject{{"name", name}, {"token", token}, {"tex", expression.tex},
            {"display", expression.display}, {"success", ok}, {"error", error},
            {"width", raster.size.width()}, {"height", raster.size.height()},
            {"descent", raster.descent}});
        prepared.replace(expression.start, expression.length, token);
    }
    const auto report = QJsonDocument(QJsonObject{{"sourceSha256", QString::fromLatin1(
        QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex())},
        {"qtVersion", QString::fromLatin1(qVersion())}, {"fontPixels", 20}, {"formulas", formulas},
        {"complete", true}, {"success", success}}).toJson();
    if (!save(QDir(directory).filePath(QStringLiteral("input.json")), report)
        || !save(QDir(directory).filePath(QStringLiteral("prepared.md")), prepared.toUtf8())) { return 3; }
    return success ? 0 : 1;
}
