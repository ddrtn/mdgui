#include <QDir>
#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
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

QString block(const QString& body, int count = -1)
{
    QString result;
    if (count >= 0) {
        result = QStringLiteral(
            "\\newcount\\MDGUIJoins\\ExplSyntaxOn"
            "\\cs_new_eq:NN \\MDGUIResume \\mdgui_code_style_resume:n"
            "\\cs_set_protected:Npn \\mdgui_code_style_resume:n #1"
            "{\\global\\advance\\MDGUIJoins by1\\relax \\MDGUIResume {#1}}\\ExplSyntaxOff");
    }
    result += QStringLiteral("\\begin{Highlighting}[]\n") + body
        + QStringLiteral("\n\\end{Highlighting}\n");
    if (count >= 0) {
        result += QStringLiteral("\\ifnum\\MDGUIJoins=%1\\relax\\else"
            "\\PackageError{mdgui-test}{Unexpected emitted cluster count}{}\\fi").arg(count);
    }
    return result;
}
} // namespace

class CodeEscapedPrefixTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void negativeControl();
    void realPdf_data();
    void realPdf();
    void pairs_data();
    void pairs();
    void allEscapes();
    void colors();
    void replay();
    void prefixWidth_data();
    void prefixWidth();
};

void CodeEscapedPrefixTests::initTestCase()
{
    for (const QString& tool : {"pandoc", "xelatex", "pdftotext", "pdftohtml", "pdffonts"}) {
        if (QStandardPaths::findExecutable(tool).isEmpty()) {
            QSKIP(qPrintable(tool + " unavailable"));
        }
    }
}

