#include "app/main_window.h"
#include "app/export_page_widget.h"
#include "app/export_diagram_widget.h"
#include "document/document_session.h"
#include "editor/markdown_editor.h"
#include "export/export_service.h"
#include "export/diagram_pages.h"
#include "export/html_styles.h"
#include "export/odt_styles.h"
#include "document/markdown_fences.h"
#include "preview/mermaid_renderer.h"
#include "preview/markdown_preview.h"

#include <QAction>
#include <QAbstractButton>
#include <QApplication>
#include <QComboBox>
#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QFileDialog>
#include <QImage>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>
#include <QLocale>
#include <QMessageBox>
#include <QProcess>
#include <QProgressDialog>
#include <QPushButton>
#include <QRegularExpression>
#include <QSettings>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QTabWidget>
#include <QXmlStreamReader>
#include <QSvgRenderer>
#include <QUrl>
#include <QDomDocument>
#include <zip.h>
#include <algorithm>
#include <limits>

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

QByteArray zipEntry(const QString& path, const char* name)
{
    int error = 0;
    zip_t* archive = zip_open(QFile::encodeName(path).constData(), ZIP_RDONLY, &error);
    if (!archive) { return {}; }
    const auto closeArchive = qScopeGuard([archive] { zip_discard(archive); });
    zip_stat_t info;
    if (zip_stat(archive, name, 0, &info) != 0 || info.size > 20 * 1024 * 1024) { return {}; }
    zip_file_t* file = zip_fopen(archive, name, 0);
    if (!file) { return {}; }
    const auto closeFile = qScopeGuard([file] { zip_fclose(file); });
    QByteArray result(static_cast<qsizetype>(info.size), '\0');
    if (zip_fread(file, result.data(), info.size) != static_cast<zip_int64_t>(info.size)) { return {}; }
    return result;
}

QStringList zipNames(const QString& path)
{
    int error = 0;
    zip_t* archive = zip_open(QFile::encodeName(path).constData(), ZIP_RDONLY, &error);
    if (!archive) { return {}; }
    const auto close = qScopeGuard([archive] { zip_discard(archive); });
    QStringList names;
    const zip_int64_t count = zip_get_num_entries(archive, 0);
    for (zip_uint64_t index = 0; index < static_cast<zip_uint64_t>(qMax<zip_int64_t>(0, count)); ++index) {
        const char* name = zip_get_name(archive, index, 0);
        if (name) { names.append(QString::fromUtf8(name)); }
    }
    return names;
}

const QByteArray odtStyles = QByteArrayLiteral(
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
    "<office:document-styles xmlns:office=\"urn:oasis:names:tc:opendocument:xmlns:office:1.0\" "
    "xmlns:style=\"urn:oasis:names:tc:opendocument:xmlns:style:1.0\" "
    "xmlns:fo=\"urn:oasis:names:tc:opendocument:xmlns:xsl-fo-compatible:1.0\">"
    "<office:styles><style:style style:name=\"Standard\" style:family=\"paragraph\">"
    "<style:text-properties fo:font-size=\"14pt\"/></style:style></office:styles>"
    "<office:automatic-styles><style:page-layout style:name=\"Mpm1\">"
    "<style:page-layout-properties fo:page-width=\"8.5in\" fo:page-height=\"11in\"/>"
    "</style:page-layout></office:automatic-styles></office:document-styles>");
const QByteArray odtContent = QByteArrayLiteral(
    "<office:document-content xmlns:office=\"urn:oasis:names:tc:opendocument:xmlns:office:1.0\" "
    "xmlns:text=\"urn:oasis:names:tc:opendocument:xmlns:text:1.0\">"
    "<office:body><office:text><text:p>Original body</text:p></office:text>"
    "</office:body></office:document-content>");

bool parseDom(QDomDocument& document, const QByteArray& bytes)
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    return static_cast<bool>(document.setContent(bytes, QDomDocument::ParseOption::UseNamespaceProcessing));
#else
    return document.setContent(bytes, true);
#endif
}

bool createOdt(const QString& path, const QByteArray& styles, const QByteArray& content)
{
    int error = 0;
    zip_t* archive = zip_open(QFile::encodeName(path).constData(), ZIP_CREATE | ZIP_EXCL, &error);
    if (!archive) { return false; }
    const auto close = qScopeGuard([&] { if (archive) { zip_discard(archive); } });
    const QByteArray mime = QByteArrayLiteral("application/vnd.oasis.opendocument.text");
    const QByteArray sentinel = QByteArrayLiteral("Untouched resource bytes");
    for (const auto& entry : {qMakePair("mimetype", mime), qMakePair("styles.xml", styles),
                             qMakePair("content.xml", content), qMakePair("Pictures/test.bin", sentinel)}) {
        zip_source_t* source = zip_source_buffer(archive, entry.second.constData(),
                                                static_cast<zip_uint64_t>(entry.second.size()), 0);
        if (!source) { return false; }
        if (zip_file_add(archive, entry.first, source, 0) < 0) {
            zip_source_free(source);
            return false;
        }
    }
    if (zip_set_file_compression(archive, 0, ZIP_CM_STORE, 0) != 0 || zip_close(archive) != 0) {
        return false;
    }
    archive = nullptr;
    return true;
}
} // namespace

