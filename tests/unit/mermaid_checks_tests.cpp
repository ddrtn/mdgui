#include "diagnostics/mermaid_checks.h"
#include "preview/mermaid_renderer.h"
#include <QSignalSpy>
#include <QTest>
#include <QImage>
#include <QPainter>
#include <QSvgRenderer>

class MermaidChecksTests : public QObject {
    Q_OBJECT
private slots:
    void svgBoundary();
    void processSample();
    void realRenderer();
};
void MermaidChecksTests::svgBoundary()
{
    const QByteArray good = "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 100 50\"><rect width=\"100\" height=\"50\" fill=\"red\"/></svg>";
    QVERIFY2(MermaidChecks::svgError(good).isEmpty(), qPrintable(MermaidChecks::svgError(good)));
    for (const auto& bad : {QByteArray("not svg"), QByteArray("<svg>"),
        QByteArray("<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"100\" height=\"50\"/>"),
        QByteArray("<svg><script>alert(1)</script></svg>"),
        QByteArray("<!DOCTYPE svg [<!ENTITY x 'test'>]><svg/>"),
        QByteArray("<svg><image href=\"file:///tmp/image.png\"/></svg>"),
        QByteArray("<svg><rect width=\"50\" height=\"50\" onclick=\"bad()\"/></svg>"),
        QByteArray("<svg viewBox=\"0 0 100000 100000\"><rect width=\"100\" height=\"50\"/></svg>")}) {
        QVERIFY2(!MermaidChecks::svgError(bad).isEmpty(), bad.constData());
    }
}
void MermaidChecksTests::processSample()
{
    auto spec = MermaidChecks::request(QStringLiteral(MDGUI_FAKE_MERMAID));
    QVERIFY(spec.input.contains(QStringLiteral("Проверка").toUtf8()));
    ToolProbe probe({spec}); QSignalSpy done(&probe, &ToolProbe::completed); probe.start();
    QTRY_COMPARE_WITH_TIMEOUT(done.count(), 1, 10000);
    QVERIFY2(probe.results()[0].success, qPrintable(probe.results()[0].status));
    QVERIFY(MermaidChecks::summary(probe.results()).contains("отрисован Qt"));
    auto bad = spec; bad.program = QStringLiteral(MDGUI_TOOL_FIXTURE); // Version-like text is not SVG.
    ToolProbe wrong({bad}); QSignalSpy rejected(&wrong, &ToolProbe::completed); wrong.start();
    QTRY_COMPARE_WITH_TIMEOUT(rejected.count(), 1, 10000);
    QVERIFY(!wrong.results()[0].success);
    QVERIFY(MermaidChecks::summary(wrong.results()).contains("не подтверждено"));
}
void MermaidChecksTests::realRenderer()
{
    const auto program = MermaidRenderer::findProgram();
    if (program.isEmpty()) { QSKIP("Requires native mmdr"); }
    ToolProbe probe({MermaidChecks::request(program)}); QSignalSpy done(&probe, &ToolProbe::completed); probe.start();
    QTRY_COMPARE_WITH_TIMEOUT(done.count(), 1, 10000);
    QVERIFY2(probe.results()[0].success, qPrintable(probe.results()[0].status + "\n" + probe.results()[0].diagnostics));
    const auto output = qEnvironmentVariable("MDGUI_MERMAID_SAMPLE_IMAGE");
    if (!output.isEmpty()) {
        QSvgRenderer renderer(probe.results()[0].output.toUtf8());
        QImage image(renderer.defaultSize().scaled(QSize(600, 600), Qt::KeepAspectRatio), QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        { QPainter painter(&image); renderer.render(&painter); }
        QVERIFY(image.save(output));
    }
}
QTEST_MAIN(MermaidChecksTests)
#include "mermaid_checks_tests.moc"
