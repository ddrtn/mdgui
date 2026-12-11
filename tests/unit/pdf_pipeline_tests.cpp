#include "app/dependency_dialog.h"
#include "diagnostics/pdf_checks.h"
#include "diagnostics/pandoc_checks.h"
#include "export/export_service.h"
#include <QApplication>
#include <QClipboard>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

class PdfPipelineTests : public QObject {
    Q_OBJECT
private slots:
    void protocol_data();
    void protocol();
    void failuresAndContinuation();
    void cancelTree_data();
    void cancelTree();
    void dialogReport();
    void realExport_data();
    void realExport();
    void realTypstResources();
    void realTemplateConflict();
};
namespace {
QString copyProgram(const QString& directory, const QString& source, const QString& name)
{
    const auto path = QDir(directory).filePath(name
#ifdef Q_OS_WIN
        + ".exe"
#endif
    );
    return QFile::copy(source, path) ? path : QString();
}
QJsonObject receipt(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}
}
void PdfPipelineTests::protocol_data()
{
    QTest::addColumn<QString>("engine");
    QTest::newRow("xelatex") << QString("xelatex");
    QTest::newRow("typst") << QString("typst");
}
void PdfPipelineTests::protocol()
{
    QFETCH(QString, engine);
    QTemporaryDir directory; QVERIFY(directory.isValid());
    const auto folder = directory.filePath(QStringLiteral("Папка с пробелами")); QVERIFY(QDir().mkpath(folder));
    const auto pandoc = copyProgram(folder, QStringLiteral(MDGUI_PIPELINE_FIXTURE), "pandoc");
    const auto pdf = copyProgram(folder, QStringLiteral(MDGUI_PDF_FIXTURE), engine);
    QVERIFY(!pandoc.isEmpty()); QVERIFY(!pdf.isEmpty());
    const auto path = directory.filePath("receipt.json");
    qputenv("MDGUI_TEST_PIPELINE_RECEIPT", path.toUtf8());
    const auto restore = qScopeGuard([] { qunsetenv("MDGUI_TEST_PIPELINE_RECEIPT"); });
    ToolProbe probe({PdfChecks::pipelineRequest(pandoc, pdf)}); QSignalSpy done(&probe, &ToolProbe::completed); probe.start();
    QTRY_COMPARE_WITH_TIMEOUT(done.count(), 1, 15000);
    const auto result = probe.results().first();
    QVERIFY2(result.success, qPrintable(result.status + "\n" + result.output));
    QVERIFY(result.artifact.startsWith("%PDF-"));
    QVERIFY(PdfChecks::pipelineSummary(probe.results()).contains("SHA-256 PDF связки:"));
    QVERIFY(PandocChecks::summary(probe.results()).isEmpty());
    const auto data = receipt(path); QVERIFY(!data.isEmpty());
    QStringList args;
    for (const auto& value : data["arguments"].toArray()) { args.append(value.toString()); }
    QVERIFY(args.contains("--pdf-engine=" + (engine == "typst" ? QString("typst") : pdf)));
    QCOMPARE(data["resolvedEngine"].toString(), pdf);
    QVERIFY(args.contains("--variable=mainfont:DejaVu Serif"));
    QVERIFY(args.contains(engine == "typst" ? "--variable=codefont:DejaVu Sans Mono" : "--variable=monofont:DejaVu Sans Mono"));
    QVERIFY(data["source"].toString().contains("mdgui-diagnostic.png"));
    QVERIFY(!data["source"].toString().contains("$a^2")); // The real preparation replaced math.
    const auto temporary = data["directory"].toString(); QVERIFY(!temporary.isEmpty());
    QVERIFY(!QDir(temporary).exists());
    QVERIFY(!QFile::exists(directory.filePath("sample.pdf")));
}
void PdfPipelineTests::failuresAndContinuation()
{
    QTemporaryDir directory;
    const auto engine = copyProgram(directory.path(), QStringLiteral(MDGUI_PDF_FIXTURE), "xelatex"); QVERIFY(!engine.isEmpty());
    const auto spec = PdfChecks::pipelineRequest(QStringLiteral(MDGUI_PIPELINE_FIXTURE), engine);
    const auto restore = qScopeGuard([] { qunsetenv("MDGUI_TEST_PIPELINE_MODE"); });
    for (const auto& mode : {"fail", "no-file", "bad", "large", "large-log"}) {
        qputenv("MDGUI_TEST_PIPELINE_MODE", mode);
        ToolProbe probe({spec}); QSignalSpy done(&probe, &ToolProbe::completed); probe.start();
        QTRY_COMPARE_WITH_TIMEOUT(done.count(), 1, 10000);
        const auto result = probe.results().first();
        QVERIFY2(!result.success, mode); QVERIFY(result.artifact.isEmpty());
        QVERIFY(result.output.toUtf8().size() <= 128 * 1024 + 3); // Possible final UTF-8 replacement character.
        if (QString(mode) == "fail") { QVERIFY(result.output.contains("pandocbounded")); }
        if (QString(mode) == "large-log") { QVERIFY(result.diagnostics.contains("усечён")); }
    }
    qunsetenv("MDGUI_TEST_PIPELINE_MODE");
    auto missing = spec; missing.pdfEngine.clear(); auto wrong = spec; wrong.pdfEngine = QStringLiteral(MDGUI_PIPELINE_FIXTURE);
    auto absentPandoc = spec; absentPandoc.program.clear();
    ToolProbe continuation({missing, wrong, absentPandoc, spec, spec}); QSignalSpy done(&continuation, &ToolProbe::completed); continuation.start();
    QTRY_COMPARE_WITH_TIMEOUT(done.count(), 1, 15000);
    QCOMPARE(continuation.results().size(), 5);
    for (int i = 0; i < 3; ++i) { QVERIFY(!continuation.results()[i].success); }
    QVERIFY(continuation.results()[3].success);
    QVERIFY(continuation.results().last().success);
}
void PdfPipelineTests::cancelTree_data()
{
    QTest::addColumn<bool>("close");
    QTest::newRow("timeout") << false;
    QTest::newRow("close") << true;
}
void PdfPipelineTests::cancelTree()
{
    QFETCH(bool, close);
    QTemporaryDir directory;
    const auto engine = copyProgram(directory.path(), QStringLiteral(MDGUI_PDF_FIXTURE), "typst"); QVERIFY(!engine.isEmpty());
    const auto path = directory.filePath("receipt.json");
    qputenv("MDGUI_TEST_PIPELINE_RECEIPT", path.toUtf8()); qputenv("MDGUI_TEST_PIPELINE_MODE", "wait");
    const auto restore = qScopeGuard([] { qunsetenv("MDGUI_TEST_PIPELINE_RECEIPT"); qunsetenv("MDGUI_TEST_PIPELINE_MODE"); });
    auto spec = PdfChecks::pipelineRequest(QStringLiteral(MDGUI_PIPELINE_FIXTURE), engine);
    spec.timeoutMs = close ? 15000 : 1500;
    auto* probe = new ToolProbe({spec}); QSignalSpy done(probe, &ToolProbe::completed); probe->start();
    QTRY_VERIFY_WITH_TIMEOUT(QFileInfo(path + ".heartbeat").size() > 0, 10000);
    if (close) { QElapsedTimer timer; timer.start(); delete probe; QVERIFY(timer.elapsed() < 2500); }
    else {
        QTRY_COMPARE_WITH_TIMEOUT(done.count(), 1, 10000);
        QVERIFY(!probe->results().first().success); QVERIFY(probe->results().first().status.contains("время ожидания"));
        delete probe;
    }
    const auto size = QFileInfo(path + ".heartbeat").size(); QTest::qWait(250);
    QCOMPARE(QFileInfo(path + ".heartbeat").size(), size);
    const auto folder = receipt(path)["directory"].toString(); QVERIFY(!folder.isEmpty()); QVERIFY(!QDir(folder).exists());
}
void PdfPipelineTests::dialogReport()
{
    QTemporaryDir directory;
    const auto engine = copyProgram(directory.path(), QStringLiteral(MDGUI_PDF_FIXTURE), "typst"); QVERIFY(!engine.isEmpty());
    const auto spec = PdfChecks::pipelineRequest(QStringLiteral(MDGUI_PIPELINE_FIXTURE), engine);
    auto* dialog = new DependencyDialog({spec}, "PDF pipeline fixture"); dialog->show();
    auto* report = dialog->findChild<QPlainTextEdit*>("dependencyReport"); QVERIFY(report);
    QTRY_VERIFY_WITH_TIMEOUT(report->toPlainText().contains("Проверка завершена"), 10000);
    QVERIFY(report->toPlainText().contains("SHA-256 PDF связки:")); QVERIFY(!report->toPlainText().contains("%PDF-"));
    QVERIFY(report->toPlainText().contains("пользовательские профили"));
    dialog->findChild<QPushButton*>("copyDependencyReport")->click();
    QCOMPARE(QApplication::clipboard()->text(), report->toPlainText());
    const auto screenshot = qEnvironmentVariable("MDGUI_PDF_PIPELINE_SCREENSHOT");
    if (!screenshot.isEmpty()) { QVERIFY(dialog->grab().save(screenshot)); }
    auto missing = spec; missing.pdfEngine.clear(); dialog->restart({missing}, "missing engine");
    QTRY_VERIFY_WITH_TIMEOUT(report->toPlainText().contains("Проверка завершена"), 5000);
    QVERIFY(!report->toPlainText().contains("SHA-256 PDF связки:"));
    dialog->close(); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}
