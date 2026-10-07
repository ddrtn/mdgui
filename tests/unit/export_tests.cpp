#include "app/main_window.h"
#include "document/document_session.h"
#include "editor/markdown_editor.h"
#include "export/export_service.h"
#include "document/markdown_fences.h"
#include "preview/mermaid_renderer.h"

#include <QAction>
#include <QAbstractButton>
#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>
#include <QMessageBox>
#include <QProcess>
#include <QProgressDialog>
#include <QSettings>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QXmlStreamReader>

namespace {
class ExportShowObserver : public QObject {
public:
    int shows = 0;
    bool eventFilter(QObject* object, QEvent* event) override
    {
        if (event->type() == QEvent::Show
            && object->objectName() == QStringLiteral("exportProgress")) {
            ++shows;
        }
        return false;
    }
};

bool writeBytes(const QString& path, const QByteArray& bytes)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
}

QByteArray readBytes(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

QStringList temporaryExports(const QString& directory)
{
    return QDir(directory).entryList({QStringLiteral(".mdgui-export-*")},
                                    QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot);
}

bool awaitResult(QSignalSpy& spy, int timeout = 10000)
{
    return !spy.isEmpty() || spy.wait(timeout);
}

QByteArray runTool(const QString& command, const QStringList& arguments)
{
    QProcess process;
    process.start(command, arguments);
    if (!process.waitForFinished(30000) || process.exitCode() != 0) {
        return {};
    }
    return process.readAllStandardOutput();
}
} // namespace

class ExportTests : public QObject {
    Q_OBJECT
private slots:
    void argumentsAndSnapshot();
    void pdfArguments();
    void pdfArguments_data();
    void pdfFontValidation();
    void diagramReadabilityWarning();
    void successfulExportWarningVisible();
    void missingDependencies();
    void failedStartCleansTemporaryFiles();
    void sourceCannotBeReplaced();
    void overwriteRequiresConsent();
    void converterFailurePreservesTarget();
    void cancellationPreservesTarget();
    void externalChangesPreserved_data();
    void externalChangesPreserved();
    void busyAndRestart();
    void interfaceStaysResponsive();
    void optionsDialog();
    void openingDoesNotShowExportProgress();
    void sharedFenceParser();
    void mermaidPreparationFailureAndCancellation();
    void mermaidPreparationResources();
    void windowExportsSnapshot();
    void closingAfterExportFinishes();
    void realFormats_data();
    void realFormats();
};

void ExportTests::argumentsAndSnapshot()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString sourcePath = dir.filePath(QStringLiteral("source.md"));
    QVERIFY(writeBytes(sourcePath, "original on disk"));
    const QString target = dir.filePath(QStringLiteral("result.html"));
    ExportService service(nullptr, QString::fromUtf8(MDGUI_FAKE_CONVERTER));
    QSignalSpy finished(&service, &ExportService::finished);
    ExportOptions options;
    options.title = QStringLiteral("Заголовок; $(touch NOT_CREATED)");
    options.author = QStringLiteral("Автор с пробелами");
    const QString source = QStringLiteral("# Несохранённый текст\n\n**source**\n");
    QString error;
    QVERIFY2(service.start(source, sourcePath, target, ExportService::Format::Html, options, &error), qPrintable(error));
    QVERIFY(awaitResult(finished));
    QVERIFY2(finished.first().at(0).toBool(), qPrintable(finished.first().at(1).toString()));
    const auto result = QJsonDocument::fromJson(readBytes(target)).object();
    QCOMPARE(result.value(QStringLiteral("input")).toString(), source);
    QCOMPARE(result.value(QStringLiteral("directory")).toString(), dir.path());
    const auto arguments = result.value(QStringLiteral("arguments")).toArray();
    QVERIFY(arguments.contains(QStringLiteral("--metadata=title:") + options.title));
    QVERIFY(arguments.contains(QStringLiteral("--metadata=author:") + options.author));
    QVERIFY(arguments.contains(QStringLiteral("--resource-path=") + dir.path()));
    QVERIFY(arguments.contains(QStringLiteral("--from=gfm")));
    QVERIFY(arguments.contains(QStringLiteral("--to=html")));
    QVERIFY(arguments.contains(QStringLiteral("--embed-resources")));
    QVERIFY(!QFile::exists(dir.filePath(QStringLiteral("NOT_CREATED"))));
    QCOMPARE(readBytes(sourcePath), QByteArray("original on disk"));
    QVERIFY(temporaryExports(dir.path()).isEmpty());
}

void ExportTests::pdfArguments_data()
{
    QTest::addColumn<bool>("typst");
    QTest::newRow("xelatex-template") << false;
    QTest::newRow("typst-template") << true;
}

