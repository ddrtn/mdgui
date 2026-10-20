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
#include <QTextBoundaryFinder>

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

QString code(const QString& cluster)
{
    // Python treats a standalone string as a docstring (italic CommentTok).
    // Its spacing makes an interior break reproducible without missing glyphs.
    return QStringLiteral("\"Start_") + cluster.repeated(20) + QStringLiteral("_End\"");
}

QString source(const QString& text, const QString& language)
{
    return QStringLiteral("```%1\n%2\n```\n").arg(language, text);
}

QString canonical(const QString& text)
{
    QString result;
    for (const auto character : text.normalized(QString::NormalizationForm_D)) {
        if (!character.isSpace()) { result += character; }
    }
    return result;
}

struct Breaks {
    bool complete = false;
    int interior = 0;
    int total = 0;
};

Breaks inspectBreaks(const QByteArray& raw, const QString& expected)
{
    QString flattened;
    QList<qsizetype> ends;
    for (const auto& line : QString::fromUtf8(raw).split(u'\n')) {
        flattened += canonical(line);
        ends.append(flattened.size());
    }
    const QString normalized = canonical(expected);
    const auto start = flattened.indexOf(normalized);
    if (start < 0) { return {}; }
    QTextBoundaryFinder finder(QTextBoundaryFinder::Grapheme, normalized);
    Breaks result{true, 0, 0};
    for (const auto end : ends) {
        const auto offset = end - start;
        if (offset <= 0 || offset >= normalized.size()) { continue; }
        ++result.total;
        finder.setPosition(offset);
        if (!finder.isAtBoundary()) { ++result.interior; }
    }
    return result;
}

QByteArray disableMapper(const QString& markdown)
{
    const auto parsed = run("pandoc", {"--from=gfm", "--to=json"}, markdown.toUtf8());
    if (parsed.code != 0) { return {}; }
    auto document = QJsonDocument::fromJson(parsed.output).object();
    auto blocks = document.value("blocks").toArray();
    // Trusted test control only. Application Markdown never receives raw TeX.
    blocks.prepend(QJsonObject{{"t", "RawBlock"}, {"c", QJsonArray{"latex",
        "\\makeatletter\\let\\FV@Break@AnyToken\\MDGUICodeOriginalAnyToken\\makeatother"}}});
    document["blocks"] = blocks;
    return QJsonDocument(document).toJson();
}
} // namespace

class CodeClusterTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void breakOracle();
    void negativeControl();
    void realPdf_data();
    void realPdf();
    void unavailableMapper_data();
    void unavailableMapper();
    void asciiDoesNotNeedMapper();
};

void CodeClusterTests::initTestCase()
{
    for (const QString& tool : {"pandoc", "xelatex", "pdftotext"}) {
        if (QStandardPaths::findExecutable(tool).isEmpty()) { QSKIP(qPrintable(tool + " unavailable")); }
    }
}

void CodeClusterTests::breakOracle()
{
    // Canonical reordering/composition must not hide an actual line break in
    // a cluster. Extraction alone, with every newline removed, would miss it.
    const QString expected = QStringLiteral("Ax̣́B");
    auto result = inspectBreaks(QStringLiteral("Ax̣\ńB\n1").toUtf8(), expected);
    QVERIFY(result.complete);
    QCOMPARE(result.interior, 1);
    result = inspectBreaks(QStringLiteral("A\nx̣́\nB\n1").toUtf8(), expected);
    QVERIFY(result.complete);
    QCOMPARE(result.interior, 0);
    QCOMPARE(result.total, 2);
    QVERIFY(!inspectBreaks("AxB", expected).complete);
}

void CodeClusterTests::negativeControl()
{
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_CODE_CLUSTER_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath("unchecked.pdf");
    QVERIFY(!QFile::exists(target));
    const QString text = code(QStringLiteral("x̣́"));
    const auto input = disableMapper(source(text, "python"));
    QVERIFY(!input.isEmpty());
    const auto result = run("pandoc", {"--from=json", "--standalone", "--pdf-engine=xelatex",
        "--pdf-engine-opt=-halt-on-error", "--variable=mainfont:DejaVu Serif",
        "--variable=monofont:DejaVu Sans Mono",
        "--variable=geometry:paperwidth=70mm,paperheight=140mm,margin=25mm",
        QStringLiteral("--lua-filter=") + MDGUI_CODE_FILTER, "--output=" + target}, input);
    QVERIFY2(result.code == 0, result.error.constData());
    QVERIFY(!result.error.contains("Missing character:"));
    const auto extracted = run("pdftotext", {"-raw", "-nopgbrk", target, "-"});
    QCOMPARE(extracted.code, 0);
    const auto breaks = inspectBreaks(extracted.output, text);
    QVERIFY(breaks.complete);
    QVERIFY(breaks.interior > 0);
}

void CodeClusterTests::realPdf_data()
{
    QTest::addColumn<QString>("language");
    QTest::addColumn<QString>("cluster");
    QTest::addColumn<QString>("font");
    QTest::addColumn<bool>("special");
    const QString dejaVu = QStringLiteral("DejaVu Sans Mono");
    QTest::newRow("plain-two-marks")
        << QString() << QStringLiteral("x̣́") << dejaVu << false;
    QTest::newRow("unknown-language")
        << QStringLiteral("mdgui-unknown") << QStringLiteral("x̣́") << dejaVu << false;
    QTest::newRow("italic-python")
        << QStringLiteral("python") << QStringLiteral("x̣́") << dejaVu << false;
    QTest::newRow("liberation-python")
        << QStringLiteral("python") << QStringLiteral("x̣́") << QStringLiteral("Liberation Mono") << false;
    QTest::newRow("canonical-composition")
        << QStringLiteral("python") << QStringLiteral("ẹ́") << dejaVu << false;
    QTest::newRow("cyrillic-accent")
        << QStringLiteral("python") << QStringLiteral("я́") << dejaVu << false;
    QTest::newRow("active-characters-plain")
        << QString() << QStringLiteral("x̣́") << dejaVu << true;
    QTest::newRow("active-characters-bash")
        << QStringLiteral("bash") << QStringLiteral("x̣́") << dejaVu << true;
}

