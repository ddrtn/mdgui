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

QString code(const QString& cluster = QStringLiteral("\\̣́"))
{
    return QStringLiteral("\"Start_") + cluster.repeated(20) + QStringLiteral("_End\"");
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

QString disablePair()
{
    return QStringLiteral("\\makeatletter\\ExplSyntaxOn"
        "\\cs_set_protected:Npn \\mdgui_code_style_pair: "
        "{\\MDGUICodeOriginalAnyToken \\ErrorTok}\\ExplSyntaxOff\\makeatother");
}

QStringList pdfArguments(const QString& target,
                         const QString& font = QStringLiteral("DejaVu Sans Mono"))
{
    QStringList arguments = {"--from=json", "--standalone", "--pdf-engine=xelatex",
        "--pdf-engine-opt=-halt-on-error", "--variable=mainfont:DejaVu Serif",
        QStringLiteral("--variable=monofont:") + font,
        "--variable=geometry:paperwidth=70mm,paperheight=140mm,margin=25mm",
        QStringLiteral("--lua-filter=") + MDGUI_CODE_FILTER, "--output=" + target};
    // Diagnostic CJK fixture: this font has no Latin x for x-height matching.
    // This is not a production font substitution or an automatic size fix.
    if (font == "Droid Sans Fallback") {
        arguments.append(QStringLiteral("--variable=monofontoptions:Scale=1"));
    }
    return arguments;
}

QString wideText()
{
    // The eight spacing marks fit alone in the continuation area. Together
    // with their backslash they do not; the font covers all these code points.
    return QStringLiteral("\"\\") + QString(QChar(0x0eb3)).repeated(8) + u'"';
}
} // namespace

class CodeStyleClusterTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void negativeControl();
    void numericNegativeControl();
    void multiNegativeControl();
    void multiPrefixStyles();
    void unicodeNegativeControl();
    void unicodeBoundaryOracle();
    void actualText_data();
    void actualText();
    void unicodePairs_data();
    void unicodePairs();
    void cjkSourceGlyphFailure();
    void standardStyles_data();
    void standardStyles();
    void realPdf_data();
    void realPdf();
    void stylePreservation();
    void replay();
    void isolation_data();
    void isolation();
    void wideNegativeControl();
    void failurePreservesTarget_data();
    void failurePreservesTarget();
    void widthBoundary_data();
    void widthBoundary();
    void unavailableMapper();
};

void CodeStyleClusterTests::initTestCase()
{
    for (const QString& tool : {"pandoc", "xelatex", "pdftotext", "pdftohtml", "pdffonts"}) {
        if (QStandardPaths::findExecutable(tool).isEmpty()) { QSKIP(qPrintable(tool + " unavailable")); }
    }
}

void CodeStyleClusterTests::negativeControl()
{
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_CODE_STYLE_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath("unchecked.pdf");
    QVERIFY(!QFile::exists(target));
    const auto input = trustedDocument(source(code()), disablePair());
    QVERIFY(!input.isEmpty());
    const auto result = run("pandoc", pdfArguments(target), input);
    QVERIFY2(result.code == 0, result.error.constData());
    QVERIFY(!result.error.contains("Missing character:"));
    const auto extracted = run("pdftotext", {"-raw", "-nopgbrk", target, "-"});
    QCOMPARE(extracted.code, 0);
    const auto breaks = inspectBreaks(extracted.output, code());
    QVERIFY(breaks.complete);
    QVERIFY(breaks.interior > 0);
}

void CodeStyleClusterTests::numericNegativeControl()
{
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_CODE_STYLE_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath("numeric-unchecked.pdf");
    QVERIFY(!QFile::exists(target));
    const QString text = QStringLiteral("0̒").repeated(20);
    const auto input = trustedDocument(source(text), QStringLiteral(
        "\\makeatletter\\ExplSyntaxOn"
        "\\cs_set_protected:Npn \\mdgui_code_style_begin: "
        "{\\exp_args:NV \\MDGUICodeOriginalAnyToken \\l_mdgui_code_style_command_tl}"
        "\\ExplSyntaxOff\\makeatother"));
    QVERIFY(!input.isEmpty());
    const auto result = run("pandoc", pdfArguments(target), input);
    QVERIFY2(result.code == 0, result.error.constData());
    QVERIFY(!result.error.contains("Missing character:"));
    const auto extracted = run("pdftotext", {"-raw", "-nopgbrk", target, "-"});
    QCOMPARE(extracted.code, 0);
    const auto breaks = inspectBreaks(extracted.output, text);
    QVERIFY2(breaks.complete, extracted.output.constData());
    QVERIFY(breaks.interior > 0);
}

