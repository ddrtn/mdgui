#include "export/export_service.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QProcess>
#include <QRectF>
#include <QScopeGuard>
#include <QSet>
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

struct Result {
    int code = -1;
    QByteArray output;
    QByteArray error;
};

Result run(const QString& tool, const QStringList& arguments, const QByteArray& input = {})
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
    return readBytes(QStringLiteral(MDGUI_FIXTURE_DIR) + "/pdf-code-wrap.md");
}

QString compact(const QString& text)
{
    QString result;
    for (const auto character : text.normalized(QString::NormalizationForm_C)) {
        if (!character.isSpace()) { result += character; }
    }
    return result;
}

QStringList codeBlocks(const QJsonValue& value)
{
    QStringList result;
    if (value.isObject()) {
        const auto object = value.toObject();
        if (object.value("t") == "CodeBlock") {
            result.append(object.value("c").toArray().at(1).toString());
        } else {
            for (auto it = object.begin(); it != object.end(); ++it) { result += codeBlocks(it.value()); }
        }
    } else if (value.isArray()) {
        for (const auto& child : value.toArray()) { result += codeBlocks(child); }
    }
    return result;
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
    std::sort(result.begin(), result.end(), [](const Word& a, const Word& b) {
        return a.page != b.page ? a.page < b.page : a.box.top() < b.box.top();
    });
    for (qsizetype first = 0; first < result.size();) {
        qsizetype last = first + 1;
        while (last < result.size() && result[last].page == result[first].page
               && result[last].box.top() - result[first].box.top() < 2) { ++last; }
        std::sort(result.begin() + first, result.begin() + last, [](const Word& a, const Word& b) {
            return a.box.left() < b.box.left();
        });
        first = last;
    }
    return result;
}

QSet<QString> codeColors(const QString& pdf)
{
    const auto result = run("pdftohtml", {"-xml", "-stdout", "-i", pdf});
    if (result.code != 0) { return {}; }
    QSet<QString> colors;
    QXmlStreamReader xml(result.output);
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isStartElement() && xml.name() == QStringLiteral("fontspec")
            && xml.attributes().value("family").contains(u"Mono")) {
            colors.insert(xml.attributes().value("color").toString());
        }
    }
    return xml.hasError() ? QSet<QString>() : colors;
}
} // namespace

class CodeWrapTests : public QObject {
    Q_OBJECT
private slots:
    void metadata_data();
    void metadata();
    void noCode();
    void scopedArguments_data();
    void scopedArguments();
    void realPdf_data();
    void realPdf();
    void oldDependencyPreservesTarget();
};

void CodeWrapTests::metadata_data()
{
    QTest::addColumn<int>("form");
    QTest::newRow("empty") << 0;
    QTest::newRow("blocks") << 1;
    QTest::newRow("list") << 2;
}

void CodeWrapTests::metadata()
{
    if (QStandardPaths::findExecutable("pandoc").isEmpty()) { QSKIP("Pandoc unavailable"); }
    QFETCH(int, form);
    const auto parsed = run("pandoc", {"--from=gfm", "--to=json"}, fixture());
    QCOMPARE(parsed.code, 0);
    auto original = QJsonDocument::fromJson(parsed.output).object();
    const QJsonObject previous{{"t", "MetaBlocks"}, {"c", QJsonArray{QJsonObject{
        {"t", "RawBlock"}, {"c", QJsonArray{"latex", "% Existing header"}}}}}};
    if (form) {
        original["meta"] = QJsonObject{{"header-includes", form == 1 ? previous
            : QJsonObject{{"t", "MetaList"}, {"c", QJsonArray{previous}}}}};
    }
    const auto after = run("pandoc", {"--from=json", "--to=latex",
        QStringLiteral("--lua-filter=") + MDGUI_CODE_FILTER,
        QStringLiteral("--lua-filter=") + MDGUI_AST_INSPECTOR}, QJsonDocument(original).toJson());
    QVERIFY2(after.code == 0, after.error.constData());
    auto result = QJsonDocument::fromJson(after.error).object();
    QVERIFY(!result.isEmpty());
    auto meta = result.value("meta").toObject();
    auto includes = meta.value("header-includes").toObject().value("c").toArray();
    QCOMPARE(includes.size(), form ? 2 : 1);
    const auto appended = includes.takeAt(includes.size() - 1).toObject();
    const QString header = appended.value("c").toArray().first().toObject()
                               .value("c").toArray().at(1).toString();
    QVERIFY(header.contains("breaknonspaceingroup"));
    QVERIFY(header.contains("commandchars=none"));
    QVERIFY(header.contains("breakanywheresymbolpre={}"));
    QVERIFY(header.contains("\\MDGUICodePreserveText"));
    QVERIFY(header.contains("\\XeTeXgenerateactualtext=1"));
    QVERIFY(!header.contains("DO_NOT_READ")); // No source text can enter trusted raw TeX.
    if (form == 1) { meta["header-includes"] = includes.first(); }
    else if (form == 2) { meta["header-includes"] = QJsonObject{{"t", "MetaList"}, {"c", includes}}; }
    else { meta.remove("header-includes"); }
    result["meta"] = meta;
    QCOMPARE(result, original); // Complete source AST and every code attribute remain exact.
    QVERIFY(after.output.contains("\\NormalTok{"));
    QVERIFY(after.output.contains("\\begin{verbatim}"));
}

