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

QByteArray trustedDocument(const QString& markdown, const QString& trustedTex)
{
    const auto parsed = run("pandoc", {"--from=gfm", "--to=json"}, markdown.toUtf8());
    if (parsed.code != 0) { return {}; }
    auto document = QJsonDocument::fromJson(parsed.output).object();
    auto blocks = document.value("blocks").toArray();
    // Trusted test control only. Application Markdown never receives raw TeX.
    blocks.prepend(QJsonObject{{"t", "RawBlock"}, {"c", QJsonArray{"latex", trustedTex}}});
    document["blocks"] = blocks;
    return QJsonDocument(document).toJson();
}

QByteArray disableMapper(const QString& markdown)
{
    return trustedDocument(markdown, QStringLiteral(
        "\\makeatletter\\let\\FV@Break@AnyToken\\MDGUICodeOriginalAnyToken\\makeatother"));
}

QString wideCluster(int marks = 20)
{
    // Lao AM is a spacing mark: this deliberately long cluster has nonzero
    // advances, unlike the zero-advance accents in the original regression.
    return QStringLiteral("ກ") + QString(QChar(0x0eb3)).repeated(marks);
}

QStringList pdfArguments(const QString& target)
{
    return {"--from=json", "--standalone", "--pdf-engine=xelatex",
        "--pdf-engine-opt=-halt-on-error", "--variable=mainfont:DejaVu Serif",
        "--variable=monofont:DejaVu Sans Mono",
        "--variable=geometry:paperwidth=70mm,paperheight=140mm,margin=25mm",
        QStringLiteral("--lua-filter=") + MDGUI_CODE_FILTER, "--output=" + target};
}
} // namespace

class CodeClusterTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void breakOracle();
    void negativeControl();
    void escapedNegativeControl();
    void backslashNegativeControl();
    void backslashGroupReplay();
    void realPdf_data();
    void realPdf();
    void mapperIsolation_data();
    void mapperIsolation();
    void wideClusterNegativeControl();
    void wideClusterPdf_data();
    void wideClusterPdf();
    void clusterWidthBoundary_data();
    void clusterWidthBoundary();
    void clusterContext_data();
    void clusterContext();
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
    QTest::newRow("escaped-left-brace")
        << QStringLiteral("python") << QStringLiteral("{̣́") << dejaVu << false;
    QTest::newRow("escaped-right-brace")
        << QStringLiteral("python") << QStringLiteral("}̣́") << dejaVu << false;
    QTest::newRow("escaped-underscore")
        << QStringLiteral("python") << QStringLiteral("_̣́") << dejaVu << false;
    QTest::newRow("escaped-hash")
        << QStringLiteral("python") << QStringLiteral("#̣́") << dejaVu << false;
    QTest::newRow("escaped-dollar")
        << QStringLiteral("python") << QStringLiteral("$̣́") << dejaVu << false;
    QTest::newRow("escaped-percent")
        << QStringLiteral("python") << QStringLiteral("%̣́") << dejaVu << false;
    QTest::newRow("escaped-ampersand")
        << QStringLiteral("python") << QStringLiteral("&̣́") << dejaVu << false;
    QTest::newRow("escaped-brace-liberation")
        << QStringLiteral("python") << QStringLiteral("{̣́")
        << QStringLiteral("Liberation Mono") << false;
    QTest::newRow("same-brace-plain")
        << QString() << QStringLiteral("{̣́") << dejaVu << false;
    QTest::newRow("same-brace-unknown-language")
        << QStringLiteral("mdgui-unknown") << QStringLiteral("{̣́") << dejaVu << false;
    QTest::newRow("escaped-brace-bash")
        << QStringLiteral("bash") << QStringLiteral("{̣́") << dejaVu << false;
    QTest::newRow("backslash-python-comment")
        << QStringLiteral("python") << QStringLiteral("\\̣́") << dejaVu << false;
    QTest::newRow("backslash-liberation-comment")
        << QStringLiteral("python") << QStringLiteral("\\̣́")
        << QStringLiteral("Liberation Mono") << false;
    QTest::newRow("backslash-bash-comment")
        << QStringLiteral("bash") << QStringLiteral("\\̣́") << dejaVu << false;
    QTest::newRow("backslash-plain")
        << QString() << QStringLiteral("\\̣́") << dejaVu << false;
    QTest::newRow("backslash-unknown-language")
        << QStringLiteral("mdgui-unknown") << QStringLiteral("\\̣́") << dejaVu << false;
}

