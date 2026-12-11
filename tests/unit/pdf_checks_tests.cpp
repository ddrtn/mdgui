#include "diagnostics/pdf_checks.h"
#include "diagnostics/pandoc_checks.h"
#include "app/dependency_dialog.h"
#include <QApplication>
#include <QClipboard>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

class PdfChecksTests : public QObject {
    Q_OBJECT
private slots:
    void protocol_data();
    void protocol();
    void isolationAndFailures();
    void fileBoundary();
    void closeWhileRunning();
    void dialogReport();
    void realEngines_data();
    void realEngines();
};
namespace {
QString copyEngine(const QString& directory, const QString& name)
{
    const auto path = QDir(directory).filePath(name
#ifdef Q_OS_WIN
        + ".exe"
#endif
    );
    if (!QFile::copy(QStringLiteral(MDGUI_PDF_FIXTURE), path)) { return {}; }
    return path;
}
}
void PdfChecksTests::protocol_data()
{
    QTest::addColumn<QString>("engine");
    QTest::newRow("xelatex") << QString("xelatex");
    QTest::newRow("typst") << QString("typst");
}
void PdfChecksTests::protocol()
{
    QFETCH(QString, engine);
    QTemporaryDir directory; QVERIFY(directory.isValid());
    QVERIFY(QDir(directory.path()).mkdir(QStringLiteral("Папка с пробелами")));
    const auto program = copyEngine(directory.filePath(QStringLiteral("Папка с пробелами")), engine);
    QVERIFY(!program.isEmpty());
    ToolProbe probe({PdfChecks::request(program)}); QSignalSpy done(&probe, &ToolProbe::completed); probe.start();
    QTRY_COMPARE_WITH_TIMEOUT(done.count(), 1, 10000);
    const auto result = probe.results().first();
    QVERIFY2(result.success, qPrintable(result.status + "\n" + result.diagnostics));
    QVERIFY(result.artifact.startsWith("%PDF-"));
    QVERIFY(PdfChecks::summary(probe.results()).contains("SHA-256 PDF"));
    QVERIFY(PdfChecks::summary(probe.results()).contains("не проверялись"));
    QVERIFY(PandocChecks::summary(probe.results()).isEmpty());
    QVERIFY(!QFile::exists(directory.filePath("sample.pdf")));
}
void PdfChecksTests::isolationAndFailures()
{
    QTemporaryDir directory; const auto program = copyEngine(directory.path(), "typst"); QVERIFY(!program.isEmpty());
    QList<ToolSpec> requests{PdfChecks::request(program)};
    requests.first().arguments.prepend("--fixture=path");
    for (const auto& mode : {"no-file", "bad", "large", "directory", "fail", "wait", "large-log"}) {
        auto spec = PdfChecks::request(program); spec.arguments.prepend(QString("--fixture=%1").arg(mode));
        if (QString(mode) == "wait") { spec.timeoutMs = 100; }
        requests.append(spec);
    }
    requests.append(PdfChecks::request(directory.filePath("missing")));
    const auto wrong = copyEngine(directory.path(), "wrong"); QVERIFY(!wrong.isEmpty());
    requests.append(PdfChecks::request(wrong));
    requests.append(PdfChecks::request(program));
    requests.last().arguments.prepend("--fixture=path");
    ToolProbe probe(requests); QSignalSpy done(&probe, &ToolProbe::completed); probe.start();
    QTRY_COMPARE_WITH_TIMEOUT(done.count(), 1, 15000);
    QCOMPARE(probe.results().size(), requests.size());
    QVERIFY(probe.results().first().success); QVERIFY(probe.results().last().success);
    QVERIFY(!probe.results().first().output.isEmpty());
    QVERIFY(!QDir(probe.results().first().output).exists());
    QVERIFY(!probe.results().last().output.isEmpty());
    QVERIFY(!QDir(probe.results().last().output).exists());
    QVERIFY(probe.results().first().output != probe.results().last().output);
    for (int i = 1; i < probe.results().size() - 1; ++i) {
        QVERIFY2(!probe.results()[i].success, qPrintable(probe.results()[i].status));
        QVERIFY(probe.results()[i].artifact.isEmpty());
    }
    QVERIFY(probe.results()[5].diagnostics.contains("fixture compiler failure"));
    QVERIFY(probe.results()[6].status.contains(QStringLiteral("время ожидания")));
    QVERIFY(probe.results()[7].status.contains(QStringLiteral("превысил")));
}
void PdfChecksTests::fileBoundary()
{
    QTemporaryDir directory; QByteArray artifact = "old";
    QVERIFY(!PdfChecks::readArtifact(directory.path(), &artifact).isEmpty()); QVERIFY(artifact.isEmpty());
    QFile file(directory.filePath("target.pdf")); QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("%PDF-1.4\n%%EOF\n"); file.close();
    // File-shape checks deliberately do not claim that these bytes form a parseable PDF.
    QVERIFY(file.copy(directory.filePath("sample.pdf")));
    QVERIFY(PdfChecks::readArtifact(directory.path(), &artifact).isEmpty());
#ifndef Q_OS_WIN
    QVERIFY(QFile::remove(directory.filePath("sample.pdf")));
    QVERIFY(QFile::link(file.fileName(), directory.filePath("sample.pdf")));
    QVERIFY(!PdfChecks::readArtifact(directory.path(), &artifact).isEmpty()); QVERIFY(artifact.isEmpty());
#endif
    QVERIFY(QFile::remove(directory.filePath("sample.pdf")));
    QFile empty(directory.filePath("sample.pdf")); QVERIFY(empty.open(QIODevice::WriteOnly)); empty.close();
    QVERIFY(!PdfChecks::readArtifact(directory.path(), &artifact).isEmpty()); QVERIFY(artifact.isEmpty());
}
void PdfChecksTests::closeWhileRunning()
{
    QTemporaryDir directory; const auto program = copyEngine(directory.path(), "xelatex"); QVERIFY(!program.isEmpty());
    auto spec = PdfChecks::request(program); spec.arguments.prepend("--fixture=wait");
    auto* probe = new ToolProbe({spec}); probe->start(); QTest::qWait(100);
    QElapsedTimer timer; timer.start(); delete probe; QVERIFY(timer.elapsed() < 2000);
}
void PdfChecksTests::dialogReport()
{
    QTemporaryDir directory; const auto program = copyEngine(directory.path(), "typst"); QVERIFY(!program.isEmpty());
    auto* dialog = new DependencyDialog({PdfChecks::request(program)}, "PDF fixture"); dialog->show();
    auto* report = dialog->findChild<QPlainTextEdit*>("dependencyReport"); QVERIFY(report);
    QTRY_VERIFY_WITH_TIMEOUT(report->toPlainText().contains("Проверка завершена"), 10000);
    QVERIFY(report->toPlainText().contains("SHA-256 PDF:"));
    QVERIFY(report->toPlainText().contains("не проверялись"));
    QVERIFY(!report->toPlainText().contains("%PDF-"));
    dialog->findChild<QPushButton*>("copyDependencyReport")->click();
    QCOMPARE(QApplication::clipboard()->text(), report->toPlainText());
    const auto screenshot = qEnvironmentVariable("MDGUI_PDF_DIAGNOSTICS_SCREENSHOT");
    if (!screenshot.isEmpty()) { QVERIFY(dialog->grab().save(screenshot)); }
    dialog->restart({PdfChecks::request(directory.filePath("missing"))}, "missing PDF engine");
    QTRY_VERIFY_WITH_TIMEOUT(report->toPlainText().contains("Проверка завершена"), 5000);
    QVERIFY(report->toPlainText().contains("не подтверждено"));
    QVERIFY(!report->toPlainText().contains("SHA-256 PDF:"));
    dialog->close(); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}
void PdfChecksTests::realEngines_data()
{
    QTest::addColumn<QString>("engine");
    QTest::newRow("xelatex") << QString("xelatex");
    QTest::newRow("typst") << QString("typst");
}
void PdfChecksTests::realEngines()
{
    QFETCH(QString, engine); const auto program = QStandardPaths::findExecutable(engine);
    if (program.isEmpty()) { QSKIP("Requires native selected PDF engine"); }
    ToolProbe probe({PdfChecks::request(program)}); QSignalSpy done(&probe, &ToolProbe::completed); probe.start();
    QTRY_COMPARE_WITH_TIMEOUT(done.count(), 1, 20000);
    const auto result = probe.results().first();
    QVERIFY2(result.success, qPrintable(result.status + "\n" + result.output + "\n" + result.diagnostics));
    const auto output = qEnvironmentVariable("MDGUI_PDF_SAMPLE_DIR");
    if (!output.isEmpty()) {
        QFile pdf(QDir(output).filePath(engine + ".pdf")); QVERIFY(pdf.open(QIODevice::WriteOnly));
        QCOMPARE(pdf.write(result.artifact), result.artifact.size());
    }
}
QTEST_MAIN(PdfChecksTests)
#include "pdf_checks_tests.moc"