void CodeWrapTests::noCode()
{
    if (QStandardPaths::findExecutable("pandoc").isEmpty()) { QSKIP("Pandoc unavailable"); }
    const QByteArray source = "# Heading\n\nText and `inline code`.\n";
    const auto before = run("pandoc", {"--from=gfm", "--to=json"}, source);
    QCOMPARE(before.code, 0);
    const auto after = run("pandoc", {"--from=gfm", "--to=latex",
        QStringLiteral("--lua-filter=") + MDGUI_CODE_FILTER,
        QStringLiteral("--lua-filter=") + MDGUI_AST_INSPECTOR}, source);
    QVERIFY2(after.code == 0, after.error.constData());
    QCOMPARE(QJsonDocument::fromJson(after.error), QJsonDocument::fromJson(before.output));
    QVERIFY(!after.output.contains("fvextra"));
}

void CodeWrapTests::scopedArguments_data()
{
    QTest::addColumn<int>("format");
    QTest::addColumn<bool>("typst");
    for (int index = 0; index < 5; ++index) {
        QTest::newRow(qPrintable(QString::number(index))) << index << false;
    }
    QTest::newRow("typst") << 0 << true;
}

void CodeWrapTests::scopedArguments()
{
    QFETCH(int, format);
    QFETCH(bool, typst);
    QTemporaryDir directory;
    const QString helper = QString::fromUtf8(MDGUI_FAKE_CONVERTER);
    const QString engine = directory.filePath(typst ? "typst" : "xelatex");
    QVERIFY(QFile::link(helper, engine));
    const auto selected = static_cast<ExportService::Format>(format);
    if (selected == ExportService::Format::Odt && QStandardPaths::findExecutable("pandoc").isEmpty()) {
        QSKIP("Pandoc required for ODT");
    }
    ExportService service(nullptr, selected == ExportService::Format::Odt ? QString() : helper, engine);
    QSignalSpy finished(&service, &ExportService::finished);
    const QString target = directory.filePath("result." + ExportService::extension(selected));
    QVERIFY(service.start(QString::fromUtf8(fixture()), {}, target, selected));
    QVERIFY(!finished.isEmpty() || finished.wait(10000));
    QVERIFY2(finished.first().at(0).toBool(), qPrintable(finished.first().at(1).toString()));
    if (selected == ExportService::Format::Odt) { QVERIFY(readBytes(target).startsWith("PK")); return; }
    const auto result = QJsonDocument::fromJson(readBytes(target)).object();
    QCOMPARE(result.value("input").toString(), QString::fromUtf8(fixture()));
    int count = 0;
    for (const auto& argument : result.value("arguments").toArray()) {
        if (argument.toString().endsWith("/latex_code.lua")) { ++count; }
    }
    QCOMPARE(count, selected == ExportService::Format::Pdf && !typst ? 1 : 0);
}