class ExportTests : public QObject {
    Q_OBJECT
private slots:
    void argumentsAndSnapshot();
    void pdfArguments();
    void pdfArguments_data();
    void pdfFontValidation();
    void pageValidation();
    void pageSettings();
    void pdfPageArguments();
    void realPdfPage();
    void htmlPrintStyles_data();
    void htmlPrintStyles();
    void realHtmlPrint_data();
    void realHtmlPrint();
    void htmlInvalidPagePreservesTarget();
    void windowMermaidErrorPolicy_data();
    void windowMermaidErrorPolicy();
    void realPdfDiagramSize();
    void diagramHeightConstraint();
    void diagramPageGeometry();
    void sparseDiagramPages();
    void fragmentPositions();
    void diagramFigureFilter();
    void realPdfFigureCaptions();
    void figureHeightGuard();
    void odtPageStyles_data();
    void odtPageStyles();
    void odtFailureCases_data();
    void odtFailureCases();
    void realOdtFragments_data();
    void realOdtFragments();
    void odtInlineCaption_data();
    void odtInlineCaption();
    void realEbookFragments_data();
    void realEbookFragments();
    void ebookFailurePreservesTarget_data();
    void ebookFailurePreservesTarget();
    void ebookFigureValidation();
    void odtFinalizationPreservesTarget();
    void paginatedPreparation();
    void paginationFailurePreservesTarget();
    void realA4Fragments();
    void diagramSettings();
    void nestedHeadingPreparation();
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
    void optionsDialog_data();
    void optionsDialog();
    void openingDoesNotShowExportProgress();
    void openingBeforeShowDoesNotShowExportProgress();
    void sharedFenceParser();
    void unfinishedMermaidPreservesTarget_data();
    void unfinishedMermaidPreservesTarget();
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
    QVERIFY(args.contains(QStringLiteral("--pdf-engine=") + (typst ? QStringLiteral("typst") : engine)));
    QVERIFY(args.contains(QStringLiteral("--variable=mainfont:DejaVu Serif")));
    QVERIFY(args.contains(typst ? QStringLiteral("--variable=codefont:DejaVu Sans Mono")
                               : QStringLiteral("--variable=monofont:DejaVu Sans Mono")));
    QVERIFY(!args.contains(QStringLiteral("--to=pdf")));
    const auto filters = std::count_if(args.cbegin(), args.cend(), [](const QJsonValue& value) {
        return value.toString().startsWith(QStringLiteral("--lua-filter="));
    });
    QCOMPARE(filters, typst ? 0 : 1);
    QVERIFY(args.contains(QStringLiteral("--from=gfm"))); // No raw TeX reader extension.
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

void ExportTests::htmlPrintStyles_data()
{
    QTest::addColumn<PageOptions>("page");
    QTest::addColumn<QByteArray>("dimensions");
    QTest::newRow("default-A4-portrait") << PageOptions{} << QByteArrayLiteral("210.000mm 297.000mm");
    PageOptions page;
    page.paper = PageOptions::Paper::A5;
    page.leftMm = 10.5;
    page.rightMm = 11.25;
    page.topMm = 12.75;
    page.bottomMm = 14.5;
    QTest::newRow("A5-asymmetric-margins") << page << QByteArrayLiteral("148.000mm 210.000mm");
    page.paper = PageOptions::Paper::Letter;
    QTest::newRow("Letter-fractional-dimensions") << page << QByteArrayLiteral("215.900mm 279.400mm");
    page.paper = PageOptions::Paper::Custom;
    page.widthMm = 190.5;
    page.heightMm = 310.25;
    page.landscape = true;
    QTest::newRow("custom-landscape") << page << QByteArrayLiteral("310.250mm 190.500mm");
}

void ExportTests::htmlPrintStyles()
{
    QFETCH(PageOptions, page);
    QFETCH(QByteArray, dimensions);
    const QLocale locale = QLocale();
    const auto restore = qScopeGuard([&] { QLocale::setDefault(locale); });
    QLocale::setDefault(QLocale(QLocale::German, QLocale::Germany));
    const QByteArray css = HtmlStyles::printHeader(page);
    QVERIFY(css.startsWith("<style id=\"mdgui-print-page\" type=\"text/css\" media=\"print\">"));
    QVERIFY(css.contains("size: " + dimensions + ";"));
    for (const auto& margin : {qMakePair("top", page.topMm), qMakePair("right", page.rightMm),
                               qMakePair("bottom", page.bottomMm), qMakePair("left", page.leftMm)}) {
        QVERIFY(css.contains(QByteArray("margin-") + margin.first + ": "
            + QByteArray::number(margin.second, 'f', 3) + "mm;"));
    }
    QVERIFY(css.contains("margin: 0; padding: 0; max-width: none; width: auto;"));
    QVERIFY(!css.contains("@import") && !css.contains("url(") && !css.contains("screen"));
    page.leftMm = std::numeric_limits<double>::quiet_NaN();
    QVERIFY(HtmlStyles::printHeader(page).isEmpty());
}

void ExportTests::realHtmlPrint_data() { htmlPrintStyles_data(); }

void ExportTests::realHtmlPrint()
{
    QFETCH(PageOptions, page);
    QFETCH(QByteArray, dimensions);
    const QString pandoc = QStandardPaths::findExecutable(QStringLiteral("pandoc"));
    if (pandoc.isEmpty()) { QSKIP("Pandoc is required"); }
    const QByteArray renderer = qgetenv("MDGUI_MERMAID_RENDERER");
    const bool present = qEnvironmentVariableIsSet("MDGUI_MERMAID_RENDERER");
    const auto restore = qScopeGuard([&] {
        if (present) { qputenv("MDGUI_MERMAID_RENDERER", renderer); }
        else { qunsetenv("MDGUI_MERMAID_RENDERER"); }
    });
    qputenv("MDGUI_MERMAID_RENDERER", QByteArray(MDGUI_FAKE_MERMAID));
    QTemporaryDir dir;
    QTemporaryDir expected;
    const QString sourcePath = dir.filePath(QStringLiteral("source.md"));
    QVERIFY(writeBytes(sourcePath, QByteArrayLiteral("OriginalOnDisk")));
    QImage image(24, 24, QImage::Format_RGB32);
    image.fill(Qt::blue);
    QVERIFY(image.save(dir.filePath(QStringLiteral("ordinary.png"))));
    const QString source = QStringLiteral("# Несохранённый заголовок\n\nBeforeMarker\n\n"
        "| Key | Value |\n| --- | --- |\n| A | Б |\n\n"
        "```cpp\n// Русский комментарий\nint value = 42;\n```\n\n"
        "![Ordinary](ordinary.png)\n\n```mermaid\nA\n```\n\nAfterMarker\n");
    ExportPreparation worker(source, expected.path(), true, QStringLiteral(MDGUI_FAKE_MERMAID), {});
    QSignalSpy prepared(&worker, &QThread::finished);
    worker.start();
    QVERIFY(awaitResult(prepared));
    worker.wait();
    QVERIFY2(worker.result.error.isEmpty(), qPrintable(worker.result.error));
    QProcess baseline;
    baseline.setWorkingDirectory(dir.path());
    baseline.start(pandoc, {QStringLiteral("--from=gfm"), QStringLiteral("--standalone"),
        QStringLiteral("--to=html"), QStringLiteral("--embed-resources"),
        QStringLiteral("--resource-path=") + dir.path()});
    QVERIFY(baseline.waitForStarted(5000));
    baseline.write(worker.result.markdown.toUtf8());
    baseline.closeWriteChannel();
    QVERIFY(baseline.waitForFinished(15000));
    QCOMPARE(baseline.exitCode(), 0);
    const QString ordinaryHtml = QString::fromUtf8(baseline.readAllStandardOutput());
    ExportService service(nullptr, pandoc);
    QSignalSpy finished(&service, &ExportService::finished);
    ExportOptions options;
    options.page = page;
    const QString target = dir.filePath(QStringLiteral("Печать ' #%.html"));
    QVERIFY(service.start(source, sourcePath, target, ExportService::Format::Html, options));
    QVERIFY(awaitResult(finished));
    QVERIFY2(finished.first().at(0).toBool(), qPrintable(finished.first().at(1).toString()));
    const QString html = QString::fromUtf8(readBytes(target));
    const QRegularExpression printStyle(QStringLiteral("<style\\b[^>]*id=\"mdgui-print-page\"[^>]*>[\\s\\S]*?</style>"));
    const auto style = printStyle.match(html);
    QVERIFY(style.hasMatch());
    QVERIFY(style.captured().contains(QStringLiteral("media=\"print\"")));
    QVERIFY(style.captured().contains(QString::fromUtf8("size: " + dimensions + ";")));
    const QRegularExpression body(QStringLiteral("<body>[\\s\\S]*?</body>"));
    QCOMPARE(body.match(html).captured(), body.match(ordinaryHtml).captured());
    const QRegularExpression defaultStyle(QStringLiteral("<style>[\\s\\S]*?</style>"));
    QCOMPARE(defaultStyle.match(html).captured(), defaultStyle.match(ordinaryHtml).captured());
    QVERIFY(html.contains(QStringLiteral("data:image/png;base64,")));
    QVERIFY(html.contains(QStringLiteral("data:image/svg+xml")));
    QVERIFY(html.contains(QStringLiteral("<table>")));
    QVERIFY(html.contains(QStringLiteral("Русский комментарий")));
    QVERIFY(html.indexOf(QStringLiteral("BeforeMarker")) < html.indexOf(QStringLiteral("Диаграмма Mermaid")));
    QVERIFY(html.indexOf(QStringLiteral("AfterMarker")) > html.indexOf(QStringLiteral("Диаграмма Mermaid")));
    QVERIFY(!html.contains(QStringLiteral(".mdgui-export-")));
    QVERIFY(!html.contains(expected.path()));
    QCOMPARE(readBytes(sourcePath), QByteArrayLiteral("OriginalOnDisk"));
    QVERIFY(temporaryExports(dir.path()).isEmpty());
}

void ExportTests::htmlInvalidPagePreservesTarget()
{
    QTemporaryDir dir;
    const QString target = dir.filePath(QStringLiteral("old.html"));
    QVERIFY(writeBytes(target, QByteArrayLiteral("previous")));
    ExportService service(nullptr, QStringLiteral(MDGUI_FAKE_CONVERTER));
    QSignalSpy started(&service, &ExportService::started);
    ExportOptions options;
    options.overwrite = true;
    for (const double invalid : {-1.0, 101.0, std::numeric_limits<double>::infinity(),
                                 std::numeric_limits<double>::quiet_NaN()}) {
        options.page.topMm = invalid;
        QString error;
        QVERIFY(!service.start("# Source", {}, target, ExportService::Format::Html, options, &error));
        QVERIFY(!error.isEmpty());
        QCOMPARE(readBytes(target), QByteArrayLiteral("previous"));
        QVERIFY(started.isEmpty() && !service.isBusy());
        QVERIFY(temporaryExports(dir.path()).isEmpty());
    }
}

void ExportTests::windowMermaidErrorPolicy_data()
{
    QTest::addColumn<bool>("keepSource");
    QTest::newRow("stop-preserve-existing-file") << false;
    QTest::newRow("explicit-source-with-warning") << true;
}

void ExportTests::windowMermaidErrorPolicy()
{
    QFETCH(bool, keepSource);
    const QByteArray renderer = qgetenv("MDGUI_MERMAID_RENDERER");
    const bool present = qEnvironmentVariableIsSet("MDGUI_MERMAID_RENDERER");
    const bool nativeDialogs = qApp->testAttribute(Qt::AA_DontUseNativeDialogs);
    const auto restore = qScopeGuard([&] {
        qApp->setAttribute(Qt::AA_DontUseNativeDialogs, nativeDialogs);
        if (present) { qputenv("MDGUI_MERMAID_RENDERER", renderer); }
        else { qunsetenv("MDGUI_MERMAID_RENDERER"); }
    });
    qApp->setAttribute(Qt::AA_DontUseNativeDialogs, true);
    qputenv("MDGUI_MERMAID_RENDERER", QByteArray(MDGUI_FAKE_MERMAID));
    QTemporaryDir dir;
    QSettings settings(dir.filePath(QStringLiteral("settings.ini")), QSettings::IniFormat);
    const QString sourcePath = dir.filePath(QStringLiteral("source.md"));
    const QString source = QStringLiteral("# Source\n\n```mermaid\nFAIL\n```\n");
    QVERIFY(writeBytes(sourcePath, source.toUtf8()));
    const QString target = dir.filePath(QStringLiteral("result.html"));
    QVERIFY(writeBytes(target, QByteArrayLiteral("previous")));
    MainWindow window(settings);
    if (!window.exportService()->isAvailable(ExportService::Format::Html)) { QSKIP("Pandoc is required"); }
    window.show();
    QVERIFY(window.openDocument(sourcePath));
    window.editor()->moveCursor(QTextCursor::End);
    window.editor()->insertPlainText(QStringLiteral("\nUnsavedMarker\n"));
    const QString snapshot = window.session()->sourceText();
    QSignalSpy finished(window.exportService(), &ExportService::finished);
    int stage = 0;
    bool sawWarning = false;
    bool sawOverwrite = false;
    bool timedOut = false;
    QElapsedTimer elapsed;
    elapsed.start();
    QTimer responder;
    responder.setInterval(20);
    connect(&responder, &QTimer::timeout, this, [&] {
        auto* modal = qApp->activeModalWidget();
        if (elapsed.elapsed() > 15000) {
            timedOut = true;
            if (auto* dialog = qobject_cast<QDialog*>(modal)) { dialog->reject(); }
            window.exportService()->cancel();
            return;
        }
        if (stage == 0) {
            auto* dialog = window.findChild<QDialog*>(QStringLiteral("exportOptions"));
            if (!dialog) { return; }
            auto* field = dialog->findChild<QCheckBox*>(QStringLiteral("exportDiagramKeepSource"));
            if (!field) { dialog->reject(); return; }
            field->setChecked(keepSource);
            dialog->findChild<QCheckBox*>(QStringLiteral("exportParagraphEnabled"))->setChecked(true);
            dialog->findChild<QComboBox*>(QStringLiteral("exportParagraphAlignment"))->setCurrentIndex(2);
            dialog->findChild<QDoubleSpinBox*>(QStringLiteral("exportParagraphFirstLine"))->setValue(7.5);
            stage = 1;
            dialog->accept();
        } else if (auto* file = qobject_cast<QFileDialog*>(modal)) {
            file->selectFile(target);
            stage = 2;
            QMetaObject::invokeMethod(file, "accept", Qt::QueuedConnection);
        } else if (auto* message = qobject_cast<QMessageBox*>(modal)) {
            if (message->standardButtons().testFlag(QMessageBox::Yes)) {
                sawOverwrite = true;
                message->button(QMessageBox::Yes)->click();
            } else {
                sawWarning = message->icon() == QMessageBox::Warning
                    && message->detailedText().contains(QStringLiteral("Диаграмма 1"));
                message->accept();
            }
        }
    });
    responder.start();
    window.findChild<QAction*>(QStringLiteral("exportAction"))->trigger();
    QVERIFY(awaitResult(finished));
    responder.stop();
    QVERIFY(!timedOut && sawOverwrite && sawWarning && stage == 2);
    QCOMPARE(finished.first().at(0).toBool(), keepSource);
    QCOMPARE(settings.value(QStringLiteral("export/diagrams/keepSourceOnError")).toBool(), keepSource);
    QVERIFY(settings.value(QStringLiteral("export/paragraph/enabled")).toBool());
    QCOMPARE(settings.value(QStringLiteral("export/paragraph/firstLineMm")).toDouble(), 7.5);
    if (keepSource) {
        const QByteArray html = readBytes(target);
        QVERIFY(html.contains("FAIL") && html.contains("UnsavedMarker"));
        QVERIFY(html.contains("text-align: center;") && html.contains("text-indent: 7.500mm;"));
        QVERIFY(!html.contains("data:image/svg+xml"));
        QCOMPARE(window.exportService()->warnings().size(), 1);
    } else {
        QCOMPARE(readBytes(target), QByteArrayLiteral("previous"));
    }
    QCOMPARE(readBytes(sourcePath), source.toUtf8());
    QCOMPARE(window.session()->sourceText(), snapshot);
    QVERIFY(window.session()->isModified());
    QVERIFY(temporaryExports(dir.path()).isEmpty());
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

void ExportTests::nestedHeadingPreparation()
{
    const QString source = QStringLiteral("```mermaid\nflowchart TB\n%% NESTED\n"
        "subgraph Root\nsubgraph Child\nA\nend\nB\nend\n```\n");
    for (bool vector : {false, true}) {
        QTemporaryDir dir;
        ExportPreparation worker(source, dir.path(), vector, QStringLiteral(MDGUI_FAKE_MERMAID), {});
        QSignalSpy finished(&worker, &QThread::finished);
        worker.start();
        QVERIFY(awaitResult(finished));
        worker.wait();
        QVERIFY2(worker.result.error.isEmpty(), qPrintable(worker.result.error));
        QVERIFY(!worker.result.markdown.contains(QStringLiteral("```mermaid")));
        if (vector) {
            QXmlStreamReader xml(readBytes(dir.filePath(QStringLiteral("mermaid-1.svg"))));
            bool heading = false;
            while (!xml.atEnd()) {
                xml.readNext();
                if (xml.isStartElement() && xml.attributes().value("id") == QStringLiteral("heading")) {
                    heading = true;
                    QVERIFY(xml.attributes().value("y").toDouble() < 10);
                }
            }
            QVERIFY(!xml.hasError() && heading);
        } else {
            const QImage image(dir.filePath(QStringLiteral("mermaid-1.png")));
            QVERIFY(!image.isNull());
            QVERIFY(image.height() >= 330);
        }
    }
}

void ExportTests::pageValidation()
{
    PageOptions page;
    QCOMPARE(page.sizeMm(), QSizeF(210, 297));
    QCOMPARE(page.contentSizeMm(), QSizeF(160, 247));
    page.paper = PageOptions::Paper::A3;
    page.landscape = true;
    QCOMPARE(page.sizeMm(), QSizeF(420, 297));
    QCOMPARE(page.contentSizeMm(), QSizeF(370, 247));
    QVERIFY(page.isValid());
    QTemporaryDir dir;
    const QString helper = QString::fromUtf8(MDGUI_FAKE_CONVERTER);
    ExportService service(nullptr, helper, helper);
    QSignalSpy started(&service, &ExportService::started);
    for (int invalid = 0; invalid < 8; ++invalid) {
        ExportOptions options;
        switch (invalid) {
        case 0: options.page.widthMm = std::numeric_limits<double>::quiet_NaN(); break;
        case 1: options.page.leftMm = std::numeric_limits<double>::infinity(); break;
        case 2: options.page.paper = static_cast<PageOptions::Paper>(100); break;
        case 3: options.page.topMm = -1; break;
        case 4: options.page.paper = PageOptions::Paper::A5;
                options.page.leftMm = 100; options.page.rightMm = 100; break;
        case 5: options.page.widthMm = 501; break;
        case 6: options.diagrams.maximumWidthMm = -1; break;
        case 7: options.diagrams.maximumHeightMm = std::numeric_limits<double>::quiet_NaN(); break;
        }
        QString error;
        QVERIFY(!service.start("source", {}, dir.filePath("invalid.pdf"),
                               ExportService::Format::Pdf, options, &error));
        QVERIFY(!error.isEmpty());
        QVERIFY(!service.isBusy());
        QVERIFY(started.isEmpty());
        QVERIFY(temporaryExports(dir.path()).isEmpty());
        QVERIFY(!service.start("source", {}, dir.filePath("invalid.odt"),
                               ExportService::Format::Odt, options, &error));
    }
    QVERIFY(QFile::link(helper, dir.filePath(QStringLiteral("typst"))));
    ExportService typst(nullptr, helper, dir.filePath(QStringLiteral("typst")));
    ExportOptions options;
    options.page = page;
    QString error;
    QVERIFY(!typst.start("source", {}, dir.filePath("unsupported.pdf"),
                          ExportService::Format::Pdf, options, &error));
    QVERIFY(error.contains(QStringLiteral("XeLaTeX")));
    QVERIFY(temporaryExports(dir.path()).isEmpty());
}

void ExportTests::pageSettings()
{
    QTemporaryDir dir;
    QSettings settings(dir.filePath(QStringLiteral("settings.ini")), QSettings::IniFormat);
    PageOptions page;
    page.paper = PageOptions::Paper::Custom;
    page.landscape = true;
    page.widthMm = 190.5;
    page.heightMm = 310;
    page.leftMm = 12;
    page.bottomMm = 18;
    {
        ExportPageWidget widget(settings);
        widget.setOptions(page);
        QCOMPARE(widget.options(), page);
        widget.save(settings);
    }
    settings.sync();
    QSettings restored(settings.fileName(), QSettings::IniFormat);
    ExportPageWidget widget(restored);
    QCOMPARE(widget.options(), page);
    restored.setValue(QStringLiteral("export/page/paper"), 100);
    ExportPageWidget corrupt(restored);
    QCOMPARE(corrupt.options(), PageOptions{});
    corrupt.setOptions({});
    corrupt.save(restored);
    ExportPageWidget reset(restored);
    QCOMPARE(reset.options(), PageOptions{});
    restored.setValue(QStringLiteral("export/page/left"), QStringLiteral("not-a-number"));
    ExportPageWidget corruptNumber(restored);
    QCOMPARE(corruptNumber.options(), PageOptions{});
}

void ExportTests::pdfPageArguments()
{
    QTemporaryDir dir;
    const QString helper = QString::fromUtf8(MDGUI_FAKE_CONVERTER);
    ExportService service(nullptr, helper, helper);
    QSignalSpy finished(&service, &ExportService::finished);
    ExportOptions options;
    options.page.paper = PageOptions::Paper::A3;
    options.page.landscape = true;
    options.page.leftMm = 12.5;
    QVERIFY(service.start("source", {}, dir.filePath("page.pdf"), ExportService::Format::Pdf, options));
    QVERIFY(awaitResult(finished));
    QVERIFY(finished.first().at(0).toBool());
    const auto args = QJsonDocument::fromJson(readBytes(dir.filePath("page.pdf"))).object()
                          .value(QStringLiteral("arguments")).toArray();
    QVERIFY(args.contains(QStringLiteral("--variable=geometry:paperwidth=420.0mm,paperheight=297.0mm,"
                                         "left=12.5mm,right=25.0mm,top=25.0mm,bottom=25.0mm")));
}

void ExportTests::realPdfPage()
{
    const QString xelatex = QStandardPaths::findExecutable(QStringLiteral("xelatex"));
    const QString pandoc = QStandardPaths::findExecutable(QStringLiteral("pandoc"));
    const QString pdfinfo = QStandardPaths::findExecutable(QStringLiteral("pdfinfo"));
    const QString pdftotext = QStandardPaths::findExecutable(QStringLiteral("pdftotext"));
    if (xelatex.isEmpty() || pandoc.isEmpty() || pdfinfo.isEmpty() || pdftotext.isEmpty()) {
        QSKIP("XeLaTeX, Pandoc and Poppler tools are required");
    }
    QTemporaryDir dir;
    ExportService service(nullptr, pandoc, xelatex);
    QSignalSpy finished(&service, &ExportService::finished);
    ExportOptions options;
    options.page.paper = PageOptions::Paper::Custom;
    options.page.widthMm = 160;
    options.page.heightMm = 120;
    options.page.leftMm = 10;
    options.page.rightMm = 15;
    options.page.topMm = 12;
    options.page.bottomMm = 18;
    const QString target = dir.filePath(QStringLiteral("custom.pdf"));
    QVERIFY(service.start("PageMarker", {}, target, ExportService::Format::Pdf, options));
    QVERIFY(awaitResult(finished, 30000));
    QVERIFY2(finished.first().at(0).toBool(), qPrintable(finished.first().at(1).toString()));
    const QString info = QString::fromUtf8(runTool(pdfinfo, {target}));
    const auto size = QRegularExpression(QStringLiteral("Page size:\\s+([0-9.]+) x ([0-9.]+) pts")).match(info);
    QVERIFY2(size.hasMatch(), qPrintable(info));
    QVERIFY(qAbs(size.captured(1).toDouble() - 160 / 25.4 * 72) < 0.1);
    QVERIFY(qAbs(size.captured(2).toDouble() - 120 / 25.4 * 72) < 0.1);
    const QByteArray bbox = runTool(pdftotext, {QStringLiteral("-bbox"), target, QStringLiteral("-")});
    QXmlStreamReader xml(bbox);
    bool marker = false;
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isStartElement() && xml.name() == QStringLiteral("word")) {
            const auto attributes = xml.attributes();
            if (xml.readElementText() == QStringLiteral("PageMarker")) {
                marker = true;
                const double x = attributes.value(QStringLiteral("xMin")).toDouble();
                const double y = attributes.value(QStringLiteral("yMin")).toDouble();
                QVERIFY(qAbs(x - 10 / 25.4 * 72) < 1);
                QVERIFY(y >= 12 / 25.4 * 72 - 1 && y < 12 / 25.4 * 72 + 15);
            }
        }
    }
    QVERIFY(marker);
}

