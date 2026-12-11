#include "diagnostics/pandoc_checks.h"
#include <QFile>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QDir>
#include <QTest>

class PandocChecksTests : public QObject {
    Q_OBJECT
private slots:
    void formatsAndFlags();
    void templates();
    void failedQueriesAreNotSupported();
    void realPandoc();
    void realTemplateConflict();
};
void PandocChecksTests::formatsAndFlags()
{
    const auto requests = PandocChecks::requests("pandoc");
    QCOMPARE(requests.size(), 4);
    QList<ToolResult> results = {{requests[0], "ok", "gfm\njson\n", true},
        {requests[1], "ok", "html5\nodt\nepub3\nfb2\nlatex\njson\nwarning: typst is unavailable", true},
        {requests[2], "ok", "--lua-filter=FILE --pdf-engine=PROGRAM --embed-resources[=true|false] --mathml-custom", true}};
    const auto report = PandocChecks::summary(results);
    QVERIFY(report.contains("Выход html5: заявлен"));
    QVERIFY(report.contains("Выход typst: не заявлен"));
    QVERIFY(report.contains("--embed-resources: заявлена"));
    QVERIFY(report.contains("--mathml: не подтверждена"));
}
void PandocChecksTests::templates()
{
    const auto spec = PandocChecks::requests("pandoc").last();
    const QString body = "\\begin{document}\n\\pandocbounded{\\includegraphics{x}}\n\\end{document}";
    const auto report = [&](const QString& latex) { return PandocChecks::summary({{spec,"ok",latex,true}}); };
    QVERIFY(report(body).contains("возможный конфликт"));
    QVERIFY(report("\\newcommand*\\pandocbounded[1]{#1}\n" + body).contains("конфликт \\pandocbounded не обнаружен"));
    QVERIFY(report("\\newcommand{\\pandocbounded}[1]{#1}\n" + body).contains("конфликт \\pandocbounded не обнаружен"));
    QVERIFY(report("\\begin{document}\n\\includegraphics{x}").contains("конфликт \\pandocbounded не обнаружен"));
    QVERIFY(report("unrelated output").contains("структура образца не найдена"));
    QVERIFY(report(body).contains("SHA-256"));
}
void PandocChecksTests::failedQueriesAreNotSupported()
{
    QList<ToolResult> results;
    for (const auto& spec : PandocChecks::requests("/invalid")) { results.append({spec,"timeout","latex\ntypst",false}); }
    const auto report = PandocChecks::summary(results);
    QVERIFY(report.contains("не подтверждено"));
    QVERIFY(!report.contains("Выход typst: заявлен"));
}
void PandocChecksTests::realPandoc()
{
    const auto program = QStandardPaths::findExecutable("pandoc");
    if (program.isEmpty()) { QSKIP("Requires Pandoc"); }
    ToolProbe probe(PandocChecks::requests(program));
    QSignalSpy finished(&probe, &ToolProbe::completed); probe.start();
    QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 15000);
    QCOMPARE(probe.results().size(), 4);
    for (const auto& result : probe.results()) { QVERIFY2(result.success, qPrintable(result.status)); }
    const auto report = PandocChecks::summary(probe.results());
    QVERIFY(report.contains("Вход gfm: заявлен"));
    QVERIFY(report.contains("Выход html5: заявлен"));
    QVERIFY(!report.contains("структура образца не найдена"));
    const auto output = qEnvironmentVariable("MDGUI_PANDOC_CHECK_REPORT");
    if (!output.isEmpty()) { QFile file(output); QVERIFY(file.open(QIODevice::WriteOnly)); file.write(report.toUtf8()); }
}
void PandocChecksTests::realTemplateConflict()
{
    const auto program = QStandardPaths::findExecutable("pandoc");
    if (program.isEmpty()) { QSKIP("Requires Pandoc"); }
    auto spec = PandocChecks::requests(program).last();
    ToolProbe baseline({spec}); QSignalSpy checked(&baseline, &ToolProbe::completed); baseline.start();
    QTRY_COMPARE_WITH_TIMEOUT(checked.count(), 1, 10000);
    QVERIFY(baseline.results()[0].success);
    if (!baseline.results()[0].output.contains("\\pandocbounded{")) {
        QSKIP("This writer does not use pandocbounded");
    }
    QTemporaryDir dir;
    QVERIFY(QDir().mkpath(dir.filePath("templates")));
    QFile file(dir.filePath("templates/default.latex")); QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("\\documentclass{article}\n\\usepackage{graphicx}\n\\begin{document}\n$body$\n\\end{document}\n");
    file.close();
    spec.arguments.append("--data-dir=" + dir.path());
    ToolProbe probe({spec}); QSignalSpy finished(&probe, &ToolProbe::completed); probe.start();
    QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 10000);
    QVERIFY2(probe.results()[0].success, qPrintable(probe.results()[0].status));
    QVERIFY(PandocChecks::summary(probe.results()).contains("возможный конфликт"));
}
QTEST_GUILESS_MAIN(PandocChecksTests)
#include "pandoc_checks_tests.moc"
