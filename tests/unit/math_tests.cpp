#include "app/main_window.h"
#include "document/document_session.h"
#include "document/markdown_math.h"
#include "document/markdown_fences.h"
#include "editor/markdown_editor.h"
#include "editor/markdown_highlighter.h"
#include "export/export_preparation.h"
#include "export/export_service.h"
#include "preview/markdown_preview.h"
#include "preview/math_markup.h"
#include "preview/math_renderer.h"
#include "preview/preview_worker.h"

#include <QApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFontMetricsF>
#include <QPainter>
#include <QProcess>
#include <QRegularExpression>
#include <QSettings>
#include <QSet>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QTextBlock>
#include <QTextDocument>
#include <QTextFragment>
#include <QTextLayout>
#include <QXmlStreamReader>
#include <QtMath>
#include <zip.h>
#include <future>
#include <clocale>
#include <locale>

namespace {
QString fixturePath(const QString& name)
{
    return QDir(qEnvironmentVariable("MDGUI_MATH_FIXTURE_DIR", QStringLiteral(MDGUI_FIXTURE_DIR)))
        .filePath(name);
}
QByteArray read(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}
QString fixture()
{
    return QString::fromUtf8(read(fixturePath(QStringLiteral("math-socks.md"))));
}
QString dependenciesSource()
{
    const QString sample = qEnvironmentVariable("MDGUI_NORMALIZATION_SAMPLE");
    return QString::fromUtf8(read(sample.isEmpty()
        ? fixturePath(QStringLiteral("math-dependencies.md")) : sample));
}
QString relationalSource()
{
    const QString sample = qEnvironmentVariable("MDGUI_RELATIONAL_SAMPLE");
    return QString::fromUtf8(read(sample.isEmpty()
        ? fixturePath(QStringLiteral("math-relational.md")) : sample));
}
int mathImages(QTextDocument* document)
{
    int count = 0;
    for (auto block = document->begin(); block.isValid(); block = block.next()) {
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            if (it.fragment().charFormat().hasProperty(MathMarkup::SourceProperty)) { ++count; }
        }
    }
    return count;
}
QByteArray entry(const QString& path, const char* name)
{
    int error = 0;
    zip_t* archive = zip_open(QFile::encodeName(path).constData(), ZIP_RDONLY, &error);
    if (!archive) { return {}; }
    zip_stat_t info;
    zip_stat_init(&info);
    QByteArray result;
    if (zip_stat(archive, name, 0, &info) == 0 && info.size < 4 * 1024 * 1024) {
        if (auto* file = zip_fopen(archive, name, 0)) {
            result.resize(static_cast<qsizetype>(info.size));
            const auto size = zip_fread(file, result.data(), info.size);
            result.resize(size < 0 ? 0 : static_cast<qsizetype>(size));
            zip_fclose(file);
        }
    }
    zip_close(archive);
    return result;
}
QList<QByteArray> zipPngs(const QString& path)
{
    int error = 0;
    zip_t* archive = zip_open(QFile::encodeName(path).constData(), ZIP_RDONLY, &error);
    if (!archive) { return {}; }
    QList<QByteArray> names;
    const auto count = zip_get_num_entries(archive, 0);
    for (zip_int64_t i = 0; i < count; ++i) {
        const QByteArray name(zip_get_name(archive, static_cast<zip_uint64_t>(i), 0));
        if (name.endsWith(".png")) { names.append(name); }
    }
    zip_close(archive);
    QList<QByteArray> images;
    for (const auto& name : names) { images.append(entry(path, name.constData())); }
    return images;
}
QByteArray imageKey(const QImage& image)
{
    if (image.isNull()) { return {}; }
    const auto rgb = image.convertToFormat(QImage::Format_RGB32);
    const auto pixels = QByteArray::fromRawData(reinterpret_cast<const char*>(rgb.constBits()),
                                               rgb.sizeInBytes());
    return QByteArray::number(rgb.width()) + 'x' + QByteArray::number(rgb.height()) + ':'
        + QCryptographicHash::hash(pixels, QCryptographicHash::Sha256);
}
} // namespace

class MathTests : public QObject {
    Q_OBJECT
private slots:
    void parsing_data();
    void parsing();
    void renderer_data();
    void renderer();
    void sampleDocument();
    void dependenciesDocument();
    void dependenciesPreparation();
    void scalableDelimiters();
    void relationalDocument();
    void fixedDelimiters();
    void overline();
    void microtexDocument();
    void microtexPreparation();
    void concurrentRendering();
    void portableResources();
    void cancellationAndLimits();
    void subscriptSpacing();
    void textSubscriptWidth_data();
    void textSubscriptWidth();
    void numericLocaleIndependence();
    void symbolStateIsolation();
    void previewSubscriptLegibility();
    void narrowPreviewKeepsFormula();
    void preview_data();
    void preview();
    void errors();
    void highlighting();
    void editing();
    void preparation();
    void realExports_data();
    void realExports();
    void preservesTarget();
};

void MathTests::parsing_data()
{
    QTest::addColumn<QString>("source");
    QTest::addColumn<int>("count");
    QTest::newRow("inline") << QString("Пусть $N_{in}$ и $x^2$.") << 2;
    QTest::newRow("display") << QString("$$\n\\frac{a}{b}\n$$") << 1;
    QTest::newRow("display-indent") << QString("$$\n    \\frac{a}{b}\n$$") << 1;
    QTest::newRow("escaped") << QString("\\$x\\$ и $y$") << 1;
    QTest::newRow("currency") << QString("Цена $5 и $10. USD $ 20; 5$") << 0;
    QTest::newRow("code") << QString("`$x$` и `` $y$ ``\n\n```tex\n$$z$$\n```\n\n$a$") << 1;
    QTest::newRow("indented") << QString("    $code$\n\t$code$\n$x$") << 1;
    QTest::newRow("link-target") << QString("[label](https://host/$x$) и $a$") << 1;
    QTest::newRow("autolink") << QString("<https://host/$x$> и $a$") << 1;
    QTest::newRow("unclosed-inline") << QString("$not closed\nnext paragraph") << 0;
    QTest::newRow("unclosed-display") << QString("$$\nx\n\nnext paragraph") << 1;
    QTest::newRow("different-fence") << QString("~~~\n$x$\n~~~\n$y$") << 1;
    QTest::newRow("bounded-count") << QString("$x$ ").repeated(10000) << 129;
}