void CodeStyleClusterTests::multiNegativeControl()
{
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_CODE_STYLE_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath("multi-unchecked.pdf");
    QVERIFY(!QFile::exists(target));
    const QString text = QStringLiteral("10̒").repeated(20);
    const auto input = trustedDocument(source(text), QStringLiteral(
        "\\makeatletter\\ExplSyntaxOn"
        "\\cs_set_protected:Npn \\mdgui_code_style_begin: "
        "{\\exp_args:NV \\MDGUICodeOriginalAnyToken \\l_mdgui_code_style_command_tl}"
        "\\ExplSyntaxOff\\makeatother"));
    QVERIFY(!input.isEmpty());
    const auto result = run("pandoc", pdfArguments(target), input);
    QVERIFY2(result.code == 0, result.error.constData());
    const auto extracted = run("pdftotext", {"-raw", "-nopgbrk", target, "-"});
    QCOMPARE(extracted.code, 0);
    const auto breaks = inspectBreaks(extracted.output, text);
    QVERIFY2(breaks.complete, extracted.output.constData());
    QVERIFY(breaks.interior > 0);
}

void CodeStyleClusterTests::multiPrefixStyles()
{
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_CODE_STYLE_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath("multi-prefix-styles.pdf");
    QVERIFY(!QFile::exists(target));
    const QString prefix = QStringLiteral("1234567890").repeated(8);
    const QString marks = QStringLiteral("̣̒");
    const QString tail = QStringLiteral("TailSuffix");
    const QString trustedTex = QStringLiteral(
        "\\renewcommand{\\ErrorTok}[1]{{\\color[rgb]{1,0,0}\\bfseries #1}}"
        "\\renewcommand{\\CommentTok}[1]{{\\color[rgb]{0,0,1}\\itshape #1}}"
        "\\begin{Highlighting}[]\n\\ErrorTok{%1}\\CommentTok{%2%3}\n"
        "\\end{Highlighting}\n").arg(prefix, marks, tail);
    const auto input = trustedDocument(source(QStringLiteral("# é")), trustedTex);
    QVERIFY(!input.isEmpty());
    const auto result = run("pandoc", pdfArguments(target), input);
    QVERIFY2(result.code == 0, result.error.constData());
    const auto extracted = run("pdftotext", {"-raw", "-nopgbrk", target, "-"});
    QCOMPARE(extracted.code, 0);
    const auto breaks = inspectBreaks(extracted.output, prefix + marks + tail);
    QVERIFY2(breaks.complete, extracted.output.constData());
    QCOMPARE(breaks.interior, 0);
    QVERIFY(breaks.total >= 3); // The first argument must not become one box.
    const auto html = run("pdftohtml", {"-xml", "-stdout", "-i", target});
    QCOMPARE(html.code, 0);
    QHash<QString, QString> colors;
    bool redPrefix = false;
    bool blueMark = false;
    bool blueTail = false;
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
            redPrefix |= color == "#ff0000" && text.contains("123");
            blueMark |= color == "#0000ff" && text.contains(QChar(0x0312));
            blueTail |= color == "#0000ff" && text.contains("Tail");
        }
    }
    QVERIFY(!xml.hasError());
    QVERIFY(redPrefix && blueMark && blueTail);
    const auto fonts = run("pdffonts", {target});
    QCOMPARE(fonts.code, 0);
    QVERIFY2(fonts.output.contains("DejaVuSansMono-Bold"), fonts.output.constData());
    QVERIFY2(fonts.output.contains("DejaVuSansMono-Oblique"), fonts.output.constData());
    QVERIFY(!fonts.output.contains("DejaVuSansMono-BoldOblique"));
}

void CodeStyleClusterTests::unicodeNegativeControl()
{
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_CODE_STYLE_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath("unicode-unchecked.pdf");
    QVERIFY(!QFile::exists(target));
    const QString text = QStringLiteral("∈̒").repeated(20);
    const auto input = trustedDocument(source(text, QStringLiteral("julia")), QStringLiteral(
        "\\makeatletter\\ExplSyntaxOn"
        "\\cs_set_protected:Npn \\mdgui_code_style_begin: "
        "{\\exp_args:NV \\MDGUICodeOriginalAnyToken \\l_mdgui_code_style_command_tl}"
        "\\ExplSyntaxOff\\makeatother"));
    QVERIFY(!input.isEmpty());
    const auto result = run("pandoc", pdfArguments(target), input);
    QVERIFY2(result.code == 0, result.error.constData());
    QVERIFY(!result.error.contains("Missing character:"));
    const auto extracted = run("pdftotext", {"-raw", "-nopgbrk", target, "-"});
    QCOMPARE(extracted.code, 0);
    const auto breaks = inspectBreaks(extracted.output, text);
    QVERIFY2(breaks.complete, extracted.output.constData());
    QVERIFY(breaks.interior > 0);
}

void CodeStyleClusterTests::unicodeBoundaryOracle()
{
    const QString regional = QStringLiteral("🇷🇺🇷");
    const auto wrong = inspectBreaks(QStringLiteral("🇷\n🇺🇷").toUtf8(), regional);
    QVERIFY(wrong.complete);
    QCOMPARE(wrong.interior, 1);
    const auto correct = inspectBreaks(QStringLiteral("🇷🇺\n🇷").toUtf8(), regional);
    QVERIFY(correct.complete);
    QCOMPARE(correct.interior, 0);
    const auto hangul = inspectBreaks(QStringLiteral("가\nᆨ").toUtf8(), QStringLiteral("각"));
    QVERIFY(hangul.complete);
    QCOMPARE(hangul.interior, 1);
}