void ExportTests::pdfArguments()
{
    QFETCH(bool, typst);
    QTemporaryDir dir;
    const QString helper = QString::fromUtf8(MDGUI_FAKE_CONVERTER);
    const QString engine = typst ? dir.filePath(QStringLiteral("typst")) : helper;
    if (typst) {
        QVERIFY(QFile::link(helper, engine));
    }
    ExportService service(nullptr, helper, engine);
    QSignalSpy finished(&service, &ExportService::finished);
    const QString target = dir.filePath(QStringLiteral("result.pdf"));
    ExportOptions options;
    options.pdfFont = QStringLiteral("DejaVu Serif");
    QVERIFY(service.start(QStringLiteral("Документ"), {}, target, ExportService::Format::Pdf, options));
    QVERIFY(awaitResult(finished));
    QVERIFY(finished.first().at(0).toBool());
    const auto args = QJsonDocument::fromJson(readBytes(target)).object().value(QStringLiteral("arguments")).toArray();
    QVERIFY(args.contains(QStringLiteral("--pdf-engine=") + engine));
    QVERIFY(args.contains(QStringLiteral("--variable=mainfont:DejaVu Serif")));
    QVERIFY(args.contains(typst ? QStringLiteral("--variable=codefont:DejaVu Sans Mono")
                               : QStringLiteral("--variable=monofont:DejaVu Sans Mono")));
    QVERIFY(!args.contains(QStringLiteral("--to=pdf")));
}

void ExportTests::pdfFontValidation()
{
    QTemporaryDir dir;
    const QString helper = QString::fromUtf8(MDGUI_FAKE_CONVERTER);
    ExportService service(nullptr, helper, helper);
    for (const QString font : {QStringLiteral("Font\\input{file}"), QStringLiteral("Font\nname"),
                               QStringLiteral("Font\n"),
                               QStringLiteral("Font{code}"), QString(121, QLatin1Char('a'))}) {
        ExportOptions options;
        options.pdfMonoFont = font;
        QString error;
        QVERIFY(!service.start("Source", {}, dir.filePath("result.pdf"),
                               ExportService::Format::Pdf, options, &error));
        QVERIFY(!error.isEmpty());
        QVERIFY(!service.isBusy());
        QVERIFY(temporaryExports(dir.path()).isEmpty());
    }
}

void ExportTests::diagramReadabilityWarning()
{
    QTemporaryDir directory;
    ExportPreparation worker(QStringLiteral("```mermaid\nWIDE\n```\n"), directory.path(),
        false, QStringLiteral(MDGUI_FAKE_MERMAID), {});
    QSignalSpy finished(&worker, &QThread::finished);
    worker.start();
    QVERIFY(awaitResult(finished));
    worker.wait();
    QVERIFY(worker.result.error.isEmpty());
    QCOMPARE(worker.result.warnings.size(), 1);
    QVERIFY(worker.result.warnings.first().contains(QStringLiteral("не более 5.2 пт")));
    QVERIFY(worker.result.warnings.first().contains(QStringLiteral("8 пт")));
    QVERIFY(QFile::exists(directory.filePath(QStringLiteral("mermaid-1.png"))));
}

void ExportTests::successfulExportWarningVisible()
{
    const QByteArray original = qgetenv("MDGUI_MERMAID_RENDERER");
    const bool present = qEnvironmentVariableIsSet("MDGUI_MERMAID_RENDERER");
    const auto restore = qScopeGuard([&] {
        if (present) {
            qputenv("MDGUI_MERMAID_RENDERER", original);
        } else {
            qunsetenv("MDGUI_MERMAID_RENDERER");
        }
    });
    qputenv("MDGUI_MERMAID_RENDERER", QByteArray(MDGUI_FAKE_MERMAID));
    QTemporaryDir directory;
    QSettings settings(directory.filePath(QStringLiteral("settings.ini")), QSettings::IniFormat);
    MainWindow window(settings);
    if (!window.exportService()->isAvailable(ExportService::Format::Odt)) {
        QSKIP("Optional Pandoc is not installed");
    }
    window.show();
    bool inspected = false;
    QTimer responder;
    responder.setInterval(20);
    connect(&responder, &QTimer::timeout, this, [&] {
        if (auto* warning = window.findChild<QMessageBox*>()) {
            inspected = warning->objectName() == QStringLiteral("exportWarnings")
                && warning->icon() == QMessageBox::Warning
                && warning->detailedText().contains(QStringLiteral("не более 5.2 пт"));
            warning->accept();
        }
    });
    responder.start();
    QSignalSpy finished(window.exportService(), &ExportService::finished);
    const QString target = directory.filePath(QStringLiteral("wide.odt"));
    QVERIFY(window.exportService()->start(QStringLiteral("```mermaid\nWIDE\n```\n"),
        {}, target, ExportService::Format::Odt));
    QVERIFY(awaitResult(finished));
    QVERIFY(finished.first().at(0).toBool());
    QVERIFY(inspected);
    QCOMPARE(window.exportService()->warnings().size(), 1);
    QVERIFY(QFileInfo::exists(target));
    QVERIFY(!window.exportService()->isBusy());
}