void MathTests::parsing()
{
    QFETCH(QString, source);
    QFETCH(int, count);
    const auto expressions = MarkdownMath::parse(source);
    QCOMPARE(expressions.size(), count);
    for (const auto& expression : expressions) {
        QVERIFY(source.mid(expression.start, expression.length).startsWith('$'));
        QVERIFY(!expression.tex.isEmpty());
    }
    if (QString::fromLatin1(QTest::currentDataTag()) == "unclosed-display") {
        QVERIFY(!expressions.first().closed);
        QVERIFY(!expressions.first().tex.contains("next paragraph"));
    }
}

void MathTests::renderer_data()
{
    QTest::addColumn<QString>("tex");
    QTest::addColumn<bool>("valid");
    QTest::newRow("indices") << QString("N_{out} = N_{in}") << true;
    QTest::newRow("sum") << QString("\\sum_{i=1}^{k} L_i + \\varepsilon") << true;
    QTest::newRow("fraction") << QString("\\frac{dS(t)}{dt} = -\\lambda S(t) + \\mu B(t)") << true;
    QTest::newRow("uncertainty") << QString("\\Delta x \\cdot \\Delta p \\geq \\frac{\\hbar_{sock}}{2}") << true;
    QTest::newRow("probability") << QString("P_{find}(t) = \\frac{1}{1 + \\alpha t}, \\quad \\alpha > 0") << true;
    QTest::newRow("limit") << QString("t \\to \\infty") << true;
    QTest::newRow("root") << QString("\\sqrt{x^2 + y^2}") << true;
    QTest::newRow("root-index") << QString("\\sqrt[3]{x}") << true;
    QTest::newRow("roman") << QString("\\mathrm{sock} + \\text{hello world} + \\sin(x)") << true;
    QTest::newRow("implication") << QString("\\forall x\\in r\\quad x[A]=y[A]\\Longrightarrow x[B]=y[B]") << true;
    QTest::newRow("sets") << QString("A\\cup B, A\\cap B, \\{x\\mid F\\models A\\to B\\}") << true;
    QTest::newRow("join") << QString("\\pi_{V_1}(r)\\bowtie\\pi_{V_2}(r)") << true;
    QTest::newRow("big-union") << QString("\\left(\\bigcup_i F_i\\right)^+=F^+") << true;
    QTest::newRow("nested-delimiters") << QString("\\left[\\frac{a}{\\left(b+c\\right)}\\right]") << true;
    QTest::newRow("brace-delimiters") << QString("\\left\\{\\frac{a}{b}\\right\\}") << true;
    QTest::newRow("invisible-delimiter") << QString("\\left.\\frac{a}{b}\\right|_0^1") << true;
    QTest::newRow("angle-delimiters") << QString("\\left\\langle\\bigcup_i A_i\\right\\rangle") << true;
    QTest::newRow("unclosed-left") << QString("\\left(x") << false;
    QTest::newRow("unclosed-left-group") << QString("{\\left(x}") << false;
    QTest::newRow("unmatched-right") << QString("x\\right)") << false;
    QTest::newRow("missing-delimiter") << QString("\\left(x\\right") << false;
    QTest::newRow("unknown-delimiter") << QString("\\left\\unknown x\\right)") << false;
    QTest::newRow("empty-delimiters") << QString("\\left(\\right)") << true;
    QTest::newRow("fixed-delimiters") << QString("\\bigl(\\frac{x}{y}\\bigr)") << true;
    QTest::newRow("fixed-angles-braces") << QString("\\bigl\\langle x\\bigr\\rangle + \\bigl\\{y\\bigr\\}") << true;
    QTest::newRow("fixed-single") << QString("\\bigl|_0^1 + \\bigr]") << true;
    QTest::newRow("fixed-invisible") << QString("\\bigl. x \\bigr|") << true;
    QTest::newRow("fixed-missing") << QString("\\bigl") << false;
    QTest::newRow("fixed-unknown") << QString("\\bigr\\unknown") << false;
    QTest::newRow("fixed-invalid") << QString("\\bigl x") << false;
    QTest::newRow("logic") << QString("p\\lor q\\land\\neg r\\Longleftrightarrow s") << true;
    QTest::newRow("escaped-whitespace") << QString("p\\\n\\land\\\r\n q\\\t\\lor r") << true;
    QTest::newRow("concatenation-empty") << QString("u\\oplus v\\notin\\varnothing") << true;
    QTest::newRow("tuple") << QString("\\langle x,y\\rangle") << true;
    QTest::newRow("overline-single") << QString("\\overline q") << true;
    QTest::newRow("overline-group") << QString("\\overline{x_1+x_2}^2") << true;
    QTest::newRow("overline-nested") << QString("\\overline{\\overline{\\frac{a}{b}}}") << true;
    QTest::newRow("overline-missing") << QString("\\overline") << false;
    QTest::newRow("overline-unclosed") << QString("\\overline{x") << false;
    QTest::newRow("overline-depth") << QString("\\overline{").repeated(30) + "x" + QString(30, '}') << false;
    QTest::newRow("nested") << QString("\\frac{1}{\\frac{a}{b}}") << true;
    QTest::newRow("unknown") << QString("\\unknown{x}") << false;
    QTest::newRow("unknown-nested") << QString("\\frac{x}{\\unknown{y}}") << false;
    QTest::newRow("matrix") << QString("\\begin{pmatrix}a&b\\\\c&d\\end{pmatrix}") << true;
    QTest::newRow("matrix-unclosed") << QString("\\begin{bmatrix}a&b") << false;
    QTest::newRow("matrix-wrong-end") << QString("\\begin{bmatrix}a&b\\end{matrix}") << false;
    QTest::newRow("array-expansion") << QString("\\begin{array}{*{9999999}{c}}a\\end{array}") << false;
    QTest::newRow("macro-definition") << QString("\\newcommand{\\x}{\\x}\\x") << false;
    QTest::newRow("font-setting") << QString("\\externalFont{private.ttf}") << false;
    QTest::newRow("global-size") << QString("\\DeclareMathSizes{10}{9}{8}{7}x") << false;
    QTest::newRow("global-color") << QString("\\definecolor{custom}{rgb}{1,0,0}x") << false;
    QTest::newRow("input") << QString("\\input{/etc/passwd}") << false;
    QTest::newRow("write") << QString("\\immediate\\write18{touch marker}") << false;
    QTest::newRow("unclosed") << QString("\\frac{a}{b") << false;
    QTest::newRow("argument") << QString("x^") << false;
    QTest::newRow("duplicate") << QString("x_1_2") << false;
    QTest::newRow("depth") << QString(40, '{') + "x" + QString(40, '}') << false;
    QTest::newRow("size") << QString(5000, 'x') << false;
    QTest::newRow("empty") << QString() << false;
}

