#include "app/export_paragraph_widget.h"
#include "app/main_window.h"
#include "export/export_service.h"
#include "export/html_styles.h"
#include "export/latex_styles.h"
#include "export/odt_styles.h"
#include "document/document_session.h"

#include <QCheckBox>
#include <QAction>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QDomDocument>
#include <QElapsedTimer>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFileDialog>
#include <QImage>
#include <QMap>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QRectF>
#include <QLocale>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QSettings>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QTextDocument>
#include <QTabWidget>
#include <QTimer>
#include <QXmlStreamReader>
#include <limits>
#include <zip.h>

namespace {
QByteArray readBytes(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

bool writeBytes(const QString& path, const QByteArray& bytes)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
}

QByteArray runTool(const QString& command, const QStringList& arguments)
{
    QProcess process;
    process.start(command, arguments);
    if (!process.waitForFinished(30000) || process.exitCode() != 0) { return {}; }
    return process.readAllStandardOutput();
}

QMap<QString, QRectF> wordBoxes(const QByteArray& bbox)
{
    QMap<QString, QRectF> result;
    QXmlStreamReader xml(bbox);
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isStartElement() && xml.name() == QStringLiteral("word")) {
            const auto a = xml.attributes();
            const QRectF box(QPointF(a.value(QStringLiteral("xMin")).toDouble(),
                                     a.value(QStringLiteral("yMin")).toDouble()),
                             QPointF(a.value(QStringLiteral("xMax")).toDouble(),
                                     a.value(QStringLiteral("yMax")).toDouble()));
            result.insert(xml.readElementText(), box);
        }
    }
    return result;
}

QMap<QString, QByteArray> zipEntries(const QString& path)
{
    int error = 0;
    zip_t* archive = zip_open(QFile::encodeName(path).constData(), ZIP_RDONLY, &error);
    if (!archive) { return {}; }
    const auto close = qScopeGuard([archive] { zip_discard(archive); });
    QMap<QString, QByteArray> result;
    const auto count = zip_get_num_entries(archive, 0);
    for (zip_uint64_t index = 0; index < static_cast<zip_uint64_t>(qMax<zip_int64_t>(0, count)); ++index) {
        zip_stat_t info;
        if (zip_stat_index(archive, index, 0, &info) != 0 || info.size > 20 * 1024 * 1024) { return {}; }
        zip_file_t* file = zip_fopen_index(archive, index, 0);
        if (!file) { return {}; }
        const auto closeFile = qScopeGuard([file] { zip_fclose(file); });
        QByteArray bytes(static_cast<qsizetype>(info.size), '\0');
        if (zip_fread(file, bytes.data(), info.size) != static_cast<zip_int64_t>(info.size)) { return {}; }
        result.insert(QString::fromUtf8(info.name), bytes);
    }
    return result;
}

bool parseDom(QDomDocument& document, const QByteArray& bytes)
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    return static_cast<bool>(document.setContent(bytes, QDomDocument::ParseOption::UseNamespaceProcessing));
#else
    return document.setContent(bytes, true);
#endif
}

QByteArray nodeBytes(const QDomNode& node)
{
    QDomDocument copy;
    copy.appendChild(copy.importNode(node, true));
    return copy.toByteArray(-1);
}

const QString styleNs = QStringLiteral("urn:oasis:names:tc:opendocument:xmlns:style:1.0");
const QString textNs = QStringLiteral("urn:oasis:names:tc:opendocument:xmlns:text:1.0");
const QString foNs = QStringLiteral("urn:oasis:names:tc:opendocument:xmlns:xsl-fo-compatible:1.0");
const QString officeNs = QStringLiteral("urn:oasis:names:tc:opendocument:xmlns:office:1.0");
} // namespace

class ParagraphTests : public QObject {
    Q_OBJECT
private slots:
    void validation();
    void settings();
    void dialogKeepsProfileAndFitsScreen();
    void rejectionPreservesTarget();
    void realHtml_data();
    void realHtml();
    void latexSettings();
    void pageIndentValidation();
    void realPdf_data();
    void realPdf();
    void realPdfLongParagraph();
    void realOdt_data();
    void realOdt();
    void realOdtLongParagraph();
    void profileFromDialog_data();
    void profileFromDialog();
    void epubHeader();
    void realEpub_data();
    void realEpub();
    void epubManifestFailures_data();
    void epubManifestFailures();
    void epubFailurePreservesTarget();
};

void ParagraphTests::validation()
{
    ParagraphOptions paragraph;
    QVERIFY(paragraph.isValid());
    QVERIFY(HtmlStyles::paragraphHeader(paragraph).isEmpty());
    paragraph.enabled = true;
    for (const auto member : {&ParagraphOptions::firstLineMm, &ParagraphOptions::beforePt,
                              &ParagraphOptions::afterPt, &ParagraphOptions::lineSpacing}) {
        for (const double value : {-1.0, 100.0, std::numeric_limits<double>::infinity(),
                                   std::numeric_limits<double>::quiet_NaN()}) {
            auto invalid = paragraph;
            invalid.*member = value;
            QString error;
            QVERIFY(!invalid.isValid(&error));
            QVERIFY(!error.isEmpty());
            QVERIFY(HtmlStyles::paragraphHeader(invalid).isEmpty());
        }
    }
    for (const int value : {-1, 4}) {
        paragraph.alignment = static_cast<ParagraphOptions::Alignment>(value);
        QVERIFY(!paragraph.isValid());
    }
    paragraph = {};
    paragraph.enabled = true;
    paragraph.firstLineMm = 30;
    paragraph.beforePt = 72;
    paragraph.afterPt = 72;
    paragraph.lineSpacing = 3;
    QVERIFY(paragraph.isValid());
    paragraph.firstLineMm = paragraph.beforePt = paragraph.afterPt = 0;
    paragraph.lineSpacing = 1;
    QVERIFY(paragraph.isValid());
    paragraph.lineSpacing = 0.9;
    QVERIFY(!paragraph.isValid());
}

void ParagraphTests::settings()
{
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("settings.ini"));
    QSettings settings(path, QSettings::IniFormat);
    ExportParagraphWidget input(settings);
    QCOMPARE(input.options(), ParagraphOptions{});
    ParagraphOptions paragraph;
    paragraph.enabled = true;
    paragraph.alignment = ParagraphOptions::Alignment::Justify;
    paragraph.firstLineMm = 7.5;
    paragraph.beforePt = 3.5;
    paragraph.afterPt = 12;
    paragraph.lineSpacing = 1.6;
    input.setOptions(paragraph);
    input.save(settings);
    settings.sync();
    QSettings reloaded(path, QSettings::IniFormat);
    ExportParagraphWidget restored(reloaded);
    QCOMPARE(restored.options(), paragraph);
    auto* enabled = restored.findChild<QCheckBox*>(QStringLiteral("exportParagraphEnabled"));
    auto* alignment = restored.findChild<QComboBox*>(QStringLiteral("exportParagraphAlignment"));
    QVERIFY(enabled->isChecked() && alignment->isEnabled());
    restored.setSupported(false);
    QVERIFY(!enabled->isEnabled() && !alignment->isEnabled());
    QCOMPARE(restored.options(), paragraph);
    restored.setSupported(true);
    QVERIFY(enabled->isEnabled() && alignment->isEnabled());
    restored.setOptions({});
    QVERIFY(!enabled->isChecked() && !alignment->isEnabled());
    restored.save(reloaded);
    reloaded.sync();
    QSettings resetSettings(path, QSettings::IniFormat);
    ExportParagraphWidget reset(resetSettings);
    QCOMPARE(reset.options(), ParagraphOptions{});
    for (const auto& corruption : {qMakePair(QStringLiteral("enabled"), QVariant("broken")),
             qMakePair(QStringLiteral("alignment"), QVariant(42)),
             qMakePair(QStringLiteral("firstLineMm"), QVariant(-1)),
             qMakePair(QStringLiteral("beforePt"), QVariant("NaN")),
             qMakePair(QStringLiteral("afterPt"), QVariant(73)),
             qMakePair(QStringLiteral("lineSpacing"), QVariant("Inf"))}) {
        settings.clear();
        input.setOptions(paragraph);
        input.save(settings);
        settings.setValue(QStringLiteral("export/paragraph/") + corruption.first, corruption.second);
        ExportParagraphWidget corrupt(settings);
        QCOMPARE(corrupt.options(), ParagraphOptions{});
    }
}

