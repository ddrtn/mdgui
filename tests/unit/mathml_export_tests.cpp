#include "app/main_window.h"
#include "document/document_session.h"
#include "document/markdown_math.h"
#include "export/export_preparation.h"
#include "export/export_service.h"
#include "export/mathml_export.h"
#include <QDialogButtonBox>

#include <QAction>
#include <QApplication>
#include <QBuffer>
#include <QCheckBox>
#include <QComboBox>
#include <QCryptographicHash>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QMessageBox>
#include <QPushButton>
#include <QScopeGuard>
#include <QSettings>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QTextDocument>
#include <QTimer>
#include <QXmlStreamReader>
#include <zip.h>

namespace {
QByteArray read(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

bool write(const QString& path, const QByteArray& bytes)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
}

QByteArray entry(const QString& path, const char* name)
{
    int error = 0;
    auto* archive = zip_open(QFile::encodeName(path).constData(), ZIP_RDONLY, &error);
    if (!archive) { return {}; }
    const auto close = qScopeGuard([&] { zip_discard(archive); });
    zip_stat_t info;
    if (zip_stat(archive, name, 0, &info) != 0 || info.size > 16 * 1024 * 1024) { return {}; }
    auto* file = zip_fopen(archive, name, 0);
    if (!file) { return {}; }
    const auto closeFile = qScopeGuard([&] { zip_fclose(file); });
    QByteArray bytes(static_cast<qsizetype>(info.size), '\0');
    return zip_fread(file, bytes.data(), info.size) == static_cast<zip_int64_t>(info.size) ? bytes : QByteArray();
}

bool package(const QString& path, const QMap<QByteArray, QByteArray>& entries)
{
    int error = 0;
    auto* archive = zip_open(QFile::encodeName(path).constData(), ZIP_CREATE | ZIP_TRUNCATE, &error);
    if (!archive) { return false; }
    for (auto it = entries.cbegin(); it != entries.cend(); ++it) {
        auto* source = zip_source_buffer(archive, it.value().constData(),
                                         static_cast<zip_uint64_t>(it.value().size()), 0);
        if (!source || zip_file_add(archive, it.key().constData(), source, 0) < 0) {
            if (source) { zip_source_free(source); }
            zip_discard(archive); return false;
        }
    }
    if (zip_close(archive) != 0) { zip_discard(archive); return false; }
    return true;
}

QByteArray png()
{
    QImage image(32, 16, QImage::Format_RGB32);
    image.fill(Qt::green);
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG");
    return bytes;
}


MathmlFormula formula()
{
    return {"mdgui-math-abc-1", "formula-01", "x^2",
        QCryptographicHash::hash(png(), QCryptographicHash::Sha256), false};
}
QByteArray wrapper(bool native = true, bool epub = false)
{
    return QByteArray("<!--mdgui-math-abc-1-begin--><span id=\"mdgui-formula-01\" data-mdgui-mode=\"")
        + (native ? "mathml" : "png") + "\" data-mdgui-source64=\"eF4y\" class=\"mdgui-math\">"
        + (native ? "<span class=\"mdgui-math-native\"><math xmlns=\"http://www.w3.org/1998/Math/MathML\" display=\"inline\"><semantics><msup><mi>x</mi><mn>2</mn></msup><annotation encoding=\"application/x-tex\">x^2</annotation></semantics></math></span>" : "")
        + "<span class=\"mdgui-math-png\"><img src=\""
        + (epub ? QByteArray("../media/test.png") : QByteArray("data:image/png;base64,") + png().toBase64())
        + "\" alt=\"x > 0\" /></span></span><!--mdgui-math-abc-1-end-->";
}
QByteArray html()
{
    return "<!DOCTYPE html><html><head><style>" + MathmlExport::css(false)
        + "</style></head><body>Before " + wrapper() + " After.</body></html>";
}
QMap<QByteArray, QByteArray> epub()
{
    return {{"mimetype", "application/epub+zip"},
        {"META-INF/container.xml", "<container><rootfiles><rootfile full-path=\"EPUB/content.opf\"/></rootfiles></container>"},
        {"EPUB/content.opf", R"(<package xmlns="http://www.idpf.org/2007/opf" version="3.0"><manifest><item id="chapter" href="text/ch001.xhtml" media-type="application/xhtml+xml" properties="mathml"/></manifest><spine><itemref idref="chapter"/></spine></package>)"},
        {"EPUB/text/ch001.xhtml", "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<!DOCTYPE html><html xmlns=\"http://www.w3.org/1999/xhtml\"><head><title>T</title></head><body>Before " + wrapper(true, true) + " After.</body></html>"},
        {"EPUB/media/test.png", png()}};
}
bool completed(QSignalSpy& spy) { return !spy.isEmpty() || spy.wait(60000); }
} // namespace

class MathmlExportTests : public QObject {
    Q_OBJECT
private slots:
    void assets();
    void finalized_data();
    void finalized();
    void rejected_data();
    void rejected();
    void rejectedEpub_data();
    void rejectedEpub();
    void dialog();
    void realExport_data();
    void realExport();
    void realDialog();
    void realAtomic_data();
    void realAtomic();
    void malformedConverter();
    void plain_data();
    void plain();
};

void MathmlExportTests::assets()
{
    QCOMPARE(MathmlExport::font().size(), 577192);
    QCOMPARE(QCryptographicHash::hash(MathmlExport::font(), QCryptographicHash::Sha256).toHex(),
        "3c93c139e6508fe733dd38e5a8acc954991058d90009312e2dc6b9fd9a80514e");
    QVERIFY(MathmlExport::license().contains("Bitstream") && MathmlExport::license().contains("AMS"));
    QVERIFY(MathmlExport::css(false).contains(MathmlExport::font().toBase64()));
    QVERIFY(MathmlExport::css(true).contains("../fonts/mdgui-math.ttf"));
}
void MathmlExportTests::finalized_data()
{
    QTest::addColumn<bool>("book"); QTest::addColumn<bool>("native");
    QTest::newRow("html-native") << false << true;
    QTest::newRow("html-png") << false << false;
    QTest::newRow("epub-native") << true << true;
    QTest::newRow("epub-png") << true << false;
}
void MathmlExportTests::finalized()
{
    QFETCH(bool, book); QFETCH(bool, native);
    QTemporaryDir dir;
    const auto path = dir.filePath(book ? "test.epub" : "test.html");
    if (book) {
        auto entries = epub();
        entries["EPUB/text/ch001.xhtml"].replace(wrapper(true, true), wrapper(native, true));
        QVERIFY(package(path, entries));
    } else { auto bytes = html(); bytes.replace(wrapper(), wrapper(native)); QVERIFY(write(path, bytes)); }
    QStringList warnings;
    const auto error = MathmlExport::finish(path, book, {formula()}, &warnings, [] { return false; });
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(warnings.size(), native ? 0 : 1);
    const auto content = book ? entry(path, "EPUB/text/ch001.xhtml") : read(path);
    QVERIFY(content.contains("Before ") && content.contains(" After."));
    QVERIFY(!content.contains("abc-1") && content.contains("mdgui-formula-01"));
    QCOMPARE(content.count("data-mdgui-mode=\""), 1);
    if (book) {
        QXmlStreamReader xml(content); while (!xml.atEnd()) { xml.readNext(); }
        QVERIFY2(!xml.hasError(), qPrintable(xml.errorString()));
        QVERIFY(content.contains("../styles/mdgui-math.css"));
        QCOMPARE(entry(path, "EPUB/fonts/mdgui-math.ttf"), MathmlExport::font());
        QCOMPARE(entry(path, "EPUB/fonts/mdgui-math-LICENSE.txt"), MathmlExport::license());
        QVERIFY(entry(path, "EPUB/content.opf").contains("font/ttf"));
        QCOMPARE(entry(path, "EPUB/media/test.png"), png());
    }
}
void MathmlExportTests::rejected_data()
{
    QTest::addColumn<int>("mutation");
    for (int i = 0; i < 13; ++i) { QTest::newRow(qPrintable(QString::number(i))) << i; }
}
void MathmlExportTests::rejected()
{
    QFETCH(int, mutation);
    QTemporaryDir dir; const auto path = dir.filePath("test.html");
    auto bytes = html();
    switch (mutation) {
    case 0: bytes.replace("-begin-->", "-lost-->"); break;
    case 1: bytes.replace("-end-->", "-lost-->"); break;
    case 2: bytes.replace("x^2</annotation>", "x^3</annotation>"); break;
    case 3: bytes.replace("eF4y", "ZmFrZQ=="); break;
    case 4: bytes.replace(png().toBase64(), QByteArray("eA==")); break;
    case 5: bytes.replace("<mi>x</mi>", "<script>x</script>"); break;
    case 6: bytes.replace("<mi>x</mi>", "<mi onclick=\"x\">x</mi>"); break;
    case 7: bytes.replace("display=\"inline\"", "display=\"block\""); break;
    case 8: bytes.replace("mdgui-formula-01", "mdgui-formula-02"); break;
    case 9: bytes.replace(wrapper(), wrapper() + wrapper()); break;
    case 10: bytes.replace(MathmlExport::font().toBase64(), "missing-font"); break;
    case 11: bytes.replace("</head>", "</lost-head>"); break;
    case 12: break; // cancellation before modifying the job file
    }
    QVERIFY(write(path, bytes));
    const auto before = read(path);
    QVERIFY(!MathmlExport::finish(path, false, {formula()}, nullptr, [mutation] { return mutation == 12; }).isEmpty());
    QCOMPARE(read(path), before);
}
void MathmlExportTests::rejectedEpub_data()
{
    QTest::addColumn<int>("mutation");
    for (int i = 0; i < 8; ++i) { QTest::newRow(qPrintable(QString::number(i))) << i; }
}
void MathmlExportTests::rejectedEpub()
{
    QFETCH(int, mutation);
    QTemporaryDir dir; const auto path = dir.filePath("test.epub"); auto entries = epub();
    switch (mutation) {
    case 0: entries.remove("EPUB/media/test.png"); break;
    case 1: entries["EPUB/media/test.png"] = "modified"; break;
    case 2: entries["EPUB/text/ch001.xhtml"].replace("-end-->", "-lost-->"); break;
    case 3: entries["EPUB/content.opf"].replace("properties=\"mathml\"", ""); break;
    case 4: entries["EPUB/content.opf"].replace("idref=\"chapter\"", "idref=\"missing\""); break;
    case 5: entries["EPUB/content.opf"].replace("version=\"3.0\"", "version=\"2.0\""); break;
    case 6: entries["EPUB/fonts/mdgui-math.ttf"] = "collision"; break;
    case 7: break;
    }
    QVERIFY(package(path, entries)); const auto before = read(path);
    QVERIFY(!MathmlExport::finish(path, true, {formula()}, nullptr, [mutation] { return mutation == 7; }).isEmpty());
    QCOMPARE(read(path), before);
}
void MathmlExportTests::dialog()
{
    QTemporaryDir dir; QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
    settings.setValue("export/htmlEpubMathml", true);
    MainWindow window(settings); window.show();
    window.session()->document()->setPlainText("Before $x_i$ After.");
    const auto source = window.session()->sourceText();
    const auto undo = window.session()->document()->isUndoAvailable();
    QTimer::singleShot(0, &window, [&] {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget()); QVERIFY(dialog);
        auto* check = dialog->findChild<QCheckBox*>("exportHtmlEpubMathml");
        auto* format = dialog->findChild<QComboBox*>("exportFormat"); QVERIFY(check && format);
        QVERIFY(check->isChecked());
        for (int i = 0; i < 5; ++i) {
            format->setCurrentIndex(i); QCOMPARE(check->isEnabled(), i == 2 || i == 3); QVERIFY(check->isChecked());
        }
        dialog->findChild<QPushButton*>("exportReset")->click();
        QVERIFY(!check->isChecked()); dialog->reject();
    });
    window.findChild<QAction*>("exportAction")->trigger();
    QVERIFY(settings.value("export/htmlEpubMathml").toBool());
    QCOMPARE(window.session()->sourceText(), source);
    QCOMPARE(window.session()->document()->isUndoAvailable(), undo);
}
void MathmlExportTests::realExport_data()
{
    QTest::addColumn<bool>("book"); QTest::addColumn<bool>("styled");
    QTest::newRow("html-default") << false << false;
    QTest::newRow("html-styled") << false << true;
    QTest::newRow("epub-default") << true << false;
    QTest::newRow("epub-styled") << true << true;
}
void MathmlExportTests::realExport()
{
    QFETCH(bool, book); QFETCH(bool, styled);
    const auto pandoc = QStandardPaths::findExecutable("pandoc");
    if (pandoc.isEmpty()) { QSKIP("Requires Pandoc"); }
    QTemporaryDir dir;
    const auto oldRenderer = qgetenv("MDGUI_MERMAID_RENDERER");
    const auto restore = qScopeGuard([&] { qputenv("MDGUI_MERMAID_RENDERER", oldRenderer); });
    qputenv("MDGUI_MERMAID_RENDERER", QFile::encodeName(qEnvironmentVariable(
        "MDGUI_EXPORT_TEST_RENDERER", QStringLiteral(MDGUI_FAKE_MERMAID))));
    const auto fixtures = qEnvironmentVariable("MDGUI_MATH_FIXTURE_DIR", QStringLiteral(MDGUI_FIXTURE_DIR));
    auto source = read(QDir(fixtures).filePath("mathml.md")); QVERIFY(!source.isEmpty());
    QVERIFY(write(dir.filePath("ordinary.png"), png()));
    source += "\n\n![ordinary](ordinary.png)\n\n| First | Second |\n|---|---|\n| One | Two |\n\n> Quote\n\n- List\n\n```cpp\nint x = 2;\n```\n\n```mermaid\ngraph LR\nA-->B\n```\n";
    ExportService service(nullptr, pandoc); QSignalSpy finished(&service, &ExportService::finished);
    ExportOptions options; options.htmlEpubMathml = true; options.title = "MathML test";
    if (styled) {
        options.paragraph.enabled = true; options.paragraph.firstLineMm = 8;
        if (book) { options.epubText = {true, "Liberation Serif", 20}; }
        else { options.htmlText = {true, "Liberation Serif", 20}; }
    }
    const auto path = dir.filePath(book ? "test.epub" : "test.html");
    QVERIFY(service.start(QString::fromUtf8(source), dir.filePath("source.md"), path,
        book ? ExportService::Format::Epub : ExportService::Format::Html, options));
    QVERIFY(completed(finished));
    QVERIFY2(finished[0][0].toBool(), qPrintable(finished[0][1].toString()));
    QByteArray content;
    if (book) {
        for (int i = 1; i <= 20; ++i) {
            const auto name = QString("EPUB/text/ch%1.xhtml").arg(i, 3, 10, QLatin1Char('0')).toUtf8();
            const auto bytes = entry(path, name.constData());
            if (bytes.isEmpty()) { break; }
            QXmlStreamReader xml(bytes); while (!xml.atEnd()) { xml.readNext(); }
            QVERIFY2(!xml.hasError(), qPrintable(xml.errorString())); content += bytes;
        }
        QCOMPARE(entry(path, "EPUB/fonts/mdgui-math.ttf"), MathmlExport::font());
        QCOMPARE(entry(path, "EPUB/fonts/mdgui-math-LICENSE.txt"), MathmlExport::license());
        QVERIFY(entry(path, "EPUB/content.opf").contains("mathml"));
        QVERIFY(!entry(path, "EPUB/styles/stylesheet1.css").isEmpty());
    } else {
        content = read(path);
        QVERIFY(content.contains(MathmlExport::font().toBase64()));
        QVERIFY(content.contains(MathmlExport::license()));
    }
    QCOMPARE(content.count("data-mdgui-mode=\"mathml\""), 7);
    QCOMPARE(content.count("data-mdgui-mode=\"png\""), 1);
    QCOMPARE(content.count("<img "), 10); // Eight backups, ordinary image and Mermaid.
    QVERIFY(content.contains(QStringLiteral("Диаграмма Mermaid").toUtf8()));
    QCOMPARE(content.count("<annotation "), 7);
    QVERIFY(content.contains("BodyEnd") && content.contains("not_math"));
    QVERIFY(content.contains("<table") && content.contains("<blockquote") && content.contains("<ul"));
    QVERIFY(!content.contains("<script") && !content.contains("-begin-->"));
    int fallbacks = 0; for (const auto& warning : service.warnings()) { if (warning.contains("MathML недоступен")) ++fallbacks; }
    QCOMPARE(fallbacks, 1);
    const auto artifacts = qEnvironmentVariable("MDGUI_MATHML_ARTIFACTS");
    if (!artifacts.isEmpty()) {
        QVERIFY(QDir().mkpath(artifacts));
        const auto base = QDir(artifacts).filePath(QTest::currentDataTag());
        QVERIFY(write(base + (book ? ".epub" : ".html"), read(path)));
        QVERIFY(write(base + "-source.md", source));
    }
}
void MathmlExportTests::realDialog()
{
    if (QStandardPaths::findExecutable("pandoc").isEmpty()) { QSKIP("Requires Pandoc"); }
    QTemporaryDir dir; QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
    settings.setValue("export/format", 2); settings.setValue("export/directory", dir.path());
    MainWindow window(settings); window.show(); window.session()->document()->setPlainText("Before $x_i$ After.");
    const auto source = window.session()->sourceText(); const auto undo = window.session()->document()->isUndoAvailable();
    bool selected = false, accepted = false;
    QTimer responder;
    connect(&responder, &QTimer::timeout, &window, [&] {
        auto* modal = qobject_cast<QDialog*>(QApplication::activeModalWidget()); if (!modal) return;
        if (modal->objectName() == "exportOptions") {
            auto* check = modal->findChild<QCheckBox*>("exportHtmlEpubMathml"); QVERIFY(check && check->isEnabled());
            check->setChecked(true); selected = true; modal->accept();
        } else if (auto* file = qobject_cast<QFileDialog*>(modal)) {
            accepted = QMetaObject::invokeMethod(file, "accept", Qt::DirectConnection);
        } else if (auto* message = qobject_cast<QMessageBox*>(modal)) {
            const auto close = qScopeGuard([&] { message->reject(); }); QFAIL(qPrintable(message->detailedText()));
        }
    });
    responder.start(20); QSignalSpy finished(window.exportService(), &ExportService::finished);
    window.findChild<QAction*>("exportAction")->trigger(); QVERIFY(selected && accepted && completed(finished));
    QVERIFY2(finished[0][0].toBool(), qPrintable(finished[0][1].toString())); responder.stop();
    QCOMPARE(read(dir.filePath("document.html")).count("data-mdgui-mode=\"mathml\""), 1);
    settings.sync(); QSettings reopened(settings.fileName(), QSettings::IniFormat);
    QVERIFY(reopened.value("export/htmlEpubMathml").toBool());
    QCOMPARE(window.session()->sourceText(), source); QCOMPARE(window.session()->document()->isUndoAvailable(), undo);
}
void MathmlExportTests::realAtomic_data()
{
    QTest::addColumn<bool>("book"); QTest::addColumn<bool>("cancel");
    QTest::newRow("html-cancel") << false << true;
    QTest::newRow("html-conflict") << false << false;
    QTest::newRow("epub-cancel") << true << true;
    QTest::newRow("epub-conflict") << true << false;
}
void MathmlExportTests::realAtomic()
{
    QFETCH(bool, book); QFETCH(bool, cancel);
    const auto pandoc = QStandardPaths::findExecutable("pandoc"); if (pandoc.isEmpty()) QSKIP("Requires Pandoc");
    QTemporaryDir dir; const auto path = dir.filePath(book ? "previous.epub" : "previous.html"); QVERIFY(write(path, "previous"));
    ExportService service(nullptr, pandoc); bool finalized = false;
    connect(&service, &ExportService::progress, this, [&](const QString& stage) {
        if (!stage.startsWith("Проверка MathML")) return;
        finalized = true; if (cancel) { service.cancel(); } else { QVERIFY(write(path, "external")); }
    });
    QSignalSpy finished(&service, &ExportService::finished); ExportOptions options;
    options.htmlEpubMathml = true; options.overwrite = true;
    QVERIFY(service.start("Before $x_i$ After", {}, path,
        book ? ExportService::Format::Epub : ExportService::Format::Html, options));
    QVERIFY(completed(finished)); QVERIFY(finalized && !finished[0][0].toBool());
    QCOMPARE(service.wasCancelled(), cancel); QCOMPARE(read(path), cancel ? "previous" : "external");
}
void MathmlExportTests::malformedConverter()
{
    QTemporaryDir dir; const auto path = dir.filePath("previous.html"); QVERIFY(write(path, "previous"));
    ExportService service(nullptr, qEnvironmentVariable("MDGUI_MATHML_CONVERTER", QStringLiteral(MDGUI_FAKE_CONVERTER)));
    QSignalSpy finished(&service, &ExportService::finished); ExportOptions options;
    options.htmlEpubMathml = true; options.overwrite = true;
    QVERIFY(service.start("Before $x_i$ After", {}, path, ExportService::Format::Html, options));
    QVERIFY(completed(finished)); QVERIFY(!finished[0][0].toBool()); QCOMPARE(read(path), "previous");
}
void MathmlExportTests::plain_data()
{
    QTest::addColumn<bool>("book"); QTest::addColumn<bool>("dollar");
    QTest::newRow("html-empty") << false << false; QTest::newRow("epub-empty") << true << false;
    QTest::newRow("html-literal-dollar") << false << true; QTest::newRow("epub-literal-dollar") << true << true;
}
void MathmlExportTests::plain()
{
    QFETCH(bool, book); QFETCH(bool, dollar);
    const auto pandoc = QStandardPaths::findExecutable("pandoc"); if (pandoc.isEmpty()) QSKIP("Requires Pandoc");
    QTemporaryDir dir; const auto path = dir.filePath(book ? "plain.epub" : "plain.html");
    ExportService service(nullptr, pandoc); QSignalSpy finished(&service, &ExportService::finished);
    ExportOptions options; options.htmlEpubMathml = true;
    QVERIFY(service.start(dollar ? "# Plain\n\nCode `$not_math$`." : "# Plain\n\nBody text.", {}, path,
        book ? ExportService::Format::Epub : ExportService::Format::Html, options));
    QVERIFY(completed(finished)); QVERIFY2(finished[0][0].toBool(), qPrintable(finished[0][1].toString()));
    QVERIFY(service.warnings().isEmpty());
    if (book) QVERIFY(entry(path, "EPUB/fonts/mdgui-math.ttf").isEmpty());
    else QVERIFY(!read(path).contains("MDGUI Math"));
}
QTEST_MAIN(MathmlExportTests)
#include "mathml_export_tests.moc"