void CodeClusterTests::realPdf()
{
    QFETCH(QString, language);
    QFETCH(QString, cluster);
    QFETCH(QString, font);
    QFETCH(bool, special);
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_CODE_CLUSTER_ARTIFACTS", directory.path());
    const QString name = QString::fromLatin1(QTest::currentDataTag());
    const QString target = QDir(root).filePath(name + ".pdf");
    const QString sourcePath = QDir(root).filePath(name + ".md");
    QVERIFY(!QFile::exists(target));
    QString text = code(cluster);
    if (special) {
        text.prepend(QStringLiteral("APP_MODE=preview java --source document.md\t'quote' \"double\"\n"
            "\\input{DO_NOT_READ} % # { } _ & $ \\end{verbatim}\n"));
    }
    const QString markdown = source(text, language);
    QVERIFY(writeBytes(sourcePath, markdown.toUtf8()));
    ExportOptions options;
    options.pdfMonoFont = font;
    if (!special) {
        options.page.paper = PageOptions::Paper::Custom;
        options.page.widthMm = 70;
        options.page.heightMm = 140;
    }
    ExportService service(nullptr, {}, QStandardPaths::findExecutable("xelatex"));
    QSignalSpy finished(&service, &ExportService::finished);
    QString error;
    QVERIFY2(service.start(markdown, sourcePath, target, ExportService::Format::Pdf, options, &error),
             qPrintable(error));
    QVERIFY(!finished.isEmpty() || finished.wait(60000));
    QVERIFY2(finished.first().at(0).toBool(), qPrintable(finished.first().at(1).toString()));
    QCOMPARE(readBytes(sourcePath), markdown.toUtf8());
    QVERIFY(readBytes(target).startsWith("%PDF-"));
    QVERIFY(QDir(root).entryList({".mdgui-export-*"}, QDir::Dirs | QDir::Hidden).isEmpty());
    const auto extracted = run("pdftotext", {"-raw", "-nopgbrk", target, "-"});
    QCOMPARE(extracted.code, 0);
    const auto breaks = inspectBreaks(extracted.output, text);
    QVERIFY2(breaks.complete, extracted.output.constData());
    QVERIFY(breaks.total >= 2);
    QCOMPARE(breaks.interior, 0);
}

void CodeClusterTests::unavailableMapper_data()
{
    QTest::addColumn<QString>("header");
    QTest::addColumn<QByteArray>("diagnostic");
    QTest::newRow("missing-public-text-api")
        << QStringLiteral("\\ExplSyntaxOn\\cs_undefine:N \\text_map_inline:nn\\ExplSyntaxOff")
        << QByteArray("MDGUI code text mapper unavailable");
    QTest::newRow("incompatible-private-scanner")
        << QStringLiteral("\\usepackage{fvextra}\\makeatletter"
                          "\\def\\FV@Break@AnyToken#1{#1}\\makeatother")
        << QByteArray("MDGUI code break scanner unavailable");
}

void CodeClusterTests::unavailableMapper()
{
    QFETCH(QString, header);
    QFETCH(QByteArray, diagnostic);
    QTemporaryDir directory;
    // The hook must not silently turn into code-point wrapping on an older
    // kernel. Simulate absence of the public API, not an entire old engine.
    const QString stub = directory.filePath("expl3-test.lua");
    QVERIFY(writeBytes(stub, (QStringLiteral("function Pandoc(doc)\n"
        "doc.meta['header-includes'] = pandoc.MetaBlocks{pandoc.RawBlock('latex', [=[")
        + header + QStringLiteral("]=])}\nreturn doc\nend\n")).toUtf8()));
    const QString target = directory.filePath("previous.pdf");
    QVERIFY(writeBytes(target, "previous PDF"));
    const auto result = run("pandoc", {"--from=gfm", "--standalone", "--pdf-engine=xelatex",
        "--pdf-engine-opt=-halt-on-error", "--lua-filter=" + stub,
        QStringLiteral("--lua-filter=") + MDGUI_CODE_FILTER, "--output=" + target},
        source(code(QStringLiteral("x̣́")), "python").toUtf8());
    QVERIFY(result.code != 0);
    QVERIFY2(result.error.contains(diagnostic), result.error.constData());
    QCOMPARE(readBytes(target), QByteArray("previous PDF"));
}

void CodeClusterTests::asciiDoesNotNeedMapper()
{
    const auto result = run("pandoc", {"--from=gfm", "--to=latex", "--standalone",
        QStringLiteral("--lua-filter=") + MDGUI_CODE_FILTER}, "```python\nprint(123)\n```\n");
    QVERIFY2(result.code == 0, result.error.constData());
    QVERIFY(result.output.contains("fvextra"));
    QVERIFY(!result.output.contains("text_map_inline"));
    QVERIFY(!result.output.contains("MDGUICodeAnyToken"));
}

QTEST_MAIN(CodeClusterTests)
#include "code_cluster_tests.moc"