void ExportTests::diagramHeightConstraint()
{
    QTemporaryDir dir;
    DiagramOptions options;
    options.maximumWidthMm = 370;
    options.maximumHeightMm = 5;
    ExportPreparation worker(QStringLiteral("```mermaid\nWIDE\n```\n"), dir.path(),
                             false, QStringLiteral(MDGUI_FAKE_MERMAID), options);
    QSignalSpy finished(&worker, &QThread::finished);
    worker.start();
    QVERIFY(awaitResult(finished));
    worker.wait();
    QVERIFY(worker.result.error.isEmpty());
    const QImage image(dir.filePath(QStringLiteral("mermaid-1.png")));
    QVERIFY(!image.isNull());
    QVERIFY(image.height() <= qCeil(5 / 25.4 * 150));
    QVERIFY(image.width() <= qCeil(100 / 25.4 * 150));
    QVERIFY(!worker.result.warnings.isEmpty());
}

void ExportTests::diagramPageGeometry()
{
    const QByteArray svg = QByteArrayLiteral(
        "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 -30 1400 2100\">"
        "<rect x=\"10\" y=\"-20\" width=\"1380\" height=\"2080\" fill=\"white\"/>"
        "<text id=\"first\" x=\"10\" y=\"0\" font-size=\"16\">First</text>"
        "<text id=\"middle\" x=\"700\" y=\"1250\" font-size=\"16\">Middle</text>"
        "<text id=\"last\" x=\"1300\" y=\"2000\" font-size=\"16\">Last</text></svg>");
    const auto plan = DiagramPages::prepare(svg, 160, 227);
    QVERIFY2(plan.error.isEmpty(), qPrintable(plan.error));
    QVERIFY(plan.regions.size() >= 2 && plan.regions.size() <= 16);
    QVERIFY(plan.millimetersPerUnit * 16 / 25.4 * 72 >= 8);
    QSvgRenderer renderer(svg);
    for (const auto& id : {QStringLiteral("first"), QStringLiteral("middle"), QStringLiteral("last")}) {
        const QRectF bounds = renderer.boundsOnElement(id).adjusted(-2, -2, 2, 2);
        bool covered = false;
        for (const auto& region : plan.regions) {
            QVERIFY(region.width() * plan.millimetersPerUnit <= 160.01);
            QVERIFY(region.height() * plan.millimetersPerUnit <= 227.01);
            QVERIFY(renderer.viewBoxF().contains(region));
            covered |= region.contains(bounds);
        }
        QVERIFY2(covered, qPrintable(id));
    }
    QCOMPARE(plan.regions.first().top(), -30.0);
    QVERIFY(!DiagramPages::prepare(svg, 1, 1).error.isEmpty());
    QVERIFY(!DiagramPages::prepare(svg, 0, 227).error.isEmpty());
    QVERIFY(!DiagramPages::prepare(svg, std::numeric_limits<double>::quiet_NaN(), 227).error.isEmpty());
    QVERIFY(!DiagramPages::prepare(svg, 160, 227, 0).error.isEmpty());
    QVERIFY(!DiagramPages::prepare(svg, 160, 227, std::numeric_limits<double>::quiet_NaN()).error.isEmpty());
    QByteArray transformed = svg;
    transformed.replace("id=\"first\"", "id=\"first\" transform=\"scale(0.5)\"");
    QVERIFY(!DiagramPages::prepare(transformed, 160, 227).error.isEmpty());
    QByteArray tiny = svg;
    tiny.replace("font-size=\"16\"", "font-size=\"0\"");
    QVERIFY(!DiagramPages::prepare(tiny, 160, 227).error.isEmpty());
}

void ExportTests::sparseDiagramPages()
{
    const QByteArray svg = QByteArrayLiteral(
        "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 5000 120\">"
        "<line x1=\"80\" y1=\"60\" x2=\"4750\" y2=\"60\" stroke=\"black\"/>"
        "<rect x=\"10\" y=\"30\" width=\"180\" height=\"60\" fill=\"white\"/>"
        "<text id=\"first\" x=\"20\" y=\"65\" font-size=\"16\">First node</text>"
        "<rect x=\"4700\" y=\"30\" width=\"250\" height=\"60\" fill=\"white\"/>"
        "<text id=\"last\" x=\"4710\" y=\"65\" font-size=\"16\">Last node</text>"
        "</svg>");
    const auto plan = DiagramPages::prepare(svg, 160, 227);
    QVERIFY2(plan.error.isEmpty(), qPrintable(plan.error));
    QCOMPARE(plan.regions.size(), 2);
    QSvgRenderer renderer(svg);
    for (const auto& id : {QStringLiteral("first"), QStringLiteral("last")}) {
        const QRectF bounds = renderer.boundsOnElement(id).adjusted(-2, -2, 2, 2);
        QVERIFY(std::any_of(plan.regions.begin(), plan.regions.end(),
            [&](const QRectF& region) { return region.contains(bounds); }));
    }
    QCOMPARE(plan.regions.first().left(), 0.0);
    QVERIFY(plan.regions.last().right() > 4900);
}

void ExportTests::fragmentPositions()
{
    const QRectF canvas(10, -30, 200, 100);
    QCOMPARE(DiagramPages::positionDescription(canvas, canvas), QStringLiteral("X 0–100%, Y 0–100%"));
    QCOMPARE(DiagramPages::positionDescription(canvas, QRectF(10, -30, 100, 100)),
             QStringLiteral("X 0–50%, Y 0–100%; продолжение: справа"));
    QCOMPARE(DiagramPages::positionDescription(canvas, QRectF(110, -30, 100, 100)),
             QStringLiteral("X 50–100%, Y 0–100%; продолжение: слева"));
    QCOMPARE(DiagramPages::positionDescription(canvas, QRectF(60, -5, 100, 50)),
             QStringLiteral("X 25–75%, Y 25–75%; продолжение: слева, справа, сверху, снизу"));
    QVERIFY(DiagramPages::positionDescription(canvas, QRectF(0, 0, 100, 50)).isEmpty());
    QVERIFY(DiagramPages::positionDescription({}, canvas).isEmpty());
    QVERIFY(DiagramPages::positionDescription(canvas,
        QRectF(std::numeric_limits<double>::quiet_NaN(), 0, 100, 50)).isEmpty());
}

void ExportTests::diagramFigureFilter()
{
    const QString pandoc = QStandardPaths::findExecutable(QStringLiteral("pandoc"));
    if (pandoc.isEmpty()) {
        QSKIP("Pandoc is required");
    }
    ExportService initializeResources;
    QFile resource(QStringLiteral(":/export/diagram_figures.lua"));
    QVERIFY(resource.open(QIODevice::ReadOnly));
    QTemporaryDir root;
    const QString directory = root.filePath(QStringLiteral("Задание ' с пробелами"));
    QVERIFY(QDir().mkpath(directory));
    const QString filter = QDir(directory).filePath(QStringLiteral("diagram_figures.lua"));
    const QString manifest = QDir(directory).filePath(QStringLiteral("diagram-figures.tsv"));
    QVERIFY(writeBytes(filter, resource.readAll()));
    const QString source = QStringLiteral("```mermaid\nA\n```\n\n"
        "> ```mermaid\n> B\n> ```\n\n- ```mermaid\n  C\n  ```\n\n"
        "![Ordinary](ordinary.png)\n\n*Ordinary caption*\n\n\\input{UNTRUSTED}\n");
    ExportPreparation worker(source, directory, false, QStringLiteral(MDGUI_FAKE_MERMAID), {});
    QSignalSpy finished(&worker, &QThread::finished);
    worker.start();
    QVERIFY(awaitResult(finished));
    worker.wait();
    QVERIFY2(worker.result.error.isEmpty(), qPrintable(worker.result.error));
    QVERIFY(writeBytes(manifest, worker.result.figureManifest));
    QCOMPARE(worker.result.figureManifest.count('\n'), 3);
    const auto convert = [&](const QString& markdown = QString()) {
        QProcess process;
        process.start(pandoc, {QStringLiteral("--from=gfm"), QStringLiteral("--to=latex"),
                              QStringLiteral("--lua-filter=") + filter});
        if (!process.waitForStarted(5000)) {
            return QPair<int, QByteArray>(-1, process.errorString().toUtf8());
        }
        process.write((markdown.isNull() ? worker.result.markdown : markdown).toUtf8());
        process.closeWriteChannel();
        if (!process.waitForFinished(15000)) {
            return QPair<int, QByteArray>(-1, process.errorString().toUtf8());
        }
        return QPair<int, QByteArray>(process.exitCode(), process.readAllStandardOutput()
                                                            + process.readAllStandardError());
    };
    const auto latex = convert();
    QVERIFY2(latex.first == 0, latex.second.constData());
    QCOMPARE(latex.second.count("\\begin{minipage}{\\linewidth}"), 3);
    QCOMPARE(latex.second.count("\\end{minipage}"), 3);
    QCOMPARE(latex.second.count("\\PackageError{mdgui}"), 3);
    QVERIFY(latex.second.contains("ordinary.png"));
    QVERIFY(latex.second.contains("Ordinary caption"));
    QVERIFY(!latex.second.contains("\\input{UNTRUSTED}"));
    QVERIFY(latex.second.contains("UNTRUSTED")); // Escaped ordinary text, never raw TeX.
    QVERIFY(writeBytes(manifest, {}));
    const auto noDiagrams = convert(QStringLiteral("# No diagrams\n"));
    QVERIFY2(noDiagrams.first == 0, noDiagrams.second.constData());
    QCOMPARE(noDiagrams.second.count("\\begin{minipage}{\\linewidth}"), 0);
    QByteArray corrupt = worker.result.figureManifest;
    corrupt.replace(QStringLiteral("Диаграмма Mermaid 1").toUtf8(), QByteArrayLiteral("Wrong caption"));
    QVERIFY(writeBytes(manifest, corrupt));
    const auto failed = convert();
    QVERIFY(failed.first != 0);
    QVERIFY(failed.second.contains("caption is missing or changed"));
    QVERIFY(writeBytes(manifest, worker.result.figureManifest + worker.result.figureManifest));
    QVERIFY(convert().first != 0);
}

