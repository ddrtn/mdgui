#include "export/export_service.h"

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

// Optional acceptance fixture generator. External readers are deliberately not
// mandatory build dependencies and this does not run over the FOR_TESTS corpus.
int main(int argc, char** argv)
{
    QApplication app(argc, argv);
    const bool epubOnly = app.arguments().size() == 4
        && app.arguments()[3] == QStringLiteral("--epub-only");
    const bool fb2Only = app.arguments().size() == 4
        && app.arguments()[3] == QStringLiteral("--fb2-only");
    if (app.arguments().size() != 3 && !epubOnly && !fb2Only) {
        std::fputs("Usage: mdgui_reader_exports SOURCE.md NEW_OUTPUT_DIRECTORY "
                   "[--epub-only|--fb2-only]\n", stderr);
        return 2;
    }
    const QString sourcePath = QFileInfo(app.arguments()[1]).absoluteFilePath();
    const QString directory = QFileInfo(app.arguments()[2]).absoluteFilePath();
    QFile source(sourcePath);
    if (!source.open(QIODevice::ReadOnly) || source.size() > 1024 * 1024) { return 2; }
    const auto bytes = source.readAll();
    const auto hash = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex();
    if (QFileInfo::exists(directory) || QFileInfo(directory).isSymLink()
        || !QDir().mkdir(directory)) {
        std::fputs("Output must be a new directory; existing results are preserved\n", stderr);
        return 2;
    }
    QJsonArray results;
    bool success = true;
    QList<ExportService::Format> formats{ExportService::Format::Odt, ExportService::Format::Epub};
    if (epubOnly) { formats = {ExportService::Format::Epub}; }
    else if (fb2Only) { formats = {ExportService::Format::Fb2}; }
    // FB2 deliberately has no paper, paragraph or font profile in ExportService.
    const QList<bool> profiles = fb2Only ? QList<bool>{false} : QList<bool>{false, true};
    for (const bool styled : profiles) {
        for (const auto format : formats) {
            ExportOptions options;
            options.title = QStringLiteral("Reader layout acceptance");
            options.author = QStringLiteral("MDGUI test fixture");
            options.paragraph.enabled = styled;
            options.paragraph.alignment = ParagraphOptions::Alignment::Justify;
            options.paragraph.firstLineMm = 7.5;
            options.paragraph.beforePt = 3.5;
            options.paragraph.afterPt = 12;
            options.paragraph.lineSpacing = 1.6;
            options.odtText = {styled && format == ExportService::Format::Odt,
                               QStringLiteral("DejaVu Sans"), 18.5};
            options.epubText = {styled && format == ExportService::Format::Epub,
                                QStringLiteral("DejaVu Sans"), 18.5};
            const QString name = (styled ? QStringLiteral("styled.") : QStringLiteral("default."))
                + ExportService::extension(format);
            const QString target = QDir(directory).filePath(name);
            ExportService service;
            QEventLoop loop;
            QTimer timer;
            timer.setSingleShot(true);
            bool done = false;
            bool exported = false;
            QString message;
            QObject::connect(&timer, &QTimer::timeout, &service, &ExportService::cancel);
            QObject::connect(&service, &ExportService::finished, &loop,
                [&](bool ok, const QString& text) {
                    exported = ok;
                    message = text;
                    done = true;
                    loop.quit();
                });
            std::fprintf(stderr, "Exporting %s\n", qPrintable(name));
            if (service.start(QString::fromUtf8(bytes), sourcePath, target, format, options, &message)) {
                timer.start(180000);
                if (!done) { loop.exec(); }
                timer.stop();
            }
            success &= exported;
            results.append(QJsonObject{{"file", name}, {"success", exported},
                {"message", message}, {"warnings", QJsonArray::fromStringList(service.warnings())}});
            QSaveFile report(QDir(directory).filePath(QStringLiteral("exports.json")));
            const auto json = QJsonDocument(QJsonObject{{"sourceSha256", QString::fromLatin1(hash)},
                {"exports", results}, {"complete", results.size() == profiles.size() * formats.size()},
                {"success", success}}).toJson();
            if (!report.open(QIODevice::WriteOnly) || report.write(json) != json.size()
                || !report.commit()) { return 3; }
            if (!exported) { std::fprintf(stderr, "%s\n", qPrintable(message)); return 1; }
        }
    }
    return success ? 0 : 1;
}