void MathTests::renderer()
{
    QFETCH(QString, tex);
    QFETCH(bool, valid);
    for (bool display : {false, true}) {
        const auto result = MathRenderer::render(tex, display, 18, Qt::black, 2);
        QCOMPARE(result.error.isEmpty(), valid);
        QCOMPARE(!result.image.isNull(), valid);
        if (valid) {
            QVERIFY(result.size.width() > 0 && result.size.height() > 0);
            int ink = 0;
            for (int y = 0; y < result.image.height(); ++y) {
                for (int x = 0; x < result.image.width(); ++x) {
                    if (result.image.pixelColor(x, y).alpha() > 128) { ++ink; }
                }
            }
            QVERIFY(ink > 8);
        }
    }
}

void MathTests::sampleDocument()
{
    const QString path = qEnvironmentVariable("MDGUI_MATH_SAMPLE");
    const QString source = path.isEmpty() ? fixture() : QString::fromUtf8(read(path));
    QVERIFY(!source.isEmpty());
    const auto expressions = MarkdownMath::parse(source);
    QCOMPARE(expressions.size(), 19);
    int displays = 0;
    for (const auto& expression : expressions) {
        QVERIFY(expression.closed);
        displays += expression.display;
        const auto result = MathRenderer::render(expression.tex, expression.display, 18, Qt::black, 2);
        QVERIFY2(result.error.isEmpty(), qPrintable(expression.tex + ": " + result.error));
    }
    QCOMPARE(displays, 4);
    PreviewRequest request;
    request.source = source;
    request.width = 760;
    request.font = QApplication::font();
    auto document = preparePreview(request, [] { return false; });
    QVERIFY(document);
    QCOMPARE(mathImages(document.get()), 19);
    QVERIFY(!document->toPlainText().contains("MDGUIMATH"));
}

void MathTests::dependenciesDocument()
{
    const QString source = dependenciesSource();
    QVERIFY(!source.isEmpty());
    const auto expressions = MarkdownMath::parse(source);
    QCOMPARE(expressions.size(), 19);
    QStringList failures;
    const QString output = qEnvironmentVariable("MDGUI_UI_ARTIFACT_DIR");
    if (!output.isEmpty()) { QVERIFY(QDir().mkpath(output)); }
    int index = 0;
    for (const auto& expression : expressions) {
        ++index;
        QVERIFY(expression.closed);
        QVERIFY(expression.display);
        for (bool exporting : {false, true}) {
            const auto result = MathRenderer::render(expression.tex, true,
                exporting ? 16 : 18, Qt::black, exporting ? 300.0 / 96 : 1.5,
                exporting ? 642 : 752);
            if (!result.error.isEmpty()) {
                failures.append(QStringLiteral("%1 (%2): %3")
                    .arg(index).arg(exporting ? "export" : "preview", result.error));
            } else if (!output.isEmpty()) {
                QVERIFY(result.image.save(output + QStringLiteral("/dependency-%1-%2.png")
                    .arg(index).arg(exporting ? "export" : "preview")));
            }
        }
    }
    QVERIFY2(failures.isEmpty(), qPrintable(failures.join(QLatin1Char('\n'))));
    for (bool dark : {false, true}) {
        PreviewRequest request;
        request.source = source;
        request.width = 800;
        request.font = QApplication::font();
        request.dark = dark;
        request.pixelRatio = 1.5;
        auto document = preparePreview(request, [] { return false; });
        QVERIFY(document);
        QCOMPARE(mathImages(document.get()), 19);
        QVERIFY(!document->toPlainText().contains("MDGUIMATH"));
        QVERIFY(!document->toPlainText().contains(QStringLiteral("Формула:")));
    }
}

void MathTests::dependenciesPreparation()
{
    QTemporaryDir directory;
    ExportPreparation worker(dependenciesSource(), directory.path(), false,
                             QStringLiteral(MDGUI_FAKE_MERMAID), {});
    QSignalSpy finished(&worker, &QThread::finished);
    worker.start();
    QVERIFY(finished.wait(15000));
    worker.wait();
    QVERIFY2(worker.result.error.isEmpty(), qPrintable(worker.result.error));
    QCOMPARE(worker.result.mathManifest.count('\n'), 19);
    QCOMPARE(QDir(directory.path()).entryList({"math-*.png"}, QDir::Files).size(), 19);
    QVERIFY(!worker.result.markdown.contains("$$"));
    for (const auto& file : QDir(directory.path()).entryList({"math-*.png"}, QDir::Files)) {
        const QImage image(directory.filePath(file));
        QVERIFY(!image.isNull());
        QVERIFY(qAbs(image.dotsPerMeterX() * 0.0254 - 300) < 1);
    }
}

void MathTests::scalableDelimiters()
{
    const auto body = MathRenderer::render("\\frac{a}{\\frac{b}{c}}", true, 24, Qt::black, 2);
    const auto enclosed = MathRenderer::render("\\left(\\frac{a}{\\frac{b}{c}}\\right)",
                                              true, 24, Qt::black, 2);
    QVERIFY(body.error.isEmpty());
    QVERIFY(enclosed.error.isEmpty());
    QVERIFY(enclosed.size.width() > body.size.width());
    const auto plain = MathRenderer::render("()", true, 24, Qt::black, 2);
    // TeX selects dedicated larger glyphs; their width may grow with their height.
    QVERIFY(enclosed.size.width() - body.size.width() <= plain.size.width() * 2.5);
    // The delimiter at the left must span most of the fraction, not a normal text line.
    const int delimiterWidth = qFloor((enclosed.image.width() - body.image.width()) / 2.0);
    int top = enclosed.image.height(), bottom = -1;
    for (int y = 0; y < enclosed.image.height(); ++y) {
        for (int x = 0; x < delimiterWidth; ++x) {
            if (enclosed.image.pixelColor(x, y).alpha() > 128) {
                top = qMin(top, y);
                bottom = qMax(bottom, y);
            }
        }
    }
    QVERIFY(bottom - top > body.image.height() * 0.75);
    // A superscript attaches to the entire delimited group.
    const auto powered = MathRenderer::render("\\left(\\bigcup_i F_i\\right)^+", true, 24, Qt::black, 2);
    QVERIFY(powered.error.isEmpty());
    const QString output = qEnvironmentVariable("MDGUI_UI_ARTIFACT_DIR");
    if (!output.isEmpty()) {
        QVERIFY(QDir().mkpath(output));
        QVERIFY(enclosed.image.save(output + "/delimiters.png"));
        QVERIFY(powered.image.save(output + "/union-closure.png"));
    }
}

