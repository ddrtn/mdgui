#include "export/export_service.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QXmlStreamReader>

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

QByteArray line(int characters)
{
    return "StartMarker" + QByteArray(characters, 'x') + "EndMarker";
}

QByteArray source(const QByteArray& code)
{
    return "BeforeMarker\n\n```\n" + code + "\n```\n\nAfterMarker\n";
}

QByteArray inject(const QByteArray& markdown, const QString& trustedTex)
{
    const auto parsed = run("pandoc", {"--from=gfm", "--to=json"}, markdown);
    if (parsed.code != 0) { return {}; }
    auto document = QJsonDocument::fromJson(parsed.output).object();
    auto blocks = document.value("blocks").toArray();
    blocks.prepend(QJsonObject{{"t", "RawBlock"}, {"c", QJsonArray{"latex", trustedTex}}});
    document["blocks"] = blocks;
    return QJsonDocument(document).toJson();
}

QStringList pdfArguments(const QString& target)
{
    return {"--from=json", "--standalone", "--pdf-engine=xelatex",
        "--pdf-engine-opt=-halt-on-error", "--variable=mainfont:DejaVu Serif",
        "--variable=monofont:DejaVu Sans Mono", "--variable=geometry:a4paper,margin=25mm",
        QStringLiteral("--lua-filter=") + MDGUI_CODE_FILTER, "--output=" + target};
}

QString compact(const QString& text)
{
    QString result;
    for (const auto character : text) {
        if (!character.isSpace()) { result += character; }
    }
    return result;
}
} // namespace

class CodeLimitTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void negativeControl();
    void geometry_data();
    void geometry();
    void boundary_data();
    void boundary();
    void missingHook();
};

void CodeLimitTests::initTestCase()
{
    for (const QString& tool : {"pandoc", "xelatex", "pdftotext"}) {
        if (QStandardPaths::findExecutable(tool).isEmpty()) { QSKIP(qPrintable(tool + " unavailable")); }
    }
}

void CodeLimitTests::negativeControl()
{
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_CODE_LIMIT_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath("unchecked.pdf");
    QVERIFY(!QFile::exists(target));
    // Test-only raw AST: bypass just the new guard, keeping the exact wrapping,
    // font, source text and page. Application input never accepts this raw TeX.
    const auto input = inject(source(line(6000)),
        "\\let\\FancyVerbFormatLine\\MDGUICodeFormatLine");
    QVERIFY(!input.isEmpty());
    const auto result = run("pandoc", pdfArguments(target), input);
    QVERIFY2(result.code == 0, result.error.constData());
    const auto text = run("pdftotext", {target, "-"});
    QCOMPARE(text.code, 0);
    QVERIFY(text.output.contains("StartMarker"));
    QVERIFY(!text.output.contains("EndMarker"));
    QVERIFY(text.output.contains("AfterMarker")); // Converter success is not data preservation.
}

void CodeLimitTests::geometry_data()
{
    QTest::addColumn<int>("profile");
    QTest::addColumn<bool>("accepted");
    QTest::newRow("a4-plain-fits") << 0 << true;
    QTest::newRow("same-line-a5-rejected") << 1 << false;
    QTest::newRow("same-line-size12-rejected") << 2 << false;
    QTest::newRow("same-line-large-margins-rejected") << 3 << false;
    QTest::newRow("highlighted-new-target-rejected") << 4 << false;
    QTest::newRow("quoted-rejected") << 5 << false;
    QTest::newRow("list-rejected") << 6 << false;
    QTest::newRow("a4-other-font-fits") << 7 << true;
    QTest::newRow("landscape-a5-rejected") << 8 << false;
}