void ParagraphTests::rejectionPreservesTarget()
{
    QTemporaryDir dir;
    const QString target = dir.filePath(QStringLiteral("old.html"));
    QVERIFY(writeBytes(target, "previous"));
    ExportService service(nullptr, QStringLiteral("/missing-pandoc"), QStringLiteral("typst"));
    QSignalSpy started(&service, &ExportService::started);
    ExportOptions options;
    options.overwrite = true;
    options.paragraph.enabled = true;
    for (const auto format : {ExportService::Format::Pdf, ExportService::Format::Fb2}) {
        QString error;
        QVERIFY(!service.start("# Source", {}, target, format, options, &error));
        QVERIFY(error.contains(QStringLiteral("абзаца")));
    }
    for (const double invalid : {-1.0, 73.0, std::numeric_limits<double>::infinity(),
                                 std::numeric_limits<double>::quiet_NaN()}) {
        options.paragraph.afterPt = invalid;
        QString error;
        for (const auto format : {ExportService::Format::Html, ExportService::Format::Epub}) {
            QVERIFY(!service.start("# Source", {}, target, format, options, &error));
            QVERIFY(!error.isEmpty());
        }
    }
    QVERIFY(started.isEmpty() && !service.isBusy());
    QCOMPARE(readBytes(target), QByteArray("previous"));
    QVERIFY(QDir(dir.path()).entryList({".mdgui-export-*"}, QDir::Dirs | QDir::Hidden).isEmpty());
}

void ParagraphTests::dialogKeepsProfileAndFitsScreen()
{
    QTemporaryDir dir;
    QSettings settings(dir.filePath(QStringLiteral("settings.ini")), QSettings::IniFormat);
    ExportParagraphWidget input(settings);
    ParagraphOptions paragraph;
    paragraph.enabled = true;
    paragraph.alignment = ParagraphOptions::Alignment::Justify;
    paragraph.firstLineMm = 7.5;
    paragraph.beforePt = 3.5;
    paragraph.afterPt = 12;
    paragraph.lineSpacing = 1.6;
    input.setOptions(paragraph);
    input.save(settings);
    MainWindow window(settings);
    window.show();
    bool verified = false;
    QTimer::singleShot(0, &window, [&] {
        auto* dialog = window.findChild<QDialog*>(QStringLiteral("exportOptions"));
        if (!dialog) { return; }
        auto* tabs = dialog->findChild<QTabWidget*>(QStringLiteral("exportTabs"));
        auto* formats = dialog->findChild<QComboBox*>(QStringLiteral("exportFormat"));
        // QWidget subclasses without Q_OBJECT cannot be used with findChild<T*>.
        // Locate the panel through its tab, whose order is part of this UI contract.
        if (tabs && tabs->count() == 5 && formats) {
            auto* panel = static_cast<ExportParagraphWidget*>(tabs->widget(2));
            auto* enabled = panel->findChild<QCheckBox*>(QStringLiteral("exportParagraphEnabled"));
            auto* alignment = panel->findChild<QComboBox*>(QStringLiteral("exportParagraphAlignment"));
            verified = panel->options() == paragraph && enabled && alignment
                && enabled->isEnabled() && alignment->isEnabled();
            formats->setCurrentIndex(0);
            const bool latex = QFileInfo(window.exportService()->pdfEngine()).baseName() == QStringLiteral("xelatex");
            verified &= enabled->isEnabled() == latex && alignment->isEnabled() == latex
                && panel->options() == paragraph;
            formats->setCurrentIndex(1);
            verified &= enabled->isEnabled() && alignment->isEnabled() && panel->options() == paragraph;
            formats->setCurrentIndex(3);
            verified &= enabled->isEnabled() && alignment->isEnabled() && panel->options() == paragraph;
            formats->setCurrentIndex(4);
            verified &= !enabled->isEnabled() && !alignment->isEnabled() && panel->options() == paragraph;
            formats->setCurrentIndex(2);
            verified &= enabled->isEnabled() && alignment->isEnabled() && panel->options() == paragraph;
            tabs->setCurrentIndex(2);
            auto* firstLine = panel->findChild<QDoubleSpinBox*>(QStringLiteral("exportParagraphFirstLine"));
            auto* paper = dialog->findChild<QComboBox*>(QStringLiteral("exportPaper"));
            auto* width = dialog->findChild<QDoubleSpinBox*>(QStringLiteral("exportPageWidth"));
            auto* buttons = dialog->findChild<QDialogButtonBox*>();
            paper->setCurrentIndex(static_cast<int>(PageOptions::Paper::Custom));
            width->setValue(70); // With 25 mm margins, only 20 mm of text remains.
            for (const int format : {2, 1}) {
                formats->setCurrentIndex(format);
                firstLine->setValue(20);
                verified &= !buttons->button(QDialogButtonBox::Ok)->isEnabled();
                firstLine->setValue(19.9);
                verified &= buttons->button(QDialogButtonBox::Ok)->isEnabled()
                    == window.exportService()->isAvailable(static_cast<ExportService::Format>(format));
            }
            formats->setCurrentIndex(3);
            firstLine->setValue(30); // EPUB is not constrained by the stored 20 mm paper area.
            verified &= buttons->button(QDialogButtonBox::Ok)->isEnabled()
                == window.exportService()->isAvailable(ExportService::Format::Epub);
            formats->setCurrentIndex(2);
            paper->setCurrentIndex(static_cast<int>(PageOptions::Paper::A4));
            firstLine->setValue(7.5);
            if (qEnvironmentVariableIsSet("MDGUI_PARAGRAPH_SCREENSHOT_PDF")) {
                formats->setCurrentIndex(0);
            }
            if (qEnvironmentVariableIsSet("MDGUI_PARAGRAPH_SCREENSHOT_ODT")) {
                formats->setCurrentIndex(1);
            }
            if (qEnvironmentVariableIsSet("MDGUI_PARAGRAPH_SCREENSHOT_EPUB")) {
                formats->setCurrentIndex(3);
            }
            verified &= dialog->height() <= 600;
            const QString screenshot = qEnvironmentVariable("MDGUI_PARAGRAPH_SCREENSHOT");
            if (!screenshot.isEmpty()) { verified &= dialog->grab().save(screenshot); }
        }
        dialog->reject();
    });
    window.findChild<QAction*>(QStringLiteral("exportAction"))->trigger();
    QVERIFY(verified);
    QVERIFY(!window.exportService()->isBusy());
}

void ParagraphTests::realHtml_data()
{
    QTest::addColumn<int>("alignment");
    QTest::addColumn<bool>("enabled");
    QTest::newRow("disabled-original-styles") << 0 << false;
    QTest::newRow("left") << 0 << true;
    QTest::newRow("justify") << 1 << true;
    QTest::newRow("center") << 2 << true;
    QTest::newRow("right") << 3 << true;
}