void MathTests::relationalDocument()
{
    const QString source = relationalSource();
    QVERIFY(!source.isEmpty());
    const int expected = qEnvironmentVariableIsEmpty("MDGUI_RELATIONAL_SAMPLE") ? 12 : 44;
    const auto expressions = MarkdownMath::parse(source);
    QCOMPARE(expressions.size(), expected);
    const QString output = qEnvironmentVariable("MDGUI_UI_ARTIFACT_DIR");
    if (!output.isEmpty()) { QVERIFY(QDir().mkpath(output)); }
    int index = 0;
    for (const auto& expression : expressions) {
        ++index;
        QVERIFY(expression.closed);
        QVERIFY(expression.display);
        for (bool exporting : {false, true}) {
            const auto result = MathRenderer::render(expression.tex, true,
                exporting ? 16 : 18, Qt::black, exporting ? 300.0 / 96 : 1.5,
                exporting ? 160.0 / 25.4 * 96 : 752);
            QVERIFY2(result.error.isEmpty(), qPrintable(QString::number(index) + ": " + result.error));
            if (!output.isEmpty()) {
                QVERIFY(result.image.save(output + QStringLiteral("/relational-%1-%2.png")
                    .arg(index).arg(exporting ? "export" : "preview")));
            }
        }
    }
    for (bool dark : {false, true}) {
        PreviewRequest request;
        request.source = source;
        request.width = 800;
        request.font = QApplication::font();
        request.dark = dark;
        request.pixelRatio = 1.5;
        auto document = preparePreview(request, [] { return false; });
        QVERIFY(document);
        QCOMPARE(mathImages(document.get()), expected);
        QVERIFY(!document->toPlainText().contains("MDGUIMATH"));
        QVERIFY(!document->toPlainText().contains(QStringLiteral("Формула:")));
        if (!output.isEmpty()) {
            QImage image(1200, 1800, QImage::Format_RGB32);
            image.fill(dark ? QColor("#1f2937") : Qt::white);
            QPainter painter(&image);
            painter.scale(1.5, 1.5);
            document->drawContents(&painter, QRectF(0, 0, 800, 1200));
            painter.end();
            QVERIFY(image.save(output + (dark ? "/relational-dark.png" : "/relational-light.png")));
        }
    }
}

void MathTests::fixedDelimiters()
{
    const auto plain = MathRenderer::render("()", true, 24, Qt::black, 2);
    const auto fixed = MathRenderer::render("\\bigl(\\bigr)", true, 24, Qt::black, 2);
    QVERIFY(plain.error.isEmpty());
    QVERIFY(fixed.error.isEmpty());
    QVERIFY(fixed.size.height() > plain.size.height() * 1.1);
    QVERIFY(fixed.size.width() >= plain.size.width());
    QVERIFY(fixed.size.width() < plain.size.width() * 2.5);
    const QString body = QStringLiteral("\\frac{a}{\\frac{b}{c}}");
    const auto sized = MathRenderer::render("\\bigl(" + body + "\\bigr)", true, 24, Qt::black, 2);
    const auto stretchy = MathRenderer::render("\\left(" + body + "\\right)", true, 24, Qt::black, 2);
    QVERIFY(sized.error.isEmpty());
    QVERIFY(stretchy.error.isEmpty());
    // A fixed delimiter remains smaller than a nested fraction's automatic delimiter.
    const int width = qFloor((fixed.image.width() - 8) / 2.0);
    const auto inkHeight = [width](const QImage& image) {
        int top = image.height(), bottom = -1;
        for (int y = 0; y < image.height(); ++y) {
            for (int x = 0; x < width; ++x) {
                if (image.pixelColor(x, y).alpha() > 128) {
                    top = qMin(top, y);
                    bottom = qMax(bottom, y);
                }
            }
        }
        return bottom - top;
    };
    QVERIFY(qAbs(inkHeight(sized.image) - inkHeight(fixed.image)) <= 2);
    QVERIFY(inkHeight(stretchy.image) > inkHeight(sized.image) * 1.25);
}

void MathTests::overline()
{
    for (const QString& body : {QStringLiteral("q"), QStringLiteral("\\frac{a+b}{c}")}) {
        const auto plain = MathRenderer::render(body, true, 24, Qt::black, 2);
        const auto barred = MathRenderer::render("\\overline{" + body + "}", true, 24, Qt::black, 2);
        const auto nested = MathRenderer::render("\\overline{\\overline{" + body + "}}",
                                                 true, 24, Qt::black, 2);
        QVERIFY(plain.error.isEmpty());
        QVERIFY(barred.error.isEmpty());
        QVERIFY(nested.error.isEmpty());
        QCOMPARE(barred.size.width(), plain.size.width());
        QCOMPARE(barred.descent, plain.descent);
        QVERIFY(barred.size.height() > plain.size.height());
        QVERIFY(nested.size.height() > barred.size.height());
        int bodyLeft = plain.image.width(), bodyRight = -1;
        for (int y = 0; y < plain.image.height(); ++y) {
            for (int x = 0; x < plain.image.width(); ++x) {
                if (plain.image.pixelColor(x, y).alpha() > 128) {
                    bodyLeft = qMin(bodyLeft, x);
                    bodyRight = qMax(bodyRight, x);
                }
            }
        }
        int top = 0;
        while (top < barred.image.height()) {
            int ink = 0;
            for (int x = 0; x < barred.image.width(); ++x) {
                ink += barred.image.pixelColor(x, top).alpha() > 128;
            }
            if (ink) {
                // Compare the bar with the expression's ink, excluding engine padding.
                QVERIFY(ink > (bodyRight - bodyLeft + 1) * 0.75);
                break;
            }
            ++top;
        }
        QVERIFY(top < barred.image.height());
    }
}

void MathTests::microtexDocument()
{
    const auto source = QString::fromUtf8(read(fixturePath(QStringLiteral("math-microtex.md"))));
    const auto formulas = MarkdownMath::parse(source);
    QCOMPARE(formulas.size(), 8);
    for (const auto& formula : formulas) {
        const auto result = MathRenderer::render(formula.tex, true, 18, Qt::black, 1.5);
        QVERIFY2(result.error.isEmpty(), qPrintable(formula.tex + ": " + result.error));
        QVERIFY(result.size.width() > 0 && result.size.height() > 0);
        QVERIFY(result.descent >= 0 && result.descent < result.size.height());
    }
    for (bool dark : {false, true}) {
        PreviewRequest request;
        request.source = source;
        request.width = 800;
        request.font = QApplication::font();
        request.dark = dark;
        request.pixelRatio = 1.5;
        auto document = preparePreview(request, [] { return false; });
        QVERIFY(document);
        QCOMPARE(mathImages(document.get()), 8);
        QVERIFY(!document->toPlainText().contains(QStringLiteral("Формула:")));
        const QString output = qEnvironmentVariable("MDGUI_UI_ARTIFACT_DIR");
        if (!output.isEmpty()) {
            QVERIFY(QDir().mkpath(output));
            QImage image(1200, 1600, QImage::Format_RGB32);
            image.fill(dark ? QColor("#1f2937") : Qt::white);
            QPainter painter(&image);
            painter.scale(1.5, 1.5);
            document->drawContents(&painter, QRectF(0, 0, 800, 1066));
            painter.end();
            QVERIFY(image.save(output + (dark ? "/microtex-dark.png" : "/microtex-light.png")));
        }
    }
}

