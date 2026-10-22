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

QByteArray inject(const QString& markdown, const QString& before = {},
                  const QString& after = {}, const QString& header = {})
{
    const auto parsed = run("pandoc", {"--from=gfm", "--to=json"}, markdown.toUtf8());
    if (parsed.code != 0) { return {}; }
    auto document = QJsonDocument::fromJson(parsed.output).object();
    const auto raw = [](const QString& text) {
        return QJsonObject{{"t", "RawBlock"}, {"c", QJsonArray{"latex", text}}};
    };
    auto blocks = document.value("blocks").toArray();
    // Raw TeX is test-owned only, never interpolated from the Markdown under test.
    if (!before.isEmpty()) { blocks.prepend(raw(before)); }
    if (!after.isEmpty()) { blocks.append(raw(after)); }
    document["blocks"] = blocks;
    if (!header.isEmpty()) {
        document["meta"] = QJsonObject{{"header-includes", QJsonObject{
            {"t", "MetaBlocks"}, {"c", QJsonArray{raw(header)}}}}};
    }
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

class CodeGlyphTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void negativeControl();
    void geometry_data();
    void geometry();
    void scope();
    void engine_data();
    void engine();
    void noCode();
};

void CodeGlyphTests::initTestCase()
{
    for (const QString& tool : {"pandoc", "xelatex", "pdftotext"}) {
        if (QStandardPaths::findExecutable(tool).isEmpty()) { QSKIP(qPrintable(tool + " unavailable")); }
    }
}

void CodeGlyphTests::negativeControl()
{
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_CODE_GLYPH_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath("unchecked.pdf");
    QVERIFY(!QFile::exists(target));
    const auto input = inject("```\nStartMarker👩‍💻EndMarker\n```\n",
                              "\\let\\MDGUICodeCheckGlyphs\\relax"
                              "\\let\\MDGUICodePreserveText\\relax");
    QVERIFY(!input.isEmpty());
    const auto result = run("pandoc", arguments(target), input);
    QVERIFY2(result.code == 0, result.error.constData());
    QVERIFY(result.error.contains("Missing character:"));
    const auto text = run("pdftotext", {target, "-"});
    QCOMPARE(text.code, 0);
    QVERIFY(text.output.contains("StartMarker"));
    QVERIFY(text.output.contains("EndMarker"));
    QVERIFY(!text.output.contains(QStringLiteral("👩").toUtf8()));
}

void CodeGlyphTests::geometry_data()
{
    QTest::addColumn<int>("profile");
    QTest::addColumn<QString>("code");
    QTest::addColumn<bool>("accepted");
    QTest::newRow("zwj-plain") << 0 << QStringLiteral("👩‍💻") << false;
    QTest::newRow("modifier-highlighted") << 1 << QStringLiteral("👍🏽") << false;
    QTest::newRow("flag-quote") << 2 << QStringLiteral("🇷🇺") << false;
    QTest::newRow("keycap-list-new-target") << 3 << QStringLiteral("1️⃣") << false;
    QTest::newRow("indic") << 4 << QStringLiteral("क्‍ष") << false;
    QTest::newRow("hangul-jamo") << 5 << QStringLiteral("각") << false;
    QTest::newRow("cyrillic-missing-in-latin-font") << 6 << QStringLiteral("Привет") << false;
    QTest::newRow("cyrillic-covered") << 7 << QStringLiteral("Привет Ёё №") << true;
    QTest::newRow("combining-covered-short") << 8 << QStringLiteral("ẹ́") << true;
}

