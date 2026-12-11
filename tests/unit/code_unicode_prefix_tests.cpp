#include "export/export_service.h"

#include <QDir>
#include <QFile>
#include <QFontDatabase>
#include <QHash>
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

QString source(const QString& text, const QString& language = QStringLiteral("python"))
{
    return QStringLiteral("~~~%1\n%2\n~~~\n").arg(language, text);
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
    // Trusted controls only. Application Markdown never becomes raw TeX.
    blocks.prepend(QJsonObject{{"t", "RawBlock"}, {"c", QJsonArray{"latex", trustedTex}}});
    document["blocks"] = blocks;
    return QJsonDocument(document).toJson();
}

QStringList arguments(const QString& target)
{
    return {"--from=json", "--standalone", "--pdf-engine=xelatex",
        "--pdf-engine-opt=-halt-on-error", "--variable=mainfont:DejaVu Serif",
        "--variable=monofont:DejaVu Sans Mono",
        "--variable=geometry:paperwidth=70mm,paperheight=140mm,margin=25mm",
        QStringLiteral("--lua-filter=") + MDGUI_CODE_FILTER, "--output=" + target};
}
} // namespace

class CodeUnicodePrefixTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void negativeControl();
    void realPdf_data();
    void realPdf();
    void compositeNegativeControl();
    void compositePairs_data();
    void compositePairs();
    void styledPrefix_data();
    void styledPrefix();
    void prefixWidthGuard_data();
    void prefixWidthGuard();
    void replay();
    void failure_data();
    void failure();
};

void CodeUnicodePrefixTests::initTestCase()
{
    for (const QString& tool : {"pandoc", "xelatex", "pdftotext", "pdftohtml", "pdffonts"}) {
        if (QStandardPaths::findExecutable(tool).isEmpty()) { QSKIP(qPrintable(tool + " unavailable")); }
    }
}

void CodeUnicodePrefixTests::negativeControl()
{
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_UNICODE_PREFIX_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath("unchecked.pdf");
    QVERIFY(!QFile::exists(target));
    const QString text = QStringLiteral("∈∈̒").repeated(20);
    const auto input = trustedDocument(source(text, "julia"), QStringLiteral(
        "\\makeatletter\\ExplSyntaxOn"
        "\\cs_set_protected:Npn \\mdgui_code_style_begin: "
        "{\\exp_args:NV \\MDGUICodeOriginalAnyToken \\l_mdgui_code_style_command_tl}"
        "\\ExplSyntaxOff\\makeatother"));
    const auto result = run("pandoc", arguments(target), input);
    QVERIFY2(result.code == 0, result.error.constData());
    const auto extracted = run("pdftotext", {"-raw", "-nopgbrk", target, "-"});
    QCOMPARE(extracted.code, 0);
    const auto breaks = inspectBreaks(extracted.output, text);
    QVERIFY2(breaks.complete, extracted.output.constData());
    QVERIFY(breaks.interior > 0);
}

void CodeUnicodePrefixTests::realPdf_data()
{
    QTest::addColumn<QString>("cluster");
    QTest::newRow("julia-repeated-operator") << QStringLiteral("∈∈̒");
    QTest::newRow("julia-mixed-operator") << QStringLiteral("≤∈̒");
}

void CodeUnicodePrefixTests::realPdf()
{
    QFETCH(QString, cluster);
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_UNICODE_PREFIX_ARTIFACTS", directory.path());
    const QString name = QString::fromLatin1(QTest::currentDataTag());
    const QString target = QDir(root).filePath(name + ".pdf");
    const QString path = QDir(root).filePath(name + ".md");
    QVERIFY(!QFile::exists(target));
    const QString text = cluster.repeated(20);
    const QString markdown = source(text, "julia");
    QVERIFY(writeBytes(path, markdown.toUtf8()));
    ExportOptions options;
    options.page.paper = PageOptions::Paper::Custom;
    options.page.widthMm = 70;
    options.page.heightMm = 140;
    ExportService service(nullptr, {}, QStandardPaths::findExecutable("xelatex"));
    QSignalSpy finished(&service, &ExportService::finished);
    QString error;
    QVERIFY2(service.start(markdown, path, target, ExportService::Format::Pdf, options, &error),
             qPrintable(error));
    QVERIFY(!finished.isEmpty() || finished.wait(60000));
    QVERIFY2(finished.first().at(0).toBool(), qPrintable(finished.first().at(1).toString()));
    QCOMPARE(readBytes(path), markdown.toUtf8());
    QVERIFY(QDir(root).entryList({".mdgui-export-*"}, QDir::Dirs | QDir::Hidden).isEmpty());
    const auto extracted = run("pdftotext", {"-raw", "-nopgbrk", target, "-"});
    QCOMPARE(extracted.code, 0);
    const auto breaks = inspectBreaks(extracted.output, text);
    QVERIFY2(breaks.complete, extracted.output.constData());
    QCOMPARE(breaks.interior, 0);
    QVERIFY(breaks.total >= 2);
}

