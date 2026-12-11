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
#include <QProcess>
#include <QRectF>
#include <QRegularExpression>
#include <cmath>
#include <QScopeGuard>
#include <QSettings>
#include <QSet>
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
    void pngTableContent();
    void realWide_data();
    void realWide();
    void realBlockReader_data();
    void realBlockReader();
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

void MathmlExportTests::pngTableContent()
{
    if (QStandardPaths::findExecutable("pandoc").isEmpty()) { QSKIP("Requires Pandoc"); }
    QTemporaryDir dir;
    const auto source = QByteArrayLiteral(
        "# Heading $x$\n\n| $a$ | Before $b$ and $c$ After |\n| --- | --- |\n"
        "| ![Ordinary](ordinary.png) | `$not_math$` |\n\n"
        "| Ordinary | Control |\n| --- | --- |\n| ![Ordinary](ordinary.png) | Text |\n\nBodyEnd $e$\n");
    const auto image = png();
    const auto sourcePath = dir.filePath("source.md");
    QVERIFY(write(sourcePath, source));
    QVERIFY(write(dir.filePath("ordinary.png"), image));
    ExportService service;
    QSignalSpy finished(&service, &ExportService::finished);
    const auto path = dir.filePath("tables.epub");
    QVERIFY(service.start(QString::fromUtf8(source), sourcePath, path, ExportService::Format::Epub));
    QVERIFY(completed(finished));
    QVERIFY2(finished[0][0].toBool(), qPrintable(finished[0][1].toString()));
    const auto content = entry(path, "EPUB/text/ch001.xhtml");
    QXmlStreamReader xml(content);
    while (!xml.atEnd()) { xml.readNext(); }
    QVERIFY2(!xml.hasError(), qPrintable(xml.errorString()));
    QCOMPARE(content.count("<table"), 2);
    QCOMPARE(content.count("class=\"mdgui-png-math-table\""), 1);
    QCOMPARE(content.count("class=\"mdgui-png-math-scroll\""), 3);
    QCOMPARE(content.count("class=\"mdgui-math-image\""), 5);
    QCOMPARE(content.count("<img "), 7);
    const auto header = content.mid(content.indexOf("<thead>"),
        content.indexOf("</thead>") - content.indexOf("<thead>"));
    QCOMPARE(header.count("class=\"mdgui-png-math-scroll\""), 3);
    QVERIFY(content.contains("BodyEnd") && content.contains("not_math")
        && content.contains("Before") && content.contains("After"));
    QCOMPARE(read(sourcePath), source);
    QCOMPARE(read(dir.filePath("ordinary.png")), image);
    int error = 0;
    auto* archive = zip_open(QFile::encodeName(path).constData(), ZIP_RDONLY, &error);
    QVERIFY(archive);
    const auto close = qScopeGuard([&] { zip_discard(archive); });
    bool foundImage = false;
    for (zip_int64_t i = 0; i < zip_get_num_entries(archive, 0); ++i) {
        const auto* name = zip_get_name(archive, static_cast<zip_uint64_t>(i), 0);
        if (name && QByteArray(name).endsWith(".png") && entry(path, name) == image) {
            foundImage = true;
        }
    }
    QVERIFY(foundImage);
}

void MathmlExportTests::realWide_data()
{
    QTest::addColumn<bool>("book");
    QTest::addColumn<bool>("mathml");
    QTest::addColumn<bool>("tall");
    QTest::newRow("html-wide") << false << true << false;
    QTest::newRow("epub-wide") << true << true << false;
    QTest::newRow("html-png") << false << false << false;
    QTest::newRow("epub-png") << true << false << false;
    QTest::newRow("html-tall") << false << true << true;
    QTest::newRow("epub-tall") << true << true << true;
    QTest::newRow("html-tall-png") << false << false << true;
    QTest::newRow("epub-tall-png") << true << false << true;
}