void ExportTests::realPdfFigureCaptions()
{
    const QString xelatex = QStandardPaths::findExecutable(QStringLiteral("xelatex"));
    const QString pandoc = QStandardPaths::findExecutable(QStringLiteral("pandoc"));
    const QString pdfimages = QStandardPaths::findExecutable(QStringLiteral("pdfimages"));
    const QString pdftotext = QStandardPaths::findExecutable(QStringLiteral("pdftotext"));
    if (xelatex.isEmpty() || pandoc.isEmpty() || pdfimages.isEmpty() || pdftotext.isEmpty()) {
        QSKIP("XeLaTeX, Pandoc and Poppler are required");
    }
    const QByteArray original = qgetenv("MDGUI_MERMAID_RENDERER");
    const bool present = qEnvironmentVariableIsSet("MDGUI_MERMAID_RENDERER");
    const auto restore = qScopeGuard([&] {
        if (present) { qputenv("MDGUI_MERMAID_RENDERER", original); }
        else { qunsetenv("MDGUI_MERMAID_RENDERER"); }
    });
    qputenv("MDGUI_MERMAID_RENDERER", QByteArray(MDGUI_FAKE_MERMAID));
    QTemporaryDir root;
    const QString directory = root.filePath(QStringLiteral("Русский каталог с пробелами"));
    QVERIFY(QDir().mkpath(directory));
    const QString target = QDir(directory).filePath(QStringLiteral("Подписи.pdf"));
    const QString sourcePath = QDir(directory).filePath(QStringLiteral("Исходник.md"));
    const QString source = QStringLiteral("Boundary marker paragraph.\n\n").repeated(28)
        + QStringLiteral("```mermaid\nWIDE\n```\n\n")
        + QStringLiteral("Another boundary marker.\n\n").repeated(25)
        + QStringLiteral("```mermaid\nTALL\n```\n\nAfterFigures\n");
    QVERIFY(writeBytes(sourcePath, source.toUtf8()));
    ExportService service(nullptr, pandoc, xelatex);
    QSignalSpy finished(&service, &ExportService::finished);
    QVERIFY(service.start(source, sourcePath, target, ExportService::Format::Pdf));
    QVERIFY(awaitResult(finished, 120000));
    QVERIFY2(finished.first().at(0).toBool(), qPrintable(finished.first().at(1).toString()));
    const QString artifact = qEnvironmentVariable("MDGUI_CAPTION_PDF");
    if (!artifact.isEmpty()) {
        QVERIFY(QFile::copy(target, artifact));
    }
    const QString listing = QString::fromUtf8(runTool(pdfimages, {QStringLiteral("-list"), target}));
    const QRegularExpression row(QStringLiteral("^\\s*(\\d+)\\s+\\d+\\s+image\\s"),
                                 QRegularExpression::MultilineOption);
    auto images = row.globalMatch(listing);
    QList<int> imagePages;
    while (images.hasNext()) {
        imagePages.append(images.next().captured(1).toInt());
    }
    QVERIFY2(imagePages.size() == 5, qPrintable(listing));
    QList<int> captionPages;
    int page = 0;
    QXmlStreamReader xml(runTool(pdftotext, {QStringLiteral("-bbox"), target, QStringLiteral("-")}));
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isStartElement() && xml.name() == QStringLiteral("page")) {
            ++page;
        } else if (xml.isStartElement() && xml.name() == QStringLiteral("word")
                   && xml.readElementText() == QStringLiteral("Диаграмма")) {
            captionPages.append(page);
        }
    }
    QVERIFY(!xml.hasError());
    QCOMPARE(captionPages, imagePages);
    QVERIFY(imagePages.last() > imagePages.first()); // Exercise real page boundaries.
    QCOMPARE(readBytes(sourcePath), source.toUtf8());
    const QByteArray text = runTool(pdftotext, {target, QStringLiteral("-")});
    QVERIFY(text.contains(QStringLiteral("продолжение").toUtf8()));
    QVERIFY(text.contains("AfterFigures"));
    QVERIFY(!text.contains(".mdgui-export-"));
    QVERIFY(temporaryExports(directory).isEmpty());
}

void ExportTests::figureHeightGuard()
{
    const QString pandoc = QStandardPaths::findExecutable(QStringLiteral("pandoc"));
    const QString xelatex = QStandardPaths::findExecutable(QStringLiteral("xelatex"));
    if (pandoc.isEmpty() || xelatex.isEmpty()) {
        QSKIP("Pandoc and XeLaTeX are required");
    }
    ExportService initializeResources;
    QFile resource(QStringLiteral(":/export/diagram_figures.lua"));
    QVERIFY(resource.open(QIODevice::ReadOnly));
    QTemporaryDir dir;
    const QString filter = dir.filePath(QStringLiteral("diagram_figures.lua"));
    QVERIFY(writeBytes(filter, resource.readAll()));
    const QString imagePath = dir.filePath(QStringLiteral("image.png"));
    QImage image(100, 50, QImage::Format_RGB32);
    image.fill(Qt::green);
    QVERIFY(image.save(imagePath));
    const QString caption = QStringLiteral("Very long caption ").repeated(300).trimmed();
    const QString url = QString::fromUtf8(QUrl::fromLocalFile(imagePath).toEncoded());
    QVERIFY(writeBytes(dir.filePath(QStringLiteral("diagram-figures.tsv")),
                       (url + QLatin1Char('\t') + caption + QLatin1Char('\n')).toUtf8()));
    QProcess process;
    process.setProcessChannelMode(QProcess::MergedChannels);
    process.start(pandoc, {QStringLiteral("--from=gfm"), QStringLiteral("--standalone"),
        QStringLiteral("--verbose"),
        QStringLiteral("--lua-filter=") + filter, QStringLiteral("--pdf-engine=") + xelatex,
        QStringLiteral("--pdf-engine-opt=-halt-on-error"),
        QStringLiteral("--output=") + dir.filePath(QStringLiteral("too-tall.pdf")),
        QStringLiteral("--variable=geometry:paperwidth=100mm,paperheight=100mm,margin=10mm")});
    QVERIFY(process.waitForStarted(5000));
    process.write(QStringLiteral("![Image](<%1>)\n\n*%2*\n").arg(url, caption).toUtf8());
    process.closeWriteChannel();
    const bool complete = process.waitForFinished(60000);
    const QByteArray log = process.readAll();
    QVERIFY2(complete, log.left(12000).constData());
    QVERIFY2(process.exitCode() != 0, log.constData());
    QVERIFY2(log.contains("Diagram with caption exceeds"), log.constData());
}

void ExportTests::odtPageStyles_data()
{
    QTest::addColumn<int>("profile");
    QTest::newRow("A4-portrait-default") << 0;
    QTest::newRow("A5-asymmetric-margins") << 1;
    QTest::newRow("custom-landscape") << 2;
}

void ExportTests::odtPageStyles()
{
    QFETCH(int, profile);
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("Стили ' с пробелами.odt"));
    QVERIFY(createOdt(path, odtStyles, odtContent));
    PageOptions page;
    if (profile == 1) {
        page.paper = PageOptions::Paper::A5;
        page.leftMm = 12;
        page.rightMm = 18;
        page.topMm = 20;
        page.bottomMm = 23;
    } else if (profile == 2) {
        page.paper = PageOptions::Paper::Custom;
        page.widthMm = 180;
        page.heightMm = 260;
        page.landscape = true;
    }
    const auto unchanged = zipEntry(path, "Pictures/test.bin");
    QVERIFY(OdtStyles::apply(path, page, 0, [] { return false; }).isEmpty());
    const QByteArray styles = zipEntry(path, "styles.xml");
    QDomDocument xml;
    QVERIFY(parseDom(xml, styles));
    const QString style = QStringLiteral("urn:oasis:names:tc:opendocument:xmlns:style:1.0");
    const QString fo = QStringLiteral("urn:oasis:names:tc:opendocument:xmlns:xsl-fo-compatible:1.0");
    const auto layout = xml.elementsByTagNameNS(style, QStringLiteral("page-layout-properties")).at(0).toElement();
    const auto mm = [](double value) { return QString::number(value, 'f', 3) + QStringLiteral("mm"); };
    QCOMPARE(layout.attributeNS(fo, QStringLiteral("page-width")), mm(page.sizeMm().width()));
    QCOMPARE(layout.attributeNS(fo, QStringLiteral("page-height")), mm(page.sizeMm().height()));
    QCOMPARE(layout.attributeNS(fo, QStringLiteral("margin-left")), mm(page.leftMm));
    QCOMPARE(layout.attributeNS(fo, QStringLiteral("margin-right")), mm(page.rightMm));
    QCOMPARE(layout.attributeNS(fo, QStringLiteral("margin-top")), mm(page.topMm));
    QCOMPARE(layout.attributeNS(fo, QStringLiteral("margin-bottom")), mm(page.bottomMm));
    QCOMPARE(layout.attributeNS(style, QStringLiteral("print-orientation")),
             page.landscape ? QStringLiteral("landscape") : QStringLiteral("portrait"));
    QVERIFY(styles.contains("14pt")); // Ordinary text styles remain untouched.
    QCOMPARE(zipEntry(path, "content.xml"), odtContent);
    QCOMPARE(zipEntry(path, "Pictures/test.bin"), unchanged);
    QCOMPARE(zipEntry(path, "mimetype"), QByteArrayLiteral("application/vnd.oasis.opendocument.text"));
    QVERIFY(OdtStyles::apply(path, page, 0, [] { return false; }).isEmpty());
    QCOMPARE(zipEntry(path, "styles.xml"), styles); // Idempotent namespace-aware rewrite.
}

void ExportTests::odtFailureCases_data()
{
    QTest::addColumn<int>("failure");
    const QStringList names = {"not-ZIP", "oversized-styles", "DTD", "malformed-XML",
        "missing-page-style", "multiple-page-styles", "missing-figure-paragraphs",
        "cancelled", "invalid-page", "excessive-depth", "cancelled-during-XML", "wrong-root",
        "invalid-paragraph", "disabled-reserved-style", "nested-reserved-style", "duplicate-body-style",
        "wrong-body-family", "cancelled-paragraph", "indent-exceeds-page", "missing-style-container"};
    for (int index = 0; index < names.size(); ++index) {
        QTest::newRow(qPrintable(names.at(index))) << index;
    }
}

void ExportTests::odtFailureCases()
{
    QFETCH(int, failure);
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("broken.odt"));
    QByteArray styles = odtStyles, content = odtContent;
    PageOptions page;
    ParagraphOptions paragraph;
    paragraph.enabled = failure >= 12 && failure != 13;
    int figures = 0;
    switch (failure) {
    case 1: styles = QByteArray(1024 * 1024 + 1, ' '); break;
    case 2: styles.prepend("<!DOCTYPE office:document-styles [<!ENTITY unsafe 'no'>]>"); break;
    case 3: content = "<broken>"; break;
    case 4: styles.replace("style:page-layout-properties", "style:unknown"); break;
    case 5: styles.replace("</style:page-layout>",
        "<style:page-layout-properties/></style:page-layout>"); break;
    case 6: figures = 1; break;
    case 8: page.leftMm = 100; page.rightMm = 100; break;
    case 9: content.replace("Original body", QByteArray("<a>").repeated(130)
        + QByteArray("</a>").repeated(130)); break;
    case 10: content.replace("Original body", QByteArray("<n/>").repeated(4000)); break;
    case 11: content = "<root/>"; break;
    case 12: paragraph.lineSpacing = std::numeric_limits<double>::quiet_NaN(); break;
    case 13: content.replace("<text:p>", "<text:p text:style-name=\"MDGUIBodyParagraph\">"); break;
    case 14: content.replace("<text:p>", "<text:list><text:list-item><text:p text:style-name=\"MDGUIBodyParagraph\">");
        content.replace("</text:p>", "</text:p></text:list-item></text:list>"); break;
    case 15: styles.replace("</office:styles>", QByteArray("<style:style style:name=\"MDGUIBodyParagraph\" style:family=\"paragraph\"/>").repeated(2)
        + "</office:styles>"); break;
    case 16: styles.replace("</office:styles>", "<style:style style:name=\"MDGUIBodyParagraph\" style:family=\"text\"/></office:styles>"); break;
    case 18: page.paper = PageOptions::Paper::Custom; page.widthMm = 70; paragraph.firstLineMm = 20; break;
    case 19: styles.replace("office:styles", "office:unknown"); break;
    }
    if (failure == 0) { QVERIFY(writeBytes(path, "not a ZIP")); }
    else { QVERIFY(createOdt(path, styles, content)); }
    const QByteArray original = readBytes(path);
    int cancellationChecks = 0;
    const auto cancel = [&] {
        return failure == 7 || failure == 17 || (failure == 10 && ++cancellationChecks >= 8);
    };
    QVERIFY(!OdtStyles::apply(path, page, figures, cancel, paragraph).isEmpty());
    QCOMPARE(readBytes(path), original);
}

void ExportTests::odtInlineCaption_data()
{
    QTest::addColumn<int>("mutation");
    for (int i = 0; i < 8; ++i) { QTest::newRow(qPrintable(QString::number(i))) << i; }
}

