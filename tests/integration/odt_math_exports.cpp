#include "document/markdown_math.h"
#include "export/export_service.h"
#include "preview/math_renderer.h"

#include <QApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QTimer>
#include <cstdio>

// Normal ExportService, fresh outputs only. No FOR_TESTS traversal.
int main(int argc, char** argv)
{
    QApplication app(argc, argv);
    if (app.arguments().size() != 3) {
        std::fputs("Usage: mdgui_odt_math_exports SOURCE.md NEW_OUTPUT_DIRECTORY\n", stderr);
        return 2;
    }
    const auto sourcePath = QFileInfo(app.arguments()[1]).absoluteFilePath();
    const auto output = QFileInfo(app.arguments()[2]).absoluteFilePath();
    QFile source(sourcePath);
    if (!source.open(QIODevice::ReadOnly) || source.size() > 1024 * 1024
        || QFileInfo::exists(output) || QFileInfo(output).isSymLink() || !QDir().mkdir(output)) { return 2; }
    const auto bytes = source.readAll();
    const auto text = QString::fromUtf8(bytes);
    const auto hash = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex();
    QJsonArray metrics, exports;
    for (const auto& expression : MarkdownMath::parse(text)) {
        const auto measured = MathRenderer::render(expression.tex, expression.display, 16,
                                                   Qt::black, 1, 16384);
        if (!measured.error.isEmpty()) { std::fprintf(stderr, "%s\n", qPrintable(measured.error)); return 1; }
        metrics.append(QJsonObject{{"tex", expression.tex}, {"display", expression.display},
            {"widthMm", measured.size.width() / 96 * 25.4}});
    }
    const auto report = [&](bool success, bool complete) {
        QSaveFile file(QDir(output).filePath("exports.json"));
        const auto data = QJsonDocument(QJsonObject{{"sourceSha256", QString::fromLatin1(hash)},
            {"metrics", metrics}, {"exports", exports}, {"success", success}, {"complete", complete}}).toJson();
        return file.open(QIODevice::WriteOnly) && file.write(data) == data.size() && file.commit();
    };
    for (int profile = 0; profile < 3; ++profile) {
        const bool a5 = profile == 1;
        for (const bool editable : {true, false}) {
            ExportOptions options;
            options.odtEditableMath = editable;
            options.page.paper = a5 ? PageOptions::Paper::A5 : PageOptions::Paper::A4;
            options.page.landscape = profile == 2;
            const auto name = QString(profile == 2 ? "a4-landscape-" : a5 ? "a5-" : "a4-")
                + (editable ? "editable.odt" : "raster.odt");
            ExportService service;
            QEventLoop loop;
            QTimer timer; timer.setSingleShot(true);
            bool success = false, done = false;
            QString message;
            QObject::connect(&timer, &QTimer::timeout, &service, &ExportService::cancel);
            QObject::connect(&service, &ExportService::finished, &loop, [&](bool ok, const QString& value) {
                success = ok; message = value; done = true; loop.quit();
            });
            std::fprintf(stderr, "Exporting %s\n", qPrintable(name));
            if (service.start(text, sourcePath, QDir(output).filePath(name), ExportService::Format::Odt,
                              options, &message)) {
                timer.start(120000);
                if (!done) { loop.exec(); }
                timer.stop();
            }
            exports.append(QJsonObject{{"file", name}, {"success", success}, {"message", message},
                {"warnings", QJsonArray::fromStringList(service.warnings())}});
            if (!report(success, exports.size() == 6)) { return 3; }
            if (!success) { std::fprintf(stderr, "%s\n", qPrintable(message)); return 1; }
        }
    }
    const bool unchanged = source.seek(0)
        && QCryptographicHash::hash(source.readAll(), QCryptographicHash::Sha256).toHex() == hash;
    if (!unchanged) { report(false, true); }
    return unchanged ? 0 : 1;
}