void CodeStyleClusterTests::actualText_data()
{
    QTest::addColumn<bool>("highlighted");
    QTest::addColumn<bool>("enabled");
    QTest::addColumn<int>("outside");
    QTest::newRow("unchecked-plain") << false << false << 0;
    QTest::newRow("unchecked-highlighted") << true << false << 0;
    QTest::newRow("plain") << false << true << 0;
    QTest::newRow("highlighted") << true << true << 0;
    QTest::newRow("preserved-outside-setting") << false << true << 1;
}

void CodeStyleClusterTests::actualText()
{
    QFETCH(bool, highlighted);
    QFETCH(bool, enabled);
    QFETCH(int, outside);
    const QString font = QStringLiteral("Droid Sans Fallback");
    if (!QFontDatabase::families().contains(font)) { QSKIP(qPrintable(font + " unavailable")); }
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_CODE_STYLE_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath(
        QStringLiteral("actual-text-") + QString::fromLatin1(QTest::currentDataTag()) + ".pdf");
    QVERIFY(!QFile::exists(target));
    const QString text = QStringLiteral("각").repeated(16);
    // These literal controls are owned by the test, not application Markdown.
    QString trustedTex = QStringLiteral("\\XeTeXgenerateactualtext=%1\\relax\n").arg(outside);
    if (!enabled) {
        trustedTex += QStringLiteral("\\renewcommand{\\MDGUICodePreserveText}"
                                     "{\\XeTeXgenerateactualtext=0\\relax}\n");
    }
    trustedTex += highlighted ? QStringLiteral("\\begin{Highlighting}[]\n")
                              : QStringLiteral("\\begin{verbatim}\n");
    trustedTex += highlighted ? QStringLiteral("\\NormalTok{%1}\n").arg(text) : text + u'\n';
    trustedTex += highlighted ? QStringLiteral("\\end{Highlighting}\n")
                              : QStringLiteral("\\end{verbatim}\n");
    trustedTex += QStringLiteral("\\ifnum\\XeTeXgenerateactualtext=%1\\relax\\else"
        "\\PackageError{mdgui-test}{ActualText escaped code scope}{}\\fi\n").arg(outside);
    const auto input = trustedDocument(source(QStringLiteral("가")), trustedTex);
    QVERIFY(!input.isEmpty());
    const auto result = run("pandoc", pdfArguments(target, font), input);
    QVERIFY2(result.code == 0, result.error.constData());
    QVERIFY(!result.error.contains("Missing character:"));
    const auto extracted = run("pdftotext", {"-raw", "-nopgbrk", target, "-"});
    QCOMPARE(extracted.code, 0);
    const auto breaks = inspectBreaks(extracted.output, text);
    if (!enabled) {
        // A better font/engine mapping may remove the need for this control.
        // It must not make the positive preservation checks conditional.
        if (breaks.complete) { QSKIP("Font/engine already preserves the source Unicode"); }
        QVERIFY(extracted.output.contains(QStringLiteral("ㄱ").toUtf8()));
        return;
    }
    QVERIFY2(breaks.complete, extracted.output.constData());
    QCOMPARE(breaks.interior, 0);
    QVERIFY(breaks.total >= 1);
    if (!QStandardPaths::findExecutable("mutool").isEmpty()) {
        const auto independent = run("mutool", {"draw", "-F", "txt", target});
        QCOMPARE(independent.code, 0);
        QVERIFY2(canonical(QString::fromUtf8(independent.output)).contains(canonical(text)),
                 independent.output.constData());
    }
}

void CodeStyleClusterTests::unicodePairs_data()
{
    QTest::addColumn<QString>("base");
    QTest::addColumn<QString>("continuation");
    QTest::addColumn<QString>("font");
    QTest::addColumn<bool>("join");
    QTest::addColumn<bool>("safeBoundaries");
    QTest::addColumn<QString>("prefix");
    const QString dejaVu = QStringLiteral("DejaVu Sans Mono");
    QTest::newRow("cyrillic-dejavu") << QStringLiteral("я") << QStringLiteral("̒")
        << dejaVu << true << true << QString();
    QTest::newRow("cyrillic-liberation") << QStringLiteral("я") << QStringLiteral("̣́")
        << QStringLiteral("Liberation Mono") << true << true << QString();
    QTest::newRow("greek") << QStringLiteral("π") << QStringLiteral("̣̒")
        << dejaVu << true << true << QString();
    QTest::newRow("unicode-operator") << QStringLiteral("∈") << QStringLiteral("̒")
        << dejaVu << true << true << QString();
    QTest::newRow("regional-indicators") << QStringLiteral("🇷") << QStringLiteral("🇺")
        << QStringLiteral("Symbola") << false << false << QString();
    QTest::newRow("regional-indicators-odd-prefix") << QStringLiteral("🇷") << QStringLiteral("🇺")
        << QStringLiteral("Symbola") << false << false << QStringLiteral("🇷🇷🇷");
    QTest::newRow("hangul-lv-t") << QStringLiteral("가") << QStringLiteral("ᆨ")
        << QStringLiteral("Droid Sans Fallback") << true << true << QString();
    QTest::newRow("separate-cyrillic-letters") << QStringLiteral("я") << QStringLiteral("Б")
        << dejaVu << false << true << QString();
}

