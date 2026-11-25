#include "document/markdown_math.h"
#include "preview/math_renderer.h"

#include <QDir>
#include <QFile>
#include <QPainter>
#include <QTest>
#include <QtMath>
#include <future>
#include <limits>

class VectorMathTests : public QObject {
    Q_OBJECT
private slots:
    void replayMatchesRaster_data();
    void replayMatchesRaster();
    void rejectsInvalidInput_data();
    void rejectsInvalidInput();
    void cancelledRecordingPublishesNothing();
    void mixedRendering();
};

void VectorMathTests::replayMatchesRaster_data()
{
    QTest::addColumn<QString>("source");
    QTest::addColumn<bool>("display");
    QTest::addColumn<qreal>("maximumWidth");
    QFile file(QDir(qEnvironmentVariable("MDGUI_MATH_FIXTURE_DIR", QStringLiteral(MDGUI_FIXTURE_DIR)))
                   .filePath(QStringLiteral("math-vector.md")));
    QVERIFY(file.open(QIODevice::ReadOnly));
    const auto expressions = MarkdownMath::parse(QString::fromUtf8(file.readAll()));
    QCOMPARE(expressions.size(), 7);
    for (qsizetype index = 0; index < expressions.size(); ++index) {
        for (const int width : {640, 220}) {
            const auto name = QByteArray::number(index + 1) + '-' + QByteArray::number(width);
            QTest::newRow(name.constData()) << expressions[index].tex
                << expressions[index].display << qreal(width);
        }
    }
}

void VectorMathTests::replayMatchesRaster()
{
    QFETCH(QString, source);
    QFETCH(bool, display);
    QFETCH(qreal, maximumWidth);
    const auto raster = MathRenderer::render(source, display, 24, Qt::black, 4, maximumWidth);
    const auto vector = MathRenderer::renderVector(source, display, 24, Qt::black, maximumWidth);
    QVERIFY2(raster.error.isEmpty(), qPrintable(raster.error));
    QVERIFY2(vector.error.isEmpty(), qPrintable(vector.error));
    QVERIFY(!vector.picture.isNull());
    QCOMPARE(vector.size, raster.size);
    QCOMPARE(vector.descent, raster.descent);
    QVERIFY(vector.descent > 0 && vector.descent < vector.size.height());
    QImage image(raster.image.size(), QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::TextAntialiasing);
    painter.scale(4, 4);
    painter.drawPicture(QPointF(), vector.picture);
    QVERIFY(painter.end());
    qint64 error = 0;
    qint64 ink = 0;
    qint64 sharedInk = 0;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const int a = qAlpha(image.pixel(x, y));
            const int b = qAlpha(raster.image.pixel(x, y));
            error += qAbs(a - b);
            if (a > 32 || b > 32) { ++ink; }
            if (a > 32 && b > 32) { ++sharedInk; }
        }
    }
    QVERIFY(ink > 100);
    // Recording may quantize transforms. Allow antialiasing differences, not
    // missing glyphs, shifted indices or a changed scale/baseline.
    QVERIFY2(double(sharedInk) / double(ink) > 0.99, "Recorded glyph placement changed");
    QVERIFY2(double(error) / (image.width() * image.height()) < 0.5,
             "Recorded glyphs differ from direct raster rendering");
}

void VectorMathTests::rejectsInvalidInput_data()
{
    QTest::addColumn<QString>("source");
    QTest::addColumn<qreal>("fontSize");
    QTest::addColumn<qreal>("width");
    QTest::newRow("empty") << QString() << qreal(24) << qreal(640);
    QTest::newRow("unknown") << QStringLiteral("\\unknown{x}") << qreal(24) << qreal(640);
    QTest::newRow("resource") << QStringLiteral("\\input{private}") << qreal(24) << qreal(640);
    QTest::newRow("unclosed") << QStringLiteral("\\frac{a}{b") << qreal(24) << qreal(640);
    QTest::newRow("too-long") << QString(4097, QLatin1Char('x')) << qreal(24) << qreal(640);
    QTest::newRow("font-size") << QStringLiteral("x") << qreal(4) << qreal(640);
    QTest::newRow("nonfinite") << QStringLiteral("x")
        << std::numeric_limits<qreal>::quiet_NaN() << qreal(640);
    QTest::newRow("too-narrow") << QStringLiteral("x+y+z") << qreal(24) << qreal(1);
}

void VectorMathTests::rejectsInvalidInput()
{
    QFETCH(QString, source);
    QFETCH(qreal, fontSize);
    QFETCH(qreal, width);
    const auto result = MathRenderer::renderVector(source, false, fontSize, Qt::black, width);
    QVERIFY(!result.error.isEmpty());
    QVERIFY(result.picture.isNull());
    QVERIFY(result.size.isEmpty());
    QCOMPARE(result.descent, 0);
}

void VectorMathTests::cancelledRecordingPublishesNothing()
{
    int checks = 0;
    const auto result = MathRenderer::renderVector(QStringLiteral("\\frac{x^2}{y_1}"),
        true, 24, Qt::black, 640, [&] { return ++checks >= 2; });
    QVERIFY(checks >= 2);
    QVERIFY(result.error.contains(QStringLiteral("отменено")));
    QVERIFY(result.picture.isNull());
    QVERIFY(result.size.isEmpty());
    const auto next = MathRenderer::renderVector(QStringLiteral("x_1"), false, 24, Qt::black);
    QVERIFY2(next.error.isEmpty(), qPrintable(next.error));
    QVERIFY(!next.picture.isNull());
}

void VectorMathTests::mixedRendering()
{
    const QString source = QStringLiteral("\\pi_{\\text{КодОбучения}}(R)");
    auto vector = std::async(std::launch::async, [source] {
        return MathRenderer::renderVector(source, true, 24, Qt::black);
    });
    const auto raster = MathRenderer::render(source, true, 24, Qt::black);
    const auto recorded = vector.get();
    QVERIFY2(raster.error.isEmpty(), qPrintable(raster.error));
    QVERIFY2(recorded.error.isEmpty(), qPrintable(recorded.error));
    QCOMPARE(recorded.size, raster.size);
    QCOMPARE(recorded.descent, raster.descent);
}

QTEST_MAIN(VectorMathTests)
#include "vector_math_tests.moc"