void ParagraphTests::realHtml()
{
    QFETCH(int, alignment);
    QFETCH(bool, enabled);
    const QString pandoc = QStandardPaths::findExecutable(QStringLiteral("pandoc"));
    if (pandoc.isEmpty()) { QSKIP("Pandoc is required"); }
    const QLocale locale = QLocale();
    const QByteArray renderer = qgetenv("MDGUI_MERMAID_RENDERER");
    const bool rendererSet = qEnvironmentVariableIsSet("MDGUI_MERMAID_RENDERER");
    const auto restore = qScopeGuard([&] {
        QLocale::setDefault(locale);
        if (rendererSet) { qputenv("MDGUI_MERMAID_RENDERER", renderer); }
        else { qunsetenv("MDGUI_MERMAID_RENDERER"); }
    });
    QLocale::setDefault(QLocale(QLocale::German, QLocale::Germany));
    qputenv("MDGUI_MERMAID_RENDERER", QByteArray(MDGUI_FAKE_MERMAID));
    QTemporaryDir dir;
    const QString sourcePath = dir.filePath(QStringLiteral("source.md"));
    QVERIFY(writeBytes(sourcePath, "OriginalOnDisk"));
    QImage image(24, 24, QImage::Format_RGB32);
    image.fill(Qt::blue);
    QVERIFY(image.save(dir.filePath(QStringLiteral("ordinary.png"))));
    const QString source = QStringLiteral("# Заголовок\n\nFirst **жирный** and `inline`.\n\nSecond paragraph.\n\n"
        "- List paragraph.\n\n  List continuation.\n\n> Quote paragraph.\n\n"
        "| Key | Value |\n| --- | --- |\n| A | Б |\n\n"
        "```cpp\n// Русский комментарий\nint value = 42;\n```\n\n"
        "![Ordinary](ordinary.png)\n\n![](ordinary.png)\n\n"
        "[![Linked](ordinary.png)](https://example.org/)\n\n```mermaid\nA\n```\n");
    ExportService service(nullptr, pandoc);
    QSignalSpy finished(&service, &ExportService::finished);
    const QString baselinePath = dir.filePath(QStringLiteral("baseline.html"));
    QVERIFY(service.start(source, sourcePath, baselinePath, ExportService::Format::Html));
    QVERIFY(!finished.isEmpty() || finished.wait(15000));
    QVERIFY2(finished.first().at(0).toBool(), qPrintable(finished.first().at(1).toString()));
    const QString baseline = QString::fromUtf8(readBytes(baselinePath));
    finished.clear();
    ExportOptions options;
    options.paragraph.enabled = enabled;
    options.paragraph.alignment = static_cast<ParagraphOptions::Alignment>(alignment);
    options.paragraph.firstLineMm = 7.5;
    options.paragraph.beforePt = 3.5;
    options.paragraph.afterPt = 12;
    options.paragraph.lineSpacing = 1.6;
    const QString target = dir.filePath(QStringLiteral("Абзац ' #%.html"));
    QVERIFY(service.start(source, sourcePath, target, ExportService::Format::Html, options));
    QVERIFY(!finished.isEmpty() || finished.wait(15000));
    QVERIFY2(finished.first().at(0).toBool(), qPrintable(finished.first().at(1).toString()));
    const QString html = QString::fromUtf8(readBytes(target));
    const QString artifacts = qEnvironmentVariable("MDGUI_PARAGRAPH_ARTIFACTS");
    if (!artifacts.isEmpty()) {
        const QString artifact = QDir(artifacts).filePath(
            QString::fromLatin1(QTest::currentDataTag()) + QStringLiteral(".html"));
        QVERIFY(!QFileInfo::exists(artifact));
        QVERIFY(writeBytes(artifact, html.toUtf8()));
    }
    const QRegularExpression body(QStringLiteral("<body>[\\s\\S]*?</body>"));
    QVERIFY(body.match(html).hasMatch() && body.match(baseline).hasMatch());
    QString content = body.match(html).captured();
    const QRegularExpression wrapper(QStringLiteral("<div class=\"mdgui-paragraph\">\\s*(<p>[\\s\\S]*?</p>)\\s*</div>"));
    auto matches = wrapper.globalMatch(content);
    int count = 0;
    while (matches.hasNext()) {
        const auto match = matches.next();
        ++count;
        QVERIFY(match.captured(1).contains(QStringLiteral("First"))
            || match.captured(1).contains(QStringLiteral("Second")));
    }
    QCOMPARE(count, enabled ? 2 : 0);
    content.replace(wrapper, QStringLiteral("\\1"));
    const QRegularExpression betweenTags(QStringLiteral(">\\s+<"));
    content.replace(betweenTags, QStringLiteral("><"));
    QString expectedContent = body.match(baseline).captured();
    expectedContent.replace(betweenTags, QStringLiteral("><"));
    QCOMPARE(content, expectedContent);
    const QRegularExpression defaultStyle(QStringLiteral("<style>[\\s\\S]*?</style>"));
    QVERIFY(defaultStyle.match(html).hasMatch());
    QCOMPARE(defaultStyle.match(html).captured(), defaultStyle.match(baseline).captured());
    const QByteArray css = HtmlStyles::paragraphHeader(options.paragraph);
    if (enabled) {
        const QStringList alignments = {"left", "justify", "center", "right"};
        QVERIFY(css.contains(("text-align: " + alignments[alignment] + ";").toUtf8()));
        QVERIFY(css.contains("text-indent: 7.500mm;") && css.contains("margin-top: 3.500pt;"));
        QVERIFY(css.contains("margin-bottom: 12.000pt;") && css.contains("line-height: 1.600;"));
        const QRegularExpression style(QStringLiteral(
            "<style\\b[^>]*id=\"mdgui-paragraph-style\"[^>]*>[\\s\\S]*?</style>"));
        const auto captured = style.match(html);
        QVERIFY(captured.hasMatch());
        // Pandoc indents header includes; whitespace is not a CSS value change.
        QCOMPARE(captured.captured().simplified(), QString::fromUtf8(css).simplified());
    } else {
        QVERIFY(!html.contains(QStringLiteral("mdgui-paragraph")));
    }
    QVERIFY(html.contains(QStringLiteral("data:image/png;base64,")));
    QVERIFY(html.contains(QStringLiteral("data:image/svg+xml")));
    QVERIFY(!html.contains(QStringLiteral(".mdgui-export-")));
    QCOMPARE(readBytes(sourcePath), QByteArray("OriginalOnDisk"));
    QVERIFY(QDir(dir.path()).entryList({".mdgui-export-*"}, QDir::Dirs | QDir::Hidden).isEmpty());
}

void ParagraphTests::latexSettings()
{
    ParagraphOptions p;
    QVERIFY(LatexStyles::paragraphSettings(p).isEmpty());
    p.enabled = true;
    p.firstLineMm = 7.5;
    p.beforePt = 3.5;
    p.afterPt = 12;
    p.lineSpacing = 1.6;
    const QLocale locale = QLocale();
    const auto restore = qScopeGuard([&] { QLocale::setDefault(locale); });
    QLocale::setDefault(QLocale(QLocale::German, QLocale::Germany));
    const QStringList alignments = {"left", "justify", "center", "right"};
    for (int i = 0; i < 4; ++i) {
        p.alignment = static_cast<ParagraphOptions::Alignment>(i);
        QCOMPARE(LatexStyles::paragraphSettings(p), alignments[i].toUtf8() + "\t7.500\t3.500\t12.000\t1.600\n");
    }
    p.lineSpacing = std::numeric_limits<double>::quiet_NaN();
    QVERIFY(LatexStyles::paragraphSettings(p).isEmpty());
}

void ParagraphTests::realPdf_data()
{
    QTest::addColumn<int>("alignment");
    QTest::newRow("pdf-left") << 0;
    QTest::newRow("pdf-justify") << 1;
    QTest::newRow("pdf-center") << 2;
    QTest::newRow("pdf-right") << 3;
}

void ParagraphTests::pageIndentValidation()
{
    QTemporaryDir dir;
    const QString target = dir.filePath("previous.pdf");
    QVERIFY(writeBytes(target, "previous"));
    ExportService service(nullptr, QStringLiteral("/missing-pandoc"), QStringLiteral("xelatex"));
    QSignalSpy started(&service, &ExportService::started);
    ExportOptions options;
    options.overwrite = true;
    options.paragraph.enabled = true;
    options.page.paper = PageOptions::Paper::Custom;
    options.page.widthMm = 70;
    for (const auto format : {ExportService::Format::Pdf, ExportService::Format::Html, ExportService::Format::Odt}) {
        for (const double indent : {20.0, 30.0}) {
            options.paragraph.firstLineMm = indent;
            QString error;
            QVERIFY(!service.start("Source", {}, target, format, options, &error));
            QVERIFY(error.contains(QStringLiteral("первой строки")));
        }
    }
    QVERIFY(started.isEmpty() && !service.isBusy());
    QCOMPARE(readBytes(target), QByteArray("previous"));
    QVERIFY(QDir(dir.path()).entryList({".mdgui-export-*"}, QDir::Dirs | QDir::Hidden).isEmpty());
}