void CodeClusterTests::escapedNegativeControl()
{
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_CODE_CLUSTER_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath("escaped-unchecked.pdf");
    QVERIFY(!QFile::exists(target));
    const QString text = code(QStringLiteral("{̣́"));
    // Disable only recognition of the new single-character escapes. Keep the
    // mapper and all width/height/missing-glyph guards in their production form.
    const auto input = trustedDocument(source(text, "python"), QStringLiteral(
        "\\ExplSyntaxOn\\cs_set_protected:Npn \\mdgui_code_if_escape:NTF #1#2#3 {#3}"
        "\\ExplSyntaxOff"));
    QVERIFY(!input.isEmpty());
    const auto result = run("pandoc", pdfArguments(target), input);
    QVERIFY2(result.code == 0, result.error.constData());
    QVERIFY(!result.error.contains("Missing character:"));
    const auto extracted = run("pdftotext", {"-raw", "-nopgbrk", target, "-"});
    QCOMPARE(extracted.code, 0);
    const auto breaks = inspectBreaks(extracted.output, text);
    QVERIFY(breaks.complete);
    QVERIFY(breaks.interior > 0);
}

void CodeClusterTests::backslashNegativeControl()
{
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_CODE_CLUSTER_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath("backslash-unchecked.pdf");
    QVERIFY(!QFile::exists(target));
    const QString text = "# " + code(QStringLiteral("\\̣́"));
    // Keep the literal mapper and guards enabled; disable only the new adapter.
    const auto input = trustedDocument(source(text, "python"), QStringLiteral(
        "\\makeatletter\\ExplSyntaxOn"
        "\\cs_set_protected:Npn \\mdgui_code_backslash: "
        "{\\MDGUICodeOriginalAnyToken \\textbackslash}"
        "\\ExplSyntaxOff\\makeatother"));
    QVERIFY(!input.isEmpty());
    const auto result = run("pandoc", pdfArguments(target), input);
    QVERIFY2(result.code == 0, result.error.constData());
    QVERIFY(!result.error.contains("Missing character:"));
    const auto extracted = run("pdftotext", {"-raw", "-nopgbrk", target, "-"});
    QCOMPARE(extracted.code, 0);
    const auto breaks = inspectBreaks(extracted.output, text);
    QVERIFY(breaks.complete);
    QVERIFY(breaks.interior > 0);
}