void PdfPipelineTests::realExport_data() { protocol_data(); }
void PdfPipelineTests::realExport()
{
    QFETCH(QString, engine);
    const auto pandoc = QStandardPaths::findExecutable("pandoc"); const auto pdf = QStandardPaths::findExecutable(engine);
    if (pandoc.isEmpty() || pdf.isEmpty()) { QSKIP("Requires native Pandoc and selected PDF engine"); }
    ToolProbe probe({PdfChecks::pipelineRequest(pandoc, pdf)}); QSignalSpy done(&probe, &ToolProbe::completed); probe.start();
    QTRY_COMPARE_WITH_TIMEOUT(done.count(), 1, 25000);
    const auto result = probe.results().first(); QVERIFY2(result.success, qPrintable(result.status + "\n" + result.output));
    const auto path = qEnvironmentVariable("MDGUI_PDF_SAMPLE_DIR");
    if (!path.isEmpty()) {
        QFile file(QDir(path).filePath("pipeline-" + engine + ".pdf")); QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(result.artifact), result.artifact.size());
    }
}
void PdfPipelineTests::realTypstResources()
{
    const auto pandoc = QStandardPaths::findExecutable("pandoc"); const auto engine = QStandardPaths::findExecutable("typst");
    if (pandoc.isEmpty() || engine.isEmpty()) { QSKIP("Requires native Pandoc and Typst"); }
    QTemporaryDir directory;
    const auto source = directory.filePath(QStringLiteral("Документы с пробелами"));
    const auto output = directory.filePath(QStringLiteral("Сборка PDF"));
    QVERIFY(QDir().mkpath(source)); QVERIFY(QDir().mkpath(output));
    QVERIFY(PdfChecks::preparePipeline(source).isEmpty());
    const auto entries = QDir(source).entryList();
    const auto permissions = QFile::permissions(source);
    const auto restore = qScopeGuard([&] { QFile::setPermissions(source, permissions); });
#ifndef Q_OS_WIN
    QVERIFY(QFile::setPermissions(source, QFile::ReadOwner | QFile::ExeOwner));
#endif
    const auto environment = qgetenv("PATH");
    ExportService exporter(nullptr, pandoc, engine); QSignalSpy finished(&exporter, &ExportService::finished);
    QString error;
    const auto target = QDir(output).filePath(QStringLiteral("Результат.pdf"));
    QVERIFY2(exporter.start(PdfChecks::pipelineSource(), QDir(source).filePath("source.md"),
        target, ExportService::Format::Pdf, {}, &error), qPrintable(error));
    QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 25000);
    QVERIFY2(finished.first()[0].toBool(), qPrintable(finished.first()[1].toString()));
    QCOMPARE(QDir(source).entryList(), entries); QCOMPARE(qgetenv("PATH"), environment);
    QFile pdf(target); QVERIFY(pdf.open(QIODevice::ReadOnly)); QVERIFY(pdf.read(5) == "%PDF-"); pdf.close();
    const auto artifacts = qEnvironmentVariable("MDGUI_PDF_SAMPLE_DIR");
    if (!artifacts.isEmpty()) {
        QFile artifact(QDir(artifacts).filePath("typst-unicode-resources.pdf"));
        QVERIFY(pdf.open(QIODevice::ReadOnly)); QVERIFY(artifact.open(QIODevice::WriteOnly));
        QCOMPARE(artifact.write(pdf.readAll()), pdf.size());
    }
}
void PdfPipelineTests::realTemplateConflict()
{
    const auto pandoc = QStandardPaths::findExecutable("pandoc"); const auto engine = QStandardPaths::findExecutable("xelatex");
    if (pandoc.isEmpty() || engine.isEmpty()) { QSKIP("Requires native Pandoc and XeLaTeX"); }
    QTemporaryDir directory; QVERIFY(QDir().mkpath(directory.filePath("pandoc/templates")));
    QFile file(directory.filePath("pandoc/templates/default.latex")); QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("\\documentclass{article}\n\\begin{document}\n"
        "\\errmessage{MDGUI diagnostic template mismatch}\n$body$\n\\end{document}\n"); file.close();
    const auto previous = qgetenv("XDG_DATA_HOME"); const bool existed = qEnvironmentVariableIsSet("XDG_DATA_HOME");
    const auto restore = qScopeGuard([&] { if (existed) { qputenv("XDG_DATA_HOME", previous); } else { qunsetenv("XDG_DATA_HOME"); } });
    qputenv("XDG_DATA_HOME", directory.path().toUtf8());
    ToolProbe probe({PdfChecks::pipelineRequest(pandoc, engine)}); QSignalSpy done(&probe, &ToolProbe::completed); probe.start();
    QTRY_COMPARE_WITH_TIMEOUT(done.count(), 1, 25000);
    const auto result = probe.results().first(); QVERIFY(!result.success); QVERIFY(result.artifact.isEmpty());
    QVERIFY2(result.output.contains("MDGUI diagnostic template mismatch"), qPrintable(result.output));
}
QTEST_MAIN(PdfPipelineTests)
#include "pdf_pipeline_tests.moc"