void CodeGlyphTests::geometry()
{
    QFETCH(int, profile);
    QFETCH(QString, code);
    QFETCH(bool, accepted);
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_CODE_GLYPH_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath(QStringLiteral("glyph-%1.pdf").arg(profile));
    const QString sourcePath = QDir(root).filePath(QStringLiteral("source-%1.md").arg(profile));
    QVERIFY(!QFile::exists(target));
    QString markdown = QStringLiteral("```\nStartMarker%1EndMarker\n```\n").arg(code);
    if (profile == 1) { markdown = QStringLiteral("```python\n\"%1\"\n```\n").arg(code); }
    if (profile == 2) { markdown = QStringLiteral("> ```\n> %1\n> ```\n").arg(code); }
    if (profile == 3) { markdown = QStringLiteral("1. Item\n\n   ```\n   %1\n   ```\n").arg(code); }
    QVERIFY(writeBytes(sourcePath, markdown.toUtf8()));
    const bool previous = profile != 3;
    if (previous) { QVERIFY(writeBytes(target, "previous PDF")); }
    ExportOptions options;
    options.overwrite = previous;
    if (profile == 6) { options.pdfMonoFont = "Latin Modern Mono"; }
    ExportService service(nullptr, {}, QStandardPaths::findExecutable("xelatex"));
    QSignalSpy finished(&service, &ExportService::finished);
    QString error;
    QVERIFY2(service.start(markdown, sourcePath, target, ExportService::Format::Pdf, options, &error),
             qPrintable(error));
    QVERIFY(!finished.isEmpty() || finished.wait(60000));
    const QString message = finished.first().at(1).toString();
    QVERIFY2(finished.first().at(0).toBool() == accepted, qPrintable(message));
    QVERIFY(!service.isBusy());
    QCOMPARE(readBytes(sourcePath), markdown.toUtf8());
    QVERIFY(QDir(root).entryList({".mdgui-export-*"}, QDir::Dirs | QDir::Hidden).isEmpty());
    if (!accepted) {
        QVERIFY2(message.contains("шрифт не содержит"), qPrintable(message));
        QVERIFY(message.contains("! Missing character:"));
        if (previous) { QCOMPARE(readBytes(target), QByteArray("previous PDF")); }
        else { QVERIFY(!QFile::exists(target)); }
        return;
    }
    const auto text = run("pdftotext", {target, "-"});
    QCOMPARE(text.code, 0);
    QVERIFY(QString::fromUtf8(text.output).normalized(QString::NormalizationForm_C)
                .contains(code.normalized(QString::NormalizationForm_C)));
    QVERIFY(text.output.contains("StartMarker"));
    QVERIFY(text.output.contains("EndMarker"));
    QVERIFY(readBytes(target).startsWith("%PDF-"));
}

void CodeGlyphTests::scope()
{
    QTemporaryDir directory;
    const QString target = directory.filePath("scope.pdf");
    const auto input = inject("```\nPlainMarker\n```\n\n```python\nprint(\"ColoredMarker\")\n```\n",
        "\\tracinglostchars=1\\relax\n"
        "\\let\\MDGUIFormatText\\FancyVerbFormatText\n"
        "\\renewcommand{\\FancyVerbFormatText}[1]{"
        "\\ifnum\\tracinglostchars=3\\else\\PackageError{test}{Code guard inactive}{}\\fi"
        "\\MDGUIFormatText{#1}}",
        "\\ifnum\\tracinglostchars=1\\else\\PackageError{test}{Code guard leaked}{}\\fi");
    QVERIFY(!input.isEmpty());
    const auto result = run("pandoc", arguments(target), input);
    QVERIFY2(result.code == 0, result.error.constData());
    const auto text = run("pdftotext", {target, "-"});
    QCOMPARE(text.code, 0);
    QVERIFY(text.output.contains("PlainMarker"));
    QVERIFY(text.output.contains("ColoredMarker"));
}

void CodeGlyphTests::engine_data()
{
    QTest::addColumn<QString>("revision");
    QTest::addColumn<bool>("accepted");
    QTest::newRow("older-engine-rejected") << QStringLiteral(".999992") << false;
    QTest::newRow("minimum-engine-accepted") << QStringLiteral(".999993") << true;
}

void CodeGlyphTests::engine()
{
    QFETCH(QString, revision);
    QFETCH(bool, accepted);
    QTemporaryDir directory;
    const QString target = directory.filePath("engine.pdf");
    // Simulates the version gate only, not running an actual historical engine.
    const auto input = inject("```\nshort\n```\n", {}, {},
                               QStringLiteral("\\def\\XeTeXrevision{%1}").arg(revision));
    QVERIFY(!input.isEmpty());
    const auto result = run("pandoc", arguments(target), input);
    if (accepted) {
        QVERIFY2(result.code == 0, result.error.constData());
        QVERIFY(readBytes(target).startsWith("%PDF-"));
    } else {
        QVERIFY(result.code != 0);
        QVERIFY2(result.error.contains("XeTeX 0.999993 or newer required"), result.error.constData());
        QVERIFY(!QFile::exists(target));
    }
}

void CodeGlyphTests::noCode()
{
    const auto result = run("pandoc", {"--from=gfm", "--to=latex", "--standalone",
        QStringLiteral("--lua-filter=") + MDGUI_CODE_FILTER}, QStringLiteral("# Header\n\n👩‍💻 `inline`\n").toUtf8());
    QCOMPARE(result.code, 0);
    QVERIFY(!result.output.contains("MDGUICodeCheckGlyphs"));
    QVERIFY(!result.output.contains("fvextra"));
    QVERIFY(!result.output.contains("tracinglostchars"));
}

QTEST_MAIN(CodeGlyphTests)
#include "code_glyph_tests.moc"