void ParagraphTests::realPdf()
{
    QFETCH(int, alignment);
    const QString pandoc = QStandardPaths::findExecutable("pandoc");
    const QString xelatex = QStandardPaths::findExecutable("xelatex");
    const QString textTool = QStandardPaths::findExecutable("pdftotext");
    const QString infoTool = QStandardPaths::findExecutable("pdfinfo");
    if (pandoc.isEmpty() || xelatex.isEmpty() || textTool.isEmpty() || infoTool.isEmpty()) {
        QSKIP("Pandoc, XeLaTeX and Poppler are required");
    }
    const QByteArray renderer = qgetenv("MDGUI_MERMAID_RENDERER");
    const bool rendererSet = qEnvironmentVariableIsSet("MDGUI_MERMAID_RENDERER");
    const auto restore = qScopeGuard([&] {
        if (rendererSet) { qputenv("MDGUI_MERMAID_RENDERER", renderer); }
        else { qunsetenv("MDGUI_MERMAID_RENDERER"); }
    });
    qputenv("MDGUI_MERMAID_RENDERER", QByteArray(MDGUI_FAKE_MERMAID));
    QTemporaryDir dir;
    const QString sourcePath = dir.filePath("source.md");
    QVERIFY(writeBytes(sourcePath, "OriginalOnDisk"));
    QImage ordinary(24, 24, QImage::Format_RGB32);
    ordinary.fill(Qt::blue);
    QVERIFY(ordinary.save(dir.filePath("ordinary.png")));
    const QString source = QStringLiteral("# Заголовок\n\nFirstMarker Первый абзац.\n\n"
        "SecondMarker Вторая строка.  \nNextLineMarker Продолжение.\n\n"
        "ThirdMarker Третий абзац.\n\n- ListMarker пункт\n\n> QuoteMarker цитата\n\n"
        "| TableMarker | Value |\n| --- | --- |\n| A | Б |\n\n"
        "```cpp\n// CodeMarker Русский комментарий\nint value = 42;\n```\n\n"
        "```mermaid\nA\n```\n\n![ImageMarker](ordinary.png)\n\nEndMarker Завершение.\n");
    ExportService service(nullptr, pandoc, xelatex);
    QSignalSpy finished(&service, &ExportService::finished);
    ExportOptions options;
    options.paragraph.enabled = true;
    options.paragraph.alignment = static_cast<ParagraphOptions::Alignment>(alignment);
    options.paragraph.firstLineMm = 7.5;
    options.paragraph.beforePt = 3.5;
    options.paragraph.afterPt = 12;
    options.paragraph.lineSpacing = 1.6;
    const QString target = dir.filePath("result.pdf");
    QVERIFY(service.start(source, sourcePath, target, ExportService::Format::Pdf, options));
    QVERIFY(!finished.isEmpty() || finished.wait(45000));
    QVERIFY2(finished.first().at(0).toBool(), qPrintable(finished.first().at(1).toString()));
    const auto boxes = wordBoxes(runTool(textTool, {"-bbox", target, "-"}));
    for (const auto& marker : {"FirstMarker", "SecondMarker", "NextLineMarker", "ThirdMarker",
                               "ListMarker", "QuoteMarker", "TableMarker", "CodeMarker", "EndMarker"}) {
        QVERIFY2(boxes.contains(marker), marker);
    }
    const double left = 25.0 / 25.4 * 72;
    const double right = 185.0 / 25.4 * 72;
    if (alignment == 0 || alignment == 1) {
        QVERIFY(qAbs(boxes["FirstMarker"].left() - left - 7.5 / 25.4 * 72) < 1);
        QVERIFY(qAbs(boxes["NextLineMarker"].left() - left) < 1);
    } else {
        QVERIFY(boxes["FirstMarker"].left() > left + 50);
        if (alignment == 3) { QVERIFY(boxes["FirstMarker"].left() > (left + right) / 2); }
    }
    const double lineGap = boxes["NextLineMarker"].top() - boxes["SecondMarker"].top();
    QVERIFY2(lineGap > 18 && lineGap < 25, qPrintable(QString::number(lineGap)));
    QVERIFY(boxes["ThirdMarker"].top() - boxes["NextLineMarker"].top() > lineGap + 10);
    QVERIFY(boxes["ListMarker"].left() < left + 30);
    QVERIFY(boxes["QuoteMarker"].left() < left + 40);
    const QString text = QString::fromUtf8(runTool(textTool, {"-raw", target, "-"}));
    QVERIFY(text.contains(QStringLiteral("Русский комментарий")) && text.contains(QStringLiteral("Диаграмма Mermaid 1")));
    const QString info = QString::fromUtf8(runTool(infoTool, {target}));
    const auto size = QRegularExpression("Page size:\\s+([0-9.]+) x ([0-9.]+) pts").match(info);
    QVERIFY(size.hasMatch());
    QVERIFY(qAbs(size.captured(1).toDouble() - 210.0 / 25.4 * 72) < 0.1);
    QVERIFY(qAbs(size.captured(2).toDouble() - 297.0 / 25.4 * 72) < 0.1);
    if (alignment == 0) {
        finished.clear();
        ExportOptions baselineOptions;
        baselineOptions.paragraph.enabled = true;
        baselineOptions.paragraph.lineSpacing = 1;
        baselineOptions.paragraph.afterPt = 0;
        const QString baselinePath = dir.filePath("baseline.pdf");
        QVERIFY(service.start(source, sourcePath, baselinePath, ExportService::Format::Pdf, baselineOptions));
        QVERIFY(!finished.isEmpty() || finished.wait(45000));
        QVERIFY2(finished.first().at(0).toBool(), qPrintable(finished.first().at(1).toString()));
        const auto baseline = wordBoxes(runTool(textTool, {"-bbox", baselinePath, "-"}));
        const double baselineLineGap = baseline["NextLineMarker"].top() - baseline["SecondMarker"].top();
        QVERIFY(qAbs(lineGap / baselineLineGap - 1.6) < 0.02);
        const double intervalDelta = (boxes["ThirdMarker"].top() - boxes["NextLineMarker"].top())
            - (baseline["ThirdMarker"].top() - baseline["NextLineMarker"].top())
            - (lineGap - baselineLineGap);
        // LaTeX pt = 1/72.27 inch; PDF coordinates use 1/72 inch.
        QVERIFY2(qAbs(intervalDelta - 15.5 * 72 / 72.27) < 0.5,
                 qPrintable(QString::number(intervalDelta)));
        for (const QString& marker : {QStringLiteral("ListMarker"), QStringLiteral("QuoteMarker"),
                                      QStringLiteral("TableMarker"), QStringLiteral("CodeMarker"),
                                      QStringLiteral("Диаграмма")}) {
            QVERIFY(baseline.contains(marker) && boxes.contains(marker));
            QVERIFY(qAbs(boxes[marker].left() - baseline[marker].left()) < 0.1);
            QVERIFY(qAbs(boxes[marker].width() - baseline[marker].width()) < 0.1);
            QVERIFY(qAbs(boxes[marker].height() - baseline[marker].height()) < 0.1);
        }
        QCOMPARE(text.simplified(), QString::fromUtf8(runTool(textTool, {"-raw", baselinePath, "-"})).simplified());
    }
    QCOMPARE(readBytes(sourcePath), QByteArray("OriginalOnDisk"));
    QVERIFY(QDir(dir.path()).entryList({".mdgui-export-*"}, QDir::Dirs | QDir::Hidden).isEmpty());
    const QString artifacts = qEnvironmentVariable("MDGUI_PARAGRAPH_ARTIFACTS");
    if (!artifacts.isEmpty()) {
        const QString artifact = QDir(artifacts).filePath(QString::fromLatin1(QTest::currentDataTag()) + ".pdf");
        QVERIFY(!QFileInfo::exists(artifact));
        QVERIFY(QFile::copy(target, artifact));
    }
}

