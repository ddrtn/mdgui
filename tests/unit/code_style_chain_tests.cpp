#include <QDir>
#include <QFile>
#include <QFileInfo>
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

QString rasterDifference(const QString& first, const QString& second)
{
    QStringList pages[2];
    const QStringList paths{first, second};
    for (int index = 0; index < 2; ++index) {
        const QString prefix = paths.at(index) + ".paint";
        const auto painted = run("pdftoppm", {"-r", "100", "-png", paths.at(index), prefix});
        if (painted.code != 0) {
            return QStringLiteral("PDF raster command failed (%1): %2")
                .arg(painted.code).arg(QString::fromUtf8(painted.error));
        }
        const QFileInfo info(prefix);
        const auto names = info.dir().entryList({info.fileName() + "-*.png"}, QDir::Files);
        for (const auto& name : names) { pages[index].append(info.dir().filePath(name)); }
    }
    if (pages[0].isEmpty() || pages[0].size() != pages[1].size()) {
        return QStringLiteral("Different or missing raster page counts");
    }
    for (qsizetype page = 0; page < pages[0].size(); ++page) {
        QFile a(pages[0].at(page));
        QFile b(pages[1].at(page));
        if (!a.open(QIODevice::ReadOnly) || !b.open(QIODevice::ReadOnly)
            || a.readAll() != b.readAll()) {
            return QStringLiteral("Raster differs at page %1").arg(page + 1);
        }
    }
    return {};
}

QString withoutClusterActualText()
{
    return QStringLiteral("\\ExplSyntaxOn"
        "\\cs_set_protected:Npn \\MDGUICodeActualStart #1 {}"
        "\\cs_set_protected:Npn \\MDGUICodeActualEnd {}\\ExplSyntaxOff");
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

QStringList styles()
{
    return {"AlertTok", "AnnotationTok", "AttributeTok", "BaseNTok", "BuiltInTok", "CharTok",
        "CommentTok", "CommentVarTok", "ConstantTok", "ControlFlowTok", "DataTypeTok", "DecValTok",
        "DocumentationTok", "ErrorTok", "ExtensionTok", "FloatTok", "FunctionTok", "ImportTok",
        "InformationTok", "KeywordTok", "NormalTok", "OperatorTok", "OtherTok", "PreprocessorTok",
        "RegionMarkerTok", "SpecialCharTok", "SpecialStringTok", "StringTok", "VariableTok",
        "VerbatimStringTok", "WarningTok"};
}
} // namespace


class CodeStyleChainTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void negativeControl();
    void chains_data();
    void chains();
    void literalNegativeControl();
    void literalBaseNegativeControl();
    void literalContinuations_data();
    void literalContinuations();
    void literalColors_data();
    void literalColors();
    void literalOpaque_data();
    void literalOpaque();
    void literalFallback();
    void mixedCopy_data();
    void mixedCopy();
    void actualEncoding();
    void missingActualEncoder();
    void encodedMetadataStops();
    void literalStops();
    void literalWidth_data();
    void literalWidth();
    void emptyBridgeNegativeControl();
    void emptyBridges_data();
    void emptyBridges();
    void emptyReentry();
    void emptyColors();
    void emptyOpaque();
    void emptyStops();
    void colors();
    void standardStyles();
    void reentry_data();
    void reentry();
    void opaque();
    void width_data();
    void width();
};

void CodeStyleChainTests::initTestCase()
{
    for (const QString& tool : {"pandoc", "xelatex", "pdftotext", "pdftohtml", "pdffonts"}) {
        if (QStandardPaths::findExecutable(tool).isEmpty()) { QSKIP(qPrintable(tool + " unavailable")); }
    }
}