void CodeWrapTests::realPdf_data()
{
    QTest::addColumn<int>("profile");
    QTest::newRow("a4-default") << 0;
    QTest::newRow("a5-serif12") << 1;
    QTest::newRow("a4-liberation11") << 2;
    QTest::newRow("long-code-block") << 3;
}

void CodeWrapTests::realPdf()
{
    for (const QString& tool : {"pandoc", "xelatex", "pdftotext", "pdftohtml"}) {
        if (QStandardPaths::findExecutable(tool).isEmpty()) { QSKIP(qPrintable(tool + " unavailable")); }
    }
    QFETCH(int, profile);
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_CODE_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath(QStringLiteral("code-%1.pdf").arg(profile));
    const QString before = QDir(root).filePath(QStringLiteral("before-%1.pdf").arg(profile));
    QVERIFY(!QFile::exists(before));
    ExportOptions options;
    if (profile == 1) {
        options.page.paper = PageOptions::Paper::A5;
        options.page.leftMm = options.page.rightMm = 15;
        options.pdfText.size = PdfTextOptions::Size::Pt12;
    } else if (profile == 2) {
        options.pdfMonoFont = "Liberation Mono";
        options.pdfText.size = PdfTextOptions::Size::Pt11;
    }
    QByteArray source = fixture();
    if (profile == 3) {
        source += "\n```python\nLongStart\n";
        for (int index = 0; index < 100; ++index) {
            source += QStringLiteral("print(\"Строка %1: ОченьДлинныйИдентификаторДляПроверкиПереносаБезПотериСимволов_01234567890123456789012345678901234567890123456789\")\n")
                .arg(index, 3, 10, QChar('0')).toUtf8();
        }
        source += "LongEnd\n```\n";
    }
    const auto size = options.page.sizeMm();
    QStringList arguments{"--from=gfm", "--standalone", "--pdf-engine=xelatex",
        "--variable=mainfont:" + options.pdfFont, "--variable=monofont:" + options.pdfMonoFont,
        QStringLiteral("--variable=geometry:paperwidth=%1mm,paperheight=%2mm,left=%3mm,right=%4mm,top=25mm,bottom=25mm")
            .arg(size.width()).arg(size.height()).arg(options.page.leftMm).arg(options.page.rightMm),
        "--output=" + before};
    if (profile == 1 || profile == 2) {
        arguments.append(QStringLiteral("--variable=fontsize:%1pt").arg(profile == 1 ? 12 : 11));
    }
    const auto control = run("pandoc", arguments, source);
    QVERIFY2(control.code == 0, control.error.constData());
    const auto oldBbox = run("pdftotext", {"-bbox", before, "-"});
    QCOMPARE(oldBbox.code, 0);
    const auto oldWords = words(oldBbox.output);
    const qreal left = options.page.leftMm * 72 / 25.4;
    const qreal right = (size.width() - options.page.rightMm) * 72 / 25.4;
    QVERIFY(std::any_of(oldWords.cbegin(), oldWords.cend(), [right](const Word& word) {
        return word.box.right() > right + 10;
    })); // Same font/page, without the fix: a successful export still overflows.
    ExportService service(nullptr, {}, QStandardPaths::findExecutable("xelatex"));
    QSignalSpy finished(&service, &ExportService::finished);
    QString error;
    QVERIFY2(service.start(QString::fromUtf8(source), {}, target, ExportService::Format::Pdf,
                           options, &error), qPrintable(error));
    QVERIFY(!finished.isEmpty() || finished.wait(60000));
    QVERIFY2(finished.first().at(0).toBool(), qPrintable(finished.first().at(1).toString()));
    const auto bbox = run("pdftotext", {"-bbox", target, "-"});
    QCOMPARE(bbox.code, 0);
    const auto extracted = words(bbox.output);
    QVERIFY(extracted.size() > 80);
    QString text;
    QMap<QString, Word> anchors, oldAnchors;
    for (const auto& word : oldWords) { oldAnchors.insert(word.text, word); }
    for (const auto& word : extracted) {
        if (word.box.top() > (size.height() - 25) * 72 / 25.4) { continue; }
        const qreal tolerance = !word.text.isEmpty() && word.text.back().isPunct() ? 3 : 1;
        QVERIFY2(word.box.left() >= left - tolerance && word.box.right() <= right + tolerance,
                 qPrintable(QStringLiteral("%1 [%2, %3], page [%4, %5]")
                     .arg(word.text).arg(word.box.left()).arg(word.box.right()).arg(left).arg(right)));
        text += word.text;
        anchors.insert(word.text, word);
    }
    const auto parsed = run("pandoc", {"--from=gfm", "--to=json"}, source);
    QCOMPARE(parsed.code, 0);
    const auto code = codeBlocks(QJsonDocument::fromJson(parsed.output).object().value("blocks"));
    QVERIFY(code.size() >= 7);
    for (const auto& block : code) { QVERIFY2(compact(text).contains(compact(block)), qPrintable(block)); }
    for (const QString& marker : {"PlainStart", "VerbatimStart", "private", "def"}) {
        QVERIFY(anchors.contains(marker) && oldAnchors.contains(marker));
        QVERIFY(qAbs(anchors.value(marker).box.height() - oldAnchors.value(marker).box.height()) < 0.01);
        QVERIFY(qAbs(anchors.value(marker).box.width() - oldAnchors.value(marker).box.width()) < 0.01);
        if (marker != "private") {
            QVERIFY(qAbs(anchors.value(marker).box.left() - oldAnchors.value(marker).box.left()) < 0.01);
        }
    }
    // fvextra uses actual monospaced spaces rather than fancyvrb's narrower
    // control spaces. Verify the four source spaces, not the old visual defect.
    QVERIFY(anchors.contains("public"));
    const qreal cell = anchors.value("PlainStart").box.width() / 10;
    QVERIFY(qAbs(anchors.value("private").box.left() - anchors.value("public").box.left()
                 - 4 * cell) < 0.01);
    QVERIFY(anchors.value("def").box.left() > left + 20); // Nested list width/indentation.
    const auto colors = codeColors(target);
    QVERIFY(colors.size() >= 4);
    QCOMPARE(colors, codeColors(before));
    if (profile == 3) {
        QVERIFY(anchors.contains("LongStart") && anchors.contains("LongEnd"));
        QVERIFY(anchors.value("LongEnd").page >= anchors.value("LongStart").page + 2);
    }
}