void CodeClusterTests::backslashGroupReplay()
{
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_CODE_CLUSTER_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath("backslash-group-replay.pdf");
    QVERIFY(!QFile::exists(target));
    // A bare escape is one logical character even though its TeX form has a
    // command and group. No multi-character width check should be inserted.
    // Nonempty/nested groups, aliases and following commands stay with fvextra.
    const auto input = trustedDocument(source(QStringLiteral("# é"), "python"),
        QString::fromUtf8(R"tex(
\def\MDGUICodeCheckCluster#1{\PackageError{mdgui-test}{Unexpected cluster guard}{}}
\let\MDGUIAlias\textbackslash
\newcommand{\MDGUIReplayOpaque}{\{Opaque\}}
\begin{Highlighting}[]
\CommentTok{Start\textbackslash{}A\textbackslash B\textbackslash{C{D}}E\textbackslash{\MDGUIReplayOpaque}F\MDGUIAlias{}G\textbackslash\MDGUIReplayOpaque\textbackslash{}End}
\end{Highlighting}
)tex"));
    QVERIFY(!input.isEmpty());
    const auto result = run("pandoc", pdfArguments(target), input);
    QVERIFY2(result.code == 0, result.error.constData());
    const auto extracted = run("pdftotext", {"-raw", "-nopgbrk", target, "-"});
    QCOMPARE(extracted.code, 0);
    QVERIFY2(inspectBreaks(extracted.output,
        QStringLiteral("Start\\A\\B\\CDE\\{Opaque}F\\G\\{Opaque}\\End")).complete,
        extracted.output.constData());
}

void CodeClusterTests::mapperIsolation_data()
{
    QTest::addColumn<bool>("poison");
    QTest::addColumn<bool>("backslash");
    QTest::newRow("escape-and-opaque-macro-remain-unexpanded") << false << false;
    QTest::newRow("canary-detects-expansion") << true << false;
    QTest::newRow("backslash-and-empty-group-remain-unexpanded") << false << true;
    QTest::newRow("backslash-canary-detects-expansion") << true << true;
}

void CodeClusterTests::mapperIsolation()
{
    QFETCH(bool, poison);
    QFETCH(bool, backslash);
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_CODE_CLUSTER_ARTIFACTS", directory.path());
    const QString name = QString::fromLatin1(QTest::currentDataTag());
    const QString target = QDir(root).filePath(name + ".pdf");
    QVERIFY(!QFile::exists(target));
    // Trusted raw TeX is test-only. Both known escapes and opaque macros are
    // allowed to execute during typesetting, but never inside the text mapper.
    QString trustedTex = QString::fromUtf8(R"tex(
\newif\ifMDGUITestMapping
\newcount\MDGUITestMaps
\let\MDGUITestBrace\{
\def\{{\ifMDGUITestMapping
\PackageError{mdgui-test}{Escape expanded in mapper}{}\fi\MDGUITestBrace}
\let\MDGUITestBackslash\textbackslash
\def\textbackslash#1{\ifMDGUITestMapping
\PackageError{mdgui-test}{Escape expanded in mapper}{}\fi
\ifstrempty{#1}{}{\PackageError{mdgui-test}{Empty group was not preserved}{}}
\MDGUITestBackslash}
\newcommand{\MDGUIOpaque}{\ifMDGUITestMapping
\PackageError{mdgui-test}{Opaque macro expanded in mapper}{}\fi Opaque}
\ExplSyntaxOn
\cs_new_eq:NN \MDGUITestOriginalMapper \text_map_inline:nn
\cs_set_protected:Npn \text_map_inline:nn #1#2
  { \MDGUITestMappingtrue \global\advance\MDGUITestMaps by1\relax
)tex");
    if (poison) {
        trustedTex += backslash ? QStringLiteral("\\textbackslash{}\n") : QStringLiteral("\\{\n");
    }
    trustedTex += QString::fromUtf8(R"tex(
    \MDGUITestOriginalMapper {#1}{#2} \MDGUITestMappingfalse }
\ExplSyntaxOff
\begin{Highlighting}[]
\MDGUIOpaque{}\CommentTok{"Start\_)tex");
    trustedTex += (backslash ? QStringLiteral("\\textbackslash{}̣́")
                            : QStringLiteral("\\{̣́")).repeated(20);
    trustedTex += QString::fromUtf8(R"tex(\_End"}
\end{Highlighting}
\ifnum\MDGUITestMaps=0\relax
\PackageError{mdgui-test}{Mapper canary was not exercised}{}\fi
)tex");
    const auto input = trustedDocument(source(QStringLiteral("x̣́"), "python"), trustedTex);
    QVERIFY(!input.isEmpty());
    const auto result = run("pandoc", pdfArguments(target), input);
    if (poison) {
        QVERIFY(result.code != 0);
        QVERIFY2(result.error.contains("Escape expanded in mapper"), result.error.constData());
        QVERIFY(!QFile::exists(target));
    } else {
        QVERIFY2(result.code == 0, result.error.constData());
        const auto extracted = run("pdftotext", {"-raw", "-nopgbrk", target, "-"});
        QCOMPARE(extracted.code, 0);
        const auto breaks = inspectBreaks(extracted.output, "Opaque"
            + code(backslash ? QStringLiteral("\\̣́") : QStringLiteral("{̣́")));
        QVERIFY2(breaks.complete, extracted.output.constData());
        QCOMPARE(breaks.interior, 0);
        QVERIFY(breaks.total >= 2);
    }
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
    // Backslashes in a Python string become separate ErrorTok macros. A comment
    // keeps the command and marks in one token; cross-style support is separate.
    if (cluster.startsWith(u'\\')) { text.prepend("# "); }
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

void CodeClusterTests::wideClusterNegativeControl()
{
    const QString text = wideCluster();
    QTextBoundaryFinder finder(QTextBoundaryFinder::Grapheme, text);
    QCOMPARE(finder.toNextBoundary(), text.size());
    QCOMPARE(finder.toNextBoundary(), -1);
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_CODE_CLUSTER_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath("wide-unchecked.pdf");
    QVERIFY(!QFile::exists(target));
    // Leave the mapper and the existing width/height/glyph guards enabled.
    // Before the fix this definition is harmless; afterwards it disables only
    // the new guard, not cluster-safe wrapping itself.
    const auto input = trustedDocument(source(text, {}), QStringLiteral(
        "\\def\\MDGUICodeCheckCluster#1{}"));
    QVERIFY(!input.isEmpty());
    const auto result = run("pandoc", pdfArguments(target), input);
    QVERIFY2(result.code == 0, result.error.constData());
    QVERIFY(!result.error.contains("Missing character:"));
    const auto bbox = run("pdftotext", {"-bbox", target, "-"});
    QCOMPARE(bbox.code, 0);
    QXmlStreamReader xml(bbox.output);
    bool outside = false;
    bool complete = false;
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isStartElement() && xml.name() == QStringLiteral("word")) {
            const qreal right = xml.attributes().value("xMax").toDouble();
            const QString word = xml.readElementText();
            if (canonical(word) == canonical(text)) {
                complete = true;
                outside = right > (70 - 25) * 72 / 25.4 + 1;
            }
        }
    }
    QVERIFY(!xml.hasError());
    QVERIFY(complete);
    QVERIFY(outside); // Full font coverage and extraction do not prove fit.
}

void CodeClusterTests::wideClusterPdf_data()
{
    QTest::addColumn<QString>("language");
    QTest::addColumn<int>("widthMm");
    QTest::addColumn<int>("marks");
    QTest::addColumn<bool>("nested");
    QTest::addColumn<bool>("accepted");
    QTest::addColumn<bool>("previous");
    QTest::newRow("wide-plain-rejected") << QString() << 70 << 20 << false << false << true;
    QTest::newRow("wide-unknown-rejected") << QStringLiteral("unknown-mdgui")
        << 70 << 20 << false << false << true;
    QTest::newRow("wide-italic-new-target-rejected") << QStringLiteral("python")
        << 70 << 20 << false << false << false;
    QTest::newRow("wide-plain-a4-fits") << QString() << 210 << 20 << false << true << false;
    QTest::newRow("wide-italic-a4-fits") << QStringLiteral("python")
        << 210 << 20 << false << true << false;
    QTest::newRow("same-cluster-wider-body-fits") << QString()
        << 100 << 20 << false << true << false;
    QTest::newRow("same-body-quote-rejected") << QString()
        << 100 << 20 << true << false << true;
    QTest::newRow("short-cluster-narrow-body-fits") << QStringLiteral("python")
        << 70 << 3 << false << true << true;
}

void CodeClusterTests::wideClusterPdf()
{
    QFETCH(QString, language);
    QFETCH(int, widthMm);
    QFETCH(int, marks);
    QFETCH(bool, nested);
    QFETCH(bool, accepted);
    QFETCH(bool, previous);
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_CODE_CLUSTER_ARTIFACTS", directory.path());
    const QString name = QString::fromLatin1(QTest::currentDataTag());
    const QString target = QDir(root).filePath(name + ".pdf");
    const QString sourcePath = QDir(root).filePath(name + ".md");
    QVERIFY(!QFile::exists(target));
    const QString text = language == "python"
        ? u'"' + wideCluster(marks) + u'"' : wideCluster(marks);
    QString markdown = source(text, language);
    if (nested) { markdown = "> " + markdown.trimmed().replace("\n", "\n> ") + "\n"; }
    QVERIFY(writeBytes(sourcePath, markdown.toUtf8()));
    if (previous) { QVERIFY(writeBytes(target, "previous PDF")); }
    ExportOptions options;
    if (widthMm != 210) {
        options.page.paper = PageOptions::Paper::Custom;
        options.page.widthMm = widthMm;
        options.page.heightMm = 140;
    }
    options.overwrite = previous;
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
        QVERIFY2(message.contains("кластер кода шире строки"), qPrintable(message));
        QVERIFY(message.contains("MDGUI code cluster exceeds line width"));
        QVERIFY(!message.contains("Missing character:"));
        if (previous) { QCOMPARE(readBytes(target), QByteArray("previous PDF")); }
        else { QVERIFY(!QFile::exists(target)); }
        return;
    }
    QVERIFY(readBytes(target).startsWith("%PDF-"));
    const auto extracted = run("pdftotext", {"-raw", "-nopgbrk", target, "-"});
    QCOMPARE(extracted.code, 0);
    const auto breaks = inspectBreaks(extracted.output, text);
    QVERIFY2(breaks.complete, extracted.output.constData());
    QCOMPARE(breaks.interior, 0);
    const auto bbox = run("pdftotext", {"-bbox", target, "-"});
    QCOMPARE(bbox.code, 0);
    QXmlStreamReader xml(bbox.output);
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isStartElement() && xml.name() == QStringLiteral("word")) {
            const qreal right = xml.attributes().value("xMax").toDouble();
            QVERIFY(right <= (widthMm - 25) * 72 / 25.4 + 0.5);
        }
    }
    QVERIFY(!xml.hasError());
}

void CodeClusterTests::clusterWidthBoundary_data()
{
    QTest::addColumn<int>("delta");
    QTest::addColumn<bool>("italic");
    QTest::newRow("regular-below-one-sp") << -1 << false;
    QTest::newRow("regular-exact") << 0 << false;
    QTest::newRow("regular-above-one-sp") << 1 << false;
    QTest::newRow("italic-below-one-sp") << -1 << true;
    QTest::newRow("italic-exact") << 0 << true;
    QTest::newRow("italic-above-one-sp") << 1 << true;
}

void CodeClusterTests::clusterWidthBoundary()
{
    QFETCH(int, delta);
    QFETCH(bool, italic);
    QTemporaryDir directory;
    const QString target = directory.filePath("boundary.pdf");
    const QString offset = delta < 0 ? "-1sp" : delta > 0 ? "+1sp" : "";
    const QString cluster = wideCluster(3);
    const auto input = trustedDocument(source(cluster, {}), QStringLiteral(
        "\\begingroup\\ttfamily%1\\setbox0=\\hbox{%2}"
        "\\linewidth=\\dimexpr\\wd0%3\\relax"
        "\\MDGUICodeCheckCluster{%2}\\endgroup")
        .arg(italic ? QStringLiteral("\\itshape") : QString(), cluster, offset));
    QVERIFY(!input.isEmpty());
    const auto result = run("pandoc", pdfArguments(target), input);
    if (delta < 0) {
        QVERIFY(result.code != 0);
        QVERIFY2(result.error.contains("MDGUI code cluster exceeds line width"),
                 result.error.constData());
        QVERIFY(!QFile::exists(target));
    } else {
        QVERIFY2(result.code == 0, result.error.constData());
        QVERIFY(readBytes(target).startsWith("%PDF-"));
    }
}

void CodeClusterTests::clusterContext_data()
{
    QTest::addColumn<QString>("markdown");
    QTest::addColumn<QString>("trustedTex");
    QTest::addColumn<bool>("accepted");
    // Prove that checking happens inside the syntax macro's selected font,
    // not in the smaller font active during fvextra's token-scanning pass.
    QTest::newRow("actual-italic-token-font")
        << source(QStringLiteral("\"x̣́\""), "python")
        << QStringLiteral("\\renewcommand{\\CommentTok}[1]{{"
                          "\\fontsize{100}{100}\\selectfont\\itshape #1}}") << false;
    QTest::newRow("fits-first-line-unwrapped")
        << source(wideCluster(8), {}) << QString() << true;
    // The first line is wider than continuations. Requiring every cluster to
    // fit the narrower paragraph is intentionally conservative when wrapping.
    QTest::newRow("continuation-width-conservative")
        << source(wideCluster(8) + "_Tail", {}) << QString() << false;
    QTest::newRow("escaped-cluster-width-rejected")
        << source(QStringLiteral("\"{") + QString(QChar(0x0eb3)).repeated(20) + u'"', "python")
        << QString() << false;
    QTest::newRow("backslash-cluster-width-rejected")
        << source(QStringLiteral("# \\") + QString(QChar(0x0eb3)).repeated(20), "python")
        << QString() << false;
}

void CodeClusterTests::clusterContext()
{
    QFETCH(QString, markdown);
    QFETCH(QString, trustedTex);
    QFETCH(bool, accepted);
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_CODE_CLUSTER_ARTIFACTS", directory.path());
    const QString name = QString::fromLatin1(QTest::currentDataTag());
    const QString target = QDir(root).filePath(name + ".pdf");
    QVERIFY(!QFile::exists(target));
    const auto input = trustedDocument(markdown, trustedTex);
    QVERIFY(!input.isEmpty());
    const auto result = run("pandoc", pdfArguments(target), input);
    if (!accepted) {
        QVERIFY(result.code != 0);
        QVERIFY2(result.error.contains("MDGUI code cluster exceeds line width"),
                 result.error.constData());
        QVERIFY(!QFile::exists(target));
    } else {
        QVERIFY2(result.code == 0, result.error.constData());
        const auto extracted = run("pdftotext", {"-raw", "-nopgbrk", target, "-"});
        QCOMPARE(extracted.code, 0);
        QVERIFY2(inspectBreaks(extracted.output, wideCluster(8)).complete,
                 extracted.output.constData());
    }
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
