#include "export/export_service.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRectF>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QXmlStreamReader>
#include <algorithm>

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

struct ToolResult {
    int code = -1;
    QByteArray output;
    QByteArray error;
};

ToolResult runTool(const QString& tool, const QStringList& arguments, const QByteArray& input = {})
{
    QProcess process;
    process.start(QStandardPaths::findExecutable(tool), arguments);
    if (!process.waitForStarted(5000)) { return {}; }
    process.write(input);
    process.closeWriteChannel();
    if (!process.waitForFinished(60000)) {
        process.kill();
        process.waitForFinished(1000);
        return {};
    }
    return {process.exitCode(), process.readAllStandardOutput(), process.readAllStandardError()};
}

QByteArray fixture()
{
    return readBytes(QStringLiteral(MDGUI_FIXTURE_DIR) + "/pdf-paragraph-wrap.md");
}

struct Word {
    QString text;
    QRectF box;
    int page = 0;
};

QList<Word> words(const QByteArray& bytes)
{
    QList<Word> result;
    QXmlStreamReader xml(bytes);
    int page = 0;
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isStartElement() && xml.name() == "page") { ++page; }
        if (xml.isStartElement() && xml.name() == "word") {
            const auto a = xml.attributes();
            const QRectF box(QPointF(a.value("xMin").toDouble(), a.value("yMin").toDouble()),
                             QPointF(a.value("xMax").toDouble(), a.value("yMax").toDouble()));
            result.append({xml.readElementText(), box, page});
        }
    }
    if (xml.hasError()) { return {}; }
    // Native PDF order can separate words from the same baseline, especially
    // with justified spaces or mixed fonts. Reconstruct this one-column prose.
    std::sort(result.begin(), result.end(), [](const Word& left, const Word& right) {
        return left.page != right.page ? left.page < right.page : left.box.top() < right.box.top();
    });
    for (qsizetype begin = 0; begin < result.size();) {
        qsizetype end = begin + 1;
        while (end < result.size() && result[end].page == result[begin].page
               && result[end].box.top() - result[begin].box.top() < 2) {
            ++end;
        }
        std::sort(result.begin() + begin, result.begin() + end, [](const Word& left, const Word& right) {
            return left.box.left() < right.box.left();
        });
        begin = end;
    }
    return result;
}

QString compact(QString text)
{
    QString result;
    for (const QChar character : text.normalized(QString::NormalizationForm_C)) {
        if (!character.isSpace()) { result += character; }
    }
    return result;
}
} // namespace

class TextWrapTests : public QObject {
    Q_OBJECT
private slots:
    void defaultFilterPreservesDocument();
    void invalidSettings_data();
    void invalidSettings();
    void scopedArguments_data();
    void scopedArguments();
    void negativeControl();
    void realPdf_data();
    void realPdf();
};

void TextWrapTests::defaultFilterPreservesDocument()
{
    if (QStandardPaths::findExecutable("pandoc").isEmpty()) { QSKIP("Pandoc unavailable"); }
    QTemporaryDir directory;
    const QString filter = directory.filePath("latex_paragraphs.lua");
    QVERIFY(QFile::copy(QStringLiteral(MDGUI_WRAP_FILTER), filter));
    QVERIFY(writeBytes(directory.filePath("paragraph-style.tsv"), "disabled\n"));
    QVERIFY(writeBytes(directory.filePath("diagram-figures.tsv"), "figure.png\tExact caption\n"));
    const QByteArray source = fixture() + "\n## Heading\n\n> Quoted paragraph\n\n"
        "- List item\n\n  Nested paragraph\n\n```text\nBlockCodeUnchanged\n```\n\n"
        "| A | B |\n|---|---|\n| Cell | `code` |\n\n"
        "![Image](image.png)\n\n![Diagram](figure.png)\n\n*Exact caption*\n";
    const auto before = runTool("pandoc", {"--from=gfm", "--to=json"}, source);
    QCOMPARE(before.code, 0);
    const auto after = runTool("pandoc", {"--from=gfm", "--to=latex", "--lua-filter=" + filter,
        QStringLiteral("--lua-filter=") + MDGUI_AST_INSPECTOR}, source);
    QVERIFY2(after.code == 0, after.error.constData());
    const auto original = QJsonDocument::fromJson(before.output).object();
    auto result = QJsonDocument::fromJson(after.error).object();
    QVERIFY(!original.isEmpty() && !result.isEmpty());
    QJsonArray blocks;
    int prefixes = 0, suffixes = 0;
    for (const auto& block : result.value("blocks").toArray()) {
        const auto node = block.toObject();
        const auto content = node.value("c").toArray();
        if (node.value("t") == "RawBlock"
            && content == QJsonArray({"latex", "\\par\\begingroup\n"
                "\\setlength{\\emergencystretch}{\\linewidth}"})) {
            ++prefixes;
        } else if (node.value("t") == "RawBlock"
                   && content == QJsonArray({"latex", "\\par\\endgroup"})) {
            ++suffixes;
        } else {
            blocks.append(block);
        }
    }
    QCOMPARE(prefixes, 2);
    QCOMPARE(suffixes, 2);
    result["blocks"] = blocks;
    QCOMPARE(result, original); // All original nodes, including Unicode, remain exact.
    QVERIFY(!after.output.contains("\\linespread"));
    QVERIFY(!after.output.contains("\\hspace*"));
}