void MathTests::microtexPreparation()
{
    QTemporaryDir directory;
    const auto source = QString::fromUtf8(read(fixturePath(QStringLiteral("math-microtex.md"))));
    ExportPreparation worker(source, directory.path(), false, {}, {});
    QSignalSpy finished(&worker, &QThread::finished);
    worker.start();
    QVERIFY(finished.wait(15000));
    worker.wait();
    QVERIFY2(worker.result.error.isEmpty(), qPrintable(worker.result.error));
    QCOMPARE(worker.result.mathManifest.count('\n'), 8);
    QCOMPARE(QDir(directory.path()).entryList({"math-*.png"}, QDir::Files).size(), 8);
    QVERIFY(!worker.result.markdown.contains("$$"));
}

void MathTests::concurrentRendering()
{
    const QString source = QStringLiteral("\\frac{\\text{Цена}+x_i}{\\sqrt[3]{y}}=\\alpha");
    const auto render = [source] {
        QList<MathResult> results;
        for (int i = 0; i < 12; ++i) {
            results.append(MathRenderer::render(source, true, 18, Qt::black, 1.5));
        }
        return results;
    };
    auto preview = std::async(std::launch::async, render);
    auto exporting = std::async(std::launch::async, render);
    const auto first = preview.get();
    const auto second = exporting.get();
    QVERIFY(!first.isEmpty());
    for (const auto& results : {first, second}) {
        for (const auto& result : results) {
            QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
            QCOMPARE(result.image, first.first().image);
        }
    }
}

void MathTests::portableResources()
{
    QTemporaryDir directory;
    QProcess process;
    auto environment = QProcessEnvironment::systemEnvironment();
    environment.insert("CLM_DEVEL", directory.filePath("missing-fonts"));
    environment.remove("MDGUI_UI_ARTIFACT_DIR");
    process.setProcessEnvironment(environment);
    process.setWorkingDirectory(directory.path());
    // Exercise initialization from two workers in a fresh process with no disk resources.
    process.start(QCoreApplication::applicationFilePath(), {"concurrentRendering", "microtexDocument"});
    QVERIFY(process.waitForFinished(30000));
    QCOMPARE(process.exitStatus(), QProcess::NormalExit);
    QVERIFY2(process.exitCode() == 0, process.readAllStandardOutput().constData());
}

void MathTests::cancellationAndLimits()
{
    auto result = MathRenderer::render("x", true, 18, Qt::black, 1, 800, [] { return true; });
    QVERIFY(result.error.contains(QStringLiteral("отменено")));
    int polls = 0;
    result = MathRenderer::render(QStringLiteral("x+").repeated(1000), true, 18, Qt::black,
                                  1, 800, [&polls] { return ++polls >= 3; });
    QVERIFY2(result.error.contains(QStringLiteral("отменено")), qPrintable(result.error));
    QVERIFY(result.image.isNull());
    const auto reference = MathRenderer::render("x^2", true, 18, Qt::black);
    result = MathRenderer::render(QStringLiteral("\\sqrt ").repeated(200) + "x", true, 18, Qt::black);
    QVERIFY(!result.error.isEmpty());
    QVERIFY(result.image.isNull());
    result = MathRenderer::render(QStringLiteral("\\newcommand{\\leak}{x}\\leak"), true, 18, Qt::black);
    QVERIFY(!result.error.isEmpty());
    QVERIFY(!MathRenderer::render("\\leak", true, 18, Qt::black).error.isEmpty());
    result = MathRenderer::render("x^2", true, 18, Qt::black);
    QVERIFY(result.error.isEmpty());
    QCOMPARE(result.image, reference.image);
}

void MathTests::subscriptSpacing()
{
    for (const QString& base : {QStringLiteral("\\pi"), QStringLiteral("\\sigma"), QStringLiteral("x")}) {
        for (qreal pixels : {12., 18.}) {
            const QString index = QStringLiteral("_{\\text{ОписаниеПозиции}}");
            const auto lower = MathRenderer::render(base + index + "(R)", true, pixels, Qt::black);
            // An invisible, zero-width superscript must not add missing horizontal space.
            const auto both = MathRenderer::render(base + index + "^{\\vphantom{x}}(R)",
                                                   true, pixels, Qt::black);
            QVERIFY2(lower.error.isEmpty(), qPrintable(lower.error));
            QVERIFY2(both.error.isEmpty(), qPrintable(both.error));
            QVERIFY2(qAbs(lower.size.width() - both.size.width()) < 0.05,
                     qPrintable(base + ": " + QString::number(lower.size.width())
                                + " / " + QString::number(both.size.width())));
        }
    }
}

void MathTests::textSubscriptWidth_data()
{
    QTest::addColumn<QString>("symbol");
    QTest::addColumn<QString>("label");
    QTest::newRow("pi-cyrillic") << QStringLiteral("\\pi") << QStringLiteral("КодОбучения");
    QTest::newRow("sigma-cyrillic") << QStringLiteral("\\sigma") << QStringLiteral("Оценка");
    QTest::newRow("pi-latin") << QStringLiteral("\\pi") << QStringLiteral("StudentCode");
    QTest::newRow("sigma-latin") << QStringLiteral("\\sigma") << QStringLiteral("Result");
}