void ParagraphTests::realPdfLongParagraph()
{
    const QString pandoc = QStandardPaths::findExecutable("pandoc");
    const QString xelatex = QStandardPaths::findExecutable("xelatex");
    const QString textTool = QStandardPaths::findExecutable("pdftotext");
    if (pandoc.isEmpty() || xelatex.isEmpty() || textTool.isEmpty()) {
        QSKIP("Pandoc, XeLaTeX and Poppler are required");
    }
    QTemporaryDir dir;
    ExportService service(nullptr, pandoc, xelatex);
    QSignalSpy finished(&service, &ExportService::finished);
    ExportOptions options;
    options.paragraph.enabled = true;
    options.paragraph.lineSpacing = 1.6;
    const QString source = QStringLiteral("# Начало\n\nLongStart ")
        + QStringLiteral("Строка длинного обычного абзаца без принудительных переносов. ").repeated(180)
        + QStringLiteral(" LongEnd\n\nLiteral \\input{missing-file} не исполняется.\n");
    const QString target = dir.filePath("long.pdf");
    QVERIFY(service.start(source, {}, target, ExportService::Format::Pdf, options));
    QVERIFY(!finished.isEmpty() || finished.wait(45000));
    QVERIFY2(finished.first().at(0).toBool(), qPrintable(finished.first().at(1).toString()));
    const QString text = QString::fromUtf8(runTool(textTool, {"-raw", target, "-"}));
    QVERIFY(text.contains("LongStart") && text.contains("LongEnd"));
    QVERIFY(text.contains(QStringLiteral("missing-file")) && text.contains(QStringLiteral("не исполняется")));
    QVERIFY(text.count(QChar('\f')) >= 2);
    const QString artifacts = qEnvironmentVariable("MDGUI_PARAGRAPH_ARTIFACTS");
    if (!artifacts.isEmpty()) {
        const QString artifact = QDir(artifacts).filePath("pdf-long.pdf");
        QVERIFY(!QFileInfo::exists(artifact));
        QVERIFY(QFile::copy(target, artifact));
    }
}

void ParagraphTests::realOdt_data()
{
    QTest::addColumn<int>("alignment");
    QTest::addColumn<bool>("enabled");
    QTest::newRow("odt-disabled") << 0 << false;
    QTest::newRow("odt-left") << 0 << true;
    QTest::newRow("odt-justify") << 1 << true;
    QTest::newRow("odt-center") << 2 << true;
    QTest::newRow("odt-right") << 3 << true;
}

void ParagraphTests::realOdt()
{
    QFETCH(int, alignment);
    QFETCH(bool, enabled);
    const QString pandoc = QStandardPaths::findExecutable("pandoc");
    if (pandoc.isEmpty()) { QSKIP("Pandoc is required"); }
    const QLocale locale;
    const QByteArray renderer = qgetenv("MDGUI_MERMAID_RENDERER");
    const bool rendererSet = qEnvironmentVariableIsSet("MDGUI_MERMAID_RENDERER");
    const auto restore = qScopeGuard([&] {
        QLocale::setDefault(locale);
        if (rendererSet) { qputenv("MDGUI_MERMAID_RENDERER", renderer); }
        else { qunsetenv("MDGUI_MERMAID_RENDERER"); }
    });
    QLocale::setDefault(QLocale(QLocale::German, QLocale::Germany));
    qputenv("MDGUI_MERMAID_RENDERER", QByteArray(MDGUI_FAKE_MERMAID));
    QTemporaryDir dir;
    const QString sourcePath = dir.filePath("source.md");
    QVERIFY(writeBytes(sourcePath, "OriginalOnDisk"));
    QImage image(24, 24, QImage::Format_RGB32);
    image.fill(Qt::blue);
    QVERIFY(image.save(dir.filePath("ordinary.png")));
    const QString source = QStringLiteral("# Заголовок\n\nFirstMarker **жирный** and `inline`.\n\n"
        "SecondMarker Вторая строка.  \nNextLineMarker Продолжение.\n\nThirdMarker Третий абзац.\n\n"
        "- ListMarker пункт\n\n  ListContinuation продолжение\n\n> QuoteMarker цитата\n\n"
        "| TableMarker | Value |\n| --- | --- |\n| A | Б |\n\n"
        "```cpp\n// CodeMarker Русский комментарий\nint value = 42;\n```\n\n"
        "![Ordinary](ordinary.png)\n\n[![Linked](ordinary.png)](https://example.org/)\n\n"
        "```mermaid\nA\n```\n\nEndMarker Завершение.\n");
    ExportService service(nullptr, pandoc);
    QSignalSpy finished(&service, &ExportService::finished);
    const QString baselinePath = dir.filePath("baseline.odt");
    QVERIFY(service.start(source, sourcePath, baselinePath, ExportService::Format::Odt));
    QVERIFY(!finished.isEmpty() || finished.wait(15000));
    QVERIFY2(finished.first().at(0).toBool(), qPrintable(finished.first().at(1).toString()));
    finished.clear();
    ExportOptions options;
    options.paragraph.enabled = enabled;
    options.paragraph.alignment = static_cast<ParagraphOptions::Alignment>(alignment);
    options.paragraph.firstLineMm = 7.5;
    options.paragraph.beforePt = 3.5;
    options.paragraph.afterPt = 12;
    options.paragraph.lineSpacing = 1.6;
    const QString target = dir.filePath(QStringLiteral("Абзац ' #%.odt"));
    QVERIFY(service.start(source, sourcePath, target, ExportService::Format::Odt, options));
    QVERIFY(!finished.isEmpty() || finished.wait(15000));
    QVERIFY2(finished.first().at(0).toBool(), qPrintable(finished.first().at(1).toString()));
    const auto baselineEntries = zipEntries(baselinePath);
    const auto entries = zipEntries(target);
    QVERIFY(!entries.isEmpty());
    QCOMPARE(entries.keys(), baselineEntries.keys());
    for (auto it = entries.cbegin(); it != entries.cend(); ++it) {
        if (it.key() != "content.xml" && it.key() != "styles.xml" && it.key() != "meta.xml") {
            QCOMPARE(it.value(), baselineEntries[it.key()]);
        }
    }
    QDomDocument content, baselineContent, styles, baselineStyles;
    QVERIFY(parseDom(content, entries["content.xml"]) && parseDom(baselineContent, baselineEntries["content.xml"]));
    QVERIFY(parseDom(styles, entries["styles.xml"]) && parseDom(baselineStyles, baselineEntries["styles.xml"]));
    const auto paragraphs = content.elementsByTagNameNS(textNs, QStringLiteral("p"));
    const auto baselineParagraphs = baselineContent.elementsByTagNameNS(textNs, QStringLiteral("p"));
    QCOMPARE(paragraphs.size(), baselineParagraphs.size());
    int marked = 0;
    for (int index = 0; index < paragraphs.size(); ++index) {
        auto paragraph = paragraphs.at(index).toElement();
        const auto baseline = baselineParagraphs.at(index).toElement();
        if (paragraph.attributeNS(textNs, QStringLiteral("style-name")) == QStringLiteral("MDGUIBodyParagraph")) {
            ++marked;
            QVERIFY(paragraph.parentNode().toElement().namespaceURI() == officeNs
                && paragraph.parentNode().toElement().localName() == QStringLiteral("text"));
            QVERIFY(paragraph.text().startsWith("FirstMarker") || paragraph.text().startsWith("SecondMarker")
                || paragraph.text().startsWith("ThirdMarker") || paragraph.text().startsWith("EndMarker"));
            paragraph.setAttributeNS(textNs, QStringLiteral("text:style-name"),
                baseline.attributeNS(textNs, QStringLiteral("style-name")));
        }
        QCOMPARE(nodeBytes(paragraph), nodeBytes(baseline));
    }
    QCOMPARE(marked, enabled ? 4 : 0);
    QCOMPARE(nodeBytes(content.elementsByTagNameNS(officeNs, QStringLiteral("body")).at(0)),
             nodeBytes(baselineContent.elementsByTagNameNS(officeNs, QStringLiteral("body")).at(0)));
    QDomElement bodyStyle;
    const auto named = styles.elementsByTagNameNS(styleNs, QStringLiteral("style"));
    for (int index = 0; index < named.size(); ++index) {
        const auto element = named.at(index).toElement();
        if (element.attributeNS(styleNs, QStringLiteral("name")) == QStringLiteral("MDGUIBodyParagraph")) {
            QVERIFY(bodyStyle.isNull());
            bodyStyle = element;
        }
    }
    QCOMPARE(!bodyStyle.isNull(), enabled);
    if (enabled) {
        const auto properties = bodyStyle.elementsByTagNameNS(styleNs, QStringLiteral("paragraph-properties")).at(0).toElement();
        const QStringList alignments = {"left", "justify", "center", "right"};
        QCOMPARE(properties.attributeNS(foNs, QStringLiteral("text-align")), alignments[alignment]);
        QCOMPARE(properties.attributeNS(foNs, QStringLiteral("text-indent")), QStringLiteral("7.500mm"));
        QCOMPARE(properties.attributeNS(foNs, QStringLiteral("margin-top")), QStringLiteral("3.500pt"));
        QCOMPARE(properties.attributeNS(foNs, QStringLiteral("margin-bottom")), QStringLiteral("12.000pt"));
        QCOMPARE(properties.attributeNS(foNs, QStringLiteral("line-height")), QStringLiteral("160.000%"));
        QCOMPARE(properties.attributeNS(foNs, QStringLiteral("keep-together")), QStringLiteral("auto"));
        QCOMPARE(properties.attributeNS(foNs, QStringLiteral("keep-with-next")), QStringLiteral("auto"));
        bodyStyle.parentNode().removeChild(bodyStyle);
    }
    QCOMPARE(styles.toByteArray(-1), baselineStyles.toByteArray(-1));
    QVERIFY(OdtStyles::apply(target, options.page, 1, [] { return false; }, options.paragraph).isEmpty());
    QCOMPARE(zipEntries(target), entries); // Idempotent; content/resources stay byte-identical.
    QCOMPARE(readBytes(sourcePath), QByteArray("OriginalOnDisk"));
    QVERIFY(QDir(dir.path()).entryList({".mdgui-export-*"}, QDir::Dirs | QDir::Hidden).isEmpty());
    const QString artifacts = qEnvironmentVariable("MDGUI_PARAGRAPH_ARTIFACTS");
    if (!artifacts.isEmpty()) {
        QVERIFY(QFile::copy(target, QDir(artifacts).filePath(QString::fromLatin1(QTest::currentDataTag()) + ".odt")));
        if (enabled && alignment == 0) {
            QVERIFY(QFile::copy(baselinePath, QDir(artifacts).filePath("odt-baseline.odt")));
        }
    }
}