void ExportTests::missingDependencies()
{
    QTemporaryDir dir;
    ExportService service(nullptr, dir.filePath(QStringLiteral("missing-pandoc")),
                          dir.filePath(QStringLiteral("missing-engine")));
    QString error;
    QVERIFY(!service.isAvailable(ExportService::Format::Html));
    QVERIFY(!service.start({}, {}, dir.filePath(QStringLiteral("result.html")),
                            ExportService::Format::Html, {}, &error));
    QVERIFY(!error.isEmpty());
    QVERIFY(!service.isBusy());
    ExportService noEngine(nullptr, QString::fromUtf8(MDGUI_FAKE_CONVERTER),
                           dir.filePath(QStringLiteral("missing-engine")));
    QVERIFY(noEngine.isAvailable(ExportService::Format::Html));
    QVERIFY(!noEngine.isAvailable(ExportService::Format::Pdf));
}

void ExportTests::sharedFenceParser()
{
    const QString source = QStringLiteral("```cpp\n```mermaid\nnot a diagram\n```\n"
        "\n> ~~~~mermaid\n> flowchart LR\n> A --> B\n> ~~~~\n"
        "\n- Item\n\n  ```MERMAID\n  flowchart TB\n  C --> D\n  ```\n"
        "\nOutside the list.\n\n    ```mermaid\n    indented code\n    ```\n"
        "\n`````mermaid\nflowchart LR\nE --> F\n```\n`````\n"
        "\n~~~mermaid\nunfinished\n");
    const auto blocks = MarkdownFences::parse(source);
    QCOMPARE(blocks.size(), 5);
    QCOMPARE(blocks.at(0).language, QStringLiteral("cpp"));
    QVERIFY(blocks.at(0).source.contains(QStringLiteral("```mermaid")));
    QCOMPARE(blocks.at(1).prefix, QStringLiteral("> "));
    QCOMPARE(blocks.at(1).source, QStringLiteral("flowchart LR\nA --> B\n"));
    QCOMPARE(blocks.at(2).prefix, QStringLiteral("  "));
    QCOMPARE(blocks.at(2).source, QStringLiteral("flowchart TB\nC --> D\n"));
    QVERIFY(blocks.at(3).source.contains(QStringLiteral("```\n")));
    QVERIFY(!blocks.at(4).closed);
    for (int i = 0; i < 4; ++i) {
        QVERIFY(blocks.at(i).closed);
        QVERIFY(source.mid(blocks.at(i).start, blocks.at(i).end - blocks.at(i).start)
                    .contains(blocks.at(i).language));
    }
    const auto inlineList = MarkdownFences::parse(QStringLiteral(
        "> 1. ```mermaid\n>    A --> B\n>    ```\n"));
    QCOMPARE(inlineList.size(), 1);
    QCOMPARE(inlineList.first().source, QStringLiteral("A --> B\n"));
    QCOMPARE(inlineList.first().prefix, QStringLiteral("> 1. "));
    QCOMPARE(inlineList.first().continuationPrefix, QStringLiteral(">    "));
}

void ExportTests::mermaidPreparationFailureAndCancellation()
{
    const QByteArray original = qgetenv("MDGUI_MERMAID_RENDERER");
    const bool present = qEnvironmentVariableIsSet("MDGUI_MERMAID_RENDERER");
    const auto restore = qScopeGuard([&] {
        if (present) {
            qputenv("MDGUI_MERMAID_RENDERER", original);
        } else {
            qunsetenv("MDGUI_MERMAID_RENDERER");
        }
    });
    qputenv("MDGUI_MERMAID_RENDERER", QByteArray(MDGUI_FAKE_MERMAID));
    QTemporaryDir dir;
    const QString target = dir.filePath(QStringLiteral("result.html"));
    QVERIFY(writeBytes(target, "previous result"));
    ExportService service(nullptr, QString::fromUtf8(MDGUI_FAKE_CONVERTER));
    ExportOptions options;
    options.overwrite = true;
    QSignalSpy finished(&service, &ExportService::finished);
    const QString broken = QStringLiteral("```mermaid\nFAIL\n```\n");
    QVERIFY(service.start(broken, {}, target, ExportService::Format::Html, options));
    QVERIFY(awaitResult(finished));
    QVERIFY(!finished.first().at(0).toBool());
    QVERIFY(finished.first().at(1).toString().contains(QStringLiteral("Диаграмма 1")));
    QCOMPARE(readBytes(target), QByteArray("previous result"));
    QVERIFY(temporaryExports(dir.path()).isEmpty());
    finished.clear();
    options.diagrams.keepSourceOnError = true;
    QVERIFY(service.start(broken, {}, target, ExportService::Format::Html, options));
    QVERIFY(awaitResult(finished));
    QVERIFY(finished.first().at(0).toBool());
    QVERIFY(finished.first().at(1).toString().contains(QStringLiteral("Предупреждения")));
    QCOMPARE(QJsonDocument::fromJson(readBytes(target)).object().value(QStringLiteral("input")).toString(), broken);
    finished.clear();
    const QByteArray previous = readBytes(target);
    QElapsedTimer timer;
    timer.start();
    QVERIFY(service.start(QStringLiteral("```mermaid\nSLOW\n```\n"), {}, target,
                          ExportService::Format::Html, options));
    QTimer::singleShot(100, &service, &ExportService::cancel);
    QVERIFY(awaitResult(finished));
    QVERIFY(service.wasCancelled());
    QVERIFY(!finished.first().at(0).toBool());
    QVERIFY(timer.elapsed() < 3000);
    QCOMPARE(readBytes(target), previous);
    QVERIFY(temporaryExports(dir.path()).isEmpty());
}