void ExportTests::odtInlineCaption()
{
    QFETCH(int, mutation);
    QTemporaryDir dir;
    QByteArray content = odtContent;
    content.replace("<office:document-content ", "<office:document-content xmlns:draw=\"urn:oasis:names:tc:opendocument:xmlns:drawing:1.0\" ");
    const QByteArray caption = "<text:span text:style-name=\"MDGUIDiagramCaptionText\">Caption &amp; Cyrillic</text:span>";
    QByteArray figure = "<text:p text:style-name=\"MDGUIDiagramImage\"><draw:frame/>"
        "<text:line-break/>" + caption + "</text:p>";
    QByteArray styles = odtStyles;
    if (mutation == 1) { figure.replace(caption, caption + caption); }
    if (mutation == 2) { figure.replace("<text:line-break/>", ""); }
    if (mutation == 3) { figure.replace("<draw:frame/>", ""); }
    if (mutation == 4) { figure = "<text:p>" + caption + "</text:p>"; }
    if (mutation == 5) { figure.replace(caption, "<text:span>" + caption + "</text:span>"); }
    if (mutation >= 6) {
        QByteArray definition = "<style:style style:name=\"MDGUIDiagramCaptionText\" style:family=\"";
        definition += mutation == 6 ? "paragraph\"/>" : "text\"/>";
        if (mutation == 7) { definition += definition; }
        styles.replace("</office:styles>", definition + "</office:styles>");
    }
    content.replace("<text:p>Original body</text:p>", figure);
    const QString path = dir.filePath("figure.odt");
    QVERIFY(createOdt(path, styles, content));
    const auto before = readBytes(path);
    const auto error = OdtStyles::apply(path, {}, 1, [] { return false; });
    if (mutation != 0) {
        QVERIFY(!error.isEmpty());
        QCOMPARE(readBytes(path), before);
        return;
    }
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(zipEntry(path, "content.xml"), content);
    QCOMPARE(zipEntry(path, "Pictures/test.bin"), QByteArray("Untouched resource bytes"));
    const auto once = zipEntry(path, "styles.xml");
    QVERIFY(OdtStyles::apply(path, {}, 1, [] { return false; }).isEmpty());
    QCOMPARE(zipEntry(path, "styles.xml"), once);
    QVERIFY(once.contains("MDGUIDiagramCaptionText"));
}

void ExportTests::realOdtFragments_data()
{
    QTest::addColumn<bool>("paginate");
    QTest::newRow("readable-fragments") << true;
    QTest::newRow("explicit-warning-no-fragments") << false;
}

void ExportTests::realOdtFragments()
{
    QFETCH(bool, paginate);
    const QString pandoc = QStandardPaths::findExecutable(QStringLiteral("pandoc"));
    if (pandoc.isEmpty()) { QSKIP("Pandoc is required"); }
    const QByteArray renderer = qgetenv("MDGUI_MERMAID_RENDERER");
    const bool rendererPresent = qEnvironmentVariableIsSet("MDGUI_MERMAID_RENDERER");
    const auto restore = qScopeGuard([&] {
        if (rendererPresent) { qputenv("MDGUI_MERMAID_RENDERER", renderer); }
        else { qunsetenv("MDGUI_MERMAID_RENDERER"); }
    });
    const auto localRenderer = qgetenv("MDGUI_EXPORT_TEST_RENDERER");
    qputenv("MDGUI_MERMAID_RENDERER", localRenderer.isEmpty()
        ? QByteArray(MDGUI_FAKE_MERMAID) : localRenderer);
    QTemporaryDir dir;
    const QString target = dir.filePath(QStringLiteral("Схемы ' с пробелами #%.odt"));
    const QString sourcePath = dir.filePath(QStringLiteral("source.md"));
    QImage ordinary(24, 24, QImage::Format_RGB32);
    ordinary.fill(Qt::blue);
    QVERIFY(ordinary.save(dir.filePath(QStringLiteral("ordinary.png"))));
    const QString source = QStringLiteral("# Body\n\n![Ordinary](ordinary.png)\n\n"
        "```mermaid\nWIDE\n```\n\n```mermaid\nTALL\n```\n\n"
        "> ```mermaid\n> A\n> ```\n\n- ```mermaid\n  B\n  ```\n\nAfterFigures\n");
    QVERIFY(writeBytes(sourcePath, source.toUtf8()));
    ExportOptions options;
    options.diagrams.overflow = paginate ? DiagramOptions::OverflowPolicy::Automatic
                                        : DiagramOptions::OverflowPolicy::Warn;
    ExportService service(nullptr, pandoc);
    QSignalSpy finished(&service, &ExportService::finished);
    QVERIFY(service.start(source, sourcePath, target, ExportService::Format::Odt, options));
    QVERIFY(awaitResult(finished, 30000));
    QVERIFY2(finished.first().at(0).toBool(), qPrintable(finished.first().at(1).toString()));
    QCOMPARE(service.warnings().size(), paginate ? 0 : 2);
    QDomDocument content, styles;
    QVERIFY(parseDom(content, zipEntry(target, "content.xml")));
    QVERIFY(parseDom(styles, zipEntry(target, "styles.xml")));
    const QString textNs = QStringLiteral("urn:oasis:names:tc:opendocument:xmlns:text:1.0");
    const QString drawNs = QStringLiteral("urn:oasis:names:tc:opendocument:xmlns:drawing:1.0");
    const QString svgNs = QStringLiteral("urn:oasis:names:tc:opendocument:xmlns:svg-compatible:1.0");
    const QString xlinkNs = QStringLiteral("http://www.w3.org/1999/xlink");
    const QString styleNs = QStringLiteral("urn:oasis:names:tc:opendocument:xmlns:style:1.0");
    const QString foNs = QStringLiteral("urn:oasis:names:tc:opendocument:xmlns:xsl-fo-compatible:1.0");
    const int expected = paginate ? 7 : 4;
    QCOMPARE(content.elementsByTagNameNS(drawNs, QStringLiteral("frame")).size(), expected + 1);
    int figures = 0, captions = 0;
    const auto paragraphs = content.elementsByTagNameNS(textNs, QStringLiteral("p"));
    for (int index = 0; index < paragraphs.size(); ++index) {
        const auto paragraph = paragraphs.at(index).toElement();
        const QString name = paragraph.attributeNS(textNs, QStringLiteral("style-name"));
        if (name != QStringLiteral("MDGUIDiagramImage")) { continue; }
        ++figures;
        const auto spans = paragraph.elementsByTagNameNS(textNs, QStringLiteral("span"));
        int inlineCaptions = 0;
        for (int span = 0; span < spans.size(); ++span) {
            if (spans.at(span).toElement().attributeNS(textNs, QStringLiteral("style-name"))
                == QStringLiteral("MDGUIDiagramCaptionText")) { ++inlineCaptions; }
        }
        QCOMPARE(inlineCaptions, 1);
        captions += inlineCaptions;
        QCOMPARE(paragraph.elementsByTagNameNS(textNs, QStringLiteral("line-break")).size(), 1);
        const auto frame = paragraph.elementsByTagNameNS(drawNs, QStringLiteral("frame")).at(0).toElement();
        QString width = frame.attributeNS(svgNs, QStringLiteral("width"));
        QVERIFY(width.endsWith(QStringLiteral("pt")));
        width.chop(2);
        const double widthPt = width.toDouble();
        QVERIFY(widthPt > 0 && widthPt / 72 * 25.4 <= 160.1);
        QString height = frame.attributeNS(svgNs, QStringLiteral("height"));
        QVERIFY(height.endsWith(QStringLiteral("pt")));
        height.chop(2);
        // A4/25mm, caption + footer reserve; allow one raster pixel at 150 DPI.
        QVERIFY(height.toDouble() / 72 * 25.4 <= 211.2);
        const auto image = frame.elementsByTagNameNS(drawNs, QStringLiteral("image")).at(0).toElement();
        const QByteArray nameBytes = image.attributeNS(xlinkNs, QStringLiteral("href")).toUtf8();
        const auto raster = QImage::fromData(zipEntry(target, nameBytes.constData()));
        QVERIFY(!raster.isNull());
        QVERIFY(qAbs(raster.width() / widthPt * 72 - 150) < 0.1); // No additional shrink.
    }
    QCOMPARE(figures, expected);
    QCOMPARE(captions, expected);
    const auto namedStyles = styles.elementsByTagNameNS(styleNs, QStringLiteral("style"));
    int boundStyles = 0;
    for (int index = 0; index < namedStyles.size(); ++index) {
        const auto style = namedStyles.at(index).toElement();
        const QString name = style.attributeNS(styleNs, QStringLiteral("name"));
        if (name == QStringLiteral("MDGUIDiagramImage") || name == QStringLiteral("MDGUIDiagramCaption")) {
            ++boundStyles;
            const auto paragraph = style.elementsByTagNameNS(styleNs, QStringLiteral("paragraph-properties")).at(0).toElement();
            QCOMPARE(paragraph.attributeNS(foNs, QStringLiteral("keep-together")), QStringLiteral("always"));
            QCOMPARE(paragraph.attributeNS(foNs, QStringLiteral("keep-with-next")), QStringLiteral("auto"));
        }
    }
    QCOMPARE(boundStyles, 2);
    const auto page = styles.elementsByTagNameNS(styleNs, QStringLiteral("page-layout-properties")).at(0).toElement();
    QCOMPARE(page.attributeNS(foNs, QStringLiteral("page-width")), QStringLiteral("210.000mm"));
    QCOMPARE(page.attributeNS(foNs, QStringLiteral("page-height")), QStringLiteral("297.000mm"));
    QVERIFY(content.toByteArray().contains("AfterFigures"));
    QCOMPARE(readBytes(sourcePath), source.toUtf8());
    QVERIFY(temporaryExports(dir.path()).isEmpty());
}

void ExportTests::realEbookFragments_data()
{
    QTest::addColumn<ExportService::Format>("format");
    QTest::addColumn<bool>("paginate");
    QTest::addColumn<int>("dpi");
    for (const auto format : {ExportService::Format::Epub, ExportService::Format::Fb2}) {
        for (const bool paginate : {true, false}) {
            for (const int dpi : {150, 300}) {
                const QByteArray name = ExportService::extension(format).toUtf8()
                    + (paginate ? "-fragments-" : "-warning-") + QByteArray::number(dpi);
                QTest::newRow(name.constData()) << format << paginate << dpi;
            }
        }
    }
}