void ParagraphTests::realOdtLongParagraph()
{
    const QString pandoc = QStandardPaths::findExecutable("pandoc");
    if (pandoc.isEmpty()) { QSKIP("Pandoc is required"); }
    QTemporaryDir dir;
    ExportService service(nullptr, pandoc);
    QSignalSpy finished(&service, &ExportService::finished);
    ExportOptions options;
    options.paragraph.enabled = true;
    options.paragraph.lineSpacing = 1.6;
    const QString source = QStringLiteral("# Начало\n\nLongStart ")
        + QStringLiteral("Строка длинного обычного абзаца без принудительных переносов. ").repeated(180)
        + QStringLiteral(" LongEnd\n\nEndMarker Завершение.\n");
    const QString target = dir.filePath("long.odt");
    QVERIFY(service.start(source, {}, target, ExportService::Format::Odt, options));
    QVERIFY(!finished.isEmpty() || finished.wait(15000));
    QVERIFY2(finished.first().at(0).toBool(), qPrintable(finished.first().at(1).toString()));
    QDomDocument content;
    QVERIFY(parseDom(content, zipEntries(target)["content.xml"]));
    const auto paragraphs = content.elementsByTagNameNS(textNs, QStringLiteral("p"));
    QCOMPARE(paragraphs.size(), 2);
    QVERIFY(paragraphs.at(0).toElement().text().startsWith("LongStart"));
    QVERIFY(paragraphs.at(0).toElement().text().endsWith("LongEnd"));
    const QString artifacts = qEnvironmentVariable("MDGUI_PARAGRAPH_ARTIFACTS");
    if (!artifacts.isEmpty()) { QVERIFY(QFile::copy(target, QDir(artifacts).filePath("odt-long.odt"))); }
}

void ParagraphTests::profileFromDialog_data()
{
    QTest::addColumn<ExportService::Format>("format");
    QTest::newRow("odt") << ExportService::Format::Odt;
    QTest::newRow("epub") << ExportService::Format::Epub;
}

void ParagraphTests::profileFromDialog()
{
    QFETCH(ExportService::Format, format);
    const bool nativeDialogs = qApp->testAttribute(Qt::AA_DontUseNativeDialogs);
    const auto restore = qScopeGuard([&] { qApp->setAttribute(Qt::AA_DontUseNativeDialogs, nativeDialogs); });
    qApp->setAttribute(Qt::AA_DontUseNativeDialogs, true);
    QTemporaryDir dir;
    QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
    MainWindow window(settings);
    if (!window.exportService()->isAvailable(format)) { QSKIP("Pandoc is required"); }
    window.show();
    window.session()->document()->setPlainText(QStringLiteral("# Заголовок\n\nUnsavedMarker Несохранённый текст.\n"));
    window.session()->document()->setModified(true);
    settings.setValue(QStringLiteral("export/format"), static_cast<int>(format));
    settings.setValue(QStringLiteral("export/directory"), dir.path());
    const QString target = dir.filePath("dialog." + ExportService::extension(format));
    QSignalSpy finished(window.exportService(), &ExportService::finished);
    QElapsedTimer elapsed;
    elapsed.start();
    bool inspected = false, timedOut = false, sawWarning = false;
    QTimer responder;
    responder.setInterval(20);
    connect(&responder, &QTimer::timeout, this, [&] {
        auto* modal = qApp->activeModalWidget();
        if (elapsed.elapsed() > 15000) {
            timedOut = true;
            if (auto* dialog = qobject_cast<QDialog*>(modal)) { dialog->reject(); }
            window.exportService()->cancel();
        } else if (auto* warning = qobject_cast<QMessageBox*>(modal)) {
            sawWarning = warning->objectName() == QStringLiteral("exportWarnings")
                && warning->detailedText().contains(QStringLiteral("рекомендательны"));
            warning->accept();
        } else if (auto* file = qobject_cast<QFileDialog*>(modal)) {
            file->selectFile(target);
            QMetaObject::invokeMethod(file, "accept", Qt::QueuedConnection);
        } else if (auto* dialog = window.findChild<QDialog*>(QStringLiteral("exportOptions"))) {
            auto* tabs = dialog->findChild<QTabWidget*>(QStringLiteral("exportTabs"));
            if (!tabs || tabs->count() != 5) { dialog->reject(); return; }
            auto* panel = static_cast<ExportParagraphWidget*>(tabs->widget(2));
            ParagraphOptions paragraph;
            paragraph.enabled = true;
            paragraph.alignment = ParagraphOptions::Alignment::Right;
            paragraph.firstLineMm = 7.5;
            paragraph.lineSpacing = 1.6;
            panel->setOptions(paragraph);
            inspected = panel->findChild<QCheckBox*>(QStringLiteral("exportParagraphEnabled"))->isEnabled();
            dialog->accept();
        }
    });
    responder.start();
    window.findChild<QAction*>(QStringLiteral("exportAction"))->trigger();
    QVERIFY(!finished.isEmpty() || finished.wait(15000));
    responder.stop();
    QVERIFY(!timedOut && inspected);
    QVERIFY2(finished.first().at(0).toBool(), qPrintable(finished.first().at(1).toString()));
    const auto entries = zipEntries(target);
    if (format == ExportService::Format::Odt) {
        QVERIFY(entries["content.xml"].contains("UnsavedMarker") && entries["content.xml"].contains("MDGUIBodyParagraph"));
        QVERIFY(entries["styles.xml"].contains("7.500mm") && entries["styles.xml"].contains("160.000%"));
        QVERIFY(entries["styles.xml"].contains("fo:text-align=\"right\""));
    } else {
        QByteArray chapters;
        for (auto it = entries.cbegin(); it != entries.cend(); ++it) {
            if (it.key().startsWith("EPUB/text/") && it.key().endsWith(".xhtml")) { chapters += it.value(); }
        }
        QVERIFY(chapters.contains("UnsavedMarker") && chapters.contains("mdgui-paragraph"));
        QVERIFY(chapters.contains("text-align: right;") && chapters.contains("text-indent: 7.500mm;"));
        QVERIFY(sawWarning);
        QCOMPARE(window.exportService()->warnings().size(), 1);
    }
    QVERIFY(settings.value(QStringLiteral("export/paragraph/enabled")).toBool());
    QCOMPARE(settings.value(QStringLiteral("export/paragraph/firstLineMm")).toDouble(), 7.5);
    QVERIFY(window.session()->isModified());
    QVERIFY(window.session()->sourceText().contains("UnsavedMarker"));
}

