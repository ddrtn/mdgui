#include "document/markdown_fences.h"
#include "document/markdown_math.h"
#include "export/export_service.h"
#include "preview/preview_worker.h"
#include "preview/mermaid_renderer.h"
#include "preview/math_markup.h"
#include "preview/math_renderer.h"

#include <QApplication>
#include <QDateTime>
#include <QDirIterator>
#include <QElapsedTimer>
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
#include <QTextImageFormat>
#include <QTimer>
#include <QUrl>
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
    const bool validInput = singleFile || QFileInfo(root).isDir();
    // Reserve a fresh report, including when FILE and REPORT name the same file.
    // Corpus inputs and reports from previous checks must never be overwritten.
    QFile reservation(app.arguments().at(2));
    if (QFileInfo(reservation).isSymLink()
        || !reservation.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
        std::fputs("Report must be a new writable file; existing reports are preserved\n", stderr);
        return 2;
    }
    reservation.close();
    QJsonArray report;
    QJsonObject stage;
    QString fatalError;
    const QString startedAt = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
    QElapsedTimer elapsed;
    elapsed.start();
    int files = 0;
    int diagrams = 0;
    int mathExpressions = 0;
    int failures = 0;
    const auto saveReport = [&](bool complete) {
        const QFileInfo destination(app.arguments().at(2));
        if (destination.isSymLink() || !destination.isFile()) {
            std::fputs("Could not save report: destination is no longer a regular file\n", stderr);
            std::fflush(stderr);
            return false;
        }
        const QByteArray bytes = QJsonDocument(QJsonObject{{"files", files}, {"diagrams", diagrams},
            {"mathExpressions", mathExpressions},
            {"failures", failures}, {"complete", complete}, {"checks", report},
            {"pid", QCoreApplication::applicationPid()}, {"startedAt", startedAt},
            {"updatedAt", QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
            {"elapsedMs", elapsed.elapsed()}, {"stage", stage}, {"fatalError", fatalError}}).toJson();
        QSaveFile output(app.arguments().at(2));
        const bool saved = output.open(QIODevice::WriteOnly)
            && output.write(bytes) == bytes.size() && output.commit();
        if (!saved) {
            std::fprintf(stderr, "Could not save report: %s\n", qPrintable(output.errorString()));
            std::fflush(stderr);
        }
        return saved;
    };
    const auto checkpoint = [&](QJsonObject next) {
        stage = std::move(next);
        stage.insert("status", "running");
        const QByteArray description = QJsonDocument(stage).toJson(QJsonDocument::Compact);
        std::fprintf(stderr, "[%lld ms] %s\n", static_cast<long long>(elapsed.elapsed()),
                     description.constData());
        std::fflush(stderr);
        return saveReport(false);
    };
    const auto finishStage = [&] {
        stage.insert("status", "finished");
        return saveReport(false);
    };
    const auto abort = [&](const QString& error) {
        ++failures;
        fatalError = error;
        stage.insert("status", "failed");
        std::fprintf(stderr, "%s\n", qPrintable(error));
        std::fflush(stderr);
        saveReport(false);
        return 2;
    };
    if (!checkpoint({{"name", "input"}, {"file", root}})) {
        return 2;
    }
    if (!validInput) {
        return abort(QStringLiteral("Corpus file or directory unavailable"));
    }
    const QString mermaidProgram = MermaidRenderer::findProgram();
    const QFileInfo rendererInfo(mermaidProgram);
    if (!rendererInfo.isFile() || !rendererInfo.isExecutable()) {
        return abort(QStringLiteral("Native Mermaid renderer unavailable"));
    }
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
        if (!checkpoint({{"name", "read"}, {"file", path}})) {
            return 2;
        }
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            ++failures;
            report.append(QJsonObject{{"file", path}, {"read", false}, {"error", file.errorString()}});
            if (!finishStage()) {
                return 2;
            }
            continue;
        }
        ++files;
        const QByteArray bytes = file.readAll();
        if (file.error() != QFileDevice::NoError) {
            return abort(QStringLiteral("Could not read %1: %2").arg(path, file.errorString()));
        }
        const QString source = QString::fromUtf8(bytes);
        int index = 0;
        for (const auto& block : MarkdownFences::parse(source)) {
            if (block.language.compare(QStringLiteral("mermaid"), Qt::CaseInsensitive) != 0) {
                continue;
            }
            ++index;
            ++diagrams;
            QJsonObject row{{"file", path}, {"block", index},
                {"type", block.source.trimmed().section(QLatin1Char('\n'), 0, 0)}};
            const qsizetype rowIndex = report.size();
            report.append(row);
            for (bool dark : {false, true}) {
                if (!checkpoint({{"name", "diagram-preview"}, {"file", path},
                                 {"block", index}, {"dark", dark}})) {
                    return 2;
                }
                PreviewRequest request;
                request.width = 800;
                request.font = QApplication::font();
                request.dark = dark;
                request.mermaidProgram = mermaidProgram;
                request.source = QStringLiteral("```mermaid\n") + block.source + QStringLiteral("```\n");
                const auto document = preparePreview(request, [] { return false; }, &renderer);
                bool image = false;
                QImage previewImage;
                if (document) {
                    for (QTextBlock line = document->begin(); line.isValid(); line = line.next()) {
                        for (auto it = line.begin(); !it.atEnd(); ++it) {
                            const auto format = it.fragment().charFormat();
                            if (format.isImageFormat()) {
                                image = true;
                                previewImage = document->resource(QTextDocument::ImageResource,
                                    QUrl(format.toImageFormat().name())).value<QImage>();
                            }
                        }
                    }
                }
                row.insert(dark ? "darkPreview" : "lightPreview",
                    image ? QStringLiteral("OK") : document ? document->toPlainText() : QStringLiteral("No document"));
                if (!image) {
                    ++failures;
                }
                report.replace(rowIndex, row);
                const QString artifacts = qEnvironmentVariable("MDGUI_CORPUS_ARTIFACTS");
                if (image && !artifacts.isEmpty()) {
                    if (!checkpoint({{"name", "diagram-artifacts"}, {"file", path},
                                     {"block", index}, {"dark", dark}})) {
                        return 2;
                    }
                    const auto diagram = renderer.render(block.source, request.mermaidProgram,
                                                          dark, [] { return false; });
                    const QString name = QFileInfo(path).completeBaseName()
                        + QStringLiteral("-mermaid-%1-").arg(index)
                        + (dark ? QStringLiteral("dark") : QStringLiteral("light"));
                    const QString svgPath = QDir(artifacts).filePath(name + QStringLiteral(".svg"));
                    const QString pngPath = QDir(artifacts).filePath(name + QStringLiteral(".png"));
                    const QString previewPath = QDir(artifacts).filePath(name + QStringLiteral("-preview.png"));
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
                    bool previewSaved = !QFileInfo::exists(previewPath) && !previewImage.isNull();
                    if (previewSaved) {
                        QImage raster(previewImage.size(), QImage::Format_ARGB32_Premultiplied);
                        raster.fill(dark ? QColor("#1f2937") : Qt::white);
                        QPainter painter(&raster);
                        painter.drawImage(QPoint(), previewImage);
                        painter.end();
                        previewSaved = raster.save(previewPath);
                    }
                    row.insert(dark ? "darkPreviewArtifact" : "lightPreviewArtifact", previewSaved);
                    if (!previewSaved) {
                        ++failures;
                    }
                }
                report.replace(rowIndex, row);
                if (!finishStage()) {
                    return 2;
                }
            }
        }
        const auto math = MarkdownMath::parse(source);
        const int mathCount = static_cast<int>(math.size());
        mathExpressions += mathCount;
        int formula = 0;
        for (const auto& expression : math) {
            ++formula;
            if (!checkpoint({{"name", "math"}, {"file", path}, {"formula", formula}})) { return 2; }
            QJsonObject row{{"file", path}, {"math", formula}, {"tex", expression.tex},
                {"line", static_cast<int>(source.left(expression.start).count(QLatin1Char('\n'))) + 1},
                {"display", expression.display}, {"closed", expression.closed}};
            bool success = true;
            for (bool exporting : {false, true}) {
                auto rendered = MathRenderer::render(expression.tex, expression.display,
                    exporting ? 16 : 18, Qt::black, exporting ? 300.0 / 96 : 1.5,
                    exporting ? 160.0 / 25.4 * 96 : 752);
                if (!expression.closed) { rendered.error = QStringLiteral("Формула: не закрыт блок $$."); }
                if (formula > MarkdownMath::MaximumExpressions) {
                    rendered.error = QStringLiteral("Формула: превышен лимит числа формул.");
                }
                const QString prefix = exporting ? QStringLiteral("export") : QStringLiteral("preview");
                row.insert(prefix + "Success", rendered.error.isEmpty());
                row.insert(prefix + "Error", rendered.error);
                success = success && rendered.error.isEmpty();
            }
            row.insert("success", success);
            report.append(row);
            if (!success) { ++failures; }
            if (!finishStage()) { return 2; }
        }
        // Exercise the selected document using temporary snapshots only.
        const bool selected = singleFile || path.endsWith("02-conceptual-er-modeling.md")
            || path.endsWith("12-acid-mvcc-isolation-locks-and-distributed-transactions.md")
            || path.endsWith("01-java-platform.md") || path.endsWith("05-io-ui.md")
            || path.endsWith("02-compose-ui-resources-and-adaptivity.md");
        if ((!selected && index <= 16) || (index == 0 && math.isEmpty())) {
            continue;
        }
        for (bool dark : {false, true}) {
            if (!checkpoint({{"name", "full-preview"}, {"file", path}, {"dark", dark}})) {
                return 2;
            }
            PreviewRequest request;
            request.width = 800;
            request.font = QApplication::font();
            request.dark = dark;
            request.mermaidProgram = mermaidProgram;
            request.source = source;
            const auto document = preparePreview(request, [] { return false; }, &renderer);
            int images = 0;
            int mathImages = 0;
            if (document) {
                for (QTextBlock line = document->begin(); line.isValid(); line = line.next()) {
                    for (auto it = line.begin(); !it.atEnd(); ++it) {
                        const auto format = it.fragment().charFormat();
                        images += format.isImageFormat() ? 1 : 0;
                        mathImages += format.hasProperty(MathMarkup::SourceProperty) ? 1 : 0;
                    }
                }
            }
            const bool success = images == index + mathCount && mathImages == mathCount;
            report.append(QJsonObject{{"file", path}, {"fullPreviewDark", dark},
                {"images", images}, {"expected", index + mathCount},
                {"mathImages", mathImages}, {"mathExpected", mathCount}, {"success", success}});
            if (!success) {
                ++failures;
            }
            if (!finishStage()) {
                return 2;
            }
        }
        if (!selected) {
            continue;
        }
        if (!checkpoint({{"name", "snapshot"}, {"file", path}})) {
            return 2;
        }
        QTemporaryDir temporary;
        QSaveFile snapshot(temporary.filePath(QStringLiteral("source.md")));
        const QByteArray snapshotBytes = source.toUtf8();
        if (!snapshot.open(QIODevice::WriteOnly) || snapshot.write(snapshotBytes) != snapshotBytes.size()
            || !snapshot.commit()) {
            return abort(QStringLiteral("Could not create temporary source snapshot"));
        }
        for (auto format : {ExportService::Format::Pdf, ExportService::Format::Odt,
                            ExportService::Format::Html, ExportService::Format::Epub,
                            ExportService::Format::Fb2}) {
            if (!checkpoint({{"name", "export"}, {"file", path},
                             {"format", ExportService::extension(format)}})) {
                return 2;
            }
            ExportService service;
            QEventLoop loop;
            QTimer timeout;
            timeout.setSingleShot(true);
            bool success = false;
            bool finished = false;
            bool timedOut = false;
            bool reportWritable = true;
            QString message;
            QObject::connect(&service, &ExportService::finished, &loop,
                [&](bool ok, const QString& text) {
                    finished = true;
                    success = ok;
                    message = text;
                    loop.quit();
                });
            QObject::connect(&service, &ExportService::progress, &loop, [&](const QString& detail) {
                QJsonObject next = stage;
                next.insert("detail", detail);
                reportWritable = reportWritable && checkpoint(next);
                if (!reportWritable) {
                    service.cancel();
                }
            });
            QObject::connect(&timeout, &QTimer::timeout, &loop, [&] {
                timedOut = true;
                stage.insert("timedOut", true);
                reportWritable = reportWritable && saveReport(false);
                std::fputs("Export deadline exceeded (120000 ms); cancelling\n", stderr);
                std::fflush(stderr);
                service.cancel();
            });
            const QString target = temporary.filePath("result." + ExportService::extension(format));
            if (service.start(source, snapshot.fileName(), target, format, exportOptions, &message)) {
                timeout.start(120000);
                if (!finished) {
                    loop.exec();
                }
            }
            timeout.stop();
            if (!reportWritable) {
                return 2;
            }
            report.append(QJsonObject{{"file", path}, {"export", ExportService::extension(format)},
                                      {"success", success}, {"message", message}, {"timedOut", timedOut},
                                      {"outputExists", QFileInfo::exists(target)},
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
            if (!finishStage()) {
                return 2;
            }
        }
    }
    stage = QJsonObject{{"name", "complete"}, {"status", "finished"}};
    if (!saveReport(true)) {
        return 2;
    }
    std::printf("Files: %d; Mermaid blocks: %d; failed checks: %d\n", files, diagrams, failures);
    return failures == 0 ? 0 : 1;
}
