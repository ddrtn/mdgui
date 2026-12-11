#include "diagnostics/tool_paths.h"
#include "app/main_window.h"
#include "app/dependency_dialog.h"
#include "document/document_session.h"
#include "editor/markdown_editor.h"
#include "preview/markdown_preview.h"
#include "printing/print_document.h"
#include <QAction>
#include <QApplication>
#include <QDialogButtonBox>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QScopeGuard>
#include <QScreen>
#include <QStandardPaths>

class ToolPathsTests : public QObject {
    Q_OBJECT
private slots:
    void pathsAndStartup();
    void applyCancelAndBusy();
    void chosenMermaidEverywhere();
    void liveMermaidChange();
    void realSelectedPandoc();
};
void ToolPathsTests::pathsAndStartup()
{
    QTemporaryDir dir;
    QSettings settings(dir.filePath("prefs.ini"), QSettings::IniFormat);
    const auto exe = dir.filePath("программа с пробелами.exe");
    QVERIFY(QFile::copy(QStringLiteral(MDGUI_FAKE_CONVERTER), exe));
    ToolPaths paths{exe, {}, exe}; QVERIFY(paths.validate().isEmpty()); QVERIFY(paths.save(settings));
    QSettings reopened(settings.fileName(), QSettings::IniFormat);
    QCOMPARE(ToolPaths::read(reopened).pandoc, exe);
    MainWindow window(reopened); QCOMPARE(window.exportService()->pandocProgram(), exe);
    QVERIFY(window.exportService()->isAvailable(ExportService::Format::Html));
    paths.pandoc = "relative"; QVERIFY(!paths.validate().isEmpty());
    paths.pandoc = dir.path(); QVERIFY(!paths.validate().isEmpty());
    paths.pandoc = exe; paths.pdfEngine = exe; QVERIFY(!paths.validate().isEmpty());
    settings.setValue("tools/pandoc", dir.filePath("missing"));
    MainWindow missing(settings); QVERIFY(!missing.exportService()->isAvailable(ExportService::Format::Html));
    QCOMPARE(missing.exportService()->pandocProgram(), dir.filePath("missing"));
}
void ToolPathsTests::applyCancelAndBusy()
{
    QTemporaryDir dir; QSettings settings(dir.filePath("prefs.ini"), QSettings::IniFormat);
    MainWindow window(settings); window.editor()->insertPlainText("unchanged **text**");
    const auto source = window.session()->sourceText();
    window.findChild<QAction*>("dependencyDiagnosticsAction")->trigger();
    auto* diagnostics = window.findChild<DependencyDialog*>(); QVERIFY(diagnostics);
    enum Mode { Cancel, Invalid, Save, Busy, Automatic } mode = Cancel;
    bool visited = false;
    QTimer answer;
    connect(&answer, &QTimer::timeout, &window, [&] {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if (!dialog || dialog->objectName() != "toolPathsDialog") { return; }
        visited = true;
        auto* field = dialog->findChild<QLineEdit*>("toolPandocPath"); QVERIFY(field);
        field->setText(mode == Invalid ? dir.filePath("absent") : mode == Automatic ? QString() : QStringLiteral(MDGUI_FAKE_CONVERTER));
        if (mode == Cancel) { dialog->reject(); return; }
        QVERIFY(dialog->width() <= dialog->screen()->availableGeometry().width());
        QVERIFY(dialog->height() <= dialog->screen()->availableGeometry().height());
        const auto screenshot = qEnvironmentVariable("MDGUI_TOOL_PATHS_SCREENSHOT");
        if (mode == Save && !screenshot.isEmpty()) { QVERIFY(dialog->grab().save(screenshot)); }
        dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Save)->click();
        if (mode == Invalid || mode == Busy) {
            QVERIFY(!dialog->findChild<QLabel*>("toolPathsError")->text().isEmpty()); dialog->reject();
        }
    });
    answer.start(20);
    const auto choose = [&] { visited = false; diagnostics->findChild<QPushButton*>("chooseToolPaths")->click(); return visited; };
    QVERIFY(choose()); QVERIFY(!settings.contains("tools/pandoc"));
    mode = Invalid; QVERIFY(choose()); QVERIFY(!settings.contains("tools/pandoc"));
    mode = Save; QVERIFY(choose());
    QCOMPARE(window.exportService()->pandocProgram(), QStringLiteral(MDGUI_FAKE_CONVERTER));
    QCOMPARE(ToolPaths::read(settings).pandoc, QStringLiteral(MDGUI_FAKE_CONVERTER));
    auto* service = window.exportService(); QSignalSpy finished(service, &ExportService::finished);
    QVERIFY(service->start("SLOW content", dir.filePath("source.md"), dir.filePath("out.html"), ExportService::Format::Html));
    mode = Busy; QVERIFY(choose()); QVERIFY(service->isBusy());
    QVERIFY(!service->setPrograms("other", {}, {}));
    QVERIFY(!finished.isEmpty() || finished.wait(5000));
    mode = Automatic; QVERIFY(choose()); QVERIFY(ToolPaths::read(settings).pandoc.isEmpty());
    QCOMPARE(service->pandocProgram(), ToolPaths{}.resolvedPandoc());
    QCOMPARE(window.session()->sourceText(), source); QVERIFY(window.editor()->document()->isUndoAvailable());
}
void ToolPathsTests::chosenMermaidEverywhere()
{
    QTemporaryDir dir; QSettings settings(dir.filePath("prefs.ini"), QSettings::IniFormat);
    const auto renderer = dir.filePath("мой renderer.exe");
    QVERIFY(QFile::copy(QStringLiteral(MDGUI_FAKE_MERMAID), renderer));
    ToolPaths paths{QStringLiteral(MDGUI_FAKE_CONVERTER), {}, renderer};
    QVERIFY(paths.save(settings));
    const auto previous = qgetenv("MDGUI_MERMAID_RENDERER");
    const auto capture = qgetenv("MDGUI_TEST_MERMAID_INPUT");
    const auto restore = qScopeGuard([&] { qputenv("MDGUI_MERMAID_RENDERER", previous); qputenv("MDGUI_TEST_MERMAID_INPUT", capture); });
    qputenv("MDGUI_MERMAID_RENDERER", "/invalid/automatic/renderer");
    MainWindow window(settings); window.setDisplayMode(MainWindow::DisplayMode::Split);
    const QString source = "```mermaid\ngraph TD\nA-->B\n```\n";
    const auto captured = dir.filePath("captured.txt");
    qputenv("MDGUI_TEST_MERMAID_INPUT", QFile::encodeName(captured));
    window.editor()->insertPlainText(source);
    QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(captured), 10000);
    QTRY_VERIFY_WITH_TIMEOUT(!window.preview()->isRendering(), 10000);
    QVERIFY(QFile::remove(captured));
    QSignalSpy finished(window.exportService(), &ExportService::finished);
    QVERIFY(window.exportService()->start(source, dir.filePath("source.md"), dir.filePath("out.html"), ExportService::Format::Html));
    QVERIFY(!finished.isEmpty() || finished.wait(10000));
    QVERIFY2(finished[0][0].toBool(), qPrintable(finished[0][1].toString()));
    QVERIFY(QFile::exists(captured)); QVERIFY(QFile::remove(captured));
    DocumentPrinting::Preparation print(source, dir.filePath("source.md"), dir.path(), {}, ToolPaths::read(settings).mermaid);
    QSignalSpy printed(&print, &QThread::finished); print.start();
    QVERIFY(!printed.isEmpty() || printed.wait(10000)); print.wait();
    QVERIFY2(print.result.error.isEmpty(), qPrintable(print.result.error));
    QVERIFY(QFile::exists(captured));
    QCOMPARE(window.session()->sourceText(), source);
}
void ToolPathsTests::liveMermaidChange()
{
    QTemporaryDir dir; QSettings settings(dir.filePath("prefs.ini"), QSettings::IniFormat);
    const auto previous = qgetenv("MDGUI_MERMAID_RENDERER");
    const auto capture = qgetenv("MDGUI_TEST_MERMAID_INPUT");
    const auto restore = qScopeGuard([&] { qputenv("MDGUI_MERMAID_RENDERER", previous); qputenv("MDGUI_TEST_MERMAID_INPUT", capture); });
    qputenv("MDGUI_MERMAID_RENDERER", "/invalid/old/renderer");
    MainWindow window(settings); window.setDisplayMode(MainWindow::DisplayMode::Split);
    QSignalSpy rendered(window.preview(), &MarkdownPreview::rendered);
    const QString source = "```mermaid\ngraph TD\nA-->B\n```\n";
    window.editor()->insertPlainText(source);
    QTRY_VERIFY_WITH_TIMEOUT(!rendered.isEmpty(), 10000);
    const auto captured = dir.filePath("new-renderer.txt");
    qputenv("MDGUI_TEST_MERMAID_INPUT", QFile::encodeName(captured));
    window.findChild<QAction*>("dependencyDiagnosticsAction")->trigger();
    auto* diagnostics = window.findChild<DependencyDialog*>(); QVERIFY(diagnostics);
    bool visited = false;
    QTimer answer;
    connect(&answer, &QTimer::timeout, &window, [&] {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if (!dialog || dialog->objectName() != "toolPathsDialog") { return; }
        visited = true;
        dialog->findChild<QLineEdit*>("toolMermaidPath")->setText(QStringLiteral(MDGUI_FAKE_MERMAID));
        dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Save)->click();
    });
    answer.start(20);
    diagnostics->findChild<QPushButton*>("chooseToolPaths")->click();
    QVERIFY(visited);
    // Stop the separate diagnostic sample before observing the preview's input.
    delete diagnostics;
    QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(captured), 10000);
    QTRY_VERIFY_WITH_TIMEOUT(!window.preview()->isRendering(), 10000);
    QCOMPARE(window.session()->sourceText(), source);
    QVERIFY(window.editor()->document()->isUndoAvailable());
    QFile input(captured); QVERIFY(input.open(QIODevice::ReadOnly));
    QCOMPARE(input.readAll().trimmed(), QByteArray("graph TD\nA-->B"));
}
void ToolPathsTests::realSelectedPandoc()
{
    const auto pandoc = QStandardPaths::findExecutable("pandoc");
    if (pandoc.isEmpty()) { QSKIP("Requires Pandoc"); }
    QTemporaryDir dir; QSettings settings(dir.filePath("prefs.ini"), QSettings::IniFormat);
    QVERIFY((ToolPaths{pandoc, {}, {}}).save(settings));
    const auto previous = qgetenv("PATH");
    const auto restore = qScopeGuard([&] { qputenv("PATH", previous); });
    qputenv("PATH", ""); // Success must come from the saved absolute path.
    MainWindow window(settings);
    auto* service = window.exportService();
    QObject::disconnect(service, nullptr, &window, nullptr);
    QCOMPARE(service->pandocProgram(), pandoc);
    QSignalSpy finished(service, &ExportService::finished);
    const auto target = dir.filePath("selected.html");
    QVERIFY(service->start("Hello **selected**", dir.filePath("source.md"), target, ExportService::Format::Html));
    QVERIFY(!finished.isEmpty() || finished.wait(10000));
    QVERIFY2(finished[0][0].toBool(), qPrintable(finished[0][1].toString()));
    QFile result(target); QVERIFY(result.open(QIODevice::ReadOnly));
    QVERIFY(result.readAll().contains("<strong>selected</strong>"));
}
QTEST_MAIN(ToolPathsTests)
#include "tool_paths_tests.moc"