void CodeWrapTests::oldDependencyPreservesTarget()
{
    if (QStandardPaths::findExecutable("pandoc").isEmpty()
        || QStandardPaths::findExecutable("xelatex").isEmpty()) { QSKIP("PDF tools unavailable"); }
    QTemporaryDir directory;
    QVERIFY(writeBytes(directory.filePath("fvextra.sty"),
        "\\NeedsTeXFormat{LaTeX2e}\n\\ProvidesPackage{fvextra}[2022/11/29 old test stub]\n"));
    const bool hadEnvironment = qEnvironmentVariableIsSet("TEXINPUTS");
    const QByteArray previous = qgetenv("TEXINPUTS");
    const auto restore = qScopeGuard([&] {
        if (hadEnvironment) { qputenv("TEXINPUTS", previous); } else { qunsetenv("TEXINPUTS"); }
    });
    qputenv("TEXINPUTS", QFile::encodeName(directory.path()) + QDir::listSeparator().toLatin1() + previous);
    const QString target = directory.filePath("previous.pdf");
    QVERIFY(writeBytes(target, "previous"));
    ExportOptions options;
    options.overwrite = true;
    ExportService service(nullptr, {}, QStandardPaths::findExecutable("xelatex"));
    QSignalSpy finished(&service, &ExportService::finished);
    QVERIFY(service.start(QString::fromUtf8(fixture()), {}, target, ExportService::Format::Pdf, options));
    QVERIFY(!finished.isEmpty() || finished.wait(60000));
    QVERIFY(!finished.first().at(0).toBool());
    const QString message = finished.first().at(1).toString();
    QVERIFY2(message.contains("fvextra 1.5 or newer required"), qPrintable(message));
    QCOMPARE(readBytes(target), QByteArray("previous"));
    QVERIFY(QDir(directory.path()).entryList({".mdgui-export-*"}, QDir::Dirs | QDir::Hidden).isEmpty());
}

QTEST_MAIN(CodeWrapTests)
#include "code_wrap_tests.moc"