void MathTests::textSubscriptWidth()
{
    if (qEnvironmentVariableIsSet("MDGUI_EXPECT_COMMA_LOCALE")) {
        QCOMPARE(QByteArray(std::localeconv()->decimal_point), QByteArray(","));
    }
    QFETCH(QString, symbol);
    QFETCH(QString, label);
    for (qreal pixels : {12., 24.}) {
        for (qreal ratio : {1., 2.}) {
            const QString source = symbol + "_{\\fgcolor{red}{\\text{" + label
                + "}}}\\fgcolor{blue}{(R)}";
            const auto result = MathRenderer::render(source, true, pixels, Qt::black, ratio);
            QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
            const auto single = MathRenderer::render(symbol + "_{\\text{"
                + label.left(1) + "}}(R)", true, pixels, Qt::black, ratio);
            QVERIFY(single.error.isEmpty());
            // A whole label must reserve more space than a single character.
            QVERIFY2(result.size.width() > single.size.width() + pixels * 0.75,
                     qPrintable(QStringLiteral("%1: label %2, one letter %3")
                        .arg(label).arg(result.size.width()).arg(single.size.width())));
            int labelRight = -1, followingLeft = result.image.width();
            for (int y = 0; y < result.image.height(); ++y) {
                for (int x = 0; x < result.image.width(); ++x) {
                    const auto color = result.image.pixelColor(x, y);
                    if (color.alpha() < 128) { continue; }
                    if (color.red() > 2 * color.blue() && color.red() > 2 * color.green()) {
                        labelRight = qMax(labelRight, x);
                    }
                    if (color.blue() > 2 * color.red() && color.blue() > 2 * color.green()) {
                        followingLeft = qMin(followingLeft, x);
                    }
                }
            }
            QVERIFY(labelRight >= 0);
            QVERIFY(followingLeft < result.image.width());
            // Check actual ink, independently of the engine's reported box width.
            QVERIFY2(labelRight < followingLeft,
                     qPrintable(QStringLiteral("%1 at %2 px / DPR %3: index ends %4, next starts %5")
                        .arg(label).arg(pixels).arg(ratio).arg(labelRight).arg(followingLeft)));
            const QString output = qEnvironmentVariable("MDGUI_UI_ARTIFACT_DIR");
            if (!output.isEmpty()) {
                QVERIFY(QDir().mkpath(output));
                QVERIFY(result.image.save(output + QStringLiteral("/index-width-%1-%2-%3.png")
                    .arg(QString::fromLatin1(QTest::currentDataTag())).arg(pixels).arg(ratio)));
            }
        }
    }
}

void MathTests::numericLocaleIndependence()
{
    QString commaLocale;
    for (const char* name : {"ru_RU.UTF-8", "ru_RU.utf8", "de_DE.UTF-8",
                             "Russian_Russia.1251", "ru-RU"}) {
        try {
            const std::locale candidate(name);
            if (std::use_facet<std::numpunct<char>>(candidate).decimal_point() == ',') {
                commaLocale = QString::fromLatin1(name);
                break;
            }
        } catch (const std::runtime_error&) {
        }
    }
    if (commaLocale.isEmpty()) { QSKIP("No installed locale with a decimal comma"); }
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    // Fresh processes also exercise font loading before any metrics are cached.
    for (const QString& locale : {QStringLiteral("C"), commaLocale}) {
        QProcess process;
        auto environment = QProcessEnvironment::systemEnvironment();
        environment.insert("LC_ALL", locale);
        environment.insert("QT_QPA_PLATFORM", "offscreen");
        environment.insert("MDGUI_UI_ARTIFACT_DIR", directory.filePath(locale));
        environment.remove("MDGUI_EXPECT_COMMA_LOCALE");
        if (locale != "C") { environment.insert("MDGUI_EXPECT_COMMA_LOCALE", "1"); }
        process.setProcessEnvironment(environment);
        process.start(QCoreApplication::applicationFilePath(), {"textSubscriptWidth"});
        QVERIFY(process.waitForFinished(30000));
        QCOMPARE(process.exitStatus(), QProcess::NormalExit);
        QVERIFY2(process.exitCode() == 0, process.readAllStandardOutput().constData());
    }
    const auto names = QDir(directory.filePath("C")).entryList({"*.png"}, QDir::Files);
    QCOMPARE(names.size(), 16);
    for (const auto& name : names) {
        const QImage baseline(directory.filePath("C/" + name));
        const QImage localized(directory.filePath(commaLocale + "/" + name));
        QVERIFY(!baseline.isNull());
        QCOMPARE(localized, baseline);
    }
}

void MathTests::symbolStateIsolation()
{
    for (const QString& symbol : {QStringLiteral("\\oplus"), QStringLiteral("\\exists"),
                                  QStringLiteral("\\pi"), QStringLiteral("\\sigma")}) {
        const QString source = "a " + symbol + " b";
        const auto reference = MathRenderer::render(source, true, 16, Qt::black);
        QVERIFY(reference.error.isEmpty());
        const auto grouped = MathRenderer::render("{" + symbol + "}", true, 16, Qt::black);
        QVERIFY(grouped.error.isEmpty());
        const auto repeated = MathRenderer::render(source, true, 16, Qt::black);
        QVERIFY(repeated.error.isEmpty());
        QCOMPARE(repeated.image, reference.image);
    }
}

void MathTests::previewSubscriptLegibility()
{
    for (qreal ratio : {1., 1.5, 2.}) {
        PreviewRequest request;
        request.width = 800;
        request.pixelRatio = ratio;
        request.font = QFont(QStringLiteral("DejaVu Sans"));
        request.font.setPixelSize(12); // Reproduce a normal 9-point UI font at 96 DPI.
        request.source = QStringLiteral("$$\n\\pi_{\\fgcolor{red}{\\text{яяяя}}}(R)\n$$");
        auto document = preparePreview(request, [] { return false; });
        QVERIFY(document);
        QCOMPARE(mathImages(document.get()), 1);
        QImage image;
        for (auto block = document->begin(); block.isValid(); block = block.next()) {
            for (auto it = block.begin(); !it.atEnd(); ++it) {
                const auto format = it.fragment().charFormat();
                if (format.isImageFormat()) {
                    image = document->resource(QTextDocument::ImageResource,
                        QUrl(format.toImageFormat().name())).value<QImage>();
                }
            }
        }
        QVERIFY(!image.isNull());
        int top = image.height(), bottom = -1;
        for (int y = 0; y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x) {
                const auto color = image.pixelColor(x, y);
                if (color.alpha() > 128 && color.red() > color.green() * 2
                    && color.red() > color.blue() * 2) {
                    top = qMin(top, y);
                    bottom = qMax(bottom, y);
                }
            }
        }
        // Script lowercase letters should retain roughly 70% of the prose x-height.
        const qreal expected = QFontMetricsF(request.font).xHeight() * 0.7 * ratio;
        QVERIFY2(bottom - top + 1 >= qRound(expected),
                 qPrintable(QStringLiteral("DPR %1: %2 pixels, expected %3")
                    .arg(ratio).arg(bottom - top + 1).arg(expected)));
    }
}

void MathTests::narrowPreviewKeepsFormula()
{
    const QString tex = QStringLiteral("\\pi_{\\text{%1}}(R)")
        .arg(QStringLiteral("параметр").repeated(6));
    const auto original = MathRenderer::render(tex, true, 12, Qt::black, 1, 1000);
    QVERIFY(original.error.isEmpty());
    PreviewRequest request;
    request.font = QFont(QStringLiteral("DejaVu Sans"));
    request.font.setPixelSize(12);
    request.width = qRound(original.size.width() * 0.6) + 48;
    request.source = "$$\n" + tex + "\n$$";
    auto document = preparePreview(request, [] { return false; });
    QVERIFY(document);
    QCOMPARE(mathImages(document.get()), 1);
    QVERIFY(!document->toPlainText().contains(QStringLiteral("Формула:")));
}

