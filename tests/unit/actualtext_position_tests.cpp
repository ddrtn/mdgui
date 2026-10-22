#include <QDir>
#include <QFile>
#include <QFontDatabase>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QtNumeric>

#include <cmath>
#include <limits>

namespace {
struct Result {
    int code = -1;
    QByteArray output;
    QByteArray error;
};

Result run(const QString& tool, const QStringList& arguments, const QString& directory = {})
{
    QProcess process;
    if (!directory.isEmpty()) { process.setWorkingDirectory(directory); }
    process.start(QStandardPaths::findExecutable(tool), arguments);
    if (!process.waitForStarted(5000)) { return {}; }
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

QStringList paintedGlyphs(const QByteArray& trace)
{
    // This deliberately reads only our fixed ASCII fixture's MuPDF trace,
    // not arbitrary PDF/XML. ActualText debug attributes are not valid XML
    // when the text contains quotes. Ignore that metadata, never native glyphs.
    QString page;
    QString paint;
    QString span;
    QStringList result;
    const QRegularExpression subset(QStringLiteral("font=\"[A-Z]{6}\\+"));
    for (const auto& raw : QString::fromUtf8(trace).split(u'\n')) {
        const QString line = raw.trimmed();
        if (line.startsWith("<page ")) { page = line; }
        else if (line.startsWith("<fill_text ")) { paint = line; }
        else if (line.startsWith("<span ")) {
            span = line;
            span.replace(subset, QStringLiteral("font=\""));
        } else if (line.startsWith("<g ")) {
            if (page.isEmpty() || paint.isEmpty() || span.isEmpty()) { return {}; }
            result.append(page + paint + span + line);
        } else if (line.startsWith("<stroke_text ") || line.startsWith("<clip_text ")) {
            return {}; // A different fixture/trace contract needs explicit handling.
        }
    }
    return result;
}

double coordinate(const QString& glyph, const QString& name)
{
    const QRegularExpression expression(u' ' + name + QStringLiteral("=\"([^\"]+)\""));
    const auto match = expression.match(glyph);
    bool valid = false;
    const double value = match.captured(1).toDouble(&valid);
    return valid ? value : qQNaN();
}
} // namespace

class ActualTextPositionTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void metrics();
    void driver_data();
    void driver();

private:
    QTemporaryDir m_directory;
    QString m_root;
    QByteArray m_source;
    QStringList m_metrics;
    QList<QList<qint64>> m_prefixes;
};

void ActualTextPositionTests::initTestCase()
{
    for (const QString& tool : {"xelatex", "xdvipdfmx", "mutool", "pdftotext"}) {
        if (QStandardPaths::findExecutable(tool).isEmpty()) { QSKIP(qPrintable(tool + " unavailable")); }
    }
    for (const QString& font : {"DejaVu Serif", "DejaVu Sans Mono"}) {
        if (!QFontDatabase::families().contains(font)) { QSKIP(qPrintable(font + " unavailable")); }
    }
    m_root = QDir(qEnvironmentVariable("MDGUI_ACTUALTEXT_POSITION_ARTIFACTS", m_directory.path()))
                 .absolutePath();
    QVERIFY(QDir(m_root).exists());
    m_source = readBytes(MDGUI_POSITION_FIXTURE);
    QVERIFY(!m_source.isEmpty());
    const QString fixture = QDir(m_root).filePath("probe.tex");
    QVERIFY(!QFile::exists(fixture));
    QVERIFY(QFile::copy(MDGUI_POSITION_FIXTURE, fixture));
    for (int mode = 0; mode < 3; ++mode) {
        const QString job = QStringLiteral("mode-%1").arg(mode);
        QVERIFY(!QFile::exists(QDir(m_root).filePath(job + ".xdv")));
        const auto result = run("xelatex", {"-no-pdf", "-halt-on-error",
            "-interaction=nonstopmode", "-jobname=" + job, "-output-directory=" + m_root,
            QStringLiteral("\\def\\ProbeMode{%1}\\input{probe.tex}").arg(mode)}, m_root);
        QVERIFY2(result.code == 0, (result.output + result.error).constData());
        const QRegularExpression expression(QStringLiteral("MDGUI-PROBE-METRICS=([^\\r\\n]+)"));
        const auto match = expression.match(QString::fromUtf8(result.output));
        QVERIFY(match.hasMatch());
        m_metrics.append(match.captured(1));
        const QRegularExpression prefixExpression(
            QStringLiteral("MDGUI-PROBE-PREFIX=(\\d+):(\\d+)"));
        auto prefixes = prefixExpression.globalMatch(QString::fromUtf8(result.output));
        QList<qint64> measured;
        while (prefixes.hasNext()) {
            const auto prefix = prefixes.next();
            QCOMPARE(prefix.captured(1).toInt(), measured.size());
            measured.append(prefix.captured(2).toLongLong());
        }
        QCOMPARE(measured.size(), 6);
        m_prefixes.append(measured);
        QVERIFY(QFile::exists(QDir(m_root).filePath(job + ".xdv")));
    }
    QCOMPARE(readBytes(fixture), m_source);
    QCOMPARE(readBytes(MDGUI_POSITION_FIXTURE), m_source);
}

