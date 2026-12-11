#include "diagnostics/tool_probe.h"
#include "app/main_window.h"
#include "app/dependency_dialog.h"
#include "document/document_session.h"
#include "editor/markdown_editor.h"
#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QFile>
#include <QElapsedTimer>
#include <QEvent>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScreen>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

class ToolProbeTests : public QObject {
    Q_OBJECT
private slots:
    void failuresAndContinuation();
    void unicodeProgram();
    void cannotStart();
    void closeDuringQuery();
    void dialogAndClipboard();
    void menuPreservesDocument();
    void separateStreams();
};
void ToolProbeTests::failuresAndContinuation()
{
    const QString fixture = QStringLiteral(MDGUI_TOOL_FIXTURE);
    ToolProbe probe({{"missing", {}}, {"invalid", "/does/not/exist"},
        {"failed", fixture, {"fail"}}, {"empty", fixture, {"empty"}},
        {"timeout", fixture, {"wait"}}, {"large", fixture, {"large"}},
        {"good", fixture}}, nullptr, 1000);
    QSignalSpy done(&probe, &ToolProbe::completed);
    probe.start(); probe.start();
    QTRY_COMPARE_WITH_TIMEOUT(done.count(), 1, 15000);
    QCOMPARE(probe.results().size(), 7);
    for (int i = 0; i < 6; ++i) { QVERIFY(!probe.results()[i].success); }
    QVERIFY(probe.results()[4].status.contains("время"));
    QVERIFY(probe.results()[3].status.contains("Пустой"));
    QVERIFY(probe.results()[5].status.contains("16"));
    QVERIFY(probe.results()[5].output.size() <= 16384);
    QVERIFY(probe.results()[6].success);
    QVERIFY(probe.results()[6].output.contains("User data directory"));
}
void ToolProbeTests::unicodeProgram()
{
    QTemporaryDir dir;
    const auto path = dir.filePath("версия с пробелами.exe");
    QVERIFY(QFile::copy(QStringLiteral(MDGUI_TOOL_FIXTURE), path));
    ToolProbe probe({{"unicode", path}});
    QSignalSpy done(&probe, &ToolProbe::completed); probe.start();
    QTRY_COMPARE_WITH_TIMEOUT(done.count(), 1, 5000);
    QVERIFY2(probe.results()[0].success, qPrintable(probe.results()[0].status));
}
void ToolProbeTests::closeDuringQuery()
{
    auto* probe = new ToolProbe({{"wait", QStringLiteral(MDGUI_TOOL_FIXTURE), {"wait"}}});
    probe->start(); QTest::qWait(100);
    QElapsedTimer timer; timer.start(); delete probe;
    QVERIFY(timer.elapsed() < 2000);
}
void ToolProbeTests::cannotStart()
{
    QTemporaryDir dir;
    const auto path = dir.filePath("broken.exe");
    QFile file(path); QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(QByteArray("\0invalid executable", 19)); file.close();
    QVERIFY(file.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
    ToolProbe probe({{"broken", path}, {"good", QStringLiteral(MDGUI_TOOL_FIXTURE)}});
    QSignalSpy done(&probe, &ToolProbe::completed); probe.start();
    QTRY_COMPARE_WITH_TIMEOUT(done.count(), 1, 5000);
    QCOMPARE(probe.results().size(), 2);
    QVERIFY(!probe.results()[0].success); QVERIFY(probe.results()[1].success);
}
void ToolProbeTests::dialogAndClipboard()
{
    auto* dialog = new DependencyDialog({{"chosen", QStringLiteral(MDGUI_TOOL_FIXTURE)}}, "formats");
    dialog->show();
    QVERIFY(dialog->width() <= dialog->screen()->availableGeometry().width());
    QVERIFY(dialog->height() <= dialog->screen()->availableGeometry().height());
    auto* report = dialog->findChild<QPlainTextEdit*>("dependencyReport"); QVERIFY(report);
    QTRY_VERIFY(report->toPlainText().contains("Проверка завершена"));
    QVERIFY(report->toPlainText().contains("fixture version"));
    dialog->findChild<QPushButton*>("copyDependencyReport")->click();
    QCOMPARE(QApplication::clipboard()->text(), report->toPlainText());
    QVERIFY(report->isReadOnly());
    const auto screenshot = qEnvironmentVariable("MDGUI_DIAGNOSTICS_SCREENSHOT");
    if (!screenshot.isEmpty()) { QVERIFY(dialog->grab().save(screenshot)); }
    dialog->close(); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}
void ToolProbeTests::menuPreservesDocument()
{
    QTemporaryDir dir; QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
    MainWindow window(settings); window.editor()->insertPlainText("unchanged **markdown**");
    const auto source = window.session()->sourceText();
    auto* action = window.findChild<QAction*>("dependencyDiagnosticsAction"); QVERIFY(action);
    action->trigger(); action->trigger();
    QCOMPARE(window.findChildren<DependencyDialog*>().size(), 1);
    auto* dialog = window.findChild<DependencyDialog*>();
    auto* report = dialog->findChild<QPlainTextEdit*>("dependencyReport"); QVERIFY(report);
    QTRY_VERIFY_WITH_TIMEOUT(report->toPlainText().contains("Проверка завершена"), 75000);
    const auto screenshot = qEnvironmentVariable("MDGUI_DIAGNOSTICS_MENU_SCREENSHOT");
    if (!screenshot.isEmpty()) { QVERIFY(dialog->grab().save(screenshot)); }
    QCOMPARE(window.session()->sourceText(), source);
    QVERIFY(window.editor()->document()->isUndoAvailable());
    window.findChild<DependencyDialog*>()->close();
}
void ToolProbeTests::separateStreams()
{
    const QString fixture = QStringLiteral(MDGUI_TOOL_FIXTURE);
    ToolProbe probe({{"writers", fixture, {"channels"}, ToolCheck::Writers},
        {"version", fixture, {"stderr"}}, {"overflow", fixture, {"large-error"}}});
    QSignalSpy done(&probe, &ToolProbe::completed); probe.start();
    QTRY_COMPARE_WITH_TIMEOUT(done.count(), 1, 10000);
    QCOMPARE(probe.results().size(), 3);
    QVERIFY(probe.results()[0].success);
    QCOMPARE(probe.results()[0].output, QString("html5"));
    QCOMPARE(probe.results()[0].diagnostics, QString("typst"));
    QVERIFY(probe.results()[1].success);
    QVERIFY(probe.results()[1].output.contains("fixture version"));
    QVERIFY(!probe.results()[2].success);
    QVERIFY(probe.results()[2].output.size() <= 16384);
}
QTEST_MAIN(ToolProbeTests)
#include "tool_probe_tests.moc"