void ExportTests::realEbookFragments()
{
    QFETCH(ExportService::Format, format);
    QFETCH(bool, paginate);
    QFETCH(int, dpi);
    const QString pandoc = QStandardPaths::findExecutable(QStringLiteral("pandoc"));
    if (pandoc.isEmpty()) { QSKIP("Pandoc is required"); }
    const QByteArray renderer = qgetenv("MDGUI_MERMAID_RENDERER");
    const bool present = qEnvironmentVariableIsSet("MDGUI_MERMAID_RENDERER");
    const auto restore = qScopeGuard([&] {
        if (present) { qputenv("MDGUI_MERMAID_RENDERER", renderer); }
        else { qunsetenv("MDGUI_MERMAID_RENDERER"); }
    });
    const QString rendererPath = qEnvironmentVariable("MDGUI_EXPORT_TEST_RENDERER",
                                                       QStringLiteral(MDGUI_FAKE_MERMAID));
    qputenv("MDGUI_MERMAID_RENDERER", rendererPath.toUtf8());
    QTemporaryDir dir;
    QTemporaryDir expected;
    const QString target = dir.filePath(QStringLiteral("Книга ' с пробелами #%."))
        + ExportService::extension(format);
    const QString sourcePath = dir.filePath(QStringLiteral("source.md"));
    QImage ordinary(24, 24, QImage::Format_RGB32);
    ordinary.fill(Qt::blue);
    QVERIFY(ordinary.save(dir.filePath(QStringLiteral("ordinary.png"))));
    const QString source = QStringLiteral("# Body\n\n![Ordinary](ordinary.png)\n\n"
        "```mermaid\nWIDE\n```\n\n```mermaid\nTALL\n```\n\n"
        "> ```mermaid\n> A\n> ```\n\n- ```mermaid\n  B\n  ```\n\nAfterFigures\n");
    QVERIFY(writeBytes(sourcePath, source.toUtf8()));
    ExportOptions options;
    options.diagrams.dpi = dpi;
    options.diagrams.overflow = paginate ? DiagramOptions::OverflowPolicy::Automatic
                                        : DiagramOptions::OverflowPolicy::Warn;
    // Paper settings, even invalid ones, must not become ebook page settings.
    options.page.paper = PageOptions::Paper::A5;
    options.page.landscape = true;
    options.page.leftMm = 1000;
    DiagramOptions preparation = options.diagrams;
    preparation.overflow = paginate ? DiagramOptions::OverflowPolicy::Paginate
                                   : DiagramOptions::OverflowPolicy::Warn;
    ExportPreparation worker(source, expected.path(), false, rendererPath, preparation, true);
    QSignalSpy prepared(&worker, &QThread::finished);
    worker.start();
    QVERIFY(awaitResult(prepared));
    worker.wait();
    QVERIFY2(worker.result.error.isEmpty(), qPrintable(worker.result.error));
    const int figures = paginate ? 7 : 4; // One wide tile, two tall tiles, two small diagrams.
    QCOMPARE(worker.result.figureManifest.count('\n'), figures);
    QHash<QByteArray, double> widths;
    for (const auto& line : worker.result.figureManifest.split('\n')) {
        if (line.isEmpty()) { continue; }
        const auto fields = line.split('\t');
        QCOMPARE(fields.size(), 3);
        const QString path = QUrl::fromPercentEncoding(fields.first());
        const QByteArray png = readBytes(path);
        const QImage image = QImage::fromData(png, "PNG");
        QVERIFY(!image.isNull());
        QVERIFY(qAbs(image.dotsPerMeterX() - qRound(dpi / 0.0254)) < 2);
        const double width = fields.last().toDouble();
        QVERIFY(width > 0 && width <= 640.01);
        QVERIFY(image.height() / double(dpi) * 96 <= 881);
        QVERIFY(qAbs(image.width() / double(dpi) * 96 - width) < 1);
        widths.insert(png, width);
        if (path.contains(QStringLiteral("-part-"))) {
            const double originalWidth = path.contains(QStringLiteral("mermaid-1-")) ? 640 / 1.025 : 160;
            QVERIFY(16 * width / originalWidth >= 16); // 12.3pt = 16.4 CSS px.
        }
    }
    ExportService service(nullptr, pandoc);
    QSignalSpy finished(&service, &ExportService::finished);
    QVERIFY(service.start(source, sourcePath, target, format, options));
    QVERIFY(awaitResult(finished, 30000));
    QVERIFY2(finished.first().at(0).toBool(), qPrintable(finished.first().at(1).toString()));
    QCOMPARE(service.warnings().size(), paginate ? 1 : 3);
    QVERIFY(service.warnings().first().contains(QStringLiteral("Читалка")));
    QHash<QString, QByteArray> resources;
    QByteArray content;
    if (format == ExportService::Format::Epub) {
        for (const QString& name : zipNames(target)) {
            if (name.endsWith(QStringLiteral(".png"))) {
                resources.insert(QFileInfo(name).fileName(), zipEntry(target, name.toUtf8().constData()));
            } else if (name.startsWith(QStringLiteral("EPUB/text/")) && name.endsWith(QStringLiteral(".xhtml"))) {
                const QByteArray xml = zipEntry(target, name.toUtf8().constData());
                QVERIFY(xml.contains(".mdgui-diagram img"));
                QVERIFY(xml.contains("object-fit: contain"));
                QVERIFY(xml.contains("max-height: max(4em, calc(100vh - 12em))"));
                QVERIFY(xml.contains(".mdgui-diagram p"));
                // PNG table rules share this header and override reader width.
                // The diagram rules must still allow reader/user overrides.
                const QRegularExpression diagramRules(
                    QStringLiteral("\\.mdgui-diagram(?:-caption)?\\b[^{}]*\\{([^{}]*)\\}"));
                auto rules = diagramRules.globalMatch(QString::fromUtf8(xml));
                QVERIFY(rules.hasNext());
                while (rules.hasNext()) {
                    QVERIFY(!rules.next().captured(1).contains(QStringLiteral("!important")));
                }
                content += xml.mid(xml.indexOf("<body"), xml.indexOf("</body>") - xml.indexOf("<body") + 7);
            }
        }
        QCOMPARE(zipEntry(target, "EPUB/styles/stylesheet1.css"),
                 runTool(pandoc, {QStringLiteral("--print-default-data-file=epub.css")}));
        content = QByteArrayLiteral("<root xmlns:epub=\"http://www.idpf.org/2007/ops\">")
            + content + QByteArrayLiteral("</root>");
    } else {
        content = readBytes(target);
    }
    QDomDocument document;
    QVERIFY2(parseDom(document, content), content.constData());
    if (format == ExportService::Format::Fb2) {
        const auto binaries = document.elementsByTagName(QStringLiteral("binary"));
        for (int index = 0; index < binaries.size(); ++index) {
            const auto binary = binaries.at(index).toElement();
            QCOMPARE(binary.attribute(QStringLiteral("content-type")), QStringLiteral("image/png"));
            resources.insert(binary.attribute(QStringLiteral("id")), QByteArray::fromBase64(binary.text().toUtf8()));
        }
    }
    const auto images = document.elementsByTagName(format == ExportService::Format::Epub
        ? QStringLiteral("img") : QStringLiteral("image"));
    QCOMPARE(images.size(), figures + 1);
    int diagrams = 0;
    for (int index = 0; index < images.size(); ++index) {
        const auto image = images.at(index).toElement();
        const QString key = format == ExportService::Format::Epub
            ? QFileInfo(image.attribute(QStringLiteral("src"))).fileName()
            : image.attributeNS(QStringLiteral("http://www.w3.org/1999/xlink"), QStringLiteral("href")).mid(1);
        QVERIFY(resources.contains(key));
        const QByteArray bytes = resources.value(key);
        const double width = widths.value(bytes, -1);
        if (width < 0) {
            QCOMPARE(bytes, readBytes(dir.filePath(QStringLiteral("ordinary.png"))));
            QVERIFY(!image.hasAttribute(QStringLiteral("width")));
            continue;
        }
        ++diagrams;
        if (format == ExportService::Format::Epub) {
            QVERIFY(qAbs(image.attribute(QStringLiteral("width")).toDouble() - width) <= 1);
            const auto group = image.parentNode().parentNode().toElement();
            QCOMPARE(group.attribute(QStringLiteral("class")), QStringLiteral("mdgui-diagram"));
            QVERIFY(group.lastChild().toElement().text().contains(QStringLiteral("Диаграмма Mermaid")));
        } else {
            QVERIFY(!image.hasAttribute(QStringLiteral("width")));
        }
    }
    QCOMPARE(diagrams, figures);
    QCOMPARE(document.documentElement().text().count(QStringLiteral("Диаграмма Mermaid")), figures);
    QVERIFY(document.documentElement().text().contains(QStringLiteral("AfterFigures")));
    QVERIFY(!content.contains(".mdgui-export-"));
    QVERIFY(!content.contains("paperwidth"));
    QCOMPARE(readBytes(sourcePath), source.toUtf8());
    QVERIFY(temporaryExports(dir.path()).isEmpty());
}

void ExportTests::ebookFailurePreservesTarget_data()
{
    QTest::addColumn<ExportService::Format>("format");
    QTest::newRow("epub") << ExportService::Format::Epub;
    QTest::newRow("fb2") << ExportService::Format::Fb2;
}

void ExportTests::ebookFailurePreservesTarget()
{
    QFETCH(ExportService::Format, format);
    const QByteArray renderer = qgetenv("MDGUI_MERMAID_RENDERER");
    const bool present = qEnvironmentVariableIsSet("MDGUI_MERMAID_RENDERER");
    const auto restore = qScopeGuard([&] {
        if (present) { qputenv("MDGUI_MERMAID_RENDERER", renderer); }
        else { qunsetenv("MDGUI_MERMAID_RENDERER"); }
    });
    qputenv("MDGUI_MERMAID_RENDERER", QByteArray(MDGUI_FAKE_MERMAID));
    QTemporaryDir dir;
    const QString target = dir.filePath(QStringLiteral("book.")) + ExportService::extension(format);
    QVERIFY(writeBytes(target, QByteArrayLiteral("previous")));
    ExportOptions options;
    options.overwrite = true;
    ExportService service(nullptr, QString::fromUtf8(MDGUI_FAKE_CONVERTER));
    QSignalSpy finished(&service, &ExportService::finished);
    QVERIFY(service.start(QStringLiteral("```mermaid\nIMPOSSIBLE\n```\n"), {}, target, format, options));
    QVERIFY(awaitResult(finished));
    QVERIFY(!finished.first().at(0).toBool());
    QCOMPARE(readBytes(target), QByteArrayLiteral("previous"));
    QVERIFY(temporaryExports(dir.path()).isEmpty());
    QString error;
    options.diagrams.maximumWidthMm = 100;
    QVERIFY(!service.start(QStringLiteral("# Text"), {}, target, format, options, &error));
    QVERIFY(error.contains(QStringLiteral("экранный профиль")));
    options.diagrams.maximumWidthMm = 0;
    finished.clear();
    QVERIFY(service.start(QStringLiteral("```mermaid\nSLOW\n```\n"), {}, target, format, options));
    QTimer::singleShot(100, &service, &ExportService::cancel);
    QVERIFY(awaitResult(finished));
    QVERIFY(service.wasCancelled());
    QCOMPARE(readBytes(target), QByteArrayLiteral("previous"));
    QVERIFY(temporaryExports(dir.path()).isEmpty());
}

void ExportTests::ebookFigureValidation()
{
    const QString pandoc = QStandardPaths::findExecutable(QStringLiteral("pandoc"));
    if (pandoc.isEmpty()) { QSKIP("Pandoc is required"); }
    ExportService initializeResources;
    QFile filter(QStringLiteral(":/export/diagram_figures.lua"));
    QVERIFY(filter.open(QIODevice::ReadOnly));
    QTemporaryDir dir;
    const QString script = dir.filePath(QStringLiteral("diagram_figures.lua"));
    const QString manifest = dir.filePath(QStringLiteral("diagram-figures.tsv"));
    QVERIFY(writeBytes(script, filter.readAll()));
    for (const QString& format : {QStringLiteral("epub3"), QStringLiteral("fb2")}) {
        const auto convert = [&](const QByteArray& input) {
            QProcess process;
            process.start(pandoc, {QStringLiteral("--from=gfm"), QStringLiteral("--to=") + format,
                QStringLiteral("--output=") + dir.filePath(QStringLiteral("book.")) + format,
                QStringLiteral("--lua-filter=") + script});
            if (!process.waitForStarted(5000)) { return -1; }
            process.write(input);
            process.closeWriteChannel();
            return process.waitForFinished(15000) ? process.exitCode() : -1;
        };
        QVERIFY(writeBytes(manifest, {}));
        QCOMPARE(convert("# No diagrams\n"), 0);
        for (const auto& row : {QByteArrayLiteral("image.png\tCaption\t0\n"),
                               QByteArrayLiteral("image.png\tCaption\t641\n"),
                               QByteArrayLiteral("image.png\tCaption\tnan\n"),
                               QByteArrayLiteral("image.png\tCaption\n"),
                               QByteArrayLiteral("image.png\tCaption\t640\n")}) {
            QVERIFY(writeBytes(manifest, row));
            const QByteArray caption = row.endsWith("\t640\n") ? QByteArrayLiteral("Changed caption")
                                                               : QByteArrayLiteral("Caption");
            QVERIFY(convert(QByteArrayLiteral("![Diagram](image.png)\n\n*") + caption + "*\n") != 0);
        }
    }
}

void ExportTests::odtFinalizationPreservesTarget()
{
    QTemporaryDir dir;
    const QString target = dir.filePath(QStringLiteral("result.odt"));
    const QByteArray previous("previous result");
    QVERIFY(writeBytes(target, previous));
    ExportOptions options;
    options.overwrite = true;
    options.paragraph.enabled = true;
    ExportService service(nullptr, QString::fromUtf8(MDGUI_FAKE_CONVERTER));
    QSignalSpy finished(&service, &ExportService::finished);
    QVERIFY(service.start("# Bad converter output", {}, target, ExportService::Format::Odt, options));
    QVERIFY(awaitResult(finished));
    QVERIFY(!finished.first().at(0).toBool());
    QVERIFY(finished.first().at(1).toString().contains(QStringLiteral("ZIP/XML")));
    QCOMPARE(readBytes(target), previous);
    QVERIFY(temporaryExports(dir.path()).isEmpty());
    finished.clear();
    connect(&service, &ExportService::progress, &service, [&service](const QString& stage) {
        if (stage == QStringLiteral("Оформление ODT…")) { service.cancel(); }
    });
    QVERIFY(service.start("# Cancel formatting", {}, target, ExportService::Format::Odt, options));
    QVERIFY(awaitResult(finished));
    QVERIFY(!finished.first().at(0).toBool());
    QVERIFY(service.wasCancelled());
    QCOMPARE(readBytes(target), previous);
    QVERIFY(temporaryExports(dir.path()).isEmpty());
}

void ExportTests::paginatedPreparation()
{
    QTemporaryDir dir;
    DiagramOptions options;
    options.overflow = DiagramOptions::OverflowPolicy::Paginate;
    options.maximumWidthMm = 160;
    options.maximumHeightMm = 227;
    const QString source = QStringLiteral("Before\n\n```mermaid\nWIDE\n```\n\n```mermaid\nTALL\n```\n\nAfter\n");
    ExportPreparation worker(source, dir.path(), false, QStringLiteral(MDGUI_FAKE_MERMAID), options);
    QSignalSpy finished(&worker, &QThread::finished);
    worker.start();
    QVERIFY(awaitResult(finished));
    worker.wait();
    QVERIFY2(worker.result.error.isEmpty(), qPrintable(worker.result.error));
    QVERIFY(worker.result.warnings.isEmpty());
    QVERIFY(worker.result.markdown.startsWith(QStringLiteral("Before\n")));
    QVERIFY(worker.result.markdown.endsWith(QStringLiteral("After\n")));
    QVERIFY(worker.result.markdown.contains(QStringLiteral("фрагмент 1/1")));
    QVERIFY(worker.result.markdown.contains(QStringLiteral("фрагмент 2/2")));
    QVERIFY(worker.result.markdown.contains(QStringLiteral("X 0–63%, Y 0–100%; продолжение: справа")));
    QVERIFY(worker.result.markdown.contains(QStringLiteral("X 0–100%, Y 0–70%; продолжение: снизу")));
    QCOMPARE(worker.result.figureManifest.count('\n'), 5);
    QCOMPARE(QDir(dir.path()).entryList({QStringLiteral("*.png")}, QDir::Files).size(), 5);
    const QImage wide(dir.filePath(QStringLiteral("mermaid-1-part-1.png")));
    const QImage tallFirst(dir.filePath(QStringLiteral("mermaid-2-part-1.png")));
    const QImage tallLast(dir.filePath(QStringLiteral("mermaid-2-part-2.png")));
    QVERIFY(!wide.isNull() && !tallFirst.isNull() && !tallLast.isNull());
    QVERIFY(wide.width() <= qCeil(160 / 25.4 * 150));
    QVERIFY(tallFirst.height() <= qCeil(227 / 25.4 * 150));
    QCOMPARE(wide.dotsPerMeterX(), qRound(150 / 0.0254));
    // A negative viewBox origin must not offset the top label out of its crop.
    const auto darkPixels = [](const QImage& image, const QRect& rect) {
        int count = 0;
        const QRect scan = rect.intersected(image.rect());
        for (int y = scan.top(); y <= scan.bottom(); ++y) {
            for (int x = scan.left(); x <= scan.right(); ++x) {
                if (qGray(image.pixel(x, y)) < 120) {
                    ++count;
                }
            }
        }
        return count;
    };
    QVERIFY(darkPixels(tallFirst, QRect(0, 0, tallFirst.width(), 50)) > 20);
    QVERIFY(darkPixels(tallLast, QRect(0, tallLast.height() - 65, tallLast.width(), 65)) > 20);
}