void MathTests::preview_data()
{
    QTest::addColumn<bool>("dark");
    QTest::newRow("light") << false;
    QTest::newRow("dark") << true;
}

void MathTests::preview()
{
    QFETCH(bool, dark);
    MarkdownPreview preview;
    QPalette palette = preview.palette();
    palette.setColor(QPalette::Base, QColor(dark ? "#171d23" : "#ffffff"));
    palette.setColor(QPalette::Text, QColor(dark ? "#f1f5f9" : "#17202a"));
    preview.setPalette(palette);
    preview.resize(780, 900);
    preview.show();
    preview.render(fixture(), {});
    QTRY_VERIFY_WITH_TIMEOUT(!preview.isRendering(), 10000);
    QCOMPARE(mathImages(preview.document()), 19);
    QVERIFY(preview.document()->toPlainText().contains("Вероятность"));
    const QString output = qEnvironmentVariable("MDGUI_UI_ARTIFACT_DIR");
    if (!output.isEmpty()) {
        QVERIFY(QDir().mkpath(output));
        QVERIFY(preview.grab().save(output + (dark ? "/math-dark.png" : "/math-light.png")));
    }
}

void MathTests::errors()
{
    PreviewRequest request;
    request.width = 600;
    request.font = QApplication::font();
    request.source = "$\\input{secret}$\n\n$$\nx";
    auto document = preparePreview(request, [] { return false; });
    QVERIFY(document);
    QCOMPARE(mathImages(document.get()), 0);
    QVERIFY(document->toPlainText().contains("\\input{secret}"));
    QVERIFY(document->toPlainText().contains("неподдерживаемая команда"));
    QVERIFY(document->toPlainText().contains("не закрыт блок"));
    request.source = QString("$x$ ").repeated(129);
    document = preparePreview(request, [] { return false; });
    QCOMPARE(mathImages(document.get()), 128);
    QVERIFY(document->toPlainText().contains("лимит 128"));
    QVERIFY(!preparePreview(request, [] { return true; }));
}

void MathTests::highlighting()
{
    QTextDocument document;
    MarkdownHighlighter highlighter(&document);
    document.setPlainText("$N_{in}$ `code $x$`\n$$\n\\frac{x}{y}\n$$\nnormal");
    highlighter.rehighlight();
    QCOMPARE(document.firstBlock().layout()->formats().first().format
        .property(MarkdownHighlighter::KindProperty).toInt(), int(MarkdownHighlighter::Math));
    QCOMPARE(document.findBlockByNumber(1).userState(), 1);
    QCOMPARE(document.findBlockByNumber(2).userState(), 1);
    QCOMPARE(document.findBlockByNumber(3).userState(), -1);
    document.setPlainText("```\n$x$\n```\nplain");
    highlighter.rehighlight();
    QCOMPARE(document.findBlockByNumber(1).layout()->formats().first().format
        .property(MarkdownHighlighter::KindProperty).toInt(), int(MarkdownHighlighter::Code));
}

void MathTests::editing()
{
    QTemporaryDir directory;
    QSettings settings(directory.filePath("settings.ini"), QSettings::IniFormat);
    MainWindow window(settings);
    window.editor()->insertPlainText("$x^2$");
    QTRY_VERIFY(!window.preview()->isRendering());
    for (const auto mode : {MainWindow::DisplayMode::Editor, MainWindow::DisplayMode::Preview,
                            MainWindow::DisplayMode::Split}) {
        window.setDisplayMode(mode);
        QCOMPARE(window.session()->sourceText(), QString("$x^2$"));
    }
    window.editor()->undo();
    QVERIFY(window.session()->sourceText().isEmpty());
    window.editor()->redo();
    QCOMPARE(window.session()->sourceText(), QString("$x^2$"));
}

void MathTests::preparation()
{
    QTemporaryDir directory;
    ExportPreparation worker(fixture(), directory.path(), false, {}, {});
    QSignalSpy finished(&worker, &QThread::finished);
    worker.start();
    QVERIFY(finished.wait(10000));
    worker.wait();
    QVERIFY2(worker.result.error.isEmpty(), qPrintable(worker.result.error));
    QCOMPARE(QDir(directory.path()).entryList({"math-*.png"}, QDir::Files).size(), 19);
    QVERIFY(worker.result.figureManifest.isEmpty());
    QCOMPARE(worker.result.mathManifest.count('\n'), 19);
    QVERIFY(!worker.result.markdown.contains("$$"));
    const QImage image(directory.filePath("math-1.png"));
    QVERIFY(!image.isNull());
    QVERIFY(qAbs(image.dotsPerMeterX() * 0.0254 - 300) < 1);
    ExportPreparation mixed("$x$\n\n```mermaid\ngraph LR\nA-->B\n```\n\n$y$",
        directory.path(), false, QStringLiteral(MDGUI_FAKE_MERMAID), {});
    QSignalSpy mixedFinished(&mixed, &QThread::finished);
    mixed.start();
    QVERIFY(mixedFinished.wait(10000));
    mixed.wait();
    QVERIFY2(mixed.result.error.isEmpty(), qPrintable(mixed.result.error));
    QVERIFY(mixed.result.markdown.contains("math-1.png"));
    QVERIFY(mixed.result.markdown.contains("mermaid-1.png"));
    QVERIFY(mixed.result.markdown.contains("math-2.png"));
    ExportPreparation cancelled(fixture(), directory.path(), false, {}, {});
    cancelled.start();
    cancelled.requestInterruption();
    QVERIFY(cancelled.wait(10000));
}

void MathTests::realExports_data()
{
    QTest::addColumn<QString>("suffix");
    QTest::addColumn<bool>("dependencies");
    QTest::addColumn<bool>("relational");
    for (int sample = 0; sample < 3; ++sample) {
        const bool dependencies = sample == 1;
        const bool relational = sample == 2;
        for (const char* suffix : {"html", "odt", "epub", "fb2", "pdf"}) {
            const QByteArray name = (dependencies ? QByteArray("dependencies-")
                : relational ? QByteArray("relational-") : QByteArray()) + suffix;
            QTest::newRow(name.constData()) << QString::fromLatin1(suffix) << dependencies << relational;
        }
    }
}

