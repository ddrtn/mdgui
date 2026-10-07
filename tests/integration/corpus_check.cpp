#include "document/markdown_fences.h"
#include "export/export_service.h"
#include "preview/preview_worker.h"
#include "preview/mermaid_renderer.h"

#include <QApplication>
#include <QDirIterator>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QImage>
#include <QPainter>
#include <QSaveFile>
#include <QSvgRenderer>
#include <QTemporaryDir>
#include <QTextBlock>
#include <QTextDocument>
#include <QTimer>
#include <QtMath>
#include <cstdio>

// Optional read-only corpus check, deliberately not part of the portable CTest suite.
int main(int argc, char* argv[])
{
    QApplication app(argc, argv);
    if (app.arguments().size() != 3 && (app.arguments().size() != 4
        || app.arguments().at(3) != QStringLiteral("--a3-landscape"))) {
        std::fputs("Usage: mdgui_corpus_check FILE_OR_DIRECTORY REPORT.json [--a3-landscape]\n", stderr);
        return 2;
    }
    const QString root = app.arguments().at(1);
    ExportOptions exportOptions;
    if (app.arguments().size() == 4) {
        exportOptions.page.paper = PageOptions::Paper::A3;
        exportOptions.page.landscape = true;
    }
    const bool singleFile = QFileInfo(root).isFile();
    if ((!singleFile && !QFileInfo(root).isDir()) || MermaidRenderer::findProgram().isEmpty()) {
        std::fputs("Corpus directory or native Mermaid renderer unavailable\n", stderr);
        return 2;
    }
    QJsonArray report;
    int files = 0;
    int diagrams = 0;
    int failures = 0;
    const auto saveReport = [&](bool complete) {
        const QByteArray bytes = QJsonDocument(QJsonObject{{"files", files}, {"diagrams", diagrams},
            {"failures", failures}, {"complete", complete}, {"checks", report}}).toJson();
        QSaveFile output(app.arguments().at(2));
        return output.open(QIODevice::WriteOnly) && output.write(bytes) == bytes.size() && output.commit();
    };
    MermaidRenderer renderer;
    QStringList paths;
    if (singleFile) {
        paths.append(root);
    } else {
        QDirIterator iterator(root, {QStringLiteral("*.md")}, QDir::Files,
                              QDirIterator::Subdirectories | QDirIterator::FollowSymlinks);
        while (iterator.hasNext()) {
            paths.append(iterator.next());
        }
    }
    for (const QString& path : paths) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            ++failures;
            continue;
        }
        ++files;
        const QString source = QString::fromUtf8(file.readAll());
        int index = 0;
        for (const auto& block : MarkdownFences::parse(source)) {
            if (block.language.compare(QStringLiteral("mermaid"), Qt::CaseInsensitive) != 0) {
                continue;
            }
            ++index;
            ++diagrams;
            QJsonObject row{{"file", path}, {"block", index},
                {"type", block.source.trimmed().section(QLatin1Char('\n'), 0, 0)}};
            for (bool dark : {false, true}) {
                PreviewRequest request;
                request.width = 800;
                request.font = QApplication::font();
                request.dark = dark;
                request.mermaidProgram = MermaidRenderer::findProgram();
                request.source = QStringLiteral("```mermaid\n") + block.source + QStringLiteral("```\n");
                const auto document = preparePreview(request, [] { return false; }, &renderer);
                bool image = false;
                if (document) {
                    for (QTextBlock line = document->begin(); line.isValid(); line = line.next()) {
                        for (auto it = line.begin(); !it.atEnd(); ++it) {
                            image |= it.fragment().charFormat().isImageFormat();
                        }
                    }
                }
                row.insert(dark ? "darkPreview" : "lightPreview",
                    image ? QStringLiteral("OK") : document ? document->toPlainText() : QStringLiteral("No document"));
                if (!image) {
                    ++failures;
                }
                const QString artifacts = qEnvironmentVariable("MDGUI_CORPUS_ARTIFACTS");
                if (image && !artifacts.isEmpty()) {
                    const auto diagram = renderer.render(block.source, request.mermaidProgram,
                                                          dark, [] { return false; });
                    const QString name = QFileInfo(path).completeBaseName()
                        + QStringLiteral("-mermaid-%1-").arg(index)
                        + (dark ? QStringLiteral("dark") : QStringLiteral("light"));
                    const QString svgPath = QDir(artifacts).filePath(name + QStringLiteral(".svg"));
                    const QString pngPath = QDir(artifacts).filePath(name + QStringLiteral(".png"));
                    QSaveFile svgFile(svgPath);
                    QSvgRenderer svg(diagram.svg);
                    const QSizeF natural = svg.viewBoxF().size();
                    const qreal scale = 4096.0 / qMax(4096.0, qMax(natural.width(), natural.height()));
                    const QSize size(qMax(1, qCeil(natural.width() * scale)),
                                     qMax(1, qCeil(natural.height() * scale)));
                    bool saved = !QFileInfo::exists(svgPath) && !QFileInfo::exists(pngPath)
                        && !diagram.svg.isEmpty() && svg.isValid()
                        && qint64(size.width()) * size.height() <= 16 * 1024 * 1024
                        && svgFile.open(QIODevice::WriteOnly)
                        && svgFile.write(diagram.svg) == diagram.svg.size() && svgFile.commit();
                    if (saved) {
                        QImage raster(size, QImage::Format_ARGB32_Premultiplied);
                        raster.fill(dark ? QColor("#1f2937") : Qt::white);
                        QPainter painter(&raster);
                        svg.render(&painter);
                        painter.end();
                        saved = raster.save(pngPath);
                    }
                    row.insert(dark ? "darkArtifacts" : "lightArtifacts", saved);
                    if (!saved) {
                        ++failures;
                    }
                }
            }
            report.append(row);
            if (!saveReport(false)) {
                return 2;
            }
        }
        // Exercise the five selected documents using temporary snapshots only.
        const bool selected = singleFile || path.endsWith("02-conceptual-er-modeling.md")
            || path.endsWith("12-acid-mvcc-isolation-locks-and-distributed-transactions.md")
            || path.endsWith("01-java-platform.md") || path.endsWith("05-io-ui.md")
            || path.endsWith("02-compose-ui-resources-and-adaptivity.md");
        if ((!selected && index <= 16) || index == 0) {
            continue;
        }
        for (bool dark : {false, true}) {
            PreviewRequest request;
            request.width = 800;
            request.font = QApplication::font();
            request.dark = dark;
            request.mermaidProgram = MermaidRenderer::findProgram();
            request.source = source;
            const auto document = preparePreview(request, [] { return false; }, &renderer);
            int images = 0;
            if (document) {
                for (QTextBlock line = document->begin(); line.isValid(); line = line.next()) {
                    for (auto it = line.begin(); !it.atEnd(); ++it) {
                        images += it.fragment().charFormat().isImageFormat() ? 1 : 0;
                    }
                }
            }
            const bool success = images == index;
            report.append(QJsonObject{{"file", path}, {"fullPreviewDark", dark},
                                      {"images", images}, {"expected", index}, {"success", success}});
            if (!success) {
                ++failures;
            }
            if (!saveReport(false)) {
                return 2;
            }
        }
        if (!selected) {
            continue;
        }
        QTemporaryDir temporary;
        QSaveFile snapshot(temporary.filePath(QStringLiteral("source.md")));
        const QByteArray snapshotBytes = source.toUtf8();
        if (!snapshot.open(QIODevice::WriteOnly) || snapshot.write(snapshotBytes) != snapshotBytes.size()
            || !snapshot.commit()) {
            return 2;
        }
        for (auto format : {ExportService::Format::Pdf, ExportService::Format::Odt,
                            ExportService::Format::Html, ExportService::Format::Epub,
                            ExportService::Format::Fb2}) {
            ExportService service;
            QEventLoop loop;
            QTimer timeout;
            timeout.setSingleShot(true);
            bool success = false;
            QString message;
            QObject::connect(&service, &ExportService::finished, &loop,
                [&](bool ok, const QString& text) { success = ok; message = text; loop.quit(); });
            QObject::connect(&timeout, &QTimer::timeout, &loop, [&] { service.cancel(); });
            const QString target = temporary.filePath("result." + ExportService::extension(format));
            if (service.start(source, snapshot.fileName(), target, format, exportOptions, &message)) {
                timeout.start(120000);
                loop.exec();
            }
            report.append(QJsonObject{{"file", path}, {"export", ExportService::extension(format)},
                                      {"success", success}, {"message", message},
                                      {"warnings", QJsonArray::fromStringList(service.warnings())}});
            const QString artifacts = qEnvironmentVariable("MDGUI_CORPUS_ARTIFACTS");
            if (success && !artifacts.isEmpty()) {
                const QString copy = QDir(artifacts).filePath(QFileInfo(path).completeBaseName()
                                      + QLatin1Char('.') + ExportService::extension(format));
                if (!QFile::copy(target, copy)) {
                    std::fprintf(stderr, "Could not preserve artifact: %s\n", qPrintable(copy));
                    ++failures;
                }
            }
            if (!success) {
                ++failures;
            }
            if (!saveReport(false)) {
                return 2;
            }
        }
    }
    if (!saveReport(true)) {
        return 2;
    }
    std::printf("Files: %d; Mermaid blocks: %d; failed checks: %d\n", files, diagrams, failures);
    return failures == 0 ? 0 : 1;
}