void ExportTests::paginationFailurePreservesTarget()
{
    const QByteArray original = qgetenv("MDGUI_MERMAID_RENDERER");
    const bool present = qEnvironmentVariableIsSet("MDGUI_MERMAID_RENDERER");
    const auto restore = qScopeGuard([&] {
        if (present) { qputenv("MDGUI_MERMAID_RENDERER", original); }
        else { qunsetenv("MDGUI_MERMAID_RENDERER"); }
    });
    qputenv("MDGUI_MERMAID_RENDERER", QByteArray(MDGUI_FAKE_MERMAID));
    QTemporaryDir dir;
    const QString target = dir.filePath(QStringLiteral("result.pdf"));
    QVERIFY(writeBytes(target, QByteArrayLiteral("previous")));
    ExportOptions options;
    options.overwrite = true;
    options.diagrams.overflow = DiagramOptions::OverflowPolicy::Paginate;
    const QString helper = QString::fromUtf8(MDGUI_FAKE_CONVERTER);
    ExportService service(nullptr, helper, helper);
    QSignalSpy finished(&service, &ExportService::finished);
    QVERIFY(service.start(QStringLiteral("```mermaid\nIMPOSSIBLE\n```\n"), {}, target,
                          ExportService::Format::Pdf, options));
    QVERIFY(awaitResult(finished));
    QVERIFY(!finished.first().at(0).toBool());
    QVERIFY(finished.first().at(1).toString().contains(QStringLiteral("не помещается")));
    QCOMPARE(readBytes(target), QByteArrayLiteral("previous"));
    QVERIFY(temporaryExports(dir.path()).isEmpty());
    QString error;
    QVERIFY(!service.start(QStringLiteral("# test"), {}, dir.filePath(QStringLiteral("result.html")),
                           ExportService::Format::Html, options, &error));
    QVERIFY(error.contains(QStringLiteral("только PDF")));
    options.diagrams.overflow = static_cast<DiagramOptions::OverflowPolicy>(100);
    QVERIFY(!service.start(QStringLiteral("# test"), {}, target, ExportService::Format::Pdf, options));
}

void ExportTests::realA4Fragments()
{
    const QString xelatex = QStandardPaths::findExecutable(QStringLiteral("xelatex"));
    const QString pandoc = QStandardPaths::findExecutable(QStringLiteral("pandoc"));
    const QString pdfimages = QStandardPaths::findExecutable(QStringLiteral("pdfimages"));
    const QString pdfinfo = QStandardPaths::findExecutable(QStringLiteral("pdfinfo"));
    if (xelatex.isEmpty() || pandoc.isEmpty() || pdfimages.isEmpty() || pdfinfo.isEmpty()) {
        QSKIP("XeLaTeX, Pandoc and Poppler are required");
    }
    const QByteArray original = qgetenv("MDGUI_MERMAID_RENDERER");
    const bool present = qEnvironmentVariableIsSet("MDGUI_MERMAID_RENDERER");
    const auto restore = qScopeGuard([&] {
        if (present) { qputenv("MDGUI_MERMAID_RENDERER", original); }
        else { qunsetenv("MDGUI_MERMAID_RENDERER"); }
    });
    qputenv("MDGUI_MERMAID_RENDERER", QByteArray(MDGUI_FAKE_MERMAID));
    QTemporaryDir dir;
    ExportService service(nullptr, pandoc, xelatex);
    QSignalSpy finished(&service, &ExportService::finished);
    const QString target = dir.filePath(QStringLiteral("a4.pdf"));
    QVERIFY(service.start(QStringLiteral("```mermaid\nWIDE\n```\n\n```mermaid\nTALL\n```\n"), {}, target,
                          ExportService::Format::Pdf));
    QVERIFY(awaitResult(finished, 30000));
    QVERIFY2(finished.first().at(0).toBool(), qPrintable(finished.first().at(1).toString()));
    QVERIFY(service.warnings().isEmpty());
    const QByteArray info = runTool(pdfinfo, {target});
    QVERIFY(info.contains("595.28 x 841.89 pts (A4)"));
    const QString listing = QString::fromUtf8(runTool(pdfimages, {QStringLiteral("-list"), target}));
    auto matches = QRegularExpression(QStringLiteral("\\s+image\\s+(\\d+)\\s+(\\d+)\\s+rgb\\s+3\\s+8"
        "\\s+image\\s+no\\s+\\d+\\s+\\d+\\s+(\\d+)\\s+(\\d+)")).globalMatch(listing);
    int images = 0;
    while (matches.hasNext()) {
        const auto match = matches.next();
        const double width = match.captured(1).toDouble();
        const double xppi = match.captured(3).toDouble();
        const double yppi = match.captured(4).toDouble();
        QVERIFY2(xppi >= 149 && xppi <= 151 && yppi >= 149 && yppi <= 151, qPrintable(listing));
        // Images 0 and 2 are explicitly small overviews; the rest are >=8 pt.
        if (images != 0 && images != 2) {
            const double regionWidth = images < 2 ? 160 / (8.2 / 72 * 25.4 / 16) : 160;
            QVERIFY(16 * width / regionWidth / xppi * 72 >= 8);
        }
        ++images;
    }
    QCOMPARE(images, 5);
}

void ExportTests::diagramSettings()
{
    QTemporaryDir dir;
    QSettings settings(dir.filePath(QStringLiteral("settings.ini")), QSettings::IniFormat);
    ExportDiagramWidget input(settings);
    input.setPaginationSupported(true);
    QCOMPARE(input.options().dpi, 150);
    QVERIFY(!input.options().keepSourceOnError);
    QCOMPARE(input.options().overflow, DiagramOptions::OverflowPolicy::Paginate);
    input.findChild<QComboBox*>(QStringLiteral("exportDiagramDpi"))->setCurrentIndex(1);
    input.findChild<QCheckBox*>(QStringLiteral("exportDiagramDark"))->setChecked(true);
    input.findChild<QCheckBox*>(QStringLiteral("exportDiagramKeepSource"))->setChecked(true);
    input.findChild<QCheckBox*>(QStringLiteral("exportDiagramPaginate"))->setChecked(false);
    input.save(settings);
    settings.sync();
    QSettings reloaded(dir.filePath(QStringLiteral("settings.ini")), QSettings::IniFormat);
    ExportDiagramWidget restored(reloaded);
    restored.setPaginationSupported(true);
    QCOMPARE(restored.options().dpi, 300);
    QVERIFY(restored.options().dark);
    QVERIFY(restored.options().keepSourceOnError);
    QCOMPARE(restored.options().overflow, DiagramOptions::OverflowPolicy::Warn);
    restored.reset();
    QCOMPARE(restored.options().dpi, 150);
    QVERIFY(!restored.options().dark);
    QVERIFY(!restored.options().keepSourceOnError);
    QCOMPARE(restored.options().overflow, DiagramOptions::OverflowPolicy::Paginate);
    restored.setPaginationSupported(false);
    QCOMPARE(restored.options().overflow, DiagramOptions::OverflowPolicy::Warn);
    settings.setValue(QStringLiteral("export/diagrams/dpi"), -300);
    settings.setValue(QStringLiteral("export/diagrams/dark"), QStringLiteral("broken"));
    settings.setValue(QStringLiteral("export/diagrams/paginate"), QStringLiteral("broken"));
    settings.setValue(QStringLiteral("export/diagrams/keepSourceOnError"), QStringLiteral("broken"));
    ExportDiagramWidget corrupt(settings);
    corrupt.setPaginationSupported(true);
    QCOMPARE(corrupt.options().dpi, 150);
    QVERIFY(!corrupt.options().dark);
    QVERIFY(!corrupt.options().keepSourceOnError);
    QCOMPARE(corrupt.options().overflow, DiagramOptions::OverflowPolicy::Paginate);
}

