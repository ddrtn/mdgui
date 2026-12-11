#include "export/export_service.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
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

QByteArray inject(const QByteArray& markdown, const QString& trustedTex)
{
    const auto parsed = run("pandoc", {"--from=gfm", "--to=json"}, markdown);
    if (parsed.code != 0) { return {}; }
    auto document = QJsonDocument::fromJson(parsed.output).object();
    auto blocks = document.value("blocks").toArray();
    // Only test-owned trusted AST can insert raw TeX; never interpolate Markdown.
    blocks.prepend(QJsonObject{{"t", "RawBlock"}, {"c", QJsonArray{"latex", trustedTex}}});
    document["blocks"] = blocks;
    return QJsonDocument(document).toJson();
}

QStringList arguments(const QString& target)
{
    return {"--from=json", "--standalone", "--pdf-engine=xelatex",
        "--pdf-engine-opt=-halt-on-error", "--variable=mainfont:DejaVu Serif",
        "--variable=monofont:DejaVu Sans Mono", "--variable=geometry:a4paper,margin=25mm",
        QStringLiteral("--lua-filter=") + MDGUI_CODE_FILTER, "--output=" + target};
}
} // namespace

class CodeWidthTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void negativeControl();
    void geometry_data();
    void geometry();
    void boundary_data();
    void boundary();
};

void CodeWidthTests::initTestCase()
{
    for (const QString& tool : {"pandoc", "xelatex", "pdftotext"}) {
        if (QStandardPaths::findExecutable(tool).isEmpty()) { QSKIP(qPrintable(tool + " unavailable")); }
    }
}

void CodeWidthTests::negativeControl()
{
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_CODE_WIDTH_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath("unchecked.pdf");
    QVERIFY(!QFile::exists(target));
    auto args = arguments(target);
    args.removeAll("--variable=geometry:a4paper,margin=25mm");
    args.append("--variable=geometry:paperwidth=50mm,paperheight=100mm,"
                "left=24.7mm,right=24.7mm,top=5mm,bottom=5mm");
    const auto input = inject("```\nEndMarker\n```\n", "\\let\\MDGUICodeCheckWidth\\relax");
    QVERIFY(!input.isEmpty());
    const auto result = run("pandoc", args, input);
    QVERIFY2(result.code == 0, result.error.constData());
    const auto bbox = run("pdftotext", {"-bbox", target, "-"});
    QCOMPARE(bbox.code, 0);
    QXmlStreamReader xml(bbox.output);
    bool outside = false;
    QString text;
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isStartElement() && xml.name() == QStringLiteral("word")) {
            const qreal right = xml.attributes().value("xMax").toDouble();
            outside |= right > (50 - 24.7) * 72 / 25.4 + 1;
            text += xml.readElementText();
        }
    }
    QVERIFY(!xml.hasError());
    QVERIFY(text.contains("EndMarker"));
    QVERIFY(outside); // Successful conversion and complete text still violate the margins.
}

void CodeWidthTests::geometry_data()
{
    QTest::addColumn<int>("profile");
    QTest::addColumn<bool>("accepted");
    QTest::newRow("a4-200-spaces") << 0 << true;
    QTest::newRow("a5-40-tabs") << 1 << true;
    QTest::newRow("quote-20mm-rejected") << 2 << false;
    QTest::newRow("nested-list-20mm-rejected") << 3 << false;
    QTest::newRow("same-quote-a4-fits") << 4 << true;
    QTest::newRow("highlighted-quote-new-target-rejected") << 5 << false;
}

void CodeWidthTests::geometry()
{
    QFETCH(int, profile);
    QFETCH(bool, accepted);
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_CODE_WIDTH_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath(QStringLiteral("width-%1.pdf").arg(profile));
    const QString sourcePath = QDir(root).filePath(QStringLiteral("source-%1.md").arg(profile));
    QVERIFY(!QFile::exists(target));
    ExportOptions options;
    if (profile == 1) { options.page.paper = PageOptions::Paper::A5; }
    if (profile == 2 || profile == 3 || profile == 5) {
        options.page.paper = PageOptions::Paper::Custom;
        options.page.widthMm = 50;
        options.page.heightMm = 100;
        options.page.leftMm = options.page.rightMm = 15;
        options.page.topMm = options.page.bottomMm = 5;
    }
    const QByteArray indent = profile == 1 ? QByteArray(40, '\t') : QByteArray(200, ' ');
    QByteArray markdown = "```\n" + indent + "EndMarker\n```\n";
    if (profile == 2 || profile == 4) { markdown = "> > ```\n> > EndMarker\n> > ```\n"; }
    if (profile == 3) { markdown = "1. Item\n\n   1. Item\n\n      ```\n      EndMarker\n      ```\n"; }
    if (profile == 5) { markdown = "> > ```python\n> > \"EndMarker\"\n> > ```\n"; }
    QVERIFY(writeBytes(sourcePath, markdown));
    const bool previous = profile != 5;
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
        QVERIFY2(message.contains("область кода слишком узкая"), qPrintable(message));
        QVERIFY(message.contains("MDGUI code area too narrow"));
        if (previous) { QCOMPARE(readBytes(target), QByteArray("previous PDF")); }
        else { QVERIFY(!QFile::exists(target)); }
        return;
    }
    const auto bbox = run("pdftotext", {"-bbox", target, "-"});
    QCOMPARE(bbox.code, 0);
    QXmlStreamReader xml(bbox.output);
    QString text;
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isStartElement() && xml.name() == QStringLiteral("word")) {
            const auto a = xml.attributes();
            const qreal y = a.value("yMin").toDouble();
            if (y >= (options.page.sizeMm().height() - options.page.bottomMm) * 72 / 25.4) { continue; }
            QVERIFY(a.value("xMin").toDouble() >= options.page.leftMm * 72 / 25.4 - 1);
            QVERIFY(a.value("xMax").toDouble()
                    <= (options.page.sizeMm().width() - options.page.rightMm) * 72 / 25.4 + 1);
            text += xml.readElementText();
        }
    }
    QVERIFY(!xml.hasError());
    QVERIFY(text.contains("EndMarker"));
    QVERIFY(readBytes(target).startsWith("%PDF-"));
}

void CodeWidthTests::boundary_data()
{
    QTest::addColumn<int>("delta");
    QTest::newRow("below-one-sp") << -1;
    QTest::newRow("exact") << 0;
    QTest::newRow("above-one-sp") << 1;
}

void CodeWidthTests::boundary()
{
    QFETCH(int, delta);
    QTemporaryDir directory;
    const QString target = directory.filePath("boundary.pdf");
    const QString offset = delta < 0 ? "-1sp" : delta > 0 ? "+1sp" : "";
    // Trusted synthetic context tests exact arithmetic with the selected font.
    const auto input = inject("```\nshort\n```\n", QStringLiteral(
        "\\begingroup\\ttfamily\\linewidth=\\dimexpr1em+\\fontdimen2\\font%1\\relax"
        "\\MDGUICodeCheckWidth\\endgroup").arg(offset));
    QVERIFY(!input.isEmpty());
    const auto result = run("pandoc", arguments(target), input);
    if (delta < 0) {
        QVERIFY(result.code != 0);
        QVERIFY2(result.error.contains("MDGUI code area too narrow"), result.error.constData());
        QVERIFY(!QFile::exists(target));
    } else {
        QVERIFY2(result.code == 0, result.error.constData());
        QVERIFY(readBytes(target).startsWith("%PDF-"));
    }
}

QTEST_MAIN(CodeWidthTests)
#include "code_width_tests.moc"