void CodeStyleChainTests::negativeControl()
{
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_CHAIN_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath("pair-only.pdf");
    QVERIFY(!QFile::exists(target));
    QString tex = QStringLiteral("\\ExplSyntaxOn"
        "\\cs_set_protected:Npn \\mdgui_code_style_continue: "
        "{\\mdgui_code_style_emit_joined:\\mdgui_code_style_resume:n {}}\\ExplSyntaxOff");
    QString lines;
    QStringList expected;
    for (int shift = 0; shift < 5; ++shift) {
        const QString prefix = QStringLiteral("Case%1_").arg(shift) + QString(shift, u'A');
        lines += prefix + QStringLiteral("\\NormalTok{x}\\VariableTok{̒}\\CommentTok{̒}")
            .repeated(20) + u'\n';
        expected.append(prefix + QStringLiteral("x̒̒").repeated(20));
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

void CodeStyleChainTests::chains_data()
{
    QTest::addColumn<QString>("base");
    QTest::addColumn<QString>("encoded");
    QTest::addColumn<int>("pieces");
    QTest::newRow("three-styles") << QStringLiteral("x") << QStringLiteral("x") << 3;
    QTest::newRow("five-styles") << QStringLiteral("x") << QStringLiteral("x") << 5;
    QTest::newRow("composite-base") << QStringLiteral("я̒") << QStringLiteral("я̒") << 3;
    QTest::newRow("escaped-base") << QStringLiteral("_") << QStringLiteral("\\_") << 3;
}

void CodeStyleChainTests::chains()
{
    QFETCH(QString, base);
    QFETCH(QString, encoded);
    QFETCH(int, pieces);
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_CHAIN_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath(
        QString::fromLatin1(QTest::currentDataTag()) + ".pdf");
    QVERIFY(!QFile::exists(target));
    const QStringList commands = {"NormalTok", "VariableTok", "CommentTok", "ErrorTok", "StringTok"};
    QString pair = QStringLiteral("\\NormalTok{%1}").arg(encoded);
    for (int part = 1; part < pieces; ++part) {
        pair += QStringLiteral("\\%1{̒}").arg(commands.at(part));
    }
    QString lines;
    QStringList expected;
    for (int shift = 0; shift < 5; ++shift) {
        const QString prefix = QStringLiteral("Case%1_").arg(shift) + QString(shift, u'A');
        lines += prefix + pair.repeated(20) + u'\n';
        expected.append(prefix + (base + QString(QChar(0x0312)).repeated(pieces - 1)).repeated(20));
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

void CodeStyleChainTests::literalNegativeControl()
{
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_CHAIN_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath("literal-before.pdf");
    QVERIFY(!QFile::exists(target));
    const QString disabled = QStringLiteral("\\ExplSyntaxOn"
        "\\cs_set_protected:Npn \\mdgui_code_style_literal:N #1"
        "{\\mdgui_code_style_replay:n {#1}}\\ExplSyntaxOff");
    QString lines;
    QStringList expected;
    for (int shift = 0; shift < 5; ++shift) {
        const QString prefix = QStringLiteral("Raw%1_").arg(shift) + QString(shift, u'A');
        lines += prefix + QStringLiteral("\\NormalTok{x}̒").repeated(20) + u'\n';
        expected.append(prefix + QStringLiteral("x̒").repeated(20));
    }
    const auto result = run("pandoc", arguments(target),
        trustedDocument(source(QStringLiteral("# é")), disabled + block(lines)));
    QVERIFY2(result.code == 0, result.error.constData());
    const auto extracted = run("pdftotext", {"-raw", "-nopgbrk", target, "-"});
    QCOMPARE(extracted.code, 0);
    int interior = 0;
    for (const auto& text : expected) {
        const auto breaks = inspectBreaks(extracted.output, text);
        QVERIFY2(breaks.complete, extracted.output.constData());
        interior += breaks.interior;
    }
    QVERIFY(interior > 0);
}

void CodeStyleChainTests::literalContinuations_data()
{
    QTest::addColumn<QString>("encoded");
    QTest::addColumn<QString>("text");
    QTest::newRow("literal-mark") << QStringLiteral("\\NormalTok{x}̒") << QStringLiteral("x̒");
    QTest::newRow("literal-to-style") << QStringLiteral("\\NormalTok{x}̒\\CommentTok{̣}")
        << QStringLiteral("x̣̒");
    QTest::newRow("style-to-literal") << QStringLiteral("\\NormalTok{x}\\CommentTok{̒}̣")
        << QStringLiteral("x̣̒");
    QTest::newRow("composite-prefix") << QStringLiteral("\\NormalTok{ABя̒}̣\\CommentTok{̒}")
        << QStringLiteral("ABя̣̒̒");
    QTest::newRow("escaped-prefix-literal") << QStringLiteral("\\ErrorTok{ABC\\_}̒\\CommentTok{̣}")
        << QStringLiteral("ABC_̣̒");
    QTest::newRow("empty-literal-bridges")
        << QStringLiteral("\\NormalTok{x}\\VariableTok{}̒\\CommentTok{}̣") << QStringLiteral("x̣̒");
    QTest::newRow("literal-reentry")
        << QStringLiteral("\\NormalTok{x}Tail\\VariableTok{Y}\\CommentTok{̒}")
        << QStringLiteral("xTailY̒");
    QTest::newRow("literal-base-mark")
        << QStringLiteral("x\\CommentTok{̒}") << QStringLiteral("x̒");
    QTest::newRow("literal-base-composite")
        << QStringLiteral("я̒\\CommentTok{̣}") << QStringLiteral("я̣̒");
    QTest::newRow("literal-base-prefix")
        << QStringLiteral("ABя̒\\CommentTok{̣}̒\\StringTok{̒}")
        << QStringLiteral("ABя̣̒̒̒");
    QTest::newRow("literal-base-empty-bridge")
        << QStringLiteral("x\\VariableTok{}\\CommentTok{̒}") << QStringLiteral("x̒");
    QTest::newRow("literal-base-reentry-tail")
        << QStringLiteral("x\\CommentTok{̒Tail}Y\\ErrorTok{̣}")
        << QStringLiteral("x̒TailỴ");
    QTest::newRow("literal-base-reentry-fallback")
        << QStringLiteral("x\\CommentTok{TailY}\\ErrorTok{̒}")
        << QStringLiteral("xTailY̒");
    QTest::newRow("literal-base-mixed-chain")
        << QStringLiteral("x\\CommentTok{̒}̒\\StringTok{̒}")
        << QStringLiteral("x̒̒̒");
    QTest::newRow("literal-base-mixed-dot")
        << QStringLiteral("x\\CommentTok{̒}̣\\StringTok{̒}") << QStringLiteral("x̣̒̒");
    QTest::newRow("styled-base-mixed-dot")
        << QStringLiteral("\\NormalTok{x}\\CommentTok{̒}̣\\StringTok{̒}")
        << QStringLiteral("x̣̒̒");
}

void CodeStyleChainTests::literalBaseNegativeControl()
{
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_CHAIN_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath("literal-base-before.pdf");
    QVERIFY(!QFile::exists(target));
    const QString disabled = QStringLiteral("\\ExplSyntaxOn"
        "\\cs_set_protected:Npn \\mdgui_code_literal_style:N #1"
        "{\\mdgui_code_flush: #1}\\ExplSyntaxOff");
    QString lines;
    QStringList expected;
    for (int shift = 0; shift < 5; ++shift) {
        const QString prefix = QStringLiteral("Raw%1_").arg(shift) + QString(shift, u'A');
        lines += prefix + QStringLiteral("x\\CommentTok{̒}").repeated(20) + u'\n';
        expected.append(prefix + QStringLiteral("x̒").repeated(20));
    }
    const auto result = run("pandoc", arguments(target),
        trustedDocument(source(QStringLiteral("# é")), disabled + block(lines)));
    QVERIFY2(result.code == 0, result.error.constData());
    const auto extracted = run("pdftotext", {"-raw", "-nopgbrk", target, "-"});
    QCOMPARE(extracted.code, 0);
    int interior = 0;
    for (const auto& text : expected) {
        const auto breaks = inspectBreaks(extracted.output, text);
        QVERIFY2(breaks.complete, extracted.output.constData());
        interior += breaks.interior;
    }
    QVERIFY(interior > 0);
}

void CodeStyleChainTests::literalContinuations()
{
    QFETCH(QString, encoded);
    QFETCH(QString, text);
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_CHAIN_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath(
        QString::fromLatin1(QTest::currentDataTag()) + ".pdf");
    QVERIFY(!QFile::exists(target));
    QString lines;
    QStringList expected;
    for (int shift = 0; shift < 5; ++shift) {
        const QString prefix = QStringLiteral("Raw%1_").arg(shift) + QString(shift, u'A');
        lines += prefix + encoded.repeated(20) + u'\n';
        expected.append(prefix + text.repeated(20));
    }
    const auto result = run("pandoc", arguments(target),
        trustedDocument(source(QStringLiteral("# é")), block(lines)));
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

void CodeStyleChainTests::literalColors_data()
{
    QTest::addColumn<bool>("literalBase");
    QTest::newRow("styled-base") << false;
    QTest::newRow("literal-base") << true;
}

void CodeStyleChainTests::literalColors()
{
    if (QStandardPaths::findExecutable("pdftoppm").isEmpty()) { QSKIP("pdftoppm unavailable"); }
    QFETCH(bool, literalBase);
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_CHAIN_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath(
        QStringLiteral("literal-colors-%1.pdf").arg(QTest::currentDataTag()));
    QVERIFY(!QFile::exists(target));
    const QString prefix = QStringLiteral("1234567890").repeated(8) + u'x';
    const QString body = literalBase
        ? prefix + QStringLiteral("\\ErrorTok{̒}\\CommentTok{̣TailSuffix}")
        : QStringLiteral("\\ErrorTok{%1}̒\\CommentTok{̣TailSuffix}").arg(prefix);
    const QString tex = QStringLiteral(
        "\\pagestyle{empty}"
        "\\renewcommand{\\ErrorTok}[1]{{\\color[rgb]{1,0,0}\\bfseries #1}}"
        "\\renewcommand{\\CommentTok}[1]{{\\color[rgb]{0,0,1}\\itshape #1}}")
        + block(body, 1)
        + (literalBase ? QStringLiteral("\\ExplSyntaxOn"
               "\\cs_set_protected:Npn \\mdgui_code_literal_style:N #1"
               "{\\mdgui_code_flush: #1}\\ExplSyntaxOff")
           : QStringLiteral("\\ExplSyntaxOn"
               "\\cs_set_protected:Npn \\mdgui_code_style_literal:N #1"
               "{\\mdgui_code_style_replay:n {#1}}\\ExplSyntaxOff"))
        + block(body);
    const auto result = run("pandoc", arguments(target),
        trustedDocument(source(QStringLiteral("# é")), tex));
    QVERIFY2(result.code == 0, result.error.constData());
    // Replacement text is grouped independently of paint styles. Keep the
    // original exact XML color/font audit on a metadata-disabled reference,
    // and require every painted page of the real output to match that audit.
    const QString reference = target.chopped(4) + "-paint-reference.pdf";
    QVERIFY(!QFile::exists(reference));
    const auto control = run("pandoc", arguments(reference),
        trustedDocument(source(QStringLiteral("# é")), withoutClusterActualText() + tex));
    QVERIFY2(control.code == 0, control.error.constData());
    const QString difference = rasterDifference(target, reference);
    QVERIFY2(difference.isEmpty(), qPrintable(difference));
    const auto html = run("pdftohtml", {"-xml", "-stdout", "-i", reference});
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
    const QString plain = literalBase ? prefix.repeated(2) : QStringLiteral("̒̒");
    const QString red = literalBase ? QStringLiteral("̒̒") : prefix.repeated(2);
    QCOMPARE(canonical(textByColor.value("#ff0000")), canonical(red));
    QCOMPARE(canonical(textByColor.value("#000000")), canonical(plain));
    QCOMPARE(canonical(textByColor.value("#0000ff")),
             canonical(QStringLiteral("̣TailSuffix̣TailSuffix#é")));
    const auto fonts = run("pdffonts", {target});
    QCOMPARE(fonts.code, 0);
    QVERIFY(fonts.output.contains("DejaVuSansMono-Bold"));
    QVERIFY(fonts.output.contains("DejaVuSansMono-Oblique"));
    QVERIFY(fonts.output.contains("DejaVuSansMono "));
    QVERIFY(!fonts.output.contains("DejaVuSansMono-BoldOblique"));
}

void CodeStyleChainTests::mixedCopy_data()
{
    QTest::addColumn<QString>("base");
    QTest::newRow("raw-base") << QStringLiteral("x");
    QTest::newRow("styled-base") << QStringLiteral("\\NormalTok{x}");
}

void CodeStyleChainTests::mixedCopy()
{
    if (QStandardPaths::findExecutable("pdftoppm").isEmpty()) { QSKIP("pdftoppm unavailable"); }
    QFETCH(QString, base);
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_CHAIN_ARTIFACTS", directory.path());
    QString lines;
    QStringList expected;
    for (int shift = 0; shift < 5; ++shift) {
        const QString prefix = QStringLiteral("Copy%1_").arg(shift) + QString(shift, u'A');
        lines += prefix + (base + QStringLiteral("\\CommentTok{̒}̣\\StringTok{̒}"))
                                 .repeated(20) + u'\n';
        expected.append(prefix + QStringLiteral("x̣̒̒").repeated(20));
    }
    QStringList targets;
    for (bool disabled : {true, false}) {
        const QString target = QDir(root).filePath(QStringLiteral("mixed-copy-%1-%2.pdf")
            .arg(QTest::currentDataTag(), disabled ? "before" : "after"));
        QVERIFY(!QFile::exists(target));
        targets.append(target);
        const QString scope = QStringLiteral(
            "\\newcount\\MDGUIActualPrior"
            "\\MDGUIActualPrior=\\XeTeXgenerateactualtext\\relax"
            "\\let\\MDGUIActualEnd\\MDGUICodeActualEnd"
            "\\renewcommand{\\MDGUICodeActualEnd}{\\MDGUIActualEnd"
            "\\ifnum\\XeTeXgenerateactualtext=1\\relax\\else"
            "\\PackageError{mdgui-test}{Engine ActualText not restored}{}\\fi}");
        const QString tex = (disabled ? withoutClusterActualText() : QString()) + scope
            + block(lines, 100)
            + QStringLiteral("\\ifnum\\XeTeXgenerateactualtext=\\MDGUIActualPrior\\relax"
                "\\else\\PackageError{mdgui-test}{ActualText escaped code scope}{}\\fi");
        const auto result = run("pandoc", arguments(target),
            trustedDocument(source(QStringLiteral("# é")), tex));
        QVERIFY2(result.code == 0, result.error.constData());
        const auto extracted = run("pdftotext", {"-raw", "-nopgbrk", target, "-"});
        QCOMPARE(extracted.code, 0);
        int interior = 0;
        for (const auto& text : expected) {
            const auto breaks = inspectBreaks(extracted.output, text);
            QVERIFY2(breaks.complete, extracted.output.constData());
            interior += breaks.interior;
        }
        if (disabled) { QVERIFY(interior > 0); }
        else { QCOMPARE(interior, 0); }
    }
    const QString difference = rasterDifference(targets[0], targets[1]);
    QVERIFY2(difference.isEmpty(), qPrintable(difference));
}

void CodeStyleChainTests::actualEncoding()
{
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_CHAIN_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath("actual-encoding.pdf");
    QVERIFY(!QFile::exists(target));
    // Encode without painting glyphs: coverage is independent of test fonts.
    const QString tex = QStringLiteral(
        "\\setbox0=\\hbox{\\MDGUICodeActualStart{x̣̒̒𝑥각}\\ExplSyntaxOn"
        "\\str_if_eq:VnF \\l_mdgui_code_actual_hex_str"
        "{FEFF0078031203230312D835DC65AC0011A8}"
        "{\\PackageError{mdgui-test}{Wrong UTF16 cluster replacement}{}}"
        "\\ExplSyntaxOff\\MDGUICodeActualEnd}");
    const auto result = run("pandoc", arguments(target),
        trustedDocument(source(QStringLiteral("# é")), tex));
    QVERIFY2(result.code == 0, result.error.constData());
}

void CodeStyleChainTests::missingActualEncoder()
{
    QTemporaryDir directory;
    const QString stub = directory.filePath("encoder-unavailable.lua");
    QFile file(stub);
    QVERIFY(file.open(QIODevice::WriteOnly));
    const QByteArray filter = R"lua(function Pandoc(doc)
doc.meta['header-includes'] = pandoc.MetaBlocks{pandoc.RawBlock('latex',
[=[\ExplSyntaxOn\cs_undefine:N \str_set_convert:Nnnn\ExplSyntaxOff]=])}
return doc
end
)lua";
    QCOMPARE(file.write(filter), filter.size());
    file.close();
    const QString target = directory.filePath("previous.pdf");
    QFile previous(target);
    QVERIFY(previous.open(QIODevice::WriteOnly));
    QCOMPARE(previous.write("previous PDF"), 12);
    previous.close();
    auto options = arguments(target);
    options.prepend("--lua-filter=" + stub);
    const auto input = trustedDocument(source(QStringLiteral("# é")), {});
    const auto result = run("pandoc", options, input);
    QVERIFY(result.code != 0);
    QVERIFY2(result.error.contains("MDGUI code ActualText encoder unavailable"),
             result.error.constData());
    QVERIFY(previous.open(QIODevice::ReadOnly));
    QCOMPARE(previous.readAll(), QByteArray("previous PDF"));
}

void CodeStyleChainTests::encodedMetadataStops()
{
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_CHAIN_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath("encoded-metadata-stops.pdf");
    QVERIFY(!QFile::exists(target));
    const QString tex = QStringLiteral(
        "\\renewcommand{\\MDGUICodeActualStart}[1]"
        "{\\PackageError{mdgui-test}{Encoded dummy entered replacement text}{}}")
        // These encoded/raw boundaries emitted zero common boxes before this
        // change too. Keep their opaque replay and complete original text.
        + block(QStringLiteral("\\ErrorTok{\\_}̒\\CommentTok{̣}\n"
            "\\ErrorTok{ABC\\_}̒\\CommentTok{̣}\n"
            "\\ErrorTok{\\textbackslash{}}̒\\CommentTok{̣}\n"), 0);
    const auto result = run("pandoc", arguments(target),
        trustedDocument(source(QStringLiteral("# é")), tex));
    QVERIFY2(result.code == 0, result.error.constData());
    const auto extracted = run("pdftotext", {"-raw", "-nopgbrk", target, "-"});
    QCOMPARE(extracted.code, 0);
    for (const auto& text : {QStringLiteral("_̣̒"), QStringLiteral("ABC_̣̒"),
                            QStringLiteral("\\̣̒")}) {
        QVERIFY2(inspectBreaks(extracted.output, text).complete, extracted.output.constData());
    }
}

void CodeStyleChainTests::literalOpaque_data()
{
    literalColors_data();
}

void CodeStyleChainTests::literalOpaque()
{
    QFETCH(bool, literalBase);
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_CHAIN_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath(
        QStringLiteral("literal-opaque-%1.pdf").arg(QTest::currentDataTag()));
    QVERIFY(!QFile::exists(target));
    const QString tex = QString::fromUtf8(R"tex(
\newif\ifMDGUITypesetting
\let\MDGUIComment\CommentTok
\renewcommand{\CommentTok}[1]{\MDGUITypesettingtrue\MDGUIComment{#1}\MDGUITypesettingfalse}
\newcommand{\MDGUIOpaque}{\ifMDGUITypesetting Opaque\else
\PackageError{mdgui-test}{Command expanded during lookahead}{}\fi}
)tex") + block(literalBase
            ? QStringLiteral("x̒\\CommentTok{̣\\MDGUIOpaque{}Tail}")
            : QStringLiteral("\\NormalTok{x}̒\\CommentTok{̣\\MDGUIOpaque{}Tail}"), 1);
    const auto result = run("pandoc", arguments(target),
        trustedDocument(source(QStringLiteral("# é")), tex));
    QVERIFY2(result.code == 0, result.error.constData());
    const auto extracted = run("pdftotext", {"-raw", "-nopgbrk", target, "-"});
    QCOMPARE(extracted.code, 0);
    const auto breaks = inspectBreaks(extracted.output, QStringLiteral("x̣̒OpaqueTail"));
    QVERIFY2(breaks.complete, extracted.output.constData());
    QCOMPARE(breaks.interior, 0);
}

void CodeStyleChainTests::literalStops()
{
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_CHAIN_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath("literal-stops.pdf");
    QVERIFY(!QFile::exists(target));
    const QString tex = QStringLiteral("\\let\\MDGUIAlias\\VariableTok\n"
        "\\ExplSyntaxOn"
        "\\mdgui_code_if_base:nTF {🇦}"
        "{\\PackageError{mdgui-test}{RI base accepted}{}}{}"
        "\\mdgui_code_if_base:nTF {A🇦}"
        "{\\PackageError{mdgui-test}{RI prefix accepted}{}}{}"
        "\\ExplSyntaxOff\n")
        + block(QStringLiteral("\\NormalTok{x}{̒}\n"
            "\\NormalTok{x}\\MDGUIAlias{}̒\n"
            "\\NormalTok{x} \\CommentTok{̒}\n"
            "x{̒}\nx\\MDGUIAlias{̒}\nx \\CommentTok{̒}\n"
            "\\_\\CommentTok{̒}\n\\textbackslash{}\\CommentTok{̒}\n"), 0);
    const auto result = run("pandoc", arguments(target),
        trustedDocument(source(QStringLiteral("# é")), tex));
    QVERIFY2(result.code == 0, result.error.constData());
}

void CodeStyleChainTests::literalFallback()
{
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_CHAIN_ARTIFACTS", directory.path());
    const QString body = QStringLiteral("1234567890").repeated(8)
        + QStringLiteral("\\CommentTok{Tail}\nx\\VariableTok{}\\CommentTok{Tail}\n");
    const QString disabled = QStringLiteral("\\ExplSyntaxOn"
        "\\cs_set_protected:Npn \\mdgui_code_literal_style:N #1"
        "{\\mdgui_code_flush: #1}\\ExplSyntaxOff");
    QByteArray reference;
    for (bool control : {true, false}) {
        const QString target = QDir(root).filePath(control ? "literal-fallback-control.pdf"
                                                          : "literal-fallback.pdf");
        QVERIFY(!QFile::exists(target));
        const QString tex = (control ? disabled : QString()) + block(body, 0);
        const auto result = run("pandoc", arguments(target),
            trustedDocument(source(QStringLiteral("# é")), tex));
        QVERIFY2(result.code == 0, result.error.constData());
        const auto bounds = run("pdftotext", {"-bbox", target, "-"});
        QCOMPARE(bounds.code, 0);
        QByteArray normalized;
        for (const auto& line : bounds.output.split('\n')) {
            if (!line.contains("<meta name=\"CreationDate\"")) {
                normalized += line + '\n';
            }
        }
        if (control) { reference = normalized; }
        else { QCOMPARE(normalized, reference); }
    }
}

void CodeStyleChainTests::literalWidth_data()
{
    QTest::addColumn<bool>("unchecked");
    QTest::addColumn<bool>("literalBase");
    QTest::newRow("literal-width-guarded") << false << false;
    QTest::newRow("literal-width-unchecked") << true << false;
    QTest::newRow("literal-base-width-guarded") << false << true;
    QTest::newRow("literal-base-width-unchecked") << true << true;
}

void CodeStyleChainTests::literalWidth()
{
    QFETCH(bool, unchecked);
    QFETCH(bool, literalBase);
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_CHAIN_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath(
        QString::fromLatin1(QTest::currentDataTag()) + ".pdf");
    QVERIFY(!QFile::exists(target));
    QString tex;
    if (unchecked) {
        tex = QStringLiteral("\\renewcommand{\\MDGUICodeStyledCluster}[1]"
            "{\\sbox{\\MDGUICodeStyledClusterBox}{#1}\\usebox{\\MDGUICodeStyledClusterBox}}");
    }
    const QString marks = QString(QChar(0x0eb3)).repeated(8);
    tex += block(literalBase ? QStringLiteral("StartPrefixx\\CommentTok{%1}").arg(marks)
                            : QStringLiteral("StartPrefix\\NormalTok{x}") + marks);
    const auto result = run("pandoc", arguments(target),
        trustedDocument(source(QStringLiteral("# é")), tex));
    if (!unchecked) {
        QVERIFY(result.code != 0);
        QVERIFY2(result.error.contains("MDGUI code cluster exceeds line width"),
                 result.error.constData());
        QVERIFY(!QFile::exists(target));
    } else {
        QVERIFY2(result.code == 0, result.error.constData());
        const auto extracted = run("pdftotext", {"-raw", "-nopgbrk", target, "-"});
        QCOMPARE(extracted.code, 0);
        QVERIFY(inspectBreaks(extracted.output, QStringLiteral("StartPrefixx") + marks).complete);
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
}

void CodeStyleChainTests::emptyBridgeNegativeControl()
{
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_CHAIN_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath("opaque-empty-bridge.pdf");
    QVERIFY(!QFile::exists(target));
    const QString tex = QStringLiteral("\\ExplSyntaxOn"
        "\\cs_set_protected:Npn \\mdgui_code_style_empty: "
        "{\\mdgui_code_style_fallback:n {}}\\ExplSyntaxOff");
    QString lines;
    QStringList expected;
    for (int shift = 0; shift < 5; ++shift) {
        const QString prefix = QStringLiteral("Case%1_").arg(shift) + QString(shift, u'A');
        lines += prefix + QStringLiteral("\\NormalTok{x}\\VariableTok{}\\CommentTok{̒}")
            .repeated(20) + u'\n';
        expected.append(prefix + QStringLiteral("x̒").repeated(20));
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

void CodeStyleChainTests::emptyBridges_data()
{
    QTest::addColumn<QString>("encoded");
    QTest::addColumn<QString>("text");
    QTest::newRow("before-first-mark")
        << QStringLiteral("\\NormalTok{x}\\VariableTok{}\\CommentTok{̒}")
        << QStringLiteral("x̒");
    QTest::newRow("between-marks")
        << QStringLiteral("\\NormalTok{x}\\VariableTok{̒}\\CommentTok{}\\ErrorTok{̒}")
        << QStringLiteral("x̒̒");
    QTest::newRow("multiple-bridges")
        << QStringLiteral("\\NormalTok{я̒}\\VariableTok{}\\CommentTok{}"
                          "\\ErrorTok{̣}\\StringTok{}\\AnnotationTok{̒}")
        << QStringLiteral("я̣̒̒");
    QTest::newRow("unicode-prefix")
        << QStringLiteral("\\NormalTok{ABCя̒}\\VariableTok{}\\CommentTok{̒}")
        << QStringLiteral("ABCя̒̒");
    QTest::newRow("escaped-prefix")
        << QStringLiteral("\\NormalTok{ABC\\_}\\VariableTok{}\\CommentTok{̒}")
        << QStringLiteral("ABC_̒");
}

void CodeStyleChainTests::emptyBridges()
{
    QFETCH(QString, encoded);
    QFETCH(QString, text);
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_CHAIN_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath(
        QString::fromLatin1(QTest::currentDataTag()) + ".pdf");
    QVERIFY(!QFile::exists(target));
    QString lines;
    QStringList expected;
    for (int shift = 0; shift < 5; ++shift) {
        const QString prefix = QStringLiteral("Case%1_").arg(shift) + QString(shift, u'A');
        lines += prefix + encoded.repeated(20) + u'\n';
        expected.append(prefix + text.repeated(20));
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

void CodeStyleChainTests::emptyReentry()
{
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_CHAIN_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath("empty-reentry.pdf");
    QVERIFY(!QFile::exists(target));
    QString lines;
    QStringList expected;
    for (int shift = 0; shift < 5; ++shift) {
        const QString prefix = QStringLiteral("Case%1_").arg(shift) + QString(shift, u'A');
        lines += prefix + QStringLiteral(
            "\\NormalTok{x}\\VariableTok{}\\CommentTok{TailY}\\ErrorTok{̒}")
            .repeated(10) + u'\n';
        expected.append(prefix + QStringLiteral("xTailY̒").repeated(10));
    }
    const auto result = run("pandoc", arguments(target),
        trustedDocument(source(QStringLiteral("# é")), block(lines, 50)));
    QVERIFY2(result.code == 0, result.error.constData());
    const auto extracted = run("pdftotext", {"-raw", "-nopgbrk", target, "-"});
    QCOMPARE(extracted.code, 0);
    for (const auto& line : expected) {
        const auto breaks = inspectBreaks(extracted.output, line);
        QVERIFY2(breaks.complete, extracted.output.constData());
        QCOMPARE(breaks.interior, 0);
    }
}

void CodeStyleChainTests::emptyColors()
{
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_CHAIN_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath("empty-colors.pdf");
    QVERIFY(!QFile::exists(target));
    const QString prefix = QStringLiteral("1234567890").repeated(8) + u'x';
    const QString body = QStringLiteral("\\ErrorTok{%1}\\VariableTok{}"
        "\\CommentTok{̒TailSuffix}").arg(prefix);
    const QString tex = QStringLiteral(
        "\\newcount\\MDGUIEmptyCalls"
        "\\renewcommand{\\ErrorTok}[1]{{\\color[rgb]{1,0,0}\\bfseries #1}}"
        "\\renewcommand{\\VariableTok}[1]{\\global\\advance\\MDGUIEmptyCalls by1\\relax #1}"
        "\\renewcommand{\\CommentTok}[1]{{\\color[rgb]{0,0,1}\\itshape #1}}")
        + block(body, 1)
        + QStringLiteral("\\newcount\\MDGUIBridgedCalls"
            "\\MDGUIBridgedCalls=\\MDGUIEmptyCalls\\relax"
            "\\MDGUIEmptyCalls=0\\relax"
            "\\ExplSyntaxOn"
            "\\cs_set_protected:Npn \\mdgui_code_style_empty: "
            "{\\mdgui_code_style_fallback:n {}}"
            "\\ExplSyntaxOff")
        + block(body)
        + QStringLiteral("\\ifnum\\MDGUIEmptyCalls=\\MDGUIBridgedCalls\\relax\\else"
            "\\PackageError{mdgui-test}{Bridge count \\the\\MDGUIBridgedCalls; "
            "control count \\the\\MDGUIEmptyCalls}{}\\fi");
    const auto result = run("pandoc", arguments(target),
        trustedDocument(source(QStringLiteral("# é")), tex));
    QVERIFY2(result.code == 0, result.error.constData());
    const auto extracted = run("pdftotext", {"-raw", "-nopgbrk", target, "-"});
    QCOMPARE(extracted.code, 0);
    const auto breaks = inspectBreaks(extracted.output, prefix + QStringLiteral("̒TailSuffix"));
    QVERIFY2(breaks.complete, extracted.output.constData());
    QCOMPARE(breaks.interior, 0);
    QVERIFY(breaks.total >= 3);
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
    QCOMPARE(canonical(textByColor.value("#ff0000")), canonical(prefix.repeated(2)));
    QCOMPARE(canonical(textByColor.value("#0000ff")),
             canonical(QStringLiteral("̒TailSuffix̒TailSuffix#é")));
    const auto fonts = run("pdffonts", {target});
    QCOMPARE(fonts.code, 0);
    QVERIFY(fonts.output.contains("DejaVuSansMono-Bold"));
    QVERIFY(fonts.output.contains("DejaVuSansMono-Oblique"));
    QVERIFY(!fonts.output.contains("DejaVuSansMono-BoldOblique"));
}

void CodeStyleChainTests::emptyOpaque()
{
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_CHAIN_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath("empty-opaque.pdf");
    QVERIFY(!QFile::exists(target));
    const QString tex = QString::fromUtf8(R"tex(
\newif\ifMDGUITypesetting
\let\MDGUIComment\CommentTok
\renewcommand{\CommentTok}[1]{\MDGUITypesettingtrue\MDGUIComment{#1}\MDGUITypesettingfalse}
\newcommand{\MDGUIOpaque}{\ifMDGUITypesetting Opaque\else
\PackageError{mdgui-test}{Command expanded during lookahead}{}\fi}
)tex") + block(QStringLiteral("\\NormalTok{x}\\VariableTok{}"
                            "\\CommentTok{̒\\MDGUIOpaque{}Tail}"), 1);
    const auto result = run("pandoc", arguments(target),
        trustedDocument(source(QStringLiteral("# é")), tex));
    QVERIFY2(result.code == 0, result.error.constData());
    const auto extracted = run("pdftotext", {"-raw", "-nopgbrk", target, "-"});
    QCOMPARE(extracted.code, 0);
    const auto breaks = inspectBreaks(extracted.output, QStringLiteral("x̒OpaqueTail"));
    QVERIFY2(breaks.complete, extracted.output.constData());
    QCOMPARE(breaks.interior, 0);
}

void CodeStyleChainTests::emptyStops()
{
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_CHAIN_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath("empty-stops.pdf");
    QVERIFY(!QFile::exists(target));
    const QString tex = QString::fromUtf8(R"tex(
\newif\ifMDGUITypesetting
\let\MDGUIOther\OtherTok
\renewcommand{\OtherTok}[1]{\MDGUITypesettingtrue\MDGUIOther{#1}\MDGUITypesettingfalse}
\newcommand{\MDGUIOpaque}{\ifMDGUITypesetting Opaque\else
\PackageError{mdgui-test}{Command expanded during lookahead}{}\fi}
)tex") + block(QStringLiteral(
        "\\NormalTok{x}\\VariableTok{}\\OtherTok{\\MDGUIOpaque{}Tail}\\CommentTok{̒}\n"
        "\\NormalTok{x}\\VariableTok{ }\\CommentTok{̒}"), 0);
    const auto result = run("pandoc", arguments(target),
        trustedDocument(source(QStringLiteral("# é")), tex));
    QVERIFY2(result.code == 0, result.error.constData());
    const auto extracted = run("pdftotext", {"-raw", "-nopgbrk", target, "-"});
    QCOMPARE(extracted.code, 0);
    QVERIFY2(inspectBreaks(extracted.output, QStringLiteral("xOpaqueTail̒")).complete,
             extracted.output.constData());
    QVERIFY2(inspectBreaks(extracted.output, QStringLiteral("x̒")).complete,
             extracted.output.constData());
}

void CodeStyleChainTests::colors()
{
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_CHAIN_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath("three-colors.pdf");
    QVERIFY(!QFile::exists(target));
    const QString prefix = QStringLiteral("1234567890").repeated(8) + u'x';
    QString tex = QStringLiteral(
        "\\renewcommand{\\ErrorTok}[1]{{\\color[rgb]{1,0,0}\\bfseries #1}}"
        "\\renewcommand{\\CommentTok}[1]{{\\color[rgb]{0,0,1}\\itshape #1}}"
        "\\renewcommand{\\StringTok}[1]{{\\color[rgb]{0,1,0}#1}}"
        "\\ExplSyntaxOn\\cs_new_eq:NN \\MDGUIBox \\MDGUICodeStyledCluster"
        "\\cs_set_protected:Npn \\MDGUICodeStyledCluster #1"
        "{\\tl_if_in:nnF {#1}{\\StringTok}"
        "{\\PackageError{mdgui-test}{Third style missing from common box}{}}"
        "\\MDGUIBox {#1}}\\ExplSyntaxOff");
    tex += block(QStringLiteral("\\ErrorTok{%1}\\CommentTok{̒}\\StringTok{̣TailSuffix}")
                     .arg(prefix), 1);
    const auto result = run("pandoc", arguments(target),
                            trustedDocument(source(QStringLiteral("# é")), tex));
    QVERIFY2(result.code == 0, result.error.constData());
    const auto extracted = run("pdftotext", {"-raw", "-nopgbrk", target, "-"});
    QCOMPARE(extracted.code, 0);
    const auto breaks = inspectBreaks(extracted.output, prefix + QStringLiteral("̣̒TailSuffix"));
    QVERIFY2(breaks.complete, extracted.output.constData());
    QCOMPARE(breaks.interior, 0);
    QVERIFY(breaks.total >= 3);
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
    QCOMPARE(canonical(textByColor.value("#ff0000")), canonical(prefix));
    QCOMPARE(canonical(textByColor.value("#0000ff")), canonical(QStringLiteral("̒#é")));
    QCOMPARE(canonical(textByColor.value("#00ff00")), canonical(QStringLiteral("̣TailSuffix")));
    const auto fonts = run("pdffonts", {target});
    QCOMPARE(fonts.code, 0);
    QVERIFY(fonts.output.contains("DejaVuSansMono-Bold"));
    QVERIFY(fonts.output.contains("DejaVuSansMono-Oblique"));
    QVERIFY(fonts.output.contains("DejaVuSansMono "));
    QVERIFY(!fonts.output.contains("DejaVuSansMono-BoldOblique"));
}

void CodeStyleChainTests::standardStyles()
{
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_CHAIN_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath("standard-styles.pdf");
    QVERIFY(!QFile::exists(target));
    const auto commands = styles();
    QString lines;
    QStringList expected;
    for (qsizetype index = 0; index < commands.size(); ++index) {
        const QString prefix = QStringLiteral("LongCase%1Prefix_").arg(index);
        const QString tail = QStringLiteral("Tail%1Suffix").arg(index);
        lines += prefix + QStringLiteral("\\%1{x}\\%2{̒}\\%3{̒%4}\n")
            .arg(commands.at(index), commands.at((index + 1) % commands.size()),
                 commands.at((index + 2) % commands.size()), tail);
        expected.append(prefix + QStringLiteral("x̒̒") + tail);
    }
    const auto result = run("pandoc", arguments(target),
        trustedDocument(source(QStringLiteral("# é")), block(lines, commands.size())));
    QVERIFY2(result.code == 0, result.error.constData());
    const auto extracted = run("pdftotext", {"-raw", "-nopgbrk", target, "-"});
    QCOMPARE(extracted.code, 0);
    for (const auto& line : expected) {
        const auto breaks = inspectBreaks(extracted.output, line);
        QVERIFY2(breaks.complete, extracted.output.constData());
        QCOMPARE(breaks.interior, 0);
        QVERIFY(breaks.total >= 1);
    }
}

void CodeStyleChainTests::reentry_data()
{
    QTest::addColumn<bool>("remainder");
    QTest::newRow("next-style") << false;
    QTest::newRow("second-argument-tail") << true;
}

void CodeStyleChainTests::reentry()
{
    QFETCH(bool, remainder);
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_CHAIN_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath(
        QString::fromLatin1(QTest::currentDataTag()) + ".pdf");
    QVERIFY(!QFile::exists(target));
    const QString pair = remainder
        ? QStringLiteral("\\NormalTok{x}\\VariableTok{̒TailY}\\ErrorTok{̒}")
        : QStringLiteral("\\NormalTok{x}\\VariableTok{̒}\\CommentTok{TailY}\\ErrorTok{̒}");
    QString lines;
    QStringList expected;
    for (int shift = 0; shift < 5; ++shift) {
        const QString prefix = QStringLiteral("Case%1_").arg(shift) + QString(shift, u'A');
        lines += prefix + pair.repeated(10) + u'\n';
        expected.append(prefix + QStringLiteral("x̒TailY̒").repeated(10));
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
    }
}

void CodeStyleChainTests::opaque()
{
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_CHAIN_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath("opaque.pdf");
    QVERIFY(!QFile::exists(target));
    const QString tex = QString::fromUtf8(R"tex(
\newif\ifMDGUITypesetting
\let\MDGUIComment\CommentTok
\renewcommand{\CommentTok}[1]{\MDGUITypesettingtrue\MDGUIComment{#1}\MDGUITypesettingfalse}
\newcommand{\MDGUIOpaque}{\ifMDGUITypesetting Opaque\else
\PackageError{mdgui-test}{Command expanded during lookahead}{}\fi}
)tex") + block(QStringLiteral("\\NormalTok{x}\\VariableTok{̒}"
                            "\\CommentTok{̒\\MDGUIOpaque{}Tail}"), 1);
    const auto result = run("pandoc", arguments(target),
                            trustedDocument(source(QStringLiteral("# é")), tex));
    QVERIFY2(result.code == 0, result.error.constData());
    const auto extracted = run("pdftotext", {"-raw", "-nopgbrk", target, "-"});
    QCOMPARE(extracted.code, 0);
    QVERIFY2(inspectBreaks(extracted.output, QStringLiteral("x̒̒OpaqueTail")).complete,
             extracted.output.constData());
}

void CodeStyleChainTests::width_data()
{
    QTest::addColumn<bool>("unchecked");
    QTest::addColumn<bool>("bridge");
    QTest::newRow("guarded") << false << false;
    QTest::newRow("unchecked") << true << false;
    QTest::newRow("bridge-guarded") << false << true;
    QTest::newRow("bridge-unchecked") << true << true;
}

void CodeStyleChainTests::width()
{
    QFETCH(bool, unchecked);
    QFETCH(bool, bridge);
    QTemporaryDir directory;
    const QString root = qEnvironmentVariable("MDGUI_CHAIN_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath(
        QString::fromLatin1(QTest::currentDataTag()) + ".pdf");
    QVERIFY(!QFile::exists(target));
    QString tex;
    if (unchecked) {
        tex = QStringLiteral("\\renewcommand{\\MDGUICodeStyledCluster}[1]"
            "{\\sbox{\\MDGUICodeStyledClusterBox}{#1}\\usebox{\\MDGUICodeStyledClusterBox}}");
    }
    const QString marks = QString(QChar(0x0eb3)).repeated(bridge ? 8 : 4);
    tex += block(bridge
        ? QStringLiteral("StartPrefixForWrapping\\NormalTok{x}"
            "\\VariableTok{}\\CommentTok{%1}").arg(marks)
        : QStringLiteral("StartPrefixForWrapping\\NormalTok{x}"
            "\\VariableTok{%1}\\CommentTok{%1}").arg(marks));
    const auto result = run("pandoc", arguments(target),
                            trustedDocument(source(QStringLiteral("# é")), tex));
    if (!unchecked) {
        QVERIFY(result.code != 0);
        QVERIFY2(result.error.contains("MDGUI code cluster exceeds line width"),
                 result.error.constData());
        QVERIFY(!QFile::exists(target));
    } else {
        QVERIFY2(result.code == 0, result.error.constData());
        const auto extracted = run("pdftotext", {"-raw", "-nopgbrk", target, "-"});
        QCOMPARE(extracted.code, 0);
        QVERIFY(inspectBreaks(extracted.output,
            QStringLiteral("StartPrefixForWrappingx") + marks
                + (bridge ? QString() : marks)).complete);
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
}

QTEST_GUILESS_MAIN(CodeStyleChainTests)
#include "code_style_chain_tests.moc"