void CodeUnicodePrefixTests::compositeNegativeControl()
{
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_UNICODE_PREFIX_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath("composite-unchecked.pdf");
    QVERIFY(!QFile::exists(target));
    const QString base = QStringLiteral("яя̒");
    const QString marks = QStringLiteral("̒");
    QString tex = QStringLiteral(
        "\\makeatletter\\ExplSyntaxOn"
        "\\cs_set_protected:Npn \\mdgui_code_style_begin: "
        "{\\exp_args:NV \\MDGUICodeOriginalAnyToken \\l_mdgui_code_style_command_tl}"
        "\\ExplSyntaxOff\\makeatother\\begin{Highlighting}[]\n");
    QStringList expected;
    for (int shift = 0; shift < 5; ++shift) {
        const QString prefix = QStringLiteral("Case%1_").arg(shift) + QString(shift, u'A');
        tex += prefix + QStringLiteral("\\NormalTok{%1}\\VariableTok{%2}")
            .arg(base, marks).repeated(20) + u'\n';
        expected.append(prefix + (base + marks).repeated(20));
    }
    tex += QStringLiteral("\\end{Highlighting}\n");
    const auto result = run("pandoc", arguments(target),
        trustedDocument(source(QStringLiteral("# é")), tex));
    QVERIFY2(result.code == 0, result.error.constData());
    const auto extracted = run("pdftotext", {"-raw", "-nopgbrk", target, "-"});
    QCOMPARE(extracted.code, 0);
    int interior = 0;
    for (const auto& line : expected) {
        const auto breaks = inspectBreaks(extracted.output, line);
        QVERIFY2(breaks.complete, extracted.output.constData());
        interior += breaks.interior;
    }
    QVERIFY(interior > 0);
}

void CodeUnicodePrefixTests::compositePairs_data()
{
    QTest::addColumn<QString>("base");
    QTest::newRow("composite-in-prefix") << QStringLiteral("я̒я");
    QTest::newRow("composite-at-end") << QStringLiteral("яя̒");
    QTest::newRow("whole-composite-cluster") << QStringLiteral("я̒");
}

void CodeUnicodePrefixTests::compositePairs()
{
    QFETCH(QString, base);
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_UNICODE_PREFIX_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath(
        QString::fromLatin1(QTest::currentDataTag()) + ".pdf");
    QVERIFY(!QFile::exists(target));
    const QString marks = QStringLiteral("̒");
    QString tex = QStringLiteral("\\begin{Highlighting}[]\n");
    QStringList expected;
    for (int shift = 0; shift < 5; ++shift) {
        const QString prefix = QStringLiteral("Case%1_").arg(shift) + QString(shift, u'A');
        tex += prefix + QStringLiteral("\\NormalTok{%1}\\VariableTok{%2}")
            .arg(base, marks).repeated(20) + u'\n';
        expected.append(prefix + (base + marks).repeated(20));
    }
    tex += QStringLiteral("\\end{Highlighting}\n");
    const auto result = run("pandoc", arguments(target),
        trustedDocument(source(QStringLiteral("# é")), tex));
    QVERIFY2(result.code == 0, result.error.constData());
    const auto extracted = run("pdftotext", {"-raw", "-nopgbrk", target, "-"});
    QCOMPARE(extracted.code, 0);
    for (const auto& line : expected) {
        const auto breaks = inspectBreaks(extracted.output, line);
        QVERIFY2(breaks.complete, extracted.output.constData());
        QCOMPARE(breaks.interior, 0);
        QVERIFY(breaks.total >= 2);
    }
}

void CodeUnicodePrefixTests::styledPrefix_data()
{
    QTest::addColumn<bool>("composite");
    QTest::newRow("single-point") << false;
    QTest::newRow("composite") << true;
}