void CodeLimitTests::geometry()
{
    QFETCH(int, profile);
    QFETCH(bool, accepted);
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_CODE_LIMIT_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath(QStringLiteral("limit-%1.pdf").arg(profile));
    const QString sourcePath = QDir(root).filePath(QStringLiteral("source-%1.md").arg(profile));
    QVERIFY(!QFile::exists(target));
    ExportOptions options;
    if (profile == 1 || profile == 8) {
        options.page.paper = PageOptions::Paper::A5;
        options.page.leftMm = options.page.rightMm = 15;
        options.page.landscape = profile == 8;
    }
    if (profile == 2) { options.pdfText.size = PdfTextOptions::Size::Pt12; }
    if (profile == 3) {
        options.page.leftMm = options.page.rightMm = 40;
        options.page.topMm = options.page.bottomMm = 40;
    }
    if (profile == 7) { options.pdfMonoFont = "Liberation Mono"; }
    const auto code = line(profile >= 4 && profile <= 6 ? 6000 : 4000);
    QByteArray markdown = source(code);
    if (profile == 4) { markdown = "```python\n\"" + code + "\"\n```\n"; }
    if (profile == 5) { markdown = "> ```\n> " + code + "\n> ```\n"; }
    if (profile == 6) { markdown = "1. Item\n\n   ```\n   " + code + "\n   ```\n"; }
    QVERIFY(writeBytes(sourcePath, markdown));
    const bool previous = !accepted && profile != 4;
    if (previous) { QVERIFY(writeBytes(target, "previous PDF")); }
    options.overwrite = previous;
    ExportService service(nullptr, {}, QStandardPaths::findExecutable("xelatex"));
    QSignalSpy finished(&service, &ExportService::finished);
    QString error;
    QVERIFY2(service.start(QString::fromUtf8(markdown), sourcePath, target,
                           ExportService::Format::Pdf, options, &error), qPrintable(error));
    QVERIFY(!finished.isEmpty() || finished.wait(60000));
    const QString message = finished.first().at(1).toString();
    QVERIFY2(finished.first().at(0).toBool() == accepted, qPrintable(message));
    QVERIFY(!service.isBusy());
    QCOMPARE(readBytes(sourcePath), markdown);
    QVERIFY(QDir(root).entryList({".mdgui-export-*"}, QDir::Dirs | QDir::Hidden).isEmpty());
    if (!accepted) {
        QVERIFY2(message.contains("одна строка кода"), qPrintable(message));
        QVERIFY(message.contains("MDGUI code line exceeds page height"));
        if (previous) { QCOMPARE(readBytes(target), QByteArray("previous PDF")); }
        else { QVERIFY(!QFile::exists(target)); }
        return;
    }
    const auto bbox = run("pdftotext", {"-bbox", target, "-"});
    QCOMPARE(bbox.code, 0);
    QXmlStreamReader xml(bbox.output);
    const auto page = options.page;
    const auto size = page.sizeMm();
    QString text;
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isStartElement() && xml.name() == QStringLiteral("word")) {
            const auto a = xml.attributes();
            const qreal y = a.value("yMin").toDouble();
            if (y >= (size.height() - page.bottomMm) * 72 / 25.4) { continue; }
            const qreal xMin = a.value("xMin").toDouble();
            const qreal xMax = a.value("xMax").toDouble();
            const qreal yMax = a.value("yMax").toDouble();
            const QString word = xml.readElementText();
            QVERIFY2(xMin >= page.leftMm * 72 / 25.4 - 1, qPrintable(word));
            QVERIFY2(xMax <= (size.width() - page.rightMm) * 72 / 25.4 + 1,
                     qPrintable(word));
            QVERIFY(y >= page.topMm * 72 / 25.4 - 1);
            QVERIFY(yMax <= (size.height() - page.bottomMm) * 72 / 25.4 + 1);
            text += word;
        }
    }
    QVERIFY(!xml.hasError());
    QVERIFY(compact(text).contains(QString::fromUtf8(code)));
    QVERIFY(text.contains("BeforeMarker") && text.contains("AfterMarker"));
}

void CodeLimitTests::boundary_data()
{
    QTest::addColumn<int>("delta");
    QTest::newRow("below-one-sp") << -1;
    QTest::newRow("exact") << 0;
    QTest::newRow("above-one-sp") << 1;
}

void CodeLimitTests::boundary()
{
    QFETCH(int, delta);
    QTemporaryDir directory;
    const QString target = directory.filePath("boundary.pdf");
    // Trusted synthetic box tests exact comparison and inclusion of depth.
    const QString offset = delta < 0 ? "-1sp" : delta > 0 ? "+1sp" : "";
    const auto input = inject(source("short"), QStringLiteral(
        "\\FancyVerbFormatLine{\\rule[-2pt]{0pt}{\\dimexpr\\textheight%1\\relax}}\\par")
        .arg(offset));
    QVERIFY(!input.isEmpty());
    const auto result = run("pandoc", pdfArguments(target), input);
    if (delta > 0) {
        QVERIFY(result.code != 0);
        QVERIFY2(result.error.contains("MDGUI code line exceeds page height"), result.error.constData());
        QVERIFY(!QFile::exists(target));
    } else {
        QVERIFY2(result.code == 0, result.error.constData());
        QVERIFY(readBytes(target).startsWith("%PDF-"));
    }
}

void CodeLimitTests::missingHook()
{
    QTemporaryDir directory;
    QVERIFY(writeBytes(directory.filePath("fvextra.sty"),
        "\\NeedsTeXFormat{LaTeX2e}\n\\ProvidesPackage{fvextra}[2022/11/30 test stub]\n"
        "\\let\\FancyVerbFormatLine\\relax\n"));
    const bool hadEnvironment = qEnvironmentVariableIsSet("TEXINPUTS");
    const QByteArray previous = qgetenv("TEXINPUTS");
    const auto restore = qScopeGuard([&] {
        if (hadEnvironment) { qputenv("TEXINPUTS", previous); } else { qunsetenv("TEXINPUTS"); }
    });
    qputenv("TEXINPUTS", QFile::encodeName(directory.path()) + QDir::listSeparator().toLatin1() + previous);
    const QString target = directory.filePath("previous.pdf");
    QVERIFY(writeBytes(target, "previous PDF"));
    ExportOptions options;
    options.overwrite = true;
    ExportService service(nullptr, {}, QStandardPaths::findExecutable("xelatex"));
    QSignalSpy finished(&service, &ExportService::finished);
    QVERIFY(service.start(QString::fromUtf8(source("short")), {}, target,
                           ExportService::Format::Pdf, options));
    QVERIFY(!finished.isEmpty() || finished.wait(60000));
    QVERIFY(!finished.first().at(0).toBool());
    const QString message = finished.first().at(1).toString();
    QVERIFY2(message.contains("MDGUI code line guard unavailable"), qPrintable(message));
    QCOMPARE(readBytes(target), QByteArray("previous PDF"));
    QVERIFY(QDir(directory.path()).entryList({".mdgui-export-*"}, QDir::Dirs | QDir::Hidden).isEmpty());
}

QTEST_MAIN(CodeLimitTests)
#include "code_limit_tests.moc"