void ParagraphTests::epubHeader()
{
    ParagraphOptions p;
    QVERIFY(HtmlStyles::epubParagraphHeader(p).isEmpty());
    p.enabled = true;
    p.firstLineMm = 7.5;
    p.beforePt = 3.5;
    p.afterPt = 12;
    p.lineSpacing = 1.6;
    const QLocale locale;
    const auto restore = qScopeGuard([&] { QLocale::setDefault(locale); });
    QLocale::setDefault(QLocale(QLocale::German, QLocale::Germany));
    for (int alignment = 0; alignment < 4; ++alignment) {
        p.alignment = static_cast<ParagraphOptions::Alignment>(alignment);
        const QByteArray css = HtmlStyles::epubParagraphHeader(p);
        QCOMPARE(css, HtmlStyles::paragraphHeader(p).replace("body > div", "div"));
        QVERIFY(css.contains("text-indent: 7.500mm;") && css.contains("line-height: 1.600;"));
        QVERIFY(!css.contains("@page") && !css.contains("!important") && !css.contains("body >"));
    }
    p.firstLineMm = 30;
    p.beforePt = 72;
    p.afterPt = 72;
    p.lineSpacing = 3;
    QVERIFY(HtmlStyles::epubParagraphHeader(p).contains("line-height: 3.000;"));
    p.firstLineMm = std::numeric_limits<double>::quiet_NaN();
    QVERIFY(HtmlStyles::epubParagraphHeader(p).isEmpty());
}

void ParagraphTests::realEpub_data()
{
    QTest::addColumn<int>("alignment");
    QTest::addColumn<bool>("enabled");
    QTest::newRow("epub-disabled") << 0 << false;
    QTest::newRow("epub-left") << 0 << true;
    QTest::newRow("epub-justify") << 1 << true;
    QTest::newRow("epub-center") << 2 << true;
    QTest::newRow("epub-right") << 3 << true;
}

void ParagraphTests::realEpub()
{
    QFETCH(int, alignment);
    QFETCH(bool, enabled);
    const QString pandoc = QStandardPaths::findExecutable("pandoc");
    if (pandoc.isEmpty()) { QSKIP("Pandoc is required"); }
    const QLocale locale;
    const QByteArray renderer = qgetenv("MDGUI_MERMAID_RENDERER");
    const bool rendererSet = qEnvironmentVariableIsSet("MDGUI_MERMAID_RENDERER");
    const auto restore = qScopeGuard([&] {
        QLocale::setDefault(locale);
        if (rendererSet) { qputenv("MDGUI_MERMAID_RENDERER", renderer); }
        else { qunsetenv("MDGUI_MERMAID_RENDERER"); }
    });
    QLocale::setDefault(QLocale(QLocale::German, QLocale::Germany));
    qputenv("MDGUI_MERMAID_RENDERER", QByteArray(MDGUI_FAKE_MERMAID));
    QTemporaryDir dir;
    const QString sourcePath = dir.filePath("source.md");
    QVERIFY(writeBytes(sourcePath, "OriginalOnDisk"));
    QImage image(24, 24, QImage::Format_RGB32);
    image.fill(Qt::blue);
    QVERIFY(image.save(dir.filePath("ordinary.png")));
    const QString source = QStringLiteral("# Первая глава\n\nFirstMarker **жирный** and `inline`.\n\n"
        "SecondMarker Вторая строка.  \nNextLineMarker Продолжение.\n\n"
        "- ListMarker пункт\n\n  ListContinuation продолжение\n\n> QuoteMarker цитата\n\n"
        "| TableMarker | Value |\n| --- | --- |\n| A | Б |\n\n"
        "```cpp\n// CodeMarker Русский комментарий\nint value = 42;\n```\n\n"
        "![Ordinary](ordinary.png)\n\n[![Linked](ordinary.png)](https://example.org/)\n\n"
        "```mermaid\nWIDE\n```\n\n> ```mermaid\n> A\n> ```\n\n"
        "# Вторая глава\n\nLongStart ")
        + QStringLiteral("Строка длинного абзаца без принудительных переносов. ").repeated(180)
        + QStringLiteral(" LongEnd\n\n*Диаграмма Mermaid 1*\n\nEndMarker Завершение.\n");
    ExportService service(nullptr, pandoc);
    QSignalSpy finished(&service, &ExportService::finished);
    const QString baselinePath = dir.filePath("baseline.epub");
    QVERIFY(service.start(source, sourcePath, baselinePath, ExportService::Format::Epub));
    QVERIFY(!finished.isEmpty() || finished.wait(15000));
    QVERIFY2(finished.first().at(0).toBool(), qPrintable(finished.first().at(1).toString()));
    const int baselineWarnings = service.warnings().size();
    finished.clear();
    ExportOptions options;
    options.paragraph.enabled = enabled;
    options.paragraph.alignment = static_cast<ParagraphOptions::Alignment>(alignment);
    options.paragraph.firstLineMm = 7.5;
    options.paragraph.beforePt = 3.5;
    options.paragraph.afterPt = 12;
    options.paragraph.lineSpacing = 1.6;
    // Even invalid stored paper settings must not influence a reflowable book.
    options.page.paper = PageOptions::Paper::Custom;
    options.page.widthMm = 70;
    options.page.leftMm = 1000;
    const QString target = dir.filePath(QStringLiteral("Книга ' #%.epub"));
    QVERIFY(service.start(source, sourcePath, target, ExportService::Format::Epub, options));
    QVERIFY(!finished.isEmpty() || finished.wait(15000));
    QVERIFY2(finished.first().at(0).toBool(), qPrintable(finished.first().at(1).toString()));
    QCOMPARE(service.warnings().size(), baselineWarnings + (enabled ? 1 : 0));
    if (enabled) { QVERIFY(service.warnings().last().contains(QStringLiteral("рекомендательны"))); }
    const auto entries = zipEntries(target);
    const auto baseline = zipEntries(baselinePath);
    QVERIFY(!entries.isEmpty());
    QCOMPARE(entries.keys(), baseline.keys());
    const QString htmlNs = QStringLiteral("http://www.w3.org/1999/xhtml");
    int chapters = 0, marked = 0, markedChapters = 0, figures = 0;
    QByteArray bodies;
    for (auto it = entries.cbegin(); it != entries.cend(); ++it) {
        if (it.key().endsWith(".css") || it.key().startsWith("EPUB/media/")) {
            QCOMPARE(it.value(), baseline[it.key()]);
        }
        if (!it.key().startsWith("EPUB/text/") || !it.key().endsWith(".xhtml")) { continue; }
        ++chapters;
        QDomDocument chapter, original;
        QVERIFY(parseDom(chapter, it.value()) && parseDom(original, baseline[it.key()]));
        const auto styleNodes = chapter.elementsByTagNameNS(htmlNs, QStringLiteral("style"));
        int profileHeaders = 0;
        for (int index = 0; index < styleNodes.size(); ++index) {
            const auto style = styleNodes.at(index).toElement();
            if (style.attribute(QStringLiteral("id")) == QStringLiteral("mdgui-paragraph-style")) {
                ++profileHeaders;
                const auto css = HtmlStyles::epubParagraphHeader(options.paragraph);
                const auto start = css.indexOf('\n') + 1;
                const auto end = css.lastIndexOf("</style>");
                QCOMPARE(style.text().simplified(), QString::fromUtf8(css.mid(start, end - start)).simplified());
            }
        }
        QCOMPARE(profileHeaders, enabled ? 1 : 0);
        QVERIFY(!it.value().contains("@page") && !it.value().contains("mdgui-print-page"));
        const auto body = chapter.elementsByTagNameNS(htmlNs, QStringLiteral("body")).at(0);
        const auto divs = chapter.elementsByTagNameNS(htmlNs, QStringLiteral("div"));
        int chapterMarked = 0;
        for (int index = divs.size() - 1; index >= 0; --index) {
            auto element = divs.at(index).toElement();
            const QString classes = element.attribute(QStringLiteral("class"));
            if (classes.split(QLatin1Char(' ')).contains(QStringLiteral("mdgui-diagram"))) { ++figures; }
            if (classes != QStringLiteral("mdgui-paragraph")) { continue; }
            ++chapterMarked;
            const auto paragraph = element.firstChildElement();
            QCOMPARE(paragraph.localName(), QStringLiteral("p"));
            QVERIFY(paragraph.text().startsWith("FirstMarker") || paragraph.text().startsWith("SecondMarker")
                || paragraph.text().startsWith("LongStart") || paragraph.text().startsWith("EndMarker")
                || paragraph.text() == QStringLiteral("Диаграмма Mermaid 1"));
            auto parent = element.parentNode();
            while (!element.firstChild().isNull()) { parent.insertBefore(element.firstChild(), element); }
            parent.removeChild(element);
        }
        marked += chapterMarked;
        markedChapters += chapterMarked > 0 ? 1 : 0;
        QCOMPARE(nodeBytes(body), nodeBytes(original.elementsByTagNameNS(htmlNs, QStringLiteral("body")).at(0)));
        bodies += nodeBytes(body);
    }
    QVERIFY(chapters >= 2 && figures > 2); // A split wide diagram and a nested diagram.
    QCOMPARE(marked, enabled ? 5 : 0);
    QCOMPARE(markedChapters, enabled ? 2 : 0);
    QVERIFY(bodies.contains("LongStart") && bodies.contains("LongEnd"));
    QVERIFY(bodies.contains(QStringLiteral("Русский комментарий").toUtf8()));
    QCOMPARE(readBytes(sourcePath), QByteArray("OriginalOnDisk"));
    QVERIFY(QDir(dir.path()).entryList({".mdgui-export-*"}, QDir::Dirs | QDir::Hidden).isEmpty());
    const QString artifacts = qEnvironmentVariable("MDGUI_PARAGRAPH_ARTIFACTS");
    if (!artifacts.isEmpty()) {
        QVERIFY(QFile::copy(target, QDir(artifacts).filePath(QString::fromLatin1(QTest::currentDataTag()) + ".epub")));
        if (enabled && alignment == 0) { QVERIFY(QFile::copy(baselinePath, QDir(artifacts).filePath("epub-baseline.epub"))); }
    }
}