void MathmlExportTests::realWide()
{
    QFETCH(bool, book); QFETCH(bool, mathml); QFETCH(bool, tall);
    if (QStandardPaths::findExecutable("pandoc").isEmpty()) { QSKIP("Requires Pandoc"); }
    const auto fixtures = qEnvironmentVariable("MDGUI_MATH_FIXTURE_DIR", QStringLiteral(MDGUI_FIXTURE_DIR));
    const auto source = read(QDir(fixtures).filePath(tall ? "mathml-tall.md" : "mathml-wide.md"));
    QVERIFY(!source.isEmpty());
    QTemporaryDir dir;
    const auto sourcePath = dir.filePath("source.md"); QVERIFY(write(sourcePath, source));
    const auto path = dir.filePath(book ? "wide.epub" : "wide.html");
    ExportOptions options; options.htmlEpubMathml = mathml; options.title = "Длинные формулы";
    ExportService service; QSignalSpy finished(&service, &ExportService::finished);
    QVERIFY(service.start(QString::fromUtf8(source), sourcePath, path,
        book ? ExportService::Format::Epub : ExportService::Format::Html, options));
    QVERIFY(completed(finished));
    QVERIFY2(finished[0][0].toBool(), qPrintable(finished[0][1].toString()));
    const auto content = book ? entry(path, "EPUB/text/ch001.xhtml") : read(path);
    QCOMPARE(content.count("data-mdgui-mode=\"mathml\""), mathml ? 3 : 0);
    QCOMPARE(content.count("data-mdgui-mode=\"png\""), mathml ? 1 : 0);
    QCOMPARE(content.count("<img "), 4);
    QCOMPARE(content.count("<table"), 2);
    QCOMPARE(content.count("class=\"mdgui-math-table\""), mathml ? 1 : 0);
    QCOMPARE(content.count("tabindex=\"0\""), mathml ? 4 : book ? 3 : 0);
    QCOMPARE(content.count("class=\"mdgui-png-math-scroll\""), book && !mathml ? 3 : 0);
    QCOMPARE(content.count("class=\"mdgui-png-math-table\""), book && !mathml ? 1 : 0);
    QVERIFY(content.contains("BodyEnd") && content.contains("not_math"));
    QCOMPARE(content.count("class=\"mdgui-math-image\""), 4);
    if (tall) {
        for (const auto& group : {QPair{QLatin1Char('T'), 60}, QPair{QLatin1Char('O'), 40}}) {
            for (int row = 1; row <= group.second; ++row) {
                QVERIFY(content.contains((QString(group.first) + QString("%1").arg(row, 3, 10, QLatin1Char('0'))).toUtf8()));
            }
        }
    }
    QCOMPARE(read(sourcePath), source);
    const auto artifacts = qEnvironmentVariable("MDGUI_MATHML_ARTIFACTS");
    if (!artifacts.isEmpty()) {
        QVERIFY(QDir().mkpath(artifacts));
        QVERIFY(write(QDir(artifacts).filePath((tall ? QString("tall") : QString("wide")) + (mathml ? QString() : QString("-png")) + (book ? ".epub" : ".html")), read(path)));
    }
}

void MathmlExportTests::realBlockReader_data()
{
    QTest::addColumn<bool>("styled");
    QTest::newRow("default") << false;
    QTest::newRow("styled") << true;
}