void CodeUnicodePrefixTests::styledPrefix()
{
    QFETCH(bool, composite);
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_UNICODE_PREFIX_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath(composite ? "styled-composite-prefix.pdf"
                                                       : "styled-prefix.pdf");
    QVERIFY(!QFile::exists(target));
    const QString prefix = composite
        ? QStringLiteral("абвг̒δαβγ̒").repeated(10) + QStringLiteral("∈̒")
        : QStringLiteral("абвгδαβγ").repeated(10) + QStringLiteral("∈");
    const QString marks = QStringLiteral("̣̒");
    const QString tail = QStringLiteral("TailSuffix");
    const QString tex = QStringLiteral(
        "\\newcount\\MDGUIPairs\\ExplSyntaxOn"
        "\\cs_new_eq:NN \\MDGUIResume \\mdgui_code_style_resume:n"
        "\\cs_set_protected:Npn \\mdgui_code_style_resume:n #1"
        "{\\global\\advance\\MDGUIPairs by1\\relax \\MDGUIResume {#1}}"
        "\\ExplSyntaxOff"
        "\\renewcommand{\\ErrorTok}[1]{{\\color[rgb]{1,0,0}\\bfseries #1}}"
        "\\renewcommand{\\CommentTok}[1]{{\\color[rgb]{0,0,1}\\itshape #1}}"
        "\\begin{Highlighting}[]\n\\ErrorTok{%1}\\CommentTok{%2%3}\n"
        "\\end{Highlighting}\n"
        "\\ifnum\\MDGUIPairs=1\\relax\\else"
        "\\PackageError{mdgui-test}{Expected one Unicode join}{}\\fi").arg(prefix, marks, tail);
    const auto input = trustedDocument(source(QStringLiteral("# é")), tex);
    const auto result = run("pandoc", arguments(target), input);
    QVERIFY2(result.code == 0, result.error.constData());
    const auto extracted = run("pdftotext", {"-raw", "-nopgbrk", target, "-"});
    QCOMPARE(extracted.code, 0);
    const auto breaks = inspectBreaks(extracted.output, prefix + marks + tail);
    QVERIFY2(breaks.complete, extracted.output.constData());
    QCOMPARE(breaks.interior, 0);
    QVERIFY(breaks.total >= 3);
    const auto html = run("pdftohtml", {"-xml", "-stdout", "-i", target});
    QCOMPARE(html.code, 0);
    QHash<QString, QString> colors;
    QString red;
    QString blue;
    QXmlStreamReader xml(html.output);
    while (!xml.atEnd()) {
        xml.readNext();
        if (!xml.isStartElement()) { continue; }
        if (xml.name() == QStringLiteral("fontspec")) {
            colors.insert(xml.attributes().value("id").toString(),
                          xml.attributes().value("color").toString());
        } else if (xml.name() == QStringLiteral("text")) {
            const QString color = colors.value(xml.attributes().value("font").toString());
            const QString text = xml.readElementText(QXmlStreamReader::IncludeChildElements);
            if (color == "#ff0000") { red += text; }
            if (color == "#0000ff") { blue += text; }
        }
    }
    QVERIFY(!xml.hasError());
    // A visual wrap may split a word across XML elements. Check all styled
    // text, not a substring that happens to fit in one extraction fragment.
    QCOMPARE(canonical(red), canonical(prefix));
    QCOMPARE(canonical(blue), canonical(marks + tail + QStringLiteral("#é")));
    const auto fonts = run("pdffonts", {target});
    QCOMPARE(fonts.code, 0);
    QVERIFY(fonts.output.contains("DejaVuSansMono-Bold"));
    QVERIFY(fonts.output.contains("DejaVuSansMono-Oblique"));
    QVERIFY(!fonts.output.contains("DejaVuSansMono-BoldOblique"));
}

void CodeUnicodePrefixTests::replay()
{
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_UNICODE_PREFIX_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath("replay.pdf");
    QVERIFY(!QFile::exists(target));
    const QString tex = QString::fromUtf8(R"tex(
\def\MDGUICodeStyledCluster#1{\PackageError{mdgui-test}{Unexpected join}{}}
\let\MDGUIAlias=я
\newcommand{\MDGUIForbidden}{\PackageError{mdgui-test}{Expanded opaque command}{}}
\ExplSyntaxOn
\mdgui_code_if_flat_base:nTF {я\MDGUIForbidden}
  {\PackageError{mdgui-test}{Command must remain opaque}{}} {}
\mdgui_code_if_flat_base:nTF {🇦🇧}
  {\PackageError{mdgui-test}{RI context must remain opaque}{}} {}
\mdgui_code_if_flat_base:nTF {я~я}
  {\PackageError{mdgui-test}{Space must remain opaque}{}} {}
\mdgui_code_if_flat_base:nTF {{я́я}}
  {\PackageError{mdgui-test}{Nested cluster must remain opaque}{}} {}
\ExplSyntaxOff
\begin{Highlighting}[]
\ErrorTok{{я́я}}\CommentTok{̒}
\ErrorTok{{яя}}\CommentTok{̒}
\ErrorTok{я\MDGUIAlias}\CommentTok{̒}
\ErrorTok{я\textbackslash{{}}}\CommentTok{̒}
\ErrorTok{я̒я̒}\CommentTok{A}
\end{Highlighting}
)tex");
    const auto result = run("pandoc", arguments(target),
                            trustedDocument(source(QStringLiteral("# é")), tex));
    QVERIFY2(result.code == 0, result.error.constData());
    const auto extracted = run("pdftotext", {"-raw", "-nopgbrk", target, "-"});
    QCOMPARE(extracted.code, 0);
    const auto breaks = inspectBreaks(extracted.output, QStringLiteral("я́я̒яя̒яя̒я\\̒я̒я̒A"));
    QVERIFY2(breaks.complete, extracted.output.constData());
}

