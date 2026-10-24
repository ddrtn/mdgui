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
    void styledPrefix();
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

void CodeUnicodePrefixTests::styledPrefix()
{
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_UNICODE_PREFIX_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath("styled-prefix.pdf");
    QVERIFY(!QFile::exists(target));
    const QString prefix = QStringLiteral("абвгδαβγ").repeated(10) + QStringLiteral("∈");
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
    bool red = false;
    bool blue = false;
    bool blueTail = false;
    QXmlStreamReader xml(html.output);
    while (!xml.atEnd()) {
        xml.readNext();
        if (!xml.isStartElement()) { continue; }
        if (xml.name() == "fontspec") {
            colors.insert(xml.attributes().value("id").toString(),
                          xml.attributes().value("color").toString());
        } else if (xml.name() == "text") {
            const QString color = colors.value(xml.attributes().value("font").toString());
            const QString text = xml.readElementText(QXmlStreamReader::IncludeChildElements);
            red |= color == "#ff0000" && text.contains(QStringLiteral("абв"));
            blue |= color == "#0000ff" && text.contains(QChar(0x0312));
            blueTail |= color == "#0000ff" && text.contains("Tail");
        }
    }
    QVERIFY(!xml.hasError());
    QVERIFY(red && blue && blueTail);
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
\mdgui_code_if_flat_base:nTF {я́я}
  {\PackageError{mdgui-test}{Internal cluster must remain opaque}{}} {}
\ExplSyntaxOff
\begin{Highlighting}[]
\ErrorTok{я́я}\CommentTok{̒}
\ErrorTok{{яя}}\CommentTok{̒}
\ErrorTok{я\MDGUIAlias}\CommentTok{̒}
\ErrorTok{я\textbackslash{}}\CommentTok{̒}
\end{Highlighting}
)tex");
    const auto result = run("pandoc", arguments(target),
                            trustedDocument(source(QStringLiteral("# é")), tex));
    QVERIFY2(result.code == 0, result.error.constData());
    const auto extracted = run("pdftotext", {"-raw", "-nopgbrk", target, "-"});
    QCOMPARE(extracted.code, 0);
    const auto breaks = inspectBreaks(extracted.output, QStringLiteral("я́я̒яя̒яя̒я\\̒"));
    QVERIFY2(breaks.complete, extracted.output.constData());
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