void ParagraphTests::epubManifestFailures_data()
{
    QTest::addColumn<int>("failure");
    const QStringList names = {"missing-width", "invalid-width", "nonfinite-width", "duplicate-url",
                              "changed-caption", "too-large", "wrong-writer", "missing-manifest"};
    for (int index = 0; index < names.size(); ++index) { QTest::newRow(qPrintable(names[index])) << index; }
}

void ParagraphTests::epubManifestFailures()
{
    QFETCH(int, failure);
    const QString pandoc = QStandardPaths::findExecutable("pandoc");
    if (pandoc.isEmpty()) { QSKIP("Pandoc is required"); }
    ExportService initializeResources(nullptr, pandoc);
    QTemporaryDir dir;
    const QString filter = dir.filePath("epub_paragraphs.lua");
    QVERIFY(QFile::copy(QStringLiteral(":/export/epub_paragraphs.lua"), filter));
    QImage image(24, 24, QImage::Format_RGB32);
    image.fill(Qt::blue);
    QVERIFY(image.save(dir.filePath("image.png")));
    QByteArray manifest("image.png\tCaption\t24\n");
    switch (failure) {
    case 0: manifest = "image.png\tCaption\n"; break;
    case 1: manifest = "image.png\tCaption\t0\n"; break;
    case 2: manifest = "image.png\tCaption\tinf\n"; break;
    case 3: manifest += manifest; break;
    case 4: manifest = "image.png\tChanged\t24\n"; break;
    case 5: manifest = QByteArray(1024 * 1024 + 1, 'x'); break;
    }
    if (failure != 7) { QVERIFY(writeBytes(dir.filePath("diagram-figures.tsv"), manifest)); }
    QVERIFY(writeBytes(dir.filePath("source.md"), "![Diagram](image.png)\n\n*Caption*\n\nOrdinary.\n"));
    QProcess process;
    process.setWorkingDirectory(dir.path());
    process.start(pandoc, {"--from=gfm", failure == 6 ? "--to=html" : "--to=epub",
                           "--lua-filter=" + filter, "--output=result.epub", "source.md"});
    QVERIFY(process.waitForFinished(15000));
    QVERIFY2(process.exitCode() != 0, process.readAllStandardError().constData());
}

void ParagraphTests::epubFailurePreservesTarget()
{
    const QString pandoc = QStandardPaths::findExecutable("pandoc");
    if (pandoc.isEmpty()) { QSKIP("Pandoc is required"); }
    const QByteArray renderer = qgetenv("MDGUI_MERMAID_RENDERER");
    const bool rendererSet = qEnvironmentVariableIsSet("MDGUI_MERMAID_RENDERER");
    const auto restore = qScopeGuard([&] {
        if (rendererSet) { qputenv("MDGUI_MERMAID_RENDERER", renderer); }
        else { qunsetenv("MDGUI_MERMAID_RENDERER"); }
    });
    qputenv("MDGUI_MERMAID_RENDERER", QByteArray(MDGUI_FAKE_MERMAID));
    QTemporaryDir dir;
    const QString target = dir.filePath("previous.epub");
    QVERIFY(writeBytes(target, "previous book"));
    ExportService service(nullptr, pandoc);
    QSignalSpy finished(&service, &ExportService::finished);
    ExportOptions options;
    options.overwrite = true;
    options.paragraph.enabled = true;
    QVERIFY(service.start("```mermaid\nFAIL\n```\n", {}, target, ExportService::Format::Epub, options));
    QVERIFY(!finished.isEmpty() || finished.wait(15000));
    QVERIFY(!finished.first().at(0).toBool());
    QCOMPARE(readBytes(target), QByteArray("previous book"));
    finished.clear();
    QVERIFY(service.start("```mermaid\nSLOW\n```\n", {}, target, ExportService::Format::Epub, options));
    QTimer::singleShot(50, &service, &ExportService::cancel);
    QVERIFY(!finished.isEmpty() || finished.wait(15000));
    QVERIFY(!finished.first().at(0).toBool() && service.wasCancelled());
    QCOMPARE(readBytes(target), QByteArray("previous book"));
    QVERIFY(QDir(dir.path()).entryList({".mdgui-export-*"}, QDir::Dirs | QDir::Hidden).isEmpty());
}

QTEST_MAIN(ParagraphTests)
#include "paragraph_tests.moc"