void ExportTests::realPdfDiagramSize()
{
    const QString xelatex = QStandardPaths::findExecutable(QStringLiteral("xelatex"));
    const QString pandoc = QStandardPaths::findExecutable(QStringLiteral("pandoc"));
    const QString pdfimages = QStandardPaths::findExecutable(QStringLiteral("pdfimages"));
    if (xelatex.isEmpty() || pandoc.isEmpty() || pdfimages.isEmpty()) {
        QSKIP("XeLaTeX, Pandoc and pdfimages are required");
    }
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
    ExportService service(nullptr, pandoc, xelatex);
    QSignalSpy finished(&service, &ExportService::finished);
    ExportOptions options;
    options.page.paper = PageOptions::Paper::A3;
    options.page.landscape = true;
    const QString target = dir.filePath(QStringLiteral("readable.pdf"));
    QVERIFY(service.start(QStringLiteral("```mermaid\nWIDE\n```\n"), {}, target,
                           ExportService::Format::Pdf, options));
    QVERIFY(awaitResult(finished, 30000));
    QVERIFY2(finished.first().at(0).toBool(), qPrintable(finished.first().at(1).toString()));
    QVERIFY(service.warnings().isEmpty());
    const QString listing = QString::fromUtf8(runTool(pdfimages, {QStringLiteral("-list"), target}));
    const auto image = QRegularExpression(QStringLiteral("\\s+image\\s+(\\d+)\\s+\\d+\\s+rgb\\s+3\\s+8"
        "\\s+image\\s+no\\s+\\d+\\s+\\d+\\s+(\\d+)\\s+\\d+")).match(listing);
    QVERIFY2(image.hasMatch(), qPrintable(listing));
    const double width = image.captured(1).toDouble();
    const double ppi = image.captured(2).toDouble();
    QVERIFY(ppi >= 149 && ppi <= 151); // No additional Pandoc page shrink.
    const double points = 16 * width / 1400 / ppi * 72;
    QVERIFY2(points >= 8, qPrintable(QStringLiteral("Actual label size: %1 pt").arg(points)));
    QVERIFY(width / ppi * 25.4 <= options.page.contentSizeMm().width() + 1);
    // An explicit cap must still win over a larger page.
    const QString helper = QString::fromUtf8(MDGUI_FAKE_CONVERTER);
    ExportService capped(nullptr, helper, helper);
    QSignalSpy cappedFinished(&capped, &ExportService::finished);
    options.diagrams.maximumWidthMm = 100;
    options.diagrams.overflow = DiagramOptions::OverflowPolicy::Warn;
    QVERIFY(capped.start(QStringLiteral("```mermaid\nWIDE\n```\n"), {},
                          dir.filePath(QStringLiteral("capped.pdf")), ExportService::Format::Pdf, options));
    QVERIFY(awaitResult(cappedFinished));
    QVERIFY(cappedFinished.first().at(0).toBool());
    QCOMPARE(capped.warnings().size(), 1);
    QVERIFY(capped.warnings().first().contains(QStringLiteral("не более 3.2 пт")));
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
    ExportOptions options;
    options.diagrams.overflow = DiagramOptions::OverflowPolicy::Warn;
    QVERIFY(window.exportService()->start(QStringLiteral("```mermaid\nWIDE\n```\n"),
        {}, target, ExportService::Format::Odt, options));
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

void ExportTests::unfinishedMermaidPreservesTarget_data()
{
    QTest::addColumn<QString>("source");
    QTest::addColumn<bool>("keepSource");
    const QStringList sources{
        QStringLiteral("BeforeMarker\r\n\r\n```mermaid\r\n%% SLOW\r\nA[Кириллица]\r\n"),
        QStringLiteral("````mermaid\n%% SLOW\nA[Кириллица]\n```\n"),
        QStringLiteral("> ~~~mermaid\n> %% SLOW\n> A[Кириллица]\n\nOutsideMarker\n")};
    for (bool keepSource : {false, true}) {
        for (int i = 0; i < sources.size(); ++i) {
            const QString name = QStringLiteral("%1-%2")
                .arg(keepSource ? QStringLiteral("keep") : QStringLiteral("reject")).arg(i);
            QTest::newRow(qPrintable(name)) << sources.at(i) << keepSource;
        }
    }
}

void ExportTests::unfinishedMermaidPreservesTarget()
{
    QFETCH(QString, source);
    QFETCH(bool, keepSource);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QByteArray oldRenderer = qgetenv("MDGUI_MERMAID_RENDERER");
    const bool rendererWasSet = qEnvironmentVariableIsSet("MDGUI_MERMAID_RENDERER");
    const QByteArray oldCapture = qgetenv("MDGUI_TEST_MERMAID_INPUT");
    const bool captureWasSet = qEnvironmentVariableIsSet("MDGUI_TEST_MERMAID_INPUT");
    const auto restore = qScopeGuard([&] {
        if (rendererWasSet) { qputenv("MDGUI_MERMAID_RENDERER", oldRenderer); }
        else { qunsetenv("MDGUI_MERMAID_RENDERER"); }
        if (captureWasSet) { qputenv("MDGUI_TEST_MERMAID_INPUT", oldCapture); }
        else { qunsetenv("MDGUI_TEST_MERMAID_INPUT"); }
    });
    const QString capturePath = directory.filePath(QStringLiteral("renderer-input.txt"));
    qputenv("MDGUI_MERMAID_RENDERER", QByteArray(MDGUI_FAKE_MERMAID));
    qputenv("MDGUI_TEST_MERMAID_INPUT", capturePath.toUtf8());
    const QString sourcePath = directory.filePath(QStringLiteral("Исходник.md"));
    const QString target = directory.filePath(QStringLiteral("result.html"));
    QVERIFY(writeBytes(sourcePath, QByteArrayLiteral("OriginalOnDisk")));
    QVERIFY(writeBytes(target, QByteArrayLiteral("PreviousResult")));
    ExportService service(nullptr, QStringLiteral(MDGUI_FAKE_CONVERTER));
    ExportOptions options;
    options.overwrite = true;
    options.diagrams.keepSourceOnError = keepSource;
    QSignalSpy finished(&service, &ExportService::finished);
    QString error;
    QVERIFY2(service.start(source, sourcePath, target, ExportService::Format::Html, options, &error),
             qPrintable(error));
    QVERIFY(awaitResult(finished));
    QCOMPARE(finished.first().at(0).toBool(), keepSource);
    QVERIFY(finished.first().at(1).toString().contains(QStringLiteral("незакрытое ограждение")));
    if (keepSource) {
        const auto result = QJsonDocument::fromJson(readBytes(target)).object();
        QCOMPARE(result.value("input").toString(), source);
    } else {
        QCOMPARE(readBytes(target), QByteArrayLiteral("PreviousResult"));
    }
    QCOMPARE(readBytes(sourcePath), QByteArrayLiteral("OriginalOnDisk"));
    QVERIFY(!QFile::exists(capturePath));
    QVERIFY(temporaryExports(directory.path()).isEmpty());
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

void ExportTests::optionsDialog_data()
{
    QTest::addColumn<bool>("dependenciesAvailable");
    QTest::newRow("available-tools") << true;
    QTest::newRow("missing-tools") << false;
}

void ExportTests::optionsDialog()
{
    QFETCH(bool, dependenciesAvailable);
    QTemporaryDir dir;
    const auto programs = dir.filePath(QStringLiteral("programs"));
    QVERIFY(QDir().mkpath(programs));
    if (dependenciesAvailable) {
#ifdef Q_OS_WIN
        const auto suffix = QStringLiteral(".exe");
#else
        const QString suffix;
#endif
        for (const auto& name : {QStringLiteral("pandoc"), QStringLiteral("xelatex")}) {
            QVERIFY(QFile::copy(QStringLiteral(MDGUI_FAKE_CONVERTER),
                                QDir(programs).filePath(name + suffix)));
        }
    }
    const auto originalPath = qgetenv("PATH");
    const bool hadPath = qEnvironmentVariableIsSet("PATH");
    const auto restorePath = qScopeGuard([&] {
        if (hadPath) { qputenv("PATH", originalPath); }
        else { qunsetenv("PATH"); }
    });
    qputenv("PATH", QFile::encodeName(programs));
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
        auto* page = dialog->findChild<QComboBox*>(QStringLiteral("exportPaper"));
        auto* tabs = dialog->findChild<QTabWidget*>(QStringLiteral("exportTabs"));
        inspected = formats && formats->count() == 5 && font && !font->isEnabled()
                    && monoFont && !monoFont->isEnabled()
                    && monoFont->text() == QStringLiteral("DejaVu Sans Mono")
                    && page && page->isEnabled() && tabs && tabs->count() == 5;
        if (inspected) {
            auto* paginateHtml = dialog->findChild<QCheckBox*>(QStringLiteral("exportDiagramPaginate"));
            auto* keepSource = dialog->findChild<QCheckBox*>(QStringLiteral("exportDiagramKeepSource"));
            auto* paragraph = dialog->findChild<QCheckBox*>(QStringLiteral("exportParagraphEnabled"));
            auto* alignment = dialog->findChild<QComboBox*>(QStringLiteral("exportParagraphAlignment"));
            inspected &= paragraph && paragraph->isEnabled() && !paragraph->isChecked()
                && alignment && !alignment->isEnabled();
            paragraph->setChecked(true);
            inspected &= alignment->isEnabled();
            inspected &= paginateHtml && !paginateHtml->isEnabled()
                && keepSource && !keepSource->isChecked();
            auto* left = dialog->findChild<QDoubleSpinBox*>(QStringLiteral("exportMarginLeft"));
            auto* right = dialog->findChild<QDoubleSpinBox*>(QStringLiteral("exportMarginRight"));
            auto* buttons = dialog->findChild<QDialogButtonBox*>();
            page->setCurrentIndex(static_cast<int>(PageOptions::Paper::A5));
            left->setValue(100);
            right->setValue(100);
            inspected &= !buttons->button(QDialogButtonBox::Ok)->isEnabled();
            for (const int ebook : {3, 4}) {
                formats->setCurrentIndex(ebook);
                auto* paginate = dialog->findChild<QCheckBox*>(QStringLiteral("exportDiagramPaginate"));
                inspected &= paginate && paginate->isEnabled() && !page->isEnabled()
                    && !font->isEnabled() && !monoFont->isEnabled();
                inspected &= buttons->button(QDialogButtonBox::Ok)->isEnabled() == dependenciesAvailable;
                inspected &= paragraph->isEnabled() == (ebook == 3)
                    && alignment->isEnabled() == (ebook == 3) && paragraph->isChecked();
            }
            formats->setCurrentIndex(2);
            inspected &= paragraph->isEnabled() && alignment->isEnabled();
            dialog->findChild<QPushButton*>(QStringLiteral("exportReset"))->click();
            inspected &= !paragraph->isChecked() && !alignment->isEnabled();
            formats->setCurrentIndex(1); // ODT supports page and diagram settings too.
            auto* paginate = dialog->findChild<QCheckBox*>(QStringLiteral("exportDiagramPaginate"));
            inspected &= page->isEnabled() && paginate && paginate->isEnabled() && !font->isEnabled();
            formats->setCurrentIndex(0);
            inspected &= font->isEnabled() && monoFont->isEnabled();
            if (QFileInfo(window.exportService()->pdfEngine()).baseName() != QStringLiteral("typst")) {
                inspected &= page->isEnabled();
                auto* paginate = dialog->findChild<QCheckBox*>(QStringLiteral("exportDiagramPaginate"));
                inspected &= paginate && paginate->isEnabled() && paginate->isChecked();
                paginate->setChecked(false);
                keepSource->setChecked(true);
                page->setCurrentIndex(static_cast<int>(PageOptions::Paper::A5));
                auto* left = dialog->findChild<QDoubleSpinBox*>(QStringLiteral("exportMarginLeft"));
                auto* right = dialog->findChild<QDoubleSpinBox*>(QStringLiteral("exportMarginRight"));
                left->setValue(100);
                right->setValue(100);
                auto* buttons = dialog->findChild<QDialogButtonBox*>();
                inspected &= !buttons->button(QDialogButtonBox::Ok)->isEnabled();
                dialog->findChild<QPushButton*>(QStringLiteral("exportReset"))->click();
                inspected &= page->currentIndex() == 0 && left->value() == 25 && right->value() == 25;
                inspected &= paginate->isChecked();
                inspected &= !keepSource->isChecked();
                tabs->setCurrentIndex(3);
                inspected &= dialog->height() <= 600;
            }
        }
        const QString screenshot = qEnvironmentVariable("MDGUI_EXPORT_SCREENSHOT");
        if (!screenshot.isEmpty()) {
            dialog->grab().save(screenshot);
        }
        dialog->reject();
    });
    action->trigger();
    QVERIFY(inspected);
    QCOMPARE(window.exportService()->isAvailable(ExportService::Format::Html), dependenciesAvailable);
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

void ExportTests::openingBeforeShowDoesNotShowExportProgress()
{
    QTemporaryDir dir;
    const QString workspace = dir.filePath(QStringLiteral("Заметки с пробелами"));
    QVERIFY(QDir().mkpath(workspace));
    const QString path = workspace + QStringLiteral("/Документ.md");
    const QByteArray source = QByteArray("# Preview after startup\n\n| A | B |\n|---|---|\n| 1 | 2 |\n\n")
                                  .repeated(500);
    QVERIFY(writeBytes(path, source));
    QSettings settings(dir.filePath(QStringLiteral("settings.ini")), QSettings::IniFormat);
    ExportShowObserver observer;
    qApp->installEventFilter(&observer);
    {
        MainWindow window(settings);
        QSignalSpy started(window.exportService(), &ExportService::started);
        QVERIFY(window.openDocument(path)); // The same order as a positional CLI file.
        window.show();
        QSignalSpy previewRendering(window.preview(), &MarkdownPreview::renderingChanged);
        window.setDisplayMode(MainWindow::DisplayMode::Split);
        QTest::qWait(4200);
        QVERIFY(!previewRendering.isEmpty());
        QVERIFY(!window.preview()->isRendering());
        QCOMPARE(observer.shows, 0);
        QVERIFY(started.isEmpty());
        QVERIFY(window.findChildren<QProgressDialog*>().isEmpty());
        QVERIFY(window.openWorkspace(workspace));
        QVERIFY(window.openDocument(path));
        QTest::qWait(400); // Let the workspace layout persist its active document.
    }
    {
        MainWindow window(settings);
        QSignalSpy started(window.exportService(), &ExportService::started);
        QVERIFY(window.openWorkspace(workspace)); // The same order as a positional CLI directory.
        QCOMPARE(window.session()->filePath(), path);
        window.show();
        QSignalSpy previewRendering(window.preview(), &MarkdownPreview::renderingChanged);
        window.setDisplayMode(MainWindow::DisplayMode::Split);
        QTest::qWait(4200);
        QVERIFY(!previewRendering.isEmpty());
        QVERIFY(!window.preview()->isRendering());
        QCOMPARE(observer.shows, 0);
        QVERIFY(started.isEmpty());
        QVERIFY(window.findChildren<QProgressDialog*>().isEmpty());
    }
    qApp->removeEventFilter(&observer);
    QCOMPARE(readBytes(path), source);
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
    const QString directory = dir.filePath(QStringLiteral("Экспорт ' с пробелами #%"));
    QVERIFY(QDir().mkpath(directory));
    QVERIFY(image.save(QDir(directory).filePath(QStringLiteral("image.png"))));
    const QString sourcePath = QDir(directory).filePath(QStringLiteral("source.md"));
    QVERIFY(writeBytes(sourcePath, "# Original on disk\n"));
    const QString target = QDir(directory).filePath(QStringLiteral("result.") + ExportService::extension(format));
    const QString source = QStringLiteral("# Русский документ\n\nSnapshotMarker Несохранённый текст.\n\n"
        "**Жирный** и *курсив*.\n\n| A | B |\n| --- | --- |\n| 1 | 2 |\n\n"
        "- [x] Задача\n\n![Изображение](image.png)\n\n```cpp\n"
        "// КириллицаКомментарий\nconst char* text = \"РусскаяСтрока\";\nint main() {}\n```\n"
        "\nКод внутри абзаца: `ВстроенныйКод`.\n")
        + (MermaidRenderer::findProgram().isEmpty() ? QString() : QStringLiteral(
            "\n```mermaid\nflowchart LR\n A[Начало] --> B[Конец]\n```\n"
            "\n```mermaid\nsequenceDiagram\n A->>B: Запрос\n B-->>A: Ответ\n```\n"
            "\n  1.\t> ~~~~mermaid\n\t\t> flowchart LR\n"
            "\t\t> A[Вложенный] --> B[Готово]\n\t\t> ~~~~\n"));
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
    QVERIFY(temporaryExports(directory).isEmpty());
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
            if (source.contains(QStringLiteral("Вложенный"))) {
                QVERIFY(text.contains(QStringLiteral("Диаграмма Mermaid 3").toUtf8()));
            }
        }
        if (source.contains(QStringLiteral("```mermaid"))) {
            const QString images = QStandardPaths::findExecutable(QStringLiteral("pdfimages"));
            if (!images.isEmpty()) {
                const QByteArray listing = runTool(images, {QStringLiteral("-list"), target});
                QVERIFY(listing.count(" image ") >= 4);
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
                QVERIFY(content.contains(QStringLiteral("Диаграмма Mermaid 3").toUtf8()));
                QVERIFY(listing.count(".png") >= 4);
            }
        }
    } else if (format == ExportService::Format::Html) {
        QVERIFY(bytes.contains("<!DOCTYPE html>"));
        QVERIFY(bytes.contains("data:image/png;base64,"));
        QVERIFY(bytes.contains("SnapshotMarker"));
        QVERIFY(bytes.contains(QStringLiteral("Русский заголовок").toUtf8()));
        if (source.contains(QStringLiteral("```mermaid"))) {
            QVERIFY(bytes.contains(QStringLiteral("Диаграмма Mermaid 3").toUtf8()));
            QVERIFY(bytes.count("data:image/svg+xml") >= 3);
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
            QVERIFY(bytes.contains(QStringLiteral("Диаграмма Mermaid 3").toUtf8()));
            QVERIFY(bytes.count("<binary") >= 4);
            QVERIFY(!bytes.contains(".mdgui-export-"));
        }
    }
}

QTEST_MAIN(ExportTests)
#include "export_tests.moc"