void ExportTests::mermaidPreparationResources()
{
    const QString source = QStringLiteral("# Before\n\n> ~~~~mermaid\n> OK\n> ~~~~\n\n"
        "- item\n\n  ```mermaid\n  OK\n  ```\n\n"
        "Outside.\n\n```cpp\n```mermaid\nnot a diagram\n```\n\nAfter\n");
    for (bool vector : {false, true}) {
        QTemporaryDir dir;
        DiagramOptions options;
        options.dpi = 300;
        ExportPreparation worker(source, dir.path(), vector, QStringLiteral(MDGUI_FAKE_MERMAID), options);
        QSignalSpy finished(&worker, &QThread::finished);
        worker.start();
        QVERIFY(awaitResult(finished));
        worker.wait();
        QVERIFY2(worker.result.error.isEmpty(), qPrintable(worker.result.error));
        const QString converted = worker.result.markdown;
        QVERIFY(converted.startsWith(QStringLiteral("# Before\n")));
        QVERIFY(converted.endsWith(QStringLiteral("After\n")));
        QVERIFY(converted.contains(QStringLiteral("> ![Диаграмма Mermaid 1]")));
        QVERIFY(converted.contains(QStringLiteral("  ![Диаграмма Mermaid 2]")));
        QVERIFY(converted.contains(QStringLiteral("```cpp\n```mermaid\nnot a diagram\n```")));
        const QString extension = vector ? QStringLiteral("svg") : QStringLiteral("png");
        QCOMPARE(QDir(dir.path()).entryList({QStringLiteral("*.") + extension}, QDir::Files).size(), 2);
        if (!vector) {
            const QImage image(dir.filePath(QStringLiteral("mermaid-1.png")));
            QVERIFY(!image.isNull());
            QVERIFY(qAbs(image.dotsPerMeterX() - 11811) < 2);
            QCOMPARE(image.width(), 500);
        }
    }
}

void ExportTests::sourceCannotBeReplaced()
{
    QTemporaryDir dir;
    const QString source = dir.filePath(QStringLiteral("source.md"));
    const QString alias = dir.filePath(QStringLiteral("alias.md"));
    QVERIFY(writeBytes(source, "protected source"));
    QVERIFY(QFile::link(source, alias));
    ExportService service(nullptr, QString::fromUtf8(MDGUI_FAKE_CONVERTER));
    ExportOptions options;
    options.overwrite = true;
    QVERIFY(!service.start(QStringLiteral("new"), source, source, ExportService::Format::Html, options));
    QVERIFY(!service.start(QStringLiteral("new"), alias, source, ExportService::Format::Html, options));
    QVERIFY(!service.start(QStringLiteral("new"), source, alias, ExportService::Format::Html, options));
    QCOMPARE(readBytes(source), QByteArray("protected source"));
}