void CodeUnicodePrefixTests::prefixWidthGuard_data()
{
    QTest::addColumn<bool>("unchecked");
    QTest::newRow("prefix-guarded") << false;
    QTest::newRow("prefix-unchecked") << true;
}

void CodeUnicodePrefixTests::prefixWidthGuard()
{
    QFETCH(bool, unchecked);
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_UNICODE_PREFIX_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath(
        QString::fromLatin1(QTest::currentDataTag()) + ".pdf");
    QVERIFY(!QFile::exists(target));
    QString tex;
    if (unchecked) { tex = QStringLiteral("\\renewcommand{\\MDGUICodeCheckCluster}[1]{}\n"); }
    tex += QStringLiteral(
        "\\begin{Highlighting}[]\nStartPrefixForWrapping\\NormalTok{%1y}\\VariableTok{̒}\n"
        "\\end{Highlighting}\n").arg(QStringLiteral("x") + QString(QChar(0x0eb3)).repeated(8));
    const auto result = run("pandoc", arguments(target),
        trustedDocument(source(QStringLiteral("# é")), tex));
    if (unchecked) {
        QVERIFY2(result.code == 0, result.error.constData());
        const auto extracted = run("pdftotext", {"-raw", "-nopgbrk", target, "-"});
        QCOMPARE(extracted.code, 0);
        QVERIFY(canonical(QString::fromUtf8(extracted.output)).contains(
            canonical(QStringLiteral("x") + QString(QChar(0x0eb3)).repeated(8)
                      + QStringLiteral("y̒"))));
        const auto bounds = run("pdftotext", {"-bbox", target, "-"});
        QCOMPARE(bounds.code, 0);
        QXmlStreamReader xml(bounds.output);
        bool overflow = false;
        constexpr double right = (70.0 - 25.0) * 72.0 / 25.4;
        while (!xml.atEnd()) {
            xml.readNext();
            if (xml.isStartElement() && xml.name() == QStringLiteral("word")) {
                overflow |= xml.attributes().value("xMax").toDouble() > right + 0.1;
            }
        }
        QVERIFY(!xml.hasError());
        QVERIFY(overflow);
    } else {
        QVERIFY(result.code != 0);
        QVERIFY2(result.error.contains("MDGUI code cluster exceeds line width"),
                 result.error.constData());
        QVERIFY(!QFile::exists(target));
    }
}

void CodeUnicodePrefixTests::failure_data()
{
    QTest::addColumn<bool>("previous");
    QTest::newRow("previous-preserved") << true;
    QTest::newRow("new-not-published") << false;
}

void CodeUnicodePrefixTests::failure()
{
    QFETCH(bool, previous);
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_UNICODE_PREFIX_ARTIFACTS", directory.path());
    const QString name = QString::fromLatin1(QTest::currentDataTag());
    const QString target = QDir(root).filePath(name + ".pdf");
    const QString path = QDir(root).filePath(name + ".md");
    QVERIFY(!QFile::exists(target));
    if (previous) { QVERIFY(writeBytes(target, "previous PDF")); }
    const QString markdown = source(
        QStringLiteral("∈∈") + QString(QChar(0x0eb3)).repeated(8), "julia");
    QVERIFY(writeBytes(path, markdown.toUtf8()));
    ExportOptions options;
    options.overwrite = previous;
    options.page.paper = PageOptions::Paper::Custom;
    options.page.widthMm = 70;
    options.page.heightMm = 140;
    ExportService service(nullptr, {}, QStandardPaths::findExecutable("xelatex"));
    QSignalSpy finished(&service, &ExportService::finished);
    QString error;
    QVERIFY2(service.start(markdown, path, target, ExportService::Format::Pdf, options, &error),
             qPrintable(error));
    QVERIFY(!finished.isEmpty() || finished.wait(60000));
    QVERIFY(!finished.first().at(0).toBool());
    QVERIFY2(finished.first().at(1).toString().contains(QStringLiteral("кластер")),
             qPrintable(finished.first().at(1).toString()));
    QCOMPARE(readBytes(path), markdown.toUtf8());
    if (previous) { QCOMPARE(readBytes(target), QByteArray("previous PDF")); }
    else { QVERIFY(!QFile::exists(target)); }
    QVERIFY(QDir(root).entryList({".mdgui-export-*"}, QDir::Dirs | QDir::Hidden).isEmpty());
}

QTEST_MAIN(CodeUnicodePrefixTests)
#include "code_unicode_prefix_tests.moc"