void TextWrapTests::invalidSettings_data()
{
    QTest::addColumn<QByteArray>("settings");
    QTest::newRow("empty") << QByteArray();
    QTest::newRow("disabled-trailing") << QByteArray("disabled\n\\input{file}");
    QTest::newRow("alignment") << QByteArray("evil\t0.000\t0.000\t0.000\t1.000\n");
    QTest::newRow("indent") << QByteArray("left\t31.000\t0.000\t0.000\t1.000\n");
}

void TextWrapTests::invalidSettings()
{
    if (QStandardPaths::findExecutable("pandoc").isEmpty()) { QSKIP("Pandoc unavailable"); }
    QFETCH(QByteArray, settings);
    QTemporaryDir directory;
    const QString filter = directory.filePath("latex_paragraphs.lua");
    QVERIFY(QFile::copy(QStringLiteral(MDGUI_WRAP_FILTER), filter));
    QVERIFY(writeBytes(directory.filePath("paragraph-style.tsv"), settings));
    QVERIFY(writeBytes(directory.filePath("diagram-figures.tsv"), {}));
    const auto result = runTool("pandoc", {"--from=gfm", "--to=latex", "--lua-filter=" + filter}, "Text");
    QVERIFY(result.code != 0);
    QVERIFY(result.error.contains("Invalid MDGUI paragraph"));
}

void TextWrapTests::scopedArguments_data()
{
    QTest::addColumn<int>("format");
    QTest::addColumn<bool>("typst");
    for (int index = 0; index < 5; ++index) {
        QTest::newRow(qPrintable(QString::number(index))) << index << false;
    }
    QTest::newRow("typst") << 0 << true;
}

void TextWrapTests::scopedArguments()
{
    QFETCH(int, format);
    QFETCH(bool, typst);
    QTemporaryDir directory;
    const QString helper = QString::fromUtf8(MDGUI_FAKE_CONVERTER);
    const QString engine = directory.filePath(typst ? "typst" : "xelatex");
    QVERIFY(QFile::link(helper, engine));
    const auto selected = static_cast<ExportService::Format>(format);
    if (selected == ExportService::Format::Odt
        && QStandardPaths::findExecutable("pandoc").isEmpty()) {
        QSKIP("Pandoc required for a valid ODT archive");
    }
    ExportService service(nullptr, selected == ExportService::Format::Odt ? QString() : helper, engine);
    QSignalSpy finished(&service, &ExportService::finished);
    const QString target = directory.filePath("result." + ExportService::extension(selected));
    QVERIFY(service.start(QString::fromUtf8(fixture()), {}, target, selected));
    QVERIFY(!finished.isEmpty() || finished.wait(10000));
    QVERIFY2(finished.first().at(0).toBool(), qPrintable(finished.first().at(1).toString()));
    if (selected == ExportService::Format::Odt) {
        QVERIFY(readBytes(target).startsWith("PK"));
        return;
    }
    const auto result = QJsonDocument::fromJson(readBytes(target)).object();
    QCOMPARE(result.value("input").toString(), QString::fromUtf8(fixture()));
    int count = 0;
    for (const auto& argument : result.value("arguments").toArray()) {
        if (argument.toString().endsWith("/latex_paragraphs.lua")) { ++count; }
    }
    QCOMPARE(count, selected == ExportService::Format::Pdf && !typst ? 1 : 0);
}