void ExportTests::failedStartCleansTemporaryFiles()
{
    QTemporaryDir dir;
    const QString converter = dir.filePath(QStringLiteral("invalid-converter"));
    QVERIFY(writeBytes(converter, "Not an executable image\n"));
    QVERIFY(QFile::setPermissions(converter, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
    ExportService service(nullptr, converter);
    QSignalSpy finished(&service, &ExportService::finished);
    const QString target = dir.filePath(QStringLiteral("result.html"));
    QVERIFY(service.start(QStringLiteral("text"), {}, target, ExportService::Format::Html));
    QVERIFY(awaitResult(finished));
    QVERIFY(!finished.first().at(0).toBool());
    QVERIFY(!service.isBusy());
    QVERIFY(!QFile::exists(target));
    QVERIFY(temporaryExports(dir.path()).isEmpty());
}

void ExportTests::overwriteRequiresConsent()
{
    QTemporaryDir dir;
    const QString target = dir.filePath(QStringLiteral("result.html"));
    QVERIFY(writeBytes(target, "existing result"));
    ExportService service(nullptr, QString::fromUtf8(MDGUI_FAKE_CONVERTER));
    QVERIFY(!service.start(QStringLiteral("new"), {}, target, ExportService::Format::Html));
    QSignalSpy finished(&service, &ExportService::finished);
    ExportOptions options;
    options.overwrite = true;
    QVERIFY(service.start(QStringLiteral("new"), {}, target, ExportService::Format::Html, options));
    QVERIFY(awaitResult(finished));
    QVERIFY(finished.first().at(0).toBool());
    QCOMPARE(QJsonDocument::fromJson(readBytes(target)).object().value(QStringLiteral("input")).toString(),
             QStringLiteral("new"));
}

void ExportTests::converterFailurePreservesTarget()
{
    QTemporaryDir dir;
    const QString target = dir.filePath(QStringLiteral("result.html"));
    QVERIFY(writeBytes(target, "existing result"));
    ExportService service(nullptr, QString::fromUtf8(MDGUI_FAKE_CONVERTER));
    QSignalSpy finished(&service, &ExportService::finished);
    ExportOptions options;
    options.overwrite = true;
    QVERIFY(service.start(QStringLiteral("FAIL"), {}, target, ExportService::Format::Html, options));
    QVERIFY(awaitResult(finished));
    QVERIFY(!finished.first().at(0).toBool());
    QVERIFY(finished.first().at(1).toString().contains(QStringLiteral("Deliberate converter failure")));
    QCOMPARE(readBytes(target), QByteArray("existing result"));
    QVERIFY(temporaryExports(dir.path()).isEmpty());
}

void ExportTests::cancellationPreservesTarget()
{
    QTemporaryDir dir;
    const QString target = dir.filePath(QStringLiteral("result.html"));
    QVERIFY(writeBytes(target, "existing result"));
    ExportService service(nullptr, QString::fromUtf8(MDGUI_FAKE_CONVERTER));
    QSignalSpy finished(&service, &ExportService::finished);
    ExportOptions options;
    options.overwrite = true;
    QVERIFY(service.start(QStringLiteral("SLOW cancel"), {}, target, ExportService::Format::Html, options));
    QTimer::singleShot(50, &service, &ExportService::cancel);
    QVERIFY(awaitResult(finished));
    QVERIFY(!finished.first().at(0).toBool());
    QVERIFY(service.wasCancelled());
    QVERIFY(!service.isBusy());
    QCOMPARE(readBytes(target), QByteArray("existing result"));
    QVERIFY(temporaryExports(dir.path()).isEmpty());
}

void ExportTests::externalChangesPreserved_data()
{
    QTest::addColumn<int>("change");
    QTest::newRow("changed-existing") << 0;
    QTest::newRow("created-new") << 1;
    QTest::newRow("deleted-existing") << 2;
    QTest::newRow("dangling-symlink") << 3;
}

void ExportTests::externalChangesPreserved()
{
    QFETCH(int, change);
    QTemporaryDir dir;
    const QString target = dir.filePath(QStringLiteral("result.html"));
    if (change == 0 || change == 2) {
        QVERIFY(writeBytes(target, "existing result"));
    }
    ExportService service(nullptr, QString::fromUtf8(MDGUI_FAKE_CONVERTER));
    QSignalSpy finished(&service, &ExportService::finished);
    ExportOptions options;
    options.overwrite = true;
    QVERIFY(service.start(QStringLiteral("SLOW conflict"), {}, target, ExportService::Format::Html, options));
    bool changed = false;
    QTimer::singleShot(100, &service, [&] {
        changed = change == 2 ? QFile::remove(target)
            : change == 3 ? QFile::link(dir.filePath(QStringLiteral("missing")), target)
                          : writeBytes(target, "external change");
    });
    QVERIFY(awaitResult(finished));
    QVERIFY(changed);
    QVERIFY(!finished.first().at(0).toBool());
    if (change < 2) {
        QCOMPARE(readBytes(target), QByteArray("external change"));
    } else {
        QVERIFY(!QFile::exists(target));
    }
    QVERIFY(temporaryExports(dir.path()).isEmpty());
}

void ExportTests::busyAndRestart()
{
    QTemporaryDir dir;
    ExportService service(nullptr, QString::fromUtf8(MDGUI_FAKE_CONVERTER));
    QSignalSpy finished(&service, &ExportService::finished);
    const QString target = dir.filePath(QStringLiteral("result.html"));
    QVERIFY(service.start(QStringLiteral("SLOW first"), {}, target, ExportService::Format::Html));
    QVERIFY(!service.start(QStringLiteral("second"), {}, target, ExportService::Format::Html));
    service.cancel();
    QVERIFY(awaitResult(finished));
    QVERIFY(!QFile::exists(target));
    finished.clear();
    QVERIFY(service.start(QStringLiteral("restart"), {}, target, ExportService::Format::Html));
    QVERIFY(awaitResult(finished));
    QVERIFY(finished.first().at(0).toBool());
    QVERIFY(!service.wasCancelled());
}

void ExportTests::interfaceStaysResponsive()
{
    QTemporaryDir dir;
    ExportService service(nullptr, QString::fromUtf8(MDGUI_FAKE_CONVERTER));
    QSignalSpy finished(&service, &ExportService::finished);
    int ticks = 0;
    QTimer heartbeat;
    heartbeat.setInterval(20);
    connect(&heartbeat, &QTimer::timeout, this, [&] { ++ticks; });
    heartbeat.start();
    const QString target = dir.filePath(QStringLiteral("result.html"));
    QVERIFY(service.start(QStringLiteral("SLOW responsive"), {}, target, ExportService::Format::Html));
    QVERIFY(awaitResult(finished));
    QVERIFY(finished.first().at(0).toBool());
    QVERIFY2(ticks >= 10, "The event loop must remain active during conversion");
}

void ExportTests::optionsDialog()
{
    QTemporaryDir dir;
    QSettings settings(dir.filePath(QStringLiteral("settings.ini")), QSettings::IniFormat);
    settings.setValue(QStringLiteral("export/pdfMonoFont"), QStringLiteral("DejaVu Sans Mono"));
    MainWindow window(settings);
    window.show();
    auto* action = window.findChild<QAction*>(QStringLiteral("exportAction"));
    QVERIFY(action);
    bool inspected = false;
    QTimer::singleShot(0, &window, [&] {
        auto* dialog = window.findChild<QDialog*>(QStringLiteral("exportOptions"));
        if (!dialog) {
            return;
        }
        auto* formats = dialog->findChild<QComboBox*>(QStringLiteral("exportFormat"));
        auto* font = dialog->findChild<QLineEdit*>(QStringLiteral("exportPdfFont"));
        auto* monoFont = dialog->findChild<QLineEdit*>(QStringLiteral("exportPdfMonoFont"));
        inspected = formats && formats->count() == 5 && font && !font->isEnabled()
                    && monoFont && !monoFont->isEnabled()
                    && monoFont->text() == QStringLiteral("DejaVu Sans Mono");
        if (inspected) {
            formats->setCurrentIndex(0);
            inspected = font->isEnabled() && monoFont->isEnabled();
        }
        const QString screenshot = qEnvironmentVariable("MDGUI_EXPORT_SCREENSHOT");
        if (!screenshot.isEmpty()) {
            dialog->grab().save(screenshot);
        }
        dialog->reject();
    });
    action->trigger();
    QVERIFY(inspected);
    QVERIFY(!window.exportService()->isBusy());
}

void ExportTests::openingDoesNotShowExportProgress()
{
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("document.md"));
    const QByteArray source = QByteArray("# Opening is not exporting\n\n").repeated(500);
    QVERIFY(writeBytes(path, source));
    QSettings settings(dir.filePath(QStringLiteral("settings.ini")), QSettings::IniFormat);
    ExportShowObserver observer;
    qApp->installEventFilter(&observer);
    {
        MainWindow window(settings);
        QSignalSpy started(window.exportService(), &ExportService::started);
        window.show();
        QVERIFY(window.openDocument(path));
        QTest::qWait(4200); // Also observe QProgressDialog's deferred force-show timer.
        QCOMPARE(observer.shows, 0);
        QVERIFY(window.openWorkspace(dir.path()));
        QTest::qWait(4200);
        QCOMPARE(observer.shows, 0);
        QVERIFY(started.isEmpty());
        QVERIFY(!window.exportService()->isBusy());
        QVERIFY(window.findChildren<QProgressDialog*>().isEmpty());
        QCOMPARE(readBytes(path), source);
        window.persistSettings();
    }
    {
        MainWindow restored(settings);
        restored.show();
        QTest::qWait(4200);
        QCOMPARE(observer.shows, 0);
        if (restored.exportService()->isAvailable(ExportService::Format::Html)) {
            QSignalSpy finished(restored.exportService(), &ExportService::finished);
            QVERIFY(restored.exportService()->start(QStringLiteral("# Actual export"), path,
                dir.filePath(QStringLiteral("result.html")), ExportService::Format::Html));
            QCOMPARE(observer.shows, 1);
            QVERIFY(awaitResult(finished));
            QVERIFY(finished.first().at(0).toBool());
            QTRY_VERIFY(restored.findChildren<QProgressDialog*>().isEmpty());
            QVERIFY(restored.openDocument(path));
            QTest::qWait(4200);
            QCOMPARE(observer.shows, 1);
        }
    }
    qApp->removeEventFilter(&observer);
}

void ExportTests::realFormats_data()
{
    QTest::addColumn<ExportService::Format>("format");
    QTest::newRow("pdf") << ExportService::Format::Pdf;
    QTest::newRow("odt") << ExportService::Format::Odt;
    QTest::newRow("html") << ExportService::Format::Html;
    QTest::newRow("epub") << ExportService::Format::Epub;
    QTest::newRow("fb2") << ExportService::Format::Fb2;
}

void ExportTests::windowExportsSnapshot()
{
    QTemporaryDir dir;
    QSettings settings(dir.filePath(QStringLiteral("settings.ini")), QSettings::IniFormat);
    MainWindow window(settings);
    if (!window.exportService()->isAvailable(ExportService::Format::Html)) {
        QSKIP("Pandoc is required for the window export test");
    }
    const QString path = dir.filePath(QStringLiteral("source.md"));
    QVERIFY(writeBytes(path, "# Original\n"));
    QVERIFY(window.openDocument(path));
    window.editor()->moveCursor(QTextCursor::End);
    window.editor()->insertPlainText(QStringLiteral("\nSnapshotBefore\n"));
    const QString snapshot = window.session()->sourceText();
    QSignalSpy finished(window.exportService(), &ExportService::finished);
    const QString target = dir.filePath(QStringLiteral("result.html"));
    QVERIFY(window.exportService()->start(snapshot, path, target, ExportService::Format::Html));
    auto* action = window.findChild<QAction*>(QStringLiteral("exportAction"));
    QVERIFY(action && !action->isEnabled());
    window.editor()->insertPlainText(QStringLiteral("AfterSnapshot\n"));
    QVERIFY(awaitResult(finished));
    QVERIFY(finished.first().at(0).toBool());
    QVERIFY(action->isEnabled());
    QVERIFY(readBytes(target).contains("SnapshotBefore"));
    QVERIFY(!readBytes(target).contains("AfterSnapshot"));
    QVERIFY(window.session()->isModified());
    window.editor()->undo();
    QCOMPARE(window.session()->sourceText(), snapshot);
    QCOMPARE(readBytes(path), QByteArray("# Original\n"));
}

void ExportTests::closingAfterExportFinishes()
{
    QTemporaryDir dir;
    QSettings settings(dir.filePath(QStringLiteral("settings.ini")), QSettings::IniFormat);
    MainWindow window(settings);
    if (!window.exportService()->isAvailable(ExportService::Format::Html)) {
        QSKIP("Pandoc is required for the close/export race test");
    }
    window.show();
    bool answered = false;
    connect(window.exportService(), &ExportService::finished, &window, [&](bool success) {
        if (!success) {
            return;
        }
        auto* question = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
        if (question) {
            answered = true;
            question->button(QMessageBox::Yes)->click();
        }
    });
    QVERIFY(window.exportService()->start(QStringLiteral("# Close race"), {},
        dir.filePath(QStringLiteral("result.html")), ExportService::Format::Html));
    QVERIFY(!window.close());
    QVERIFY(answered);
    QTRY_VERIFY_WITH_TIMEOUT(!window.isVisible(), 10000);
}

void ExportTests::realFormats()
{
    QFETCH(ExportService::Format, format);
    ExportService service;
    if (!service.isAvailable(format)) {
        QSKIP("Install Pandoc and Typst or XeLaTeX to run real conversion tests");
    }
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QImage image(24, 24, QImage::Format_RGB32);
    image.fill(Qt::blue);
    QVERIFY(image.save(dir.filePath(QStringLiteral("image.png"))));
    const QString sourcePath = dir.filePath(QStringLiteral("source.md"));
    QVERIFY(writeBytes(sourcePath, "# Original on disk\n"));
    const QString target = dir.filePath(QStringLiteral("result.") + ExportService::extension(format));
    const QString source = QStringLiteral("# Русский документ\n\nSnapshotMarker Несохранённый текст.\n\n"
        "**Жирный** и *курсив*.\n\n| A | B |\n| --- | --- |\n| 1 | 2 |\n\n"
        "- [x] Задача\n\n![Изображение](image.png)\n\n```cpp\n"
        "// КириллицаКомментарий\nconst char* text = \"РусскаяСтрока\";\nint main() {}\n```\n"
        "\nКод внутри абзаца: `ВстроенныйКод`.\n")
        + (MermaidRenderer::findProgram().isEmpty() ? QString() : QStringLiteral(
            "\n```mermaid\nflowchart LR\n A[Начало] --> B[Конец]\n```\n"
            "\n```mermaid\nsequenceDiagram\n A->>B: Запрос\n B-->>A: Ответ\n```\n"));
    ExportOptions options;
    options.title = QStringLiteral("Русский заголовок");
    options.author = QStringLiteral("Тестовый автор");
    QString error;
    QSignalSpy finished(&service, &ExportService::finished);
    QVERIFY2(service.start(source, sourcePath, target, format, options, &error), qPrintable(error));
    QVERIFY(awaitResult(finished, 120000));
    QVERIFY2(finished.first().at(0).toBool(), qPrintable(finished.first().at(1).toString()));
    const QByteArray bytes = readBytes(target);
    QVERIFY(bytes.size() > 100);
    QCOMPARE(readBytes(sourcePath), QByteArray("# Original on disk\n"));
    QVERIFY(temporaryExports(dir.path()).isEmpty());
    if (format == ExportService::Format::Pdf) {
        QVERIFY(bytes.startsWith("%PDF-"));
        const QString tool = QStandardPaths::findExecutable(QStringLiteral("pdftotext"));
        if (!tool.isEmpty()) {
            const QByteArray text = runTool(tool, {target, QStringLiteral("-")});
            QVERIFY(text.contains("SnapshotMarker"));
            QVERIFY(text.contains(QStringLiteral("Русский заголовок").toUtf8()));
            QVERIFY(text.contains(QStringLiteral("КириллицаКомментарий").toUtf8()));
            QVERIFY(text.contains(QStringLiteral("РусскаяСтрока").toUtf8()));
            QVERIFY(text.contains(QStringLiteral("ВстроенныйКод").toUtf8()));
        }
        if (source.contains(QStringLiteral("```mermaid"))) {
            const QString images = QStandardPaths::findExecutable(QStringLiteral("pdfimages"));
            if (!images.isEmpty()) {
                const QByteArray listing = runTool(images, {QStringLiteral("-list"), target});
                QVERIFY(listing.count(" image ") >= 3);
            }
        }
    } else if (format == ExportService::Format::Odt || format == ExportService::Format::Epub) {
        QVERIFY(bytes.startsWith("PK"));
        const QString tool = QStandardPaths::findExecutable(QStringLiteral("unzip"));
        if (!tool.isEmpty()) {
            const QString document = format == ExportService::Format::Odt
                ? QStringLiteral("content.xml") : QStringLiteral("EPUB/text/*.xhtml");
            const QByteArray content = runTool(tool, {QStringLiteral("-p"), target, document});
            QVERIFY(content.contains("SnapshotMarker"));
            QVERIFY(content.contains(QStringLiteral("Несохранённый").toUtf8()));
            const QByteArray listing = runTool(tool, {QStringLiteral("-Z1"), target});
            QVERIFY(listing.contains(format == ExportService::Format::Odt ? "Pictures/" : "EPUB/media/"));
            if (source.contains(QStringLiteral("```mermaid"))) {
                QVERIFY(content.contains(QStringLiteral("Диаграмма Mermaid").toUtf8()));
                QVERIFY(!content.contains(".mdgui-export-"));
                QVERIFY(listing.count(".png") >= 3);
            }
        }
    } else if (format == ExportService::Format::Html) {
        QVERIFY(bytes.contains("<!DOCTYPE html>"));
        QVERIFY(bytes.contains("data:image/png;base64,"));
        QVERIFY(bytes.contains("SnapshotMarker"));
        QVERIFY(bytes.contains(QStringLiteral("Русский заголовок").toUtf8()));
        if (source.contains(QStringLiteral("```mermaid"))) {
            QVERIFY(bytes.count("data:image/svg+xml") >= 2);
            QVERIFY(!bytes.contains(".mdgui-export-"));
        }
    } else {
        QXmlStreamReader xml(bytes);
        bool fictionBook = false;
        QString text;
        while (!xml.atEnd()) {
            xml.readNext();
            if (xml.isStartElement() && xml.name() == QStringLiteral("FictionBook")) {
                fictionBook = true;
            }
            if (xml.isCharacters()) {
                text += xml.text();
            }
        }
        QVERIFY2(!xml.hasError(), qPrintable(xml.errorString()));
        QVERIFY(fictionBook);
        QVERIFY(text.contains(QStringLiteral("SnapshotMarker")));
        QVERIFY(text.contains(QStringLiteral("Русский заголовок")));
        if (source.contains(QStringLiteral("```mermaid"))) {
            QVERIFY(bytes.count("<binary") >= 3);
            QVERIFY(!bytes.contains(".mdgui-export-"));
        }
    }
}

QTEST_MAIN(ExportTests)
#include "export_tests.moc"