void MathmlExportTests::realBlockReader()
{
    QFETCH(bool, styled);
    const bool requireInlineSize = qEnvironmentVariable("MDGUI_MATHML_REQUIRE_INLINE_SIZE") == "1";
    QList<QSize> layouts = {{360, 640}, {360, 320}, {360, 480}, {360, 800}, {640, 960}};
    const auto selectedLayout = qEnvironmentVariable("MDGUI_MATHML_READER_LAYOUT");
    if (!selectedLayout.isEmpty()) {
        const auto match = QRegularExpression("\\A([0-9]{3,5})x([0-9]{3,5})\\z").match(selectedLayout);
        QVERIFY2(match.hasMatch(), "MDGUI_MATHML_READER_LAYOUT must be WIDTHxHEIGHT (100..10000)");
        const QSize size(match.captured(1).toInt(), match.captured(2).toInt());
        QVERIFY(size.width() >= 100 && size.width() <= 10000 && size.height() >= 100 && size.height() <= 10000);
        layouts = {size};
    }
    for (const auto* tool : {"pandoc", "mutool", "pdfimages", "pdftotext"}) {
        if (QStandardPaths::findExecutable(tool).isEmpty()) {
            if (requireInlineSize) { QFAIL("Strict reader acceptance requires Pandoc, MuPDF and Poppler"); }
            QSKIP("Requires Pandoc, MuPDF and Poppler");
        }
    }
    QMap<QString, QString> versions;
    for (const auto* tool : {"mutool", "pandoc"}) {
        QProcess version;
        version.setProcessChannelMode(QProcess::MergedChannels);
        version.start(tool, {QString::fromLatin1(tool) == "pandoc" ? "--version" : "-v"});
        QVERIFY(version.waitForFinished(30000));
        QCOMPARE(version.exitStatus(), QProcess::NormalExit);
        QCOMPARE(version.exitCode(), 0);
        versions[tool] = QString::fromUtf8(version.readAll()).trimmed();
        QVERIFY(!versions[tool].isEmpty());
    }
    QTemporaryDir dir;
    const auto fixtures = qEnvironmentVariable("MDGUI_MATH_FIXTURE_DIR", QStringLiteral(MDGUI_FIXTURE_DIR));
    const auto source = read(QDir(fixtures).filePath("mathml.md"));
    QVERIFY(!source.isEmpty());
    const auto sourcePath = dir.filePath("source.md");
    QVERIFY(write(sourcePath, source));
    const auto epubPath = dir.filePath("formulas.epub");
    ExportOptions options; options.htmlEpubMathml = true; options.title = "MathML test";
    if (styled) {
        options.paragraph = {true, ParagraphOptions::Alignment::Justify, 8, 2, 5, 1.5};
        options.epubText = {true, "Liberation Serif", 20};
    }
    ExportService service;
    QSignalSpy finished(&service, &ExportService::finished);
    QVERIFY(service.start(QString::fromUtf8(source), sourcePath, epubPath, ExportService::Format::Epub, options));
    QVERIFY(completed(finished));
    QVERIFY2(finished[0][0].toBool(), qPrintable(finished[0][1].toString()));
    struct Formula { QSize pixels; double width = 0, height = 0; bool display = false; QByteArray hash; };
    const auto pixelHash = [](const QImage& image) {
        const auto rgba = image.convertToFormat(QImage::Format_RGBA8888);
        QCryptographicHash hash(QCryptographicHash::Sha256);
        for (int row = 0; row < rgba.height(); ++row) {
            hash.addData(QByteArrayView(reinterpret_cast<const char*>(rgba.constScanLine(row)), rgba.width() * 4));
        }
        return hash.result();
    };
    QMap<QString, Formula> expected;
    QXmlStreamReader xml(entry(epubPath, "EPUB/text/ch001.xhtml"));
    QString current;
    int depth = 0, formulaDepth = 0;
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isStartElement()) {
            ++depth;
            if (xml.name() == QStringLiteral("span") && !xml.attributes().value("data-mdgui-mode").isEmpty()) {
                current = xml.attributes().value("id").toString();
                QVERIFY(!expected.contains(current));
                formulaDepth = depth;
                expected[current].display = xml.attributes().value("class").toString().split(' ').contains("mdgui-math-display");
            } else if (xml.name() == QStringLiteral("img") && !current.isEmpty()) {
                auto& item = expected[current];
                item.width = xml.attributes().value("width").toDouble();
                item.height = xml.attributes().value("height").toDouble();
                const auto name = QDir::cleanPath("EPUB/text/" + xml.attributes().value("src").toString()).toUtf8();
                const auto image = QImage::fromData(entry(epubPath, name.constData()), "PNG");
                QVERIFY(!image.isNull() && item.width > 0 && item.height > 0);
                item.pixels = image.size(); item.hash = pixelHash(image);
            }
        } else if (xml.isEndElement()) {
            if (depth == formulaDepth) { current.clear(); }
            --depth;
        }
    }
    QVERIFY(!xml.hasError()); QCOMPARE(expected.size(), 8);
    const auto run = [&](const QString& program, const QStringList& args) {
        QProcess process; process.setProcessChannelMode(QProcess::MergedChannels);
        process.start(program, args);
        if (!process.waitForFinished(30000)) { process.kill(); process.waitForFinished(); return false; }
        return process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0;
    };
    QStringList inlineFailures;
    for (int layout = 0; layout < layouts.size(); ++layout) {
        const auto size = layouts[layout];
        const auto base = dir.filePath(QString("layout-%1").arg(layout));
        const auto pdf = base + ".pdf";
        QVERIFY(run("mutool", {"draw", "-W", QString::number(size.width()), "-H", QString::number(size.height()),
            "-S", "12", "-F", "pdf", "-o", pdf, epubPath}));
        QVERIFY(run("mutool", {"draw", "-F", "trace", "-o", base + ".xml", pdf}));
        QVERIFY(run("pdfimages", {"-png", pdf, base + "-image"}));
        QVERIFY(run("pdftotext", {"-bbox", pdf, base + "-bbox.html"}));
        struct Box { int page; QRectF rect; };
        QMap<QString, Box> images;
        QJsonArray geometry;
        QXmlStreamReader trace(read(base + ".xml")); int page = 0;
        while (!trace.atEnd()) {
            trace.readNext();
            if (trace.isStartElement() && trace.name() == QStringLiteral("page")) { ++page; }
            if (!trace.isStartElement() || trace.name() != QStringLiteral("fill_image")) { continue; }
            const QSize pixels(trace.attributes().value("width").toInt(), trace.attributes().value("height").toInt());
            QString id;
            for (auto it = expected.cbegin(); it != expected.cend(); ++it) {
                if (it->pixels == pixels) { QVERIFY(id.isEmpty()); id = it.key(); }
            }
            QVERIFY(!id.isEmpty() && !images.contains(id));
            const auto values = trace.attributes().value("transform").toString().split(' ', Qt::SkipEmptyParts);
            QCOMPARE(values.size(), 6);
            QVERIFY(qAbs(values[1].toDouble()) < .01 && qAbs(values[2].toDouble()) < .01);
            const QRectF rect(values[4].toDouble(), values[5].toDouble(), values[0].toDouble(), values[3].toDouble());
            const auto& item = expected[id];
            const auto diagnostic = QString("%1, %2x%3: %4x%5 instead of %6x%7").arg(id)
                .arg(size.width()).arg(size.height()).arg(rect.width()).arg(rect.height()).arg(item.width).arg(item.height);
            const bool originalSize = qAbs(rect.width() - item.width) <= 1 && qAbs(rect.height() - item.height) <= 1;
            geometry.append(QJsonObject{{"id", id}, {"display", item.display}, {"page", page},
                {"pixels", QJsonArray{pixels.width(), pixels.height()}},
                {"expectedSize", QJsonArray{item.width, item.height}},
                {"rect", QJsonArray{rect.x(), rect.y(), rect.width(), rect.height()}},
                {"originalSize", originalSize}});
            if (item.display) {
                QVERIFY2(originalSize, qPrintable(diagnostic));
            } else if (!originalSize) {
                // Collect every layout before strict acceptance fails so that the
                // complete evidence, including later pages, can be retained.
                inlineFailures.append(diagnostic);
                qWarning("Unresolved MuPDF inline image: %s", qPrintable(diagnostic));
            }
            QVERIFY(rect.left() >= -1 && rect.top() >= -1
                && rect.right() <= size.width() + 1 && rect.bottom() <= size.height() + 1);
            images[id] = {page, rect};
        }
        QVERIFY(!trace.hasError()); QCOMPARE(images.size(), 8);
        const auto files = QDir(dir.path()).entryList({QString("layout-%1-image-*.png").arg(layout)}, QDir::Files);
        QCOMPARE(files.size(), 8);
        QSet<QByteArray> hashes;
        for (const auto& file : files) { const QImage image(dir.filePath(file)); QVERIFY(!image.isNull()); hashes.insert(pixelHash(image)); }
        QCOMPARE(hashes.size(), 8);
        for (const auto& item : expected) { QVERIFY(hashes.contains(item.hash)); }
        QMap<QString, Box> words; QList<Box> allWords;
        QXmlStreamReader bbox(read(base + "-bbox.html")); page = 0;
        while (!bbox.atEnd()) {
            bbox.readNext();
            if (bbox.isStartElement() && bbox.name() == QStringLiteral("page")) { ++page; }
            if (!bbox.isStartElement() || bbox.name() != QStringLiteral("word")) { continue; }
            const auto a = bbox.attributes();
            const QRectF rect(QPointF(a.value("xMin").toDouble(), a.value("yMin").toDouble()),
                QPointF(a.value("xMax").toDouble(), a.value("yMax").toDouble()));
            auto text = bbox.readElementText(); if (text.endsWith('.')) { text.chop(1); }
            words[text] = {page, rect}; allWords.append({page, rect});
        }
        QVERIFY(!bbox.hasError());
        QJsonObject markers;
        for (const auto* number : {"01", "02", "06", "08"}) {
            for (const auto* side : {"Before", "After"}) {
                const auto name = QString::fromLatin1(side) + number;
                QVERIFY(words.contains(name));
                const auto& word = words[name];
                markers[name] = QJsonObject{{"page", word.page},
                    {"rect", QJsonArray{word.rect.x(), word.rect.y(), word.rect.width(), word.rect.height()}}};
            }
        }
        for (const auto* number : {"01", "06", "08"}) {
            const auto before = QString("Before") + number, after = QString("After") + number;
            QVERIFY(words.contains(before) && words.contains(after));
            QCOMPARE(words[before].page, words[after].page);
            QVERIFY(qAbs(words[before].rect.top() - words[after].rect.top()) < .5);
        }
        for (auto it = images.cbegin(); it != images.cend(); ++it) {
            for (const auto& word : allWords) {
                const auto overlap = it->rect.intersected(word.rect);
                QVERIFY2(word.page != it->page || overlap.width() <= 1 || overlap.height() <= 1, qPrintable(it.key()));
            }
        }
        const auto artifacts = qEnvironmentVariable("MDGUI_MATHML_READER_ARTIFACTS");
        if (!artifacts.isEmpty()) {
            QVERIFY(QDir().mkpath(artifacts));
            const auto prefix = QDir(artifacts).filePath(QString("%1-%2x%3").arg(QTest::currentDataTag()).arg(size.width()).arg(size.height()));
            QVERIFY(write(prefix + ".pdf", read(pdf))); QVERIFY(write(prefix + "-trace.xml", read(base + ".xml")));
            QVERIFY(write(prefix + "-bbox.html", read(base + "-bbox.html"))); QVERIFY(write(prefix + ".epub", read(epubPath)));
            const QJsonObject report{{"profile", QString::fromLatin1(QTest::currentDataTag())},
                {"reader", versions["mutool"]}, {"pandoc", versions["pandoc"]},
                {"sourceSha256", QString::fromLatin1(QCryptographicHash::hash(source, QCryptographicHash::Sha256).toHex())},
                {"viewport", QJsonArray{size.width(), size.height()}},
                {"formulas", geometry}, {"textMarkers", markers}, {"pngPixelsPreserved", true},
                {"inlineSizeRequired", requireInlineSize}};
            QVERIFY(write(prefix + "-geometry.json", QJsonDocument(report).toJson()));
        }
    }
    QCOMPARE(read(sourcePath), source);
    QVERIFY2(!requireInlineSize || inlineFailures.isEmpty(), qPrintable(inlineFailures.join('\n')));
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