void TextWrapTests::negativeControl()
{
    for (const QString& tool : {"pandoc", "xelatex", "pdftotext"}) {
        if (QStandardPaths::findExecutable(tool).isEmpty()) { QSKIP(qPrintable(tool + " unavailable")); }
    }
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_WRAP_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath("wrap-before.pdf");
    QVERIFY(!QFile::exists(target));
    const auto baseline = runTool("pandoc", {"--from=gfm", "--standalone", "--pdf-engine=xelatex",
        "--variable=mainfont:DejaVu Serif", "--variable=monofont:DejaVu Sans Mono",
        "--variable=geometry:paperwidth=210mm,paperheight=297mm,left=25mm,right=25mm,top=25mm,bottom=25mm",
        "--output=" + target}, fixture());
    QVERIFY2(baseline.code == 0, baseline.error.constData());
    const auto bbox = runTool("pdftotext", {"-bbox", target, "-"});
    QCOMPARE(bbox.code, 0);
    const auto extracted = words(bbox.output);
    QVERIFY(!extracted.isEmpty());
    bool overflow = false;
    for (const auto& word : extracted) {
        if (word.box.right() > (210 - 25) * 72 / 25.4 + 10) { overflow = true; }
    }
    QVERIFY2(overflow, "The independent fixture must reproduce substantial overflow without the fix");
}

void TextWrapTests::realPdf_data()
{
    QTest::addColumn<int>("profile");
    QTest::newRow("a4-default-serif10") << 0;
    QTest::newRow("a5-justify-serif12") << 1;
    QTest::newRow("a4-left-sans11") << 2;
    QTest::newRow("a4-center-serif10") << 3;
    QTest::newRow("a4-right-serif12") << 4;
}

void TextWrapTests::realPdf()
{
    for (const QString& tool : {"pandoc", "xelatex", "pdftotext"}) {
        if (QStandardPaths::findExecutable(tool).isEmpty()) { QSKIP(qPrintable(tool + " unavailable")); }
    }
    QFETCH(int, profile);
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_WRAP_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath(QStringLiteral("wrap-%1.pdf").arg(profile));
    ExportOptions options;
    if (profile) {
        options.paragraph.enabled = true;
        options.paragraph.firstLineMm = 7.5;
        options.paragraph.beforePt = 8;
        options.paragraph.afterPt = 9;
        options.paragraph.lineSpacing = 1.5;
        options.paragraph.alignment = profile == 1 ? ParagraphOptions::Alignment::Justify
            : profile == 2 ? ParagraphOptions::Alignment::Left
            : profile == 3 ? ParagraphOptions::Alignment::Center : ParagraphOptions::Alignment::Right;
        options.pdfText.size = profile == 2 ? PdfTextOptions::Size::Pt11
            : profile == 3 ? PdfTextOptions::Size::Pt10 : PdfTextOptions::Size::Pt12;
        if (profile == 1) {
            options.page.paper = PageOptions::Paper::A5;
            options.page.leftMm = options.page.rightMm = 15;
        }
        if (profile == 2) { options.pdfFont = "DejaVu Sans"; }
    }
    ExportService service(nullptr, {}, QStandardPaths::findExecutable("xelatex"));
    QSignalSpy finished(&service, &ExportService::finished);
    QString error;
    QVERIFY2(service.start(QString::fromUtf8(fixture()), {}, target, ExportService::Format::Pdf,
                           options, &error), qPrintable(error));
    QVERIFY(!finished.isEmpty() || finished.wait(60000));
    QVERIFY2(finished.first().at(0).toBool(), qPrintable(finished.first().at(1).toString()));
    const auto bbox = runTool("pdftotext", {"-bbox", target, "-"});
    QCOMPARE(bbox.code, 0);
    const auto extracted = words(bbox.output);
    QVERIFY(extracted.size() > 70);
    QString all;
    const qreal left = options.page.leftMm * 72 / 25.4;
    const qreal right = (options.page.sizeMm().width() - options.page.rightMm) * 72 / 25.4;
    qreal textHeight = 0;
    for (const auto& word : extracted) {
        // Microtype deliberately hangs trailing punctuation outside the margin.
        const qreal tolerance = !word.text.isEmpty() && word.text.back().isPunct() ? 3 : 1;
        QVERIFY2(word.box.left() >= left - tolerance && word.box.right() <= right + tolerance,
                 qPrintable(QStringLiteral("%1 [%2, %3], page [%4, %5]")
                     .arg(word.text).arg(word.box.left()).arg(word.box.right()).arg(left).arg(right)));
        if (word.text == QStringLiteral("Окно")) { textHeight = word.box.height(); }
        all += word.text;
    }
    const int size = profile == 0 ? 10 : static_cast<int>(options.pdfText.size);
    QVERIFY2(qAbs(textHeight - size) < 0.3, "The selected font size must not be reduced to fit");
    QString expected = QString::fromUtf8(fixture());
    expected.remove('`').remove('*');
    QVERIFY2(compact(all).contains(compact(expected)), qPrintable(all));
}

QTEST_MAIN(TextWrapTests)
#include "text_wrap_tests.moc"
