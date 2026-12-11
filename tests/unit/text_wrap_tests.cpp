#include "export/export_service.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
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
        if (xml.isStartElement() && xml.name() == QStringLiteral("page")) { ++page; }
        if (xml.isStartElement() && xml.name() == QStringLiteral("word")) {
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

const QString listPrefix = QStringLiteral("\\begingroup\\setlength{\\emergencystretch}{\\linewidth}");
const QString listSuffix = QStringLiteral("\\par\\endgroup");

QJsonValue withoutListBoundaries(const QJsonValue& value, int* prefixes, int* suffixes)
{
    if (value.isObject()) {
        auto object = value.toObject();
        for (auto it = object.begin(); it != object.end(); ++it) {
            it.value() = withoutListBoundaries(it.value(), prefixes, suffixes);
        }
        return object;
    }
    if (value.isArray()) {
        QJsonArray result;
        for (const auto& child : value.toArray()) {
            const auto object = child.toObject();
            const auto content = object.value("c").toArray();
            if (object.value("t") == "RawInline" && content == QJsonArray({"latex", listPrefix})) {
                ++*prefixes;
            } else if (object.value("t") == "RawInline" && content == QJsonArray({"latex", listSuffix})) {
                ++*suffixes;
            } else {
                result.append(withoutListBoundaries(child, prefixes, suffixes));
            }
        }
        return result;
    }
    return value;
}

QString inlineText(const QJsonArray& inlines)
{
    QString result;
    for (const auto& value : inlines) {
        const auto node = value.toObject();
        const QString type = node.value("t").toString();
        const auto content = node.value("c");
        if (type == "Str") { result += content.toString(); }
        else if (type == "Code") { result += content.toArray().at(1).toString(); }
        else if (type == "Space" || type == "SoftBreak" || type == "LineBreak") { result += ' '; }
        else if (type == "Link") { result += inlineText(content.toArray().at(1).toArray()); }
        else { result += inlineText(content.toArray()); }
    }
    return result;
}

QStringList paragraphs(const QJsonValue& value)
{
    QStringList result;
    if (value.isObject()) {
        const auto object = value.toObject();
        if (object.value("t") == "Plain" || object.value("t") == "Para") {
            result.append(inlineText(object.value("c").toArray()));
        } else {
            for (auto it = object.begin(); it != object.end(); ++it) { result += paragraphs(it.value()); }
        }
    } else if (value.isArray()) {
        for (const auto& child : value.toArray()) { result += paragraphs(child); }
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
    void listFilter_data();
    void listFilter();
    void listManifestFailures_data();
    void listManifestFailures();
    void listDepthLimit();
    void listFailurePreservesTarget();
    void listNegativeControl();
    void realListPdf_data();
    void realListPdf();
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
    int listPrefixes = 0, listSuffixes = 0;
    QCOMPARE(withoutListBoundaries(result, &listPrefixes, &listSuffixes), original);
    QCOMPARE(listPrefixes, 2);
    QCOMPARE(listSuffixes, 2); // Only two paragraphs directly inside the list.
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

void TextWrapTests::listFilter_data()
{
    QTest::addColumn<bool>("styled");
    QTest::newRow("default") << false;
    QTest::newRow("prose-profile-not-inherited") << true;
}

void TextWrapTests::listFilter()
{
    if (QStandardPaths::findExecutable("pandoc").isEmpty()) { QSKIP("Pandoc unavailable"); }
    QFETCH(bool, styled);
    QTemporaryDir directory;
    const QString filter = directory.filePath("latex_paragraphs.lua");
    QVERIFY(QFile::copy(QStringLiteral(MDGUI_WRAP_FILTER), filter));
    QVERIFY(writeBytes(directory.filePath("paragraph-style.tsv"), styled
        ? QByteArray("right\t20.000\t30.000\t40.000\t2.500\n") : QByteArray("disabled\n")));
    QVERIFY(writeBytes(directory.filePath("diagram-figures.tsv"),
        "figure.png\tExact caption\nfigure-tight.png\tTight caption\n"));
    const QByteArray source = readBytes(QStringLiteral(MDGUI_FIXTURE_DIR) + "/pdf-list-wrap.md")
        + "\n## Exclusions\n\n- BeforeBlocks\n\n  ```text\n  CodeBlockUnchanged\n  ```\n\n"
          "  > Quoted paragraph\n  >\n  > - Quoted list unchanged\n\n"
          "  | A | B |\n  |---|---|\n  | Cell | `code` |\n\n"
          "  ![Image](image.png)\n\n  ![Diagram](figure.png)\n\n  *Exact caption*\n";
    const auto parsed = runTool("pandoc", {"--from=gfm", "--to=json"}, source);
    QCOMPARE(parsed.code, 0);
    auto original = QJsonDocument::fromJson(parsed.output).object();
    QJsonArray blocks;
    for (const auto& value : original.value("blocks").toArray()) {
        if (value.toObject().value("t") != "Para") { blocks.append(value); }
    }
    // Generated figures can also contain adjacent Plain nodes in tight items.
    const auto figure = runTool("pandoc", {"--from=gfm", "--to=json"},
                                "![Diagram](figure-tight.png)\n\n*Tight caption*\n");
    QCOMPARE(figure.code, 0);
    QJsonArray tight;
    for (const auto& value : QJsonDocument::fromJson(figure.output).object().value("blocks").toArray()) {
        auto block = value.toObject();
        block["t"] = "Plain";
        tight.append(block);
    }
    QCOMPARE(tight.size(), 2);
    blocks.append(QJsonObject{{"t", "BulletList"}, {"c", QJsonArray{tight}}});
    original["blocks"] = blocks;
    const auto after = runTool("pandoc", {"--from=json", "--to=latex", "--lua-filter=" + filter,
        QStringLiteral("--lua-filter=") + MDGUI_AST_INSPECTOR}, QJsonDocument(original).toJson());
    QVERIFY2(after.code == 0, after.error.constData());
    const auto result = QJsonDocument::fromJson(after.error).object();
    QVERIFY(!result.isEmpty());
    int prefixes = 0, suffixes = 0;
    QCOMPARE(withoutListBoundaries(result, &prefixes, &suffixes), original);
    QCOMPARE(prefixes, 9);
    QCOMPARE(suffixes, prefixes);
    QVERIFY(!after.output.contains("\\linespread"));
    QVERIFY(!after.output.contains("\\hspace*"));
    QVERIFY(!after.output.contains("\\raggedleft"));
    QVERIFY(after.output.contains("\\setcounter{enumi}{6}"));
    QVERIFY(after.output.contains("\\tightlist"));
}

void TextWrapTests::listManifestFailures_data()
{
    QTest::addColumn<QByteArray>("caption");
    QTest::newRow("missing") << QByteArray();
    QTest::newRow("wrong-text") << QByteArray("*Wrong caption*");
    QTest::newRow("wrong-style") << QByteArray("Exact caption");
}

void TextWrapTests::listManifestFailures()
{
    if (QStandardPaths::findExecutable("pandoc").isEmpty()) { QSKIP("Pandoc unavailable"); }
    QFETCH(QByteArray, caption);
    QTemporaryDir directory;
    const QString filter = directory.filePath("latex_paragraphs.lua");
    QVERIFY(QFile::copy(QStringLiteral(MDGUI_WRAP_FILTER), filter));
    QVERIFY(writeBytes(directory.filePath("paragraph-style.tsv"), "disabled\n"));
    QVERIFY(writeBytes(directory.filePath("diagram-figures.tsv"), "figure.png\tExact caption\n"));
    const auto result = runTool("pandoc", {"--from=gfm", "--to=latex", "--lua-filter=" + filter},
        "- ![Diagram](figure.png)\n\n  " + caption + "\n");
    QVERIFY(result.code != 0);
    QVERIFY(result.error.contains("figure caption is missing or changed"));
}

void TextWrapTests::listDepthLimit()
{
    if (QStandardPaths::findExecutable("pandoc").isEmpty()) { QSKIP("Pandoc unavailable"); }
    QTemporaryDir directory;
    const QString filter = directory.filePath("latex_paragraphs.lua");
    QVERIFY(QFile::copy(QStringLiteral(MDGUI_WRAP_FILTER), filter));
    QVERIFY(writeBytes(directory.filePath("paragraph-style.tsv"), "disabled\n"));
    QVERIFY(writeBytes(directory.filePath("diagram-figures.tsv"), {}));
    const auto parsed = runTool("pandoc", {"--from=gfm", "--to=json"}, "- Leaf\n");
    QCOMPARE(parsed.code, 0);
    for (const int depth : {32, 33}) {
        auto document = QJsonDocument::fromJson(parsed.output).object();
        QJsonValue block = document.value("blocks").toArray().first();
        for (int index = 1; index < depth; ++index) {
            block = QJsonObject{{"t", "BulletList"}, {"c", QJsonArray{QJsonArray{block}}}};
        }
        document["blocks"] = QJsonArray{block};
        const auto result = runTool("pandoc", {"--from=json", "--to=latex", "--lua-filter=" + filter},
                                    QJsonDocument(document).toJson());
        if (depth == 32) { QVERIFY2(result.code == 0, result.error.constData()); }
        else {
            QVERIFY(result.code != 0);
            QVERIFY(result.error.contains("list nesting exceeds the wrapping limit"));
        }
    }
}

void TextWrapTests::listFailurePreservesTarget()
{
    if (QStandardPaths::findExecutable("pandoc").isEmpty()
        || QStandardPaths::findExecutable("xelatex").isEmpty()) {
        QSKIP("Pandoc and XeLaTeX required");
    }
    QTemporaryDir directory;
    const QString target = directory.filePath("previous.pdf");
    QVERIFY(writeBytes(target, "previous"));
    QString source;
    for (int depth = 0; depth < 33; ++depth) { source += QString(depth * 2, ' ') + "- Node\n"; }
    ExportOptions options;
    options.overwrite = true;
    ExportService service(nullptr, {}, QStandardPaths::findExecutable("xelatex"));
    QSignalSpy finished(&service, &ExportService::finished);
    QVERIFY(service.start(source, {}, target, ExportService::Format::Pdf, options));
    QVERIFY(!finished.isEmpty() || finished.wait(10000));
    QVERIFY(!finished.first().at(0).toBool());
    QVERIFY(finished.first().at(1).toString().contains("list nesting exceeds the wrapping limit"));
    QCOMPARE(readBytes(target), QByteArray("previous"));
    QVERIFY(QDir(directory.path()).entryList({".mdgui-export-*"}, QDir::Dirs | QDir::Hidden).isEmpty());
}

void TextWrapTests::listNegativeControl()
{
    for (const QString& tool : {"pandoc", "xelatex", "pdftotext"}) {
        if (QStandardPaths::findExecutable(tool).isEmpty()) { QSKIP(qPrintable(tool + " unavailable")); }
    }
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_WRAP_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath("list-before.pdf");
    QVERIFY(!QFile::exists(target));
    const auto baseline = runTool("pandoc", {"--from=gfm", "--standalone", "--pdf-engine=xelatex",
        "--variable=mainfont:DejaVu Serif", "--variable=monofont:DejaVu Sans Mono",
        "--variable=geometry:paperwidth=210mm,paperheight=297mm,left=25mm,right=25mm,top=25mm,bottom=25mm",
        "--output=" + target}, readBytes(QStringLiteral(MDGUI_FIXTURE_DIR) + "/pdf-list-wrap.md"));
    QVERIFY2(baseline.code == 0, baseline.error.constData());
    const auto bbox = runTool("pdftotext", {"-bbox", target, "-"});
    QCOMPARE(bbox.code, 0);
    const auto extracted = words(bbox.output);
    QVERIFY(!extracted.isEmpty());
    QVERIFY(std::any_of(extracted.cbegin(), extracted.cend(), [](const Word& word) {
        return word.box.right() > (210 - 25) * 72 / 25.4 + 10;
    }));
}

void TextWrapTests::realListPdf_data()
{
    QTest::addColumn<int>("profile");
    QTest::newRow("a4-default") << 0;
    QTest::newRow("a5-12pt-prose-profile") << 1;
    QTest::newRow("a4-sans11") << 2;
    QTest::newRow("long-item-across-pages") << 3;
}

void TextWrapTests::realListPdf()
{
    for (const QString& tool : {"pandoc", "xelatex", "pdftotext"}) {
        if (QStandardPaths::findExecutable(tool).isEmpty()) { QSKIP(qPrintable(tool + " unavailable")); }
    }
    QFETCH(int, profile);
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_WRAP_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath(QStringLiteral("list-%1.pdf").arg(profile));
    ExportOptions options;
    if (profile == 1) {
        options.page.paper = PageOptions::Paper::A5;
        options.page.leftMm = options.page.rightMm = 15;
        options.pdfText.size = PdfTextOptions::Size::Pt12;
        options.paragraph.enabled = true;
        options.paragraph.alignment = ParagraphOptions::Alignment::Right;
        options.paragraph.firstLineMm = 20;
        options.paragraph.beforePt = 10;
        options.paragraph.afterPt = 12;
        options.paragraph.lineSpacing = 2.5;
    } else if (profile == 2) {
        options.pdfFont = "DejaVu Sans";
        options.pdfText.size = PdfTextOptions::Size::Pt11;
    }
    QByteArray source = readBytes(QStringLiteral(MDGUI_FIXTURE_DIR) + "/pdf-list-wrap.md");
    QVERIFY(!source.isEmpty());
    if (profile == 3) {
        source += "\n## Long item\n\n1. ДлинныйПункт ";
        for (int index = 0; index < 200; ++index) {
            source += QStringLiteral("Проверка состояния сохраняет порядок уведомлений и представление документа. ").toUtf8();
        }
        source += QStringLiteral("ДлинныйКонец\n").toUtf8();
    }
    ExportService service(nullptr, {}, QStandardPaths::findExecutable("xelatex"));
    QSignalSpy finished(&service, &ExportService::finished);
    QString error;
    QVERIFY2(service.start(QString::fromUtf8(source), {}, target, ExportService::Format::Pdf,
                           options, &error), qPrintable(error));
    QVERIFY(!finished.isEmpty() || finished.wait(60000));
    QVERIFY2(finished.first().at(0).toBool(), qPrintable(finished.first().at(1).toString()));
    const auto bbox = runTool("pdftotext", {"-bbox", target, "-"});
    QCOMPARE(bbox.code, 0);
    const auto extracted = words(bbox.output);
    QVERIFY(extracted.size() > 100);
    const qreal left = options.page.leftMm * 72 / 25.4;
    const qreal right = (options.page.sizeMm().width() - options.page.rightMm) * 72 / 25.4;
    const qreal bottom = (options.page.sizeMm().height() - options.page.bottomMm) * 72 / 25.4;
    QString all, joined;
    QMap<QString, Word> anchors;
    for (qsizetype index = 0; index < extracted.size(); ++index) {
        const auto& word = extracted[index];
        if (word.box.top() >= bottom) { continue; } // Page-number footers, not list text.
        const qreal tolerance = !word.text.isEmpty() && word.text.back().isPunct() ? 3 : 1;
        QVERIFY2(word.box.left() >= left - tolerance && word.box.right() <= right + tolerance,
                 qPrintable(QStringLiteral("%1 [%2, %3], page [%4, %5]")
                     .arg(word.text).arg(word.box.left()).arg(word.box.right()).arg(left).arg(right)));
        all += word.text;
        QString text = word.text;
        if (text.endsWith('-') && index + 1 < extracted.size()
            && (extracted[index + 1].page != word.page
                || extracted[index + 1].box.top() > word.box.top() + 2)) {
            text.chop(1); // Only the native writer's discretionary line-end hyphen.
        }
        joined += text;
        anchors.insert(word.text, word);
    }
    const auto parsed = runTool("pandoc", {"--from=gfm", "--to=json"}, source);
    QCOMPARE(parsed.code, 0);
    const auto expected = paragraphs(QJsonDocument::fromJson(parsed.output).object().value("blocks"));
    QVERIFY(expected.size() >= 9);
    for (const auto& paragraph : expected) {
        QVERIFY2(compact(all).contains(compact(paragraph)) || compact(joined).contains(compact(paragraph)),
                 qPrintable(paragraph));
    }
    for (const QString& marker : {"ПервыйПункт", "ВложенныйПункт", "СвободныйПункт",
                                  "ПродолжениеПункта", "7.", "8.", "9."}) {
        QVERIFY2(anchors.contains(marker), qPrintable(marker));
    }
    const auto first = anchors.value("ПервыйПункт");
    QVERIFY(first.box.left() > left + 15);
    QVERIFY(anchors.value("ВложенныйПункт").box.left() > first.box.left() + 15);
    QVERIFY(qAbs(anchors.value("СвободныйПункт").box.left()
                 - anchors.value("ПродолжениеПункта").box.left()) < 1);
    QVERIFY(qAbs(anchors.value("7.").box.left() - anchors.value("9.").box.left()) < 1);
    const int size = profile == 1 ? 12 : profile == 2 ? 11 : 10;
    QVERIFY(qAbs(first.box.height() - size) < 0.3);
    qreal nextLine = bottom;
    for (const auto& word : extracted) {
        if (word.page == first.page && word.box.top() > first.box.top() + 5) {
            nextLine = qMin(nextLine, word.box.top());
        }
    }
    const qreal lineStep = nextLine - first.box.top();
    QVERIFY2(lineStep > size * 1.1 && lineStep < size * 1.4,
             "List text must not inherit the prose profile's 2.5 line spacing");
    if (profile == 3) {
        QVERIFY(anchors.contains("ДлинныйПункт") && anchors.contains("ДлинныйКонец"));
        QVERIFY(anchors.value("ДлинныйКонец").page >= anchors.value("ДлинныйПункт").page + 2);
    }
}

QTEST_MAIN(TextWrapTests)
#include "text_wrap_tests.moc"