void CodeStyleClusterTests::unicodePairs()
{
    QFETCH(QString, base);
    QFETCH(QString, continuation);
    QFETCH(QString, font);
    QFETCH(bool, join);
    QFETCH(bool, safeBoundaries);
    QFETCH(QString, prefix);
    if (!QFontDatabase::families().contains(font)) { QSKIP(qPrintable(font + " unavailable")); }
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_CODE_STYLE_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath(
        QStringLiteral("unicode-") + QString::fromLatin1(QTest::currentDataTag()) + ".pdf");
    QVERIFY(!QFile::exists(target));
    QCOMPARE(base.toUcs4().size(), 1);
    // Trusted literal fixtures only; application Markdown never becomes raw TeX.
    QString trustedTex = QString::fromUtf8(R"tex(
\newcount\MDGUIUnicodePairs
\ExplSyntaxOn
\cs_new_eq:NN \MDGUIUnicodeResume \mdgui_code_style_resume:n
\cs_set_protected:Npn \mdgui_code_style_resume:n #1
  { \global\advance\MDGUIUnicodePairs by1\relax \MDGUIUnicodeResume {#1} }
\ExplSyntaxOff
\begin{Highlighting}[]
)tex");
    constexpr int repeats = 16;
    if (!prefix.isEmpty()) { trustedTex += QStringLiteral("\\NormalTok{%1}").arg(prefix); }
    trustedTex += QStringLiteral("\\NormalTok{%1}\\VariableTok{%2}")
        .arg(base, continuation).repeated(repeats);
    trustedTex += QStringLiteral("\n\\end{Highlighting}\n"
        "\\ifnum\\MDGUIUnicodePairs=%1\\relax\\else"
        "\\PackageError{mdgui-test}{Unexpected Unicode join count}{}\\fi")
        .arg(join ? repeats : 0);
    const auto input = trustedDocument(source(base), trustedTex);
    QVERIFY(!input.isEmpty());
    const auto result = run("pandoc", pdfArguments(target, font), input);
    QVERIFY2(result.code == 0, result.error.constData());
    QVERIFY(!result.error.contains("Missing character:"));
    const auto extracted = run("pdftotext", {"-raw", "-nopgbrk", target, "-"});
    QCOMPARE(extracted.code, 0);
    const QString expected = prefix + (base + continuation).repeated(repeats);
    const auto breaks = inspectBreaks(extracted.output, expected);
    QVERIFY2(breaks.complete, extracted.output.constData());
    if (safeBoundaries) { QCOMPARE(breaks.interior, 0); }
    QVERIFY(breaks.total >= 1);
    if (font == "Droid Sans Fallback" && !QStandardPaths::findExecutable("mutool").isEmpty()) {
        const auto independent = run("mutool", {"draw", "-F", "txt", target});
        QCOMPARE(independent.code, 0);
        QVERIFY2(canonical(QString::fromUtf8(independent.output)).contains(canonical(expected)),
                 independent.output.constData());
    }
}

void CodeStyleClusterTests::cjkSourceGlyphFailure()
{
    const QString font = QStringLiteral("Droid Sans Fallback");
    if (!QFontDatabase::families().contains(font)) { QSKIP(qPrintable(font + " unavailable")); }
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_CODE_STYLE_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath("cjk-missing-source-x.pdf");
    QVERIFY(!QFile::exists(target));
    const auto input = trustedDocument(source(QStringLiteral("가x")), QString());
    QVERIFY(!input.isEmpty());
    const auto result = run("pandoc", pdfArguments(target, font), input);
    QVERIFY(result.code != 0);
    QVERIFY2(result.error.contains("Missing character:") && result.error.contains("U+0078"),
             result.error.constData());
    QVERIFY(!QFile::exists(target));
}

void CodeStyleClusterTests::standardStyles_data()
{
    QTest::addColumn<bool>("multi");
    QTest::newRow("single-base") << false;
    QTest::newRow("ascii-multi-base") << true;
}

void CodeStyleClusterTests::standardStyles()
{
    QFETCH(bool, multi);
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_CODE_STYLE_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath(multi ? "multi-standard-styles.pdf"
                                                   : "standard-styles.pdf");
    QVERIFY(!QFile::exists(target));
    const QStringList styles = {"AlertTok", "AnnotationTok", "AttributeTok", "BaseNTok",
        "BuiltInTok", "CharTok", "CommentTok", "CommentVarTok", "ConstantTok", "ControlFlowTok",
        "DataTypeTok", "DecValTok", "DocumentationTok", "ErrorTok", "ExtensionTok", "FloatTok",
        "FunctionTok", "ImportTok", "InformationTok", "KeywordTok", "NormalTok", "OperatorTok",
        "OtherTok", "PreprocessorTok", "RegionMarkerTok", "SpecialCharTok", "SpecialStringTok",
        "StringTok", "VariableTok", "VerbatimStringTok", "WarningTok"};
    QList<QPair<QString, QString>> bases = {{"0", "0"}, {"x", "x"}, {"!", "!"},
        {"\\{", "{"}, {"\\}", "}"}, {"\\_", "_"}, {"\\#", "#"}, {"\\$", "$"}, {"\\%", "%"},
        {"\\&", "&"}, {"\\textbackslash{}", "\\"},
        {QStringLiteral("я"), QStringLiteral("я")},
        {QStringLiteral("π"), QStringLiteral("π")},
        {QStringLiteral("∈"), QStringLiteral("∈")}};
    if (multi) { bases = {{"12345", "12345"}, {"Token", "Token"},
                          {"0xAB", "0xAB"}, {"1.5!", "1.5!"}}; }
    const QString marks = QStringLiteral("̒́");
    QString trustedTex = QString::fromUtf8(R"tex(
\newcount\MDGUIStylePairs
\ExplSyntaxOn
\cs_new_eq:NN \MDGUIStyleResume \mdgui_code_style_resume:n
\cs_set_protected:Npn \mdgui_code_style_resume:n #1
  { \global\advance\MDGUIStylePairs by1\relax \MDGUIStyleResume {#1} }
\ExplSyntaxOff
\begin{Highlighting}[]
)tex");
    QStringList expected;
    for (qsizetype index = 0; index < styles.size(); ++index) {
        const auto& base = bases.at(index % bases.size());
        const QString prefix = QStringLiteral("LongPrefixCase%1_").arg(index);
        const QString tail = QStringLiteral("TailLongSuffix%1").arg(index);
        trustedTex += QStringLiteral("%1\\%2{%3}\\%4{%5%6}\n")
            .arg(prefix, styles.at(index), base.first, styles.at((index + 1) % styles.size()),
                 marks, tail);
        expected.append(prefix + base.second + marks + tail);
    }
    if (multi) {
        const QString resetPrefix = QStringLiteral("LongPrefixForResettingSingleCharacterTail");
        trustedTex += resetPrefix + QStringLiteral("\\DecValTok{0}\\NormalTok{%1}\n").arg(marks);
        expected.append(resetPrefix + QStringLiteral("0") + marks);
    }
    trustedTex += QStringLiteral("\\end{Highlighting}\n"
        "\\ifnum\\MDGUIStylePairs=%1\\relax\\else"
        "\\PackageError{mdgui-test}{Not every standard style pair was joined}{}\\fi")
        .arg(styles.size() + (multi ? 1 : 0));
    const auto input = trustedDocument(source(QStringLiteral("# é")), trustedTex);
    QVERIFY(!input.isEmpty());
    const auto result = run("pandoc", pdfArguments(target), input);
    QVERIFY2(result.code == 0, result.error.constData());
    const auto extracted = run("pdftotext", {"-raw", "-nopgbrk", target, "-"});
    QCOMPARE(extracted.code, 0);
    for (const auto& text : expected) {
        const auto breaks = inspectBreaks(extracted.output, text);
        QVERIFY2(breaks.complete, qPrintable(text + "\n" + QString::fromUtf8(extracted.output)));
        QCOMPARE(breaks.interior, 0);
        QVERIFY(breaks.total >= 2);
    }
}

void CodeStyleClusterTests::realPdf_data()
{
    QTest::addColumn<QString>("language");
    QTest::addColumn<QString>("cluster");
    QTest::addColumn<QString>("font");
    QTest::addColumn<bool>("bare");
    const QString dejaVu = QStringLiteral("DejaVu Sans Mono");
    QTest::newRow("python-two-marks") << QStringLiteral("python") << QStringLiteral("\\̣́")
        << dejaVu << false;
    QTest::newRow("python-liberation") << QStringLiteral("python") << QStringLiteral("\\̣́")
        << QStringLiteral("Liberation Mono") << false;
    QTest::newRow("python-one-mark") << QStringLiteral("python") << QStringLiteral("\\́")
        << dejaVu << false;
    QTest::newRow("plain-control") << QString() << QStringLiteral("\\̣́") << dejaVu << false;
    QTest::newRow("unknown-control") << QStringLiteral("mdgui-unknown")
        << QStringLiteral("\\̣́") << dejaVu << false;
    QTest::newRow("python-number") << QStringLiteral("python") << QStringLiteral("0̒")
        << dejaVu << true;
    QTest::newRow("python-multi-number") << QStringLiteral("python") << QStringLiteral("10̒")
        << dejaVu << true;
    QTest::newRow("cpp-multi-hex") << QStringLiteral("cpp") << QStringLiteral("0xFF̣̒")
        << dejaVu << true;
    QTest::newRow("java-multi-number") << QStringLiteral("java") << QStringLiteral("1234̒")
        << dejaVu << true;
    QTest::newRow("javascript-multi-float") << QStringLiteral("javascript") << QStringLiteral("1.5̒")
        << dejaVu << true;
    QTest::newRow("cpp-number") << QStringLiteral("cpp") << QStringLiteral("0̣́")
        << dejaVu << true;
    QTest::newRow("java-number") << QStringLiteral("java") << QStringLiteral("0̒")
        << dejaVu << true;
    QTest::newRow("javascript-number") << QStringLiteral("javascript") << QStringLiteral("0̣́")
        << dejaVu << true;
    QTest::newRow("bash-same-token-control") << QStringLiteral("bash") << QStringLiteral("\\̣́")
        << dejaVu << false;
    QTest::newRow("julia-membership") << QStringLiteral("julia") << QStringLiteral("∈̒")
        << dejaVu << true;
    QTest::newRow("julia-comparison") << QStringLiteral("julia") << QStringLiteral("≤̒")
        << dejaVu << true;
}

void CodeStyleClusterTests::realPdf()
{
    QFETCH(QString, language);
    QFETCH(QString, cluster);
    QFETCH(QString, font);
    QFETCH(bool, bare);
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_CODE_STYLE_ARTIFACTS", directory.path());
    const QString name = QString::fromLatin1(QTest::currentDataTag());
    const QString target = QDir(root).filePath(name + ".pdf");
    const QString path = QDir(root).filePath(name + ".md");
    QVERIFY(!QFile::exists(target));
    const QString text = bare ? cluster.repeated(20) : code(cluster);
    const QString markdown = source(text, language);
    QVERIFY(writeBytes(path, markdown.toUtf8()));
    ExportOptions options;
    options.pdfMonoFont = font;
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
    QVERIFY(readBytes(target).startsWith("%PDF-"));
    QVERIFY(QDir(root).entryList({".mdgui-export-*"}, QDir::Dirs | QDir::Hidden).isEmpty());
    const auto extracted = run("pdftotext", {"-raw", "-nopgbrk", target, "-"});
    QCOMPARE(extracted.code, 0);
    const auto breaks = inspectBreaks(extracted.output, text);
    QVERIFY2(breaks.complete, extracted.output.constData());
    QCOMPARE(breaks.interior, 0);
    QVERIFY(breaks.total >= 2);
}

void CodeStyleClusterTests::stylePreservation()
{
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_CODE_STYLE_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath("styles.pdf");
    QVERIFY(!QFile::exists(target));
    const auto input = trustedDocument(source(code()), QStringLiteral(
        "\\renewcommand{\\ErrorTok}[1]{{\\color[rgb]{1,0,0}\\bfseries #1}}"
        "\\renewcommand{\\CommentTok}[1]{{\\color[rgb]{0,0,1}\\itshape #1}}"));
    QVERIFY(!input.isEmpty());
    const auto result = run("pandoc", pdfArguments(target), input);
    QVERIFY2(result.code == 0, result.error.constData());
    const auto extracted = run("pdftotext", {"-raw", "-nopgbrk", target, "-"});
    QCOMPARE(extracted.code, 0);
    const auto breaks = inspectBreaks(extracted.output, code());
    QVERIFY2(breaks.complete, extracted.output.constData());
    QCOMPARE(breaks.interior, 0);
    const auto html = run("pdftohtml", {"-xml", "-stdout", "-i", target});
    QCOMPARE(html.code, 0);
    QHash<QString, QString> colors;
    bool redBase = false;
    bool blueMark = false;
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
            redBase |= color == "#ff0000" && text.contains(u'\\');
            blueMark |= color == "#0000ff" && text.contains(QChar(0x0301));
        }
    }
    QVERIFY(!xml.hasError());
    QVERIFY(redBase);
    QVERIFY(blueMark);
    const auto fonts = run("pdffonts", {target});
    QCOMPARE(fonts.code, 0);
    QVERIFY2(fonts.output.contains("DejaVuSansMono-Bold"), fonts.output.constData());
    QVERIFY2(fonts.output.contains("DejaVuSansMono-Oblique"), fonts.output.constData());
    QVERIFY(!fonts.output.contains("DejaVuSansMono-BoldOblique"));
}

void CodeStyleClusterTests::replay()
{
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_CODE_STYLE_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath("replay.pdf");
    QVERIFY(!QFile::exists(target));
    const QString trustedTex = QString::fromUtf8(R"tex(
\def\MDGUICodeStyledCluster#1{\PackageError{mdgui-test}{Unexpected style pair}{}}
\let\MDGUIOtherTok\CommentTok
\let\MDGUIBaseTok\DecValTok
\let\MDGUILiteralAlias=x
\let\MDGUIBackslashAlias\textbackslash
\newcommand{\MDGUIOpaque}{Opaque}
\begin{Highlighting}[]
StartAAAAAAAAAAAAAAAAAAAA\ErrorTok{{XX}}\CommentTok{̣́}\ErrorTok{\textbackslash{}}\CommentTok{A}\ErrorTok{\textbackslash{}}\CommentTok{}\ErrorTok{\textbackslash{}}\MDGUIOtherTok{̣́}\ErrorTok{\MDGUIBackslashAlias{}}\CommentTok{̣́}\ErrorTok{\textbackslash{}}\CommentTok{{̣́}N}\ErrorTok{\textbackslash{}}\CommentTok{'Q}\ErrorTok{\textbackslash{}}\CommentTok{\MDGUIOpaque N}\ErrorTok{{яя}}\CommentTok{́}\ErrorTok{\MDGUILiteralAlias}\CommentTok{́}\MDGUIBaseTok{0}\CommentTok{́}\ErrorTok{'}\CommentTok{́}\DecValTok{{0}}\NormalTok{́}\ErrorTok{12\MDGUILiteralAlias}\CommentTok{́}\ErrorTok{\textbackslash{}}ZEndZZZZZZZZZZZZZZZZZZZZ
\end{Highlighting}
)tex");
    const auto input = trustedDocument(source(QStringLiteral("# é")), trustedTex);
    QVERIFY(!input.isEmpty());
    const auto result = run("pandoc", pdfArguments(target), input);
    QVERIFY2(result.code == 0, result.error.constData());
    const auto extracted = run("pdftotext", {"-raw", "-nopgbrk", target, "-"});
    QCOMPARE(extracted.code, 0);
    const QString expected = QStringLiteral("StartAAAAAAAAAAAAAAAAAAAAXX̣́\\A\\\\̣́\\̣́\\̣́N"
        "\\'Q\\OpaqueNяя́x́0́'́0́12x́\\ZEndZZZZZZZZZZZZZZZZZZZZ");
    QVERIFY2(inspectBreaks(extracted.output, expected).complete, extracted.output.constData());
}

void CodeStyleClusterTests::isolation_data()
{
    QTest::addColumn<bool>("poison");
    QTest::newRow("commands-remain-unexpanded") << false;
    QTest::newRow("canary-detects-expansion") << true;
}

void CodeStyleClusterTests::isolation()
{
    QFETCH(bool, poison);
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_CODE_STYLE_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath(QString::fromLatin1(QTest::currentDataTag()) + ".pdf");
    QVERIFY(!QFile::exists(target));
    QString trustedTex = QString::fromUtf8(R"tex(
\newif\ifMDGUITestMapping
\newcount\MDGUITestMaps
\let\MDGUITestError\ErrorTok
\let\MDGUITestComment\CommentTok
\let\MDGUITestSlash\textbackslash
\newif\ifMDGUITestTypesetting
\newcommand{\MDGUITestCheck}{\ifMDGUITestMapping
\PackageError{mdgui-test}{Style command expanded in mapper}{}\fi}
\renewcommand{\ErrorTok}[1]{\MDGUITestCheck\MDGUITestError{#1}}
\renewcommand{\CommentTok}[1]{\MDGUITestCheck
\MDGUITestTypesettingtrue\MDGUITestComment{#1}\MDGUITestTypesettingfalse}
\renewcommand{\textbackslash}{\MDGUITestCheck\MDGUITestSlash}
\newcommand{\MDGUIOpaque}{\ifMDGUITestTypesetting Opaque\else
\PackageError{mdgui-test}{Opaque command expanded while scanning}{}\fi}
\ExplSyntaxOn
\cs_new_eq:NN \MDGUITestMapper \text_map_inline:nn
\cs_set_protected:Npn \text_map_inline:nn #1#2
  { \MDGUITestMappingtrue \global\advance\MDGUITestMaps by1\relax
)tex");
    if (poison) { trustedTex += QStringLiteral("\\ErrorTok{}\n"); }
    trustedTex += QString::fromUtf8(R"tex(
    \MDGUITestMapper {#1}{#2} \MDGUITestMappingfalse }
\ExplSyntaxOff
\AtEndDocument{\ifnum\MDGUITestMaps=0\relax
\PackageError{mdgui-test}{Mapper canary was not exercised}{}\fi}
\begin{Highlighting}[]
\CommentTok{"StartLongPrefixForWrapping}\ErrorTok{\textbackslash{}}\CommentTok{̣́\MDGUIOpaque{}Tail"}
\ErrorTok{я}\CommentTok{̒\MDGUIOpaque{}UnicodeTail}
\ErrorTok{12345}\CommentTok{̒\MDGUIOpaque{}MultiTail}
\end{Highlighting}
)tex");
    const auto input = trustedDocument(source(code()), trustedTex);
    QVERIFY(!input.isEmpty());
    const auto result = run("pandoc", pdfArguments(target), input);
    if (poison) {
        QVERIFY(result.code != 0);
        QVERIFY2(result.error.contains("Style command expanded in mapper"), result.error.constData());
        QVERIFY(!QFile::exists(target));
    } else {
        QVERIFY2(result.code == 0, result.error.constData());
        const auto extracted = run("pdftotext", {"-raw", "-nopgbrk", target, "-"});
        QCOMPARE(extracted.code, 0);
        const auto breaks = inspectBreaks(extracted.output, code());
        QVERIFY2(breaks.complete, extracted.output.constData());
        QCOMPARE(breaks.interior, 0);
        QVERIFY(breaks.total >= 2);
        QVERIFY(canonical(QString::fromUtf8(extracted.output)).contains("OpaqueTail"));
        QVERIFY(canonical(QString::fromUtf8(extracted.output)).contains(
            canonical(QStringLiteral("я̒OpaqueUnicodeTail"))));
        QVERIFY(canonical(QString::fromUtf8(extracted.output)).contains(
            canonical(QStringLiteral("12345̒OpaqueMultiTail"))));
    }
}

void CodeStyleClusterTests::wideNegativeControl()
{
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_CODE_STYLE_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath("wide-unchecked.pdf");
    QVERIFY(!QFile::exists(target));
    const auto input = trustedDocument(source(wideText()), disablePair());
    QVERIFY(!input.isEmpty());
    const auto result = run("pandoc", pdfArguments(target), input);
    QVERIFY2(result.code == 0, result.error.constData());
    QVERIFY(!result.error.contains("Missing character:"));
    const auto extracted = run("pdftotext", {"-raw", "-nopgbrk", target, "-"});
    QCOMPARE(extracted.code, 0);
    const auto breaks = inspectBreaks(extracted.output, wideText());
    QVERIFY2(breaks.complete, extracted.output.constData());
    QVERIFY(breaks.interior > 0);
}

void CodeStyleClusterTests::failurePreservesTarget_data()
{
    QTest::addColumn<bool>("previous");
    QTest::addColumn<bool>("unicode");
    QTest::addColumn<bool>("multi");
    QTest::newRow("previous-pdf-preserved") << true << false << false;
    QTest::newRow("new-target-not-published") << false << false << false;
    QTest::newRow("unicode-previous-pdf-preserved") << true << true << false;
    QTest::newRow("unicode-new-target-not-published") << false << true << false;
    QTest::newRow("multi-previous-pdf-preserved") << true << false << true;
    QTest::newRow("multi-new-target-not-published") << false << false << true;
}

void CodeStyleClusterTests::failurePreservesTarget()
{
    QFETCH(bool, previous);
    QFETCH(bool, unicode);
    QFETCH(bool, multi);
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_CODE_STYLE_ARTIFACTS", directory.path());
    const QString name = QString::fromLatin1(QTest::currentDataTag());
    const QString target = QDir(root).filePath(name + ".pdf");
    const QString path = QDir(root).filePath(name + ".md");
    QVERIFY(!QFile::exists(target));
    if (previous) { QVERIFY(writeBytes(target, "previous PDF")); }
    const QString text = multi
        ? QStringLiteral("value = 12345") + QString(QChar(0x0eb3)).repeated(8)
        : unicode ? QStringLiteral("Prefix_∈") + QString(QChar(0x0eb3)).repeated(8) : wideText();
    const QString markdown = source(text, unicode ? QStringLiteral("julia")
                                                 : QStringLiteral("python"));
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
    const QString message = finished.first().at(1).toString();
    QVERIFY2(message.contains(QStringLiteral("кластер")), qPrintable(message));
    QCOMPARE(readBytes(path), markdown.toUtf8());
    if (previous) { QCOMPARE(readBytes(target), QByteArray("previous PDF")); }
    else { QVERIFY(!QFile::exists(target)); }
    QVERIFY(QDir(root).entryList({".mdgui-export-*"}, QDir::Dirs | QDir::Hidden).isEmpty());
}

void CodeStyleClusterTests::widthBoundary_data()
{
    QTest::addColumn<int>("delta");
    QTest::newRow("below-one-sp") << -1;
    QTest::newRow("exact") << 0;
    QTest::newRow("above-one-sp") << 1;
}

void CodeStyleClusterTests::widthBoundary()
{
    QFETCH(int, delta);
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_CODE_STYLE_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath(QString::fromLatin1(QTest::currentDataTag()) + ".pdf");
    QVERIFY(!QFile::exists(target));
    const QString offset = delta < 0 ? "-1sp" : delta > 0 ? "+1sp" : "";
    // One reference box and one actual output box. Measuring then re-typesetting
    // the output would execute the style a third time.
    const QString trustedTex = QStringLiteral(
        "\\newcount\\MDGUICalls\\let\\MDGUIError\\ErrorTok"
        "\\renewcommand{\\ErrorTok}[1]{\\global\\advance\\MDGUICalls by1\\relax\\MDGUIError{#1}}"
        "\\begingroup\\ttfamily\\setbox0=\\hbox{\\ErrorTok{\\textbackslash{}}\\CommentTok{̣́}}"
        "\\linewidth=\\dimexpr\\wd0%1\\relax"
        "\\MDGUICodeStyledCluster{\\ErrorTok{\\textbackslash{}}\\CommentTok{̣́}}\\endgroup"
        "\\ifnum\\MDGUICalls=2\\relax\\else"
        "\\PackageError{mdgui-test}{Styled cluster was typeset twice}{}\\fi").arg(offset);
    const auto input = trustedDocument(source(QStringLiteral("# é")), trustedTex);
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

void CodeStyleClusterTests::unavailableMapper()
{
    QTemporaryDir directory;
    const QString stub = directory.filePath("unavailable.lua");
    QVERIFY(writeBytes(stub, R"lua(function Pandoc(doc)
doc.meta['header-includes'] = pandoc.MetaBlocks{pandoc.RawBlock('latex',
[=[\ExplSyntaxOn\cs_undefine:N \text_map_break:\ExplSyntaxOff]=])}
return doc
end
)lua"));
    const QString target = directory.filePath("previous.pdf");
    QVERIFY(writeBytes(target, "previous PDF"));
    auto arguments = pdfArguments(target);
    arguments.prepend("--lua-filter=" + stub);
    const auto input = trustedDocument(source(code()), {});
    QVERIFY(!input.isEmpty());
    const auto result = run("pandoc", arguments, input);
    QVERIFY(result.code != 0);
    QVERIFY2(result.error.contains("MDGUI code text mapper unavailable"), result.error.constData());
    QCOMPARE(readBytes(target), QByteArray("previous PDF"));
}

QTEST_MAIN(CodeStyleClusterTests)
#include "code_style_cluster_tests.moc"