void CodeEscapedPrefixTests::negativeControl()
{
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_ESCAPED_PREFIX_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath("opaque-escaped-base.pdf");
    QVERIFY(!QFile::exists(target));
    const QString tex = QStringLiteral("\\ExplSyntaxOn"
        "\\cs_set_protected:Npn \\mdgui_code_if_encoded_base:nTF #1#2#3 {#3}"
        "\\ExplSyntaxOff");
    QString lines;
    QStringList expected;
    for (int shift = 0; shift < 5; ++shift) {
        const QString prefix = QStringLiteral("Case%1_").arg(shift) + QString(shift, u'A');
        lines += prefix
            + QStringLiteral("\\NormalTok{я\\_}\\VariableTok{̒}").repeated(20) + u'\n';
        expected.append(prefix + QStringLiteral("я_̒").repeated(20));
    }
    const auto result = run("pandoc", arguments(target),
        trustedDocument(source(QStringLiteral("# é")), tex + block(lines)));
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

void CodeEscapedPrefixTests::pairs_data()
{
    QTest::addColumn<QString>("encoded");
    QTest::addColumn<QString>("text");
    QTest::newRow("escape-at-end") << QStringLiteral("я\\_") << QStringLiteral("я_");
    QTest::newRow("escape-at-start") << QStringLiteral("\\_яя̒") << QStringLiteral("_яя̒");
    QTest::newRow("escape-in-middle") << QStringLiteral("я\\{я") << QStringLiteral("я{я");
    QTest::newRow("escaped-composite") << QStringLiteral("я\\_̒") << QStringLiteral("я_̒");
    QTest::newRow("backslash-at-end")
        << QStringLiteral("яя\\textbackslash{}") << QStringLiteral("яя\\");
}

void CodeEscapedPrefixTests::realPdf_data()
{
    QTest::addColumn<QString>("language");
    QTest::addColumn<QString>("style");
    QTest::addColumn<bool>("disabled");
    QTest::newRow("unchecked-python") << QStringLiteral("python")
        << QStringLiteral("CharTok") << true;
    QTest::newRow("python") << QStringLiteral("python") << QStringLiteral("CharTok") << false;
    QTest::newRow("javascript") << QStringLiteral("javascript")
        << QStringLiteral("SpecialCharTok") << false;
    QTest::newRow("java") << QStringLiteral("java") << QStringLiteral("SpecialCharTok") << false;
}

void CodeEscapedPrefixTests::realPdf()
{
    QFETCH(QString, language);
    QFETCH(QString, style);
    QFETCH(bool, disabled);
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_ESCAPED_PREFIX_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath(
        QString::fromLatin1(QTest::currentDataTag()) + ".pdf");
    QVERIFY(!QFile::exists(target));
    QStringList lines;
    for (int shift = 0; shift < 5; ++shift) {
        lines.append(QStringLiteral("Case%1_").arg(shift) + QString(shift, u'A')
                     + QStringLiteral("\"\\n̒\"").repeated(20));
    }
    const QString markdown = source(lines.join(u'\n'), language);
    const auto latex = run("pandoc", {"--from=gfm", "--to=latex"}, markdown.toUtf8());
    QCOMPARE(latex.code, 0);
    QVERIFY2(latex.output.contains(
        QStringLiteral("\\%1{\\textbackslash{}n}").arg(style).toUtf8()),
        latex.output.constData());
    const QString tex = disabled ? QStringLiteral("\\ExplSyntaxOn"
        "\\cs_set_protected:Npn \\mdgui_code_if_encoded_base:nTF #1#2#3 {#3}"
        "\\ExplSyntaxOff") : QString();
    const auto result = run("pandoc", arguments(target), trustedDocument(markdown, tex));
    QVERIFY2(result.code == 0, result.error.constData());
    const auto extracted = run("pdftotext", {"-raw", "-nopgbrk", target, "-"});
    QCOMPARE(extracted.code, 0);
    int interior = 0;
    for (const auto& line : lines) {
        const auto breaks = inspectBreaks(extracted.output, line);
        QVERIFY2(breaks.complete, extracted.output.constData());
        interior += breaks.interior;
        QVERIFY(breaks.total >= 2);
    }
    if (disabled) { QVERIFY(interior > 0); }
    else { QCOMPARE(interior, 0); }
}

void CodeEscapedPrefixTests::pairs()
{
    QFETCH(QString, encoded);
    QFETCH(QString, text);
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_ESCAPED_PREFIX_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath(
        QString::fromLatin1(QTest::currentDataTag()) + ".pdf");
    QVERIFY(!QFile::exists(target));
    QString lines;
    QStringList expected;
    const QString pair = QStringLiteral("\\NormalTok{%1}\\VariableTok{̒}\\CommentTok{̒}")
        .arg(encoded);
    for (int shift = 0; shift < 5; ++shift) {
        const QString prefix = QStringLiteral("Case%1_").arg(shift) + QString(shift, u'A');
        lines += prefix + pair.repeated(20) + u'\n';
        expected.append(prefix + (text + QStringLiteral("̒̒")).repeated(20));
    }
    const auto result = run("pandoc", arguments(target),
        trustedDocument(source(QStringLiteral("# é")), block(lines, 100)));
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

void CodeEscapedPrefixTests::allEscapes()
{
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_ESCAPED_PREFIX_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath("all-escapes.pdf");
    QVERIFY(!QFile::exists(target));
    const QStringList escapes = {"\\{", "\\}", "\\_", "\\#", "\\$", "\\%", "\\&",
                                 "\\textbackslash{}"};
    const QStringList literal = {"{", "}", "_", "#", "$", "%", "&", "\\"};
    QString lines;
    QStringList expected;
    for (qsizetype index = 0; index < escapes.size(); ++index) {
        const QString prefix = QStringLiteral("Case%1_").arg(index);
        lines += prefix + QStringLiteral("\\NormalTok{я%1}\\VariableTok{̒}")
            .arg(escapes.at(index)).repeated(20) + u'\n';
        expected.append(prefix + (QStringLiteral("я") + literal.at(index) + u'̒').repeated(20));
    }
    const auto result = run("pandoc", arguments(target),
        trustedDocument(source(QStringLiteral("# é")), block(lines, 160)));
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

void CodeEscapedPrefixTests::colors()
{
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_ESCAPED_PREFIX_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath("escaped-colors.pdf");
    QVERIFY(!QFile::exists(target));
    const QString encoded = QStringLiteral("я\\_\\{\\textbackslash{}я̒").repeated(12) + u'x';
    const QString text = QStringLiteral("я_{\\я̒").repeated(12) + u'x';
    const QString tex = QStringLiteral(
        "\\renewcommand{\\ErrorTok}[1]{{\\color[rgb]{1,0,0}\\bfseries #1}}"
        "\\renewcommand{\\CommentTok}[1]{{\\color[rgb]{0,0,1}\\itshape #1}}")
        + block(QStringLiteral("\\ErrorTok{%1}\\CommentTok{̒TailSuffix}").arg(encoded), 1);
    const auto result = run("pandoc", arguments(target),
        trustedDocument(source(QStringLiteral("# é")), tex));
    QVERIFY2(result.code == 0, result.error.constData());
    const auto extracted = run("pdftotext", {"-raw", "-nopgbrk", target, "-"});
    QCOMPARE(extracted.code, 0);
    const auto breaks = inspectBreaks(extracted.output, text + QStringLiteral("̒TailSuffix"));
    QVERIFY2(breaks.complete, extracted.output.constData());
    QCOMPARE(breaks.interior, 0);
    QVERIFY(breaks.total >= 4);
    const auto html = run("pdftohtml", {"-xml", "-stdout", "-i", target});
    QCOMPARE(html.code, 0);
    QHash<QString, QString> colors;
    QHash<QString, QString> textByColor;
    QXmlStreamReader xml(html.output);
    while (!xml.atEnd()) {
        xml.readNext();
        if (!xml.isStartElement()) { continue; }
        if (xml.name() == QStringLiteral("fontspec")) {
            colors.insert(xml.attributes().value("id").toString(),
                          xml.attributes().value("color").toString());
        } else if (xml.name() == QStringLiteral("text")) {
            const QString color = colors.value(xml.attributes().value("font").toString());
            textByColor[color] += xml.readElementText(QXmlStreamReader::IncludeChildElements);
        }
    }
    QVERIFY(!xml.hasError());
    QCOMPARE(canonical(textByColor.value("#ff0000")), canonical(text));
    QCOMPARE(canonical(textByColor.value("#0000ff")), canonical(QStringLiteral("̒TailSuffix#é")));
    const auto fonts = run("pdffonts", {target});
    QCOMPARE(fonts.code, 0);
    QVERIFY(fonts.output.contains("DejaVuSansMono-Bold"));
    QVERIFY(fonts.output.contains("DejaVuSansMono-Oblique"));
    QVERIFY(!fonts.output.contains("DejaVuSansMono-BoldOblique"));
}

void CodeEscapedPrefixTests::replay()
{
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_ESCAPED_PREFIX_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath("opaque-replay.pdf");
    QVERIFY(!QFile::exists(target));
    const QString tex = QString::fromUtf8(R"tex(
\newif\ifMDGUITypesetting
\let\MDGUINormal\NormalTok
\renewcommand{\NormalTok}[1]{\MDGUITypesettingtrue\MDGUINormal{#1}\MDGUITypesettingfalse}
\let\MDGUIAlias=я
\newcommand{\MDGUIOpaque}{\ifMDGUITypesetting O\else
\PackageError{mdgui-test}{Opaque command expanded during lookahead}{}\fi}
\ExplSyntaxOn
\cs_new_protected:Npn \MDGUIReject #1
  {\mdgui_code_if_encoded_base:nTF {#1}
    {\PackageError{mdgui-test}{Opaque argument accepted}{}} {}}
\MDGUIReject {я\MDGUIOpaque}
\MDGUIReject {я\MDGUIAlias}
\MDGUIReject {я\textbackslash}
\MDGUIReject {я\textbackslash{Bad}}
\MDGUIReject {я{\_}}
\MDGUIReject {я~\_}
\MDGUIReject {я\_🇦}
\exp_args:Ne \MDGUIReject {я\exp_not:N \_\char_generate:nn {127}{12}}
\exp_args:Ne \MDGUIReject {я\exp_not:N \_\char_generate:nn {133}{12}}
\ExplSyntaxOff
)tex") + block(QStringLiteral(
        "\\NormalTok{я\\MDGUIOpaque}\\VariableTok{̒}\n"
        "\\NormalTok{я\\MDGUIAlias}\\VariableTok{̒}\n"
        "\\NormalTok{я{\\_}}\\VariableTok{̒}\n"
        "\\NormalTok{я\\textbackslash{Bad}}\\VariableTok{̒}\n"
        "\\NormalTok{я\\_}\\VariableTok{A}\n"
        "\\NormalTok{я\\_̒я}\\VariableTok{A}\n"));
    const auto result = run("pandoc", arguments(target),
        trustedDocument(source(QStringLiteral("# é")), tex));
    QVERIFY2(result.code == 0, result.error.constData());
    const auto extracted = run("pdftotext", {"-raw", "-nopgbrk", target, "-"});
    QCOMPARE(extracted.code, 0);
    const auto breaks = inspectBreaks(extracted.output,
        QStringLiteral("яO̒яя̒я_̒я\\Bad̒я_Aя_̒яA"));
    QVERIFY2(breaks.complete, extracted.output.constData());
}

void CodeEscapedPrefixTests::prefixWidth_data()
{
    QTest::addColumn<bool>("unchecked");
    QTest::newRow("escaped-prefix-guarded") << false;
    QTest::newRow("escaped-prefix-unchecked") << true;
}

void CodeEscapedPrefixTests::prefixWidth()
{
    QFETCH(bool, unchecked);
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_ESCAPED_PREFIX_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath(
        QString::fromLatin1(QTest::currentDataTag()) + ".pdf");
    QVERIFY(!QFile::exists(target));
    QString tex;
    if (unchecked) { tex = QStringLiteral("\\renewcommand{\\MDGUICodeCheckCluster}[1]{}\n"); }
    const QString marks = QString(QChar(0x0eb3)).repeated(8);
    tex += block(QStringLiteral("StartPrefixForWrapping\\NormalTok{\\_%1y}\\VariableTok{̒}")
        .arg(marks));
    const auto result = run("pandoc", arguments(target),
        trustedDocument(source(QStringLiteral("# é")), tex));
    if (!unchecked) {
        QVERIFY(result.code != 0);
        QVERIFY2(result.error.contains("MDGUI code cluster exceeds line width"),
                 result.error.constData());
        QVERIFY(!QFile::exists(target));
        return;
    }
    QVERIFY2(result.code == 0, result.error.constData());
    const auto extracted = run("pdftotext", {"-raw", "-nopgbrk", target, "-"});
    QCOMPARE(extracted.code, 0);
    QVERIFY(inspectBreaks(extracted.output,
        QStringLiteral("StartPrefixForWrapping_") + marks + QStringLiteral("y̒")).complete);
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
}

QTEST_GUILESS_MAIN(CodeEscapedPrefixTests)
#include "code_escaped_prefix_tests.moc"