void ActualTextPositionTests::metrics()
{
    QCOMPARE(m_metrics.size(), 3);
    QCOMPARE(m_metrics.at(0), m_metrics.at(1));
    QCOMPARE(m_metrics.at(0), m_metrics.at(2));
    QCOMPARE(m_prefixes.size(), 3);
    QCOMPARE(m_prefixes.at(0), m_prefixes.at(1));
    QCOMPARE(m_prefixes.at(0), m_prefixes.at(2));
    QCOMPARE(m_prefixes.first().first(), 0);
    for (qsizetype index = 1; index < m_prefixes.first().size(); ++index) {
        QVERIFY(m_prefixes.first().at(index) > m_prefixes.first().at(index - 1));
    }
    qInfo().noquote() << "Identical TeX width/height/depth:" << m_metrics.first();
}

void ActualTextPositionTests::driver_data()
{
    QTest::addColumn<int>("digits");
    for (int digits = 2; digits <= 5; ++digits) {
        QTest::newRow(qPrintable(QStringLiteral("digits-%1").arg(digits))) << digits;
    }
}

void ActualTextPositionTests::driver()
{
    QFETCH(int, digits);
    QList<QStringList> glyphs;
    for (int mode = 0; mode < 3; ++mode) {
        const QString job = QDir(m_root).filePath(QStringLiteral("mode-%1").arg(mode));
        const QString target = job + QStringLiteral("-digits-%1.pdf").arg(digits);
        QVERIFY(!QFile::exists(target));
        const auto converted = run("xdvipdfmx", {"-d", QString::number(digits),
                                                "-o", target, job + ".xdv"});
        QVERIFY2(converted.code == 0, converted.error.constData());
        const auto trace = run("mutool", {"draw", "-F", "trace", target});
        QVERIFY2(trace.code == 0, trace.error.constData());
        glyphs.append(paintedGlyphs(trace.output));
        QVERIFY(glyphs.last().size() > 100);
        const auto text = run("pdftotext", {"-raw", "-nopgbrk", target, "-"});
        QCOMPARE(text.code, 0);
        QString compact = QString::fromUtf8(text.output);
        compact.remove(QRegularExpression(QStringLiteral("\\s+")));
        const QString expected = QStringLiteral("APP_MODE=previewjava--sourcedocument.md'quote'\"double\"");
        QCOMPARE(compact, expected.repeated(2) + u'1');
    }
    // Exact native coordinates, font, size, color, advance and glyph order.
    // No tolerance/projection is used for the matched-flush positive control.
    QCOMPARE(glyphs.at(1), glyphs.at(2));
    QCOMPARE(glyphs.at(0).size(), glyphs.at(1).size());
    const QRegularExpression positions(QStringLiteral(" [xy]=\"[^\"]+\""));
    double maxX = 0.0;
    double maxY = 0.0;
    for (qsizetype index = 0; index < glyphs.at(0).size(); ++index) {
        const auto& before = glyphs.at(0).at(index);
        const auto& after = glyphs.at(1).at(index);
        const double dx = qAbs(coordinate(before, "x") - coordinate(after, "x"));
        const double dy = qAbs(coordinate(before, "y") - coordinate(after, "y"));
        QVERIFY(qIsFinite(dx) && qIsFinite(dy));
        maxX = qMax(maxX, dx);
        maxY = qMax(maxY, dy);
        QCOMPARE(QString(before).remove(positions), QString(after).remove(positions));
    }
    // Characterize the external driver, not a requirement that its bug remain.
    // Future corrected drivers may legitimately report zero here.
    qInfo() << "Unflushed/ActualText max native coordinate delta (PDF pt):" << maxX << maxY;
    // Independent TeX reference for the first line's six word starts, not
    // the previous PDF. Prefixes were measured without touching painted nodes.
    const QList<qsizetype> starts = {0, 16, 20, 28, 39, 46};
    const double spToPdf = 72.0 / (72.27 * 65536.0);
    for (qsizetype mode = 0; mode < glyphs.size(); ++mode) {
        const auto& records = glyphs.at(mode);
        const double origin = coordinate(records.first(), "x");
        double maxError = 0.0;
        for (qsizetype word = 0; word < starts.size(); ++word) {
            const double x = coordinate(records.at(starts.at(word)), "x");
            const double expected = double(m_prefixes.at(mode).at(word)) * spToPdf;
            const double error = qAbs((x - origin) - expected);
            QVERIFY(qIsFinite(error));
            maxError = qMax(maxError, error);
            if (mode != 0) {
                // Two serialized coordinates contribute <= one decimal unit;
                // MuPDF stores coordinates as floats. Add one TeX scaled point
                // for reference arithmetic. This is an independent rounding
                // bound, not a relaxed off/on comparison (which stays exact).
                const double bound = std::pow(10.0, -digits)
                    + std::numeric_limits<float>::epsilon() * (qAbs(x) + qAbs(origin))
                    + spToPdf;
                QVERIFY2(error <= bound, qPrintable(QStringLiteral(
                    "Word %1: TeX-reference error %2 exceeds rounding bound %3")
                    .arg(word).arg(error, 0, 'g', 10).arg(bound, 0, 'g', 10)));
            }
        }
        qInfo() << "Mode" << mode << "max word-start error versus TeX (PDF pt):" << maxError;
    }
    QCOMPARE(readBytes(MDGUI_POSITION_FIXTURE), m_source);
}

QTEST_MAIN(ActualTextPositionTests)
#include "actualtext_position_tests.moc"