void MathTests::realExports()
{
    QFETCH(QString, suffix);
    QFETCH(bool, dependencies);
    QFETCH(bool, relational);
    const QString pandoc = QStandardPaths::findExecutable("pandoc");
    const QString engine = QStandardPaths::findExecutable("xelatex");
    if (pandoc.isEmpty() || (suffix == "pdf" && (engine.isEmpty()
        || QStandardPaths::findExecutable("pdfimages").isEmpty()))) { QSKIP("Export tools unavailable"); }
    QTemporaryDir directory;
    const QString root = directory.filePath("Формулы с пробелами");
    QVERIFY(QDir().mkpath(root));
    const QString path = QDir(root).filePath("формулы." + suffix);
    ExportService service(nullptr, pandoc, engine);
    QSignalSpy finished(&service, &ExportService::finished);
    const QString sample = qEnvironmentVariable("MDGUI_MATH_SAMPLE");
    const QString source = relational ? relationalSource() : dependencies ? dependenciesSource()
        : sample.isEmpty() ? fixture() : QString::fromUtf8(read(sample));
    const auto expectedImages = MarkdownMath::parse(source).size();
    QCOMPARE(expectedImages, relational
        ? (qEnvironmentVariableIsEmpty("MDGUI_RELATIONAL_SAMPLE") ? 12 : 44) : 19);
    int diagrams = 0;
    for (const auto& block : MarkdownFences::parse(source)) {
        if (block.language.compare("mermaid", Qt::CaseInsensitive) == 0) { ++diagrams; }
    }
    QString error;
    using Format = ExportService::Format;
    const auto format = suffix == "html" ? Format::Html : suffix == "odt" ? Format::Odt
        : suffix == "epub" ? Format::Epub : suffix == "fb2" ? Format::Fb2 : Format::Pdf;
    QVERIFY2(service.start(source, {}, path, format, {}, &error), qPrintable(error));
    QVERIFY(finished.wait(dependencies || relational ? 120000 : 60000));
    QVERIFY2(finished.first().first().toBool(), qPrintable(finished.first().at(1).toString()));
    const auto bytes = read(path);
    QVERIFY(!bytes.isEmpty());
    const QString output = qEnvironmentVariable("MDGUI_UI_ARTIFACT_DIR");
    if (!output.isEmpty()) {
        QVERIFY(QDir().mkpath(output));
        const QString copy = output + (relational ? "/relational-export."
            : dependencies ? "/dependencies-export." : "/math-export.") + suffix;
        if (!QFile::exists(copy)) { QVERIFY(QFile::copy(path, copy)); }
    }
    QList<QByteArray> images;
    if (suffix == "html") {
        QCOMPARE(bytes.count("data:image/png;base64,"), expectedImages);
        QCOMPARE(bytes.count("vertical-align:middle"), expectedImages);
        auto widths = QRegularExpression("<img[^>]*\\bwidth(?:=|:)").globalMatch(QString::fromUtf8(bytes));
        int count = 0;
        while (widths.hasNext()) { widths.next(); ++count; }
        QCOMPARE(count, expectedImages);
        auto pngs = QRegularExpression("data:image/png;base64,([A-Za-z0-9+/=]+)")
            .globalMatch(QString::fromUtf8(bytes));
        while (pngs.hasNext()) { images.append(QByteArray::fromBase64(pngs.next().captured(1).toLatin1())); }
    } else if (suffix == "fb2") {
        QXmlStreamReader xml(bytes);
        int references = 0, binaries = 0;
        while (!xml.atEnd()) {
            xml.readNext();
            if (xml.isStartElement() && xml.name() == QStringLiteral("image")) { ++references; }
            if (xml.isStartElement() && xml.name() == QStringLiteral("binary")) {
                ++binaries;
                images.append(QByteArray::fromBase64(xml.readElementText().toLatin1()));
            }
        }
        QVERIFY(!xml.hasError());
        QVERIFY(references >= expectedImages + diagrams);
        QCOMPARE(references, binaries);
    } else if (suffix == "odt") {
        QVERIFY(entry(path, "content.xml").count("draw:image") >= expectedImages + diagrams);
        images = zipPngs(path);
    } else if (suffix == "epub") {
        QVERIFY(entry(path, "EPUB/content.opf").count("image/png") >= expectedImages + diagrams);
        images = zipPngs(path);
    } else {
        QProcess process;
        process.start("pdfimages", {"-list", path});
        QVERIFY(process.waitForFinished(10000));
        QCOMPARE(process.exitCode(), 0);
        const auto listing = process.readAllStandardOutput();
        QVERIFY(listing.contains("image"));
        QVERIFY(listing.count('\n') >= expectedImages + diagrams + 2);
        process.start("pdfimages", {"-png", path, directory.filePath("pdf-image")});
        QVERIFY(process.waitForFinished(10000));
        QCOMPARE(process.exitCode(), 0);
        for (const auto& name : QDir(directory.path()).entryList({"pdf-image-*.png"}, QDir::Files)) {
            images.append(read(directory.filePath(name)));
        }
    }
    QSet<QByteArray> actualImages;
    for (const auto& png : images) {
        const QImage image = QImage::fromData(png);
        QVERIFY(!image.isNull());
        actualImages.insert(imageKey(image));
    }
    // Count formula rasters independently of Mermaid pagination or SVG embedding.
    const bool reflowable = suffix == "epub" || suffix == "fb2";
    const qreal maximumWidthMm = reflowable ? 640.0 / 96 * 25.4 : 160;
    for (const auto& expression : MarkdownMath::parse(source)) {
        const auto rendered = MathRenderer::render(expression.tex, expression.display, 16,
            Qt::black, 300.0 / 96, maximumWidthMm / 25.4 * 96);
        QVERIFY2(rendered.error.isEmpty(), qPrintable(rendered.error));
        QImage expected(rendered.image.size(), QImage::Format_RGB32);
        expected.fill(Qt::white);
        QPainter painter(&expected);
        painter.drawImage(0, 0, rendered.image);
        painter.end();
        QVERIFY2(actualImages.contains(imageKey(expected)), qPrintable(expression.tex));
    }
}

void MathTests::preservesTarget()
{
    QTemporaryDir directory;
    const QString path = directory.filePath("existing.html");
    QFile target(path);
    QVERIFY(target.open(QIODevice::WriteOnly));
    target.write("previous result");
    target.close();
    ExportOptions options;
    options.overwrite = true;
    ExportService service(nullptr, QStringLiteral(MDGUI_FAKE_CONVERTER));
    QSignalSpy finished(&service, &ExportService::finished);
    QVERIFY(service.start("$\\input{private}$", {}, path, ExportService::Format::Html, options));
    QVERIFY(finished.wait(10000));
    QVERIFY(!finished.first().first().toBool());
    QCOMPARE(read(path), QByteArray("previous result"));
}

QTEST_MAIN(MathTests)
#include "math_tests.moc"
