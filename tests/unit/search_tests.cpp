#include "app/main_window.h"
#include "app/project_search_dialog.h"
#include "document/document_session.h"
#include "document/text_search.h"
#include "editor/markdown_editor.h"
#include "preview/markdown_preview.h"
#include "workspace/project_search.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QDir>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QSettings>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QTest>
#include <QTextDocument>
#include <QTimer>
#include <QTreeWidget>

namespace {
bool write(const QString& path, const QByteArray& bytes)
{
    if (!QDir().mkpath(QFileInfo(path).absolutePath())) { return false; }
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
}
QByteArray read(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}
} // namespace

class SearchTests : public QObject {
    Q_OBJECT
private slots:
    void literalMatches_data();
    void literalMatches();
    void directionsAndLimits();
    void replacementUndoAndFormat();
    void replacementUi();
    void projectSnapshotAndFilters();
    void projectLimitsAndCancellation();
    void projectDialog();
    void staleAndChangedScope();
    void cancelAndClose();
};

void SearchTests::literalMatches_data()
{
    QTest::addColumn<QString>("source"); QTest::addColumn<QString>("term");
    QTest::addColumn<bool>("sensitive"); QTest::addColumn<bool>("words"); QTest::addColumn<int>("count");
    const auto row = [](const char* name, const QString& source, const QString& term, bool sensitive, bool words, int count) {
        QTest::newRow(name) << source << term << sensitive << words << count;
    };
    row("empty", "abc", "", false, false, 0);
    row("empty-source", "", "x", false, false, 0);
    row("literal-dot", "a.b axb a.b", "a.b", false, false, 2);
    row("literal-brackets", "[x] [x]", "[x]", false, false, 2);
    row("overlap", "aaaaa", "aa", false, false, 2);
    row("case", "Alpha alpha ALPHA", "alpha", false, false, 3);
    row("sensitive", "Alpha alpha ALPHA", "alpha", true, false, 1);
    row("russian", "Кот кот коты кот_два", "кот", false, true, 2);
    row("underscore", "word_word word", "word", false, true, 1);
    row("number", "a1 1 1_a", "1", false, true, 1);
    row("combining", "a\u0301 a", "a", false, true, 1);
    row("combining-full", "a\u0301 a", "a\u0301", false, true, 1);
    row("astral-neighbour", "𐐀foo foo𐐀 foo", "foo", false, true, 1);
    row("emoji", "😀😀", "😀", false, false, 2);
    row("nbsp", "a\u00a0b a b", "a\u00a0b", false, false, 1);
    row("multiline", "a\nb\na\nb", "a\nb", false, false, 2);
    row("missing", "text", "longer term", false, false, 0);
}

void SearchTests::literalMatches()
{
    QFETCH(QString, source); QFETCH(QString, term); QFETCH(bool, sensitive); QFETCH(bool, words); QFETCH(int, count);
    const TextSearch::Query query{term, sensitive, words};
    const auto result = TextSearch::all(source, query);
    QVERIFY(result.complete); QCOMPARE(result.items.size(), count);
    int end = 0;
    for (const auto& match : result.items) {
        QVERIFY(match.start >= end); QCOMPARE(match.length, term.size());
        QVERIFY(TextSearch::matchesAt(source, query, match.start));
        end = match.start + match.length;
    }
}

void SearchTests::directionsAndLimits()
{
    const TextSearch::Query query{"a", false, false};
    QCOMPARE(TextSearch::find("a a", query, 3)->start, 0);
    QCOMPARE(TextSearch::find("a a", query, 0, true)->start, 2);
    QCOMPARE(TextSearch::find("a a", query, 2, true)->start, 0);
    QVERIFY(!TextSearch::find("a a", query, 3, false, false));
    QVERIFY(!TextSearch::find("a a", query, 0, true, false));
    const auto limited = TextSearch::all("a a a", query, 2);
    QVERIFY(!limited.complete); QCOMPARE(limited.items.size(), 2);
    int calls = 0;
    const auto cancelled = TextSearch::all("a a a", query, 10, [&] { return ++calls > 1; });
    QVERIFY(cancelled.cancelled); QCOMPARE(cancelled.items.size(), 1);
    QTextDocument document; document.setPlainText("a a a"); document.setModified(false);
    const auto noPartial = TextSearch::replaceAll(document, query, "x", 2);
    QVERIFY(!noPartial.error.isEmpty()); QCOMPARE(document.toPlainText(), QString("a a a"));
    QVERIFY(!document.isModified());
}

void SearchTests::replacementUndoAndFormat()
{
    QTemporaryDir root;
    const QByteArray bytes = QByteArray::fromHex("efbbbf") + "# Кот\r\nкот\r\n`кот`\r\n";
    QVERIFY(write(root.filePath("doc.md"), bytes));
    DocumentSession document; QVERIFY(document.openFile(root.filePath("doc.md")));
    const auto original = document.sourceText();
    QTextCursor cursor(document.document()); cursor.insertText("prefix ");
    const auto result = TextSearch::replaceAll(*document.document(), {"кот", false, false}, "котёнок");
    QCOMPARE(result.count, 3);
    QCOMPARE(document.sourceText(), QString("prefix # котёнок\nкотёнок\n`котёнок`\n"));
    QCOMPARE(read(root.filePath("doc.md")), bytes);
    document.document()->undo(); QCOMPARE(document.sourceText(), "prefix " + original);
    QVERIFY(document.isModified());
    document.document()->undo(); QCOMPARE(document.sourceText(), original); QVERIFY(!document.isModified());
    document.document()->redo(); document.document()->redo();
    QCOMPARE(document.saveFile(), DocumentSession::SaveResult::Saved);
    QCOMPARE(read(root.filePath("doc.md")), QByteArray::fromHex("efbbbf") + QByteArray("prefix # котёнок\r\nкотёнок\r\n`котёнок`\r\n"));
    document.document()->setPlainText("x x"); document.document()->setModified(false);
    QCOMPARE(TextSearch::replaceAll(*document.document(), {"x"}, "x").count, 0);
    QVERIFY(!document.isModified()); QVERIFY(!document.document()->isUndoAvailable());
    QCOMPARE(TextSearch::replaceAll(*document.document(), {"x"}, "").count, 2);
    QCOMPARE(document.sourceText(), QString(" "));
    document.document()->undo(); QCOMPARE(document.sourceText(), QString("x x"));
}

void SearchTests::replacementUi()
{
    QTemporaryDir root; QVERIFY(write(root.filePath("doc.md"), "alpha alphabet Alpha"));
    QSettings settings(root.filePath("settings.ini"), QSettings::IniFormat);
    MainWindow window(settings); window.show(); QVERIFY(window.openDocument(root.filePath("doc.md")));
    window.setDisplayMode(MainWindow::DisplayMode::Preview);
    window.findChild<QAction*>("replaceAction")->trigger();
    QCOMPARE(window.displayMode(), MainWindow::DisplayMode::Split);
    auto* input = window.findChild<QLineEdit*>("searchInput");
    auto* replacement = window.findChild<QLineEdit*>("replaceInput");
    QVERIFY(input && replacement && replacement->isVisible());
    input->setText("alpha"); replacement->setText("X");
    window.findChild<QCheckBox*>("searchWholeWords")->setChecked(true);
    window.findChild<QPushButton*>("replaceNextButton")->click();
    QCOMPARE(window.session()->sourceText(), QString("X alphabet Alpha"));
    QCOMPARE(window.editor()->textCursor().selectedText(), QString("Alpha"));
    replacement->setText("Y"); window.findChild<QPushButton*>("replaceAllButton")->click();
    QCOMPARE(window.session()->sourceText(), QString("X alphabet Y"));
    window.editor()->undo(); QCOMPARE(window.session()->sourceText(), QString("X alphabet Alpha"));
    window.editor()->undo(); QCOMPARE(window.session()->sourceText(), QString("alpha alphabet Alpha"));
    QVERIFY(!window.session()->isModified());
    window.findChild<QCheckBox*>("searchCaseSensitive")->setChecked(true);
    input->setText("Alpha"); window.editor()->moveCursor(QTextCursor::Start);
    QMetaObject::invokeMethod(input, "returnPressed", Qt::DirectConnection);
    QCOMPARE(window.editor()->textCursor().selectedText(), QString("Alpha"));
    QCOMPARE(window.editor()->textCursor().selectionStart(), 15);
    const auto screenshot = qEnvironmentVariable("MDGUI_REPLACE_SCREENSHOT");
    if (!screenshot.isEmpty()) { QTest::qWait(300); QVERIFY(window.grab().save(screenshot)); }
    QCOMPARE(read(root.filePath("doc.md")), QByteArray("alpha alphabet Alpha"));
}

void SearchTests::projectSnapshotAndFilters()
{
    QTemporaryDir root, outside;
    QVERIFY(write(root.filePath("A.md"), "# needle\n`needle`\n"));
    QVERIFY(write(root.filePath("nested/B.MARKDOWN"), QByteArray::fromHex("efbbbf") + "one\r\nneedle\r\n"));
    QVERIFY(write(root.filePath(".git/private.md"), "needle"));
    QVERIFY(write(root.filePath(".mdgui/private.md"), "needle"));
    QVERIFY(write(root.filePath("ignored.txt"), "needle"));
    QVERIFY(write(outside.filePath("other.md"), "needle"));
    QVERIFY(QFile::link(outside.path(), root.filePath("alias")));
    const ProjectSearch::Request request{root.path(), root.filePath("A.md"), "😀 needle\nunsaved needle\n", {"needle"}, {}};
    const auto report = ProjectSearch::run(request);
    QVERIFY2(report.complete, qPrintable(report.error)); QCOMPARE(report.checkedFiles, 2); QCOMPARE(report.matches.size(), 3);
    QCOMPARE(report.matches[0].line, 1); QCOMPARE(report.matches[0].column, 4);
    QCOMPARE(report.matches[1].line, 2);
    QCOMPARE(report.matches[2].line, 2); QCOMPARE(report.matches[2].column, 1);
    QCOMPARE(read(root.filePath("A.md")), QByteArray("# needle\n`needle`\n"));
    QVERIFY(!QFile::exists(root.filePath(".mdgui/layout.json")));
}

void SearchTests::projectLimitsAndCancellation()
{
    QTemporaryDir root; QVERIFY(write(root.filePath("A.md"), "needle needle"));
    QVERIFY(write(root.filePath("B.md"), "needle"));
    ProjectSearch::Request request{root.path(), {}, {}, {"needle"}, {}};
    request.limits.matches = 1;
    auto report = ProjectSearch::run(request); QVERIFY(!report.complete); QCOMPARE(report.matches.size(), 1);
    request.limits = {}; request.limits.files = 1;
    report = ProjectSearch::run(request); QVERIFY(!report.complete); QCOMPARE(report.checkedFiles, 1);
    request.limits = {}; request.limits.bytesPerFile = 2;
    QVERIFY(!ProjectSearch::run(request).complete);
    request.limits = {}; request.limits.totalBytes = 2;
    QVERIFY(!ProjectSearch::run(request).complete);
    request.limits = {}; bool stop = false;
    report = ProjectSearch::run(request, [&] { return stop; }, [&](const QString&, int) { stop = true; });
    QVERIFY(report.cancelled); QVERIFY(!report.complete);
    QVERIFY(write(root.filePath("Z.md"), QByteArray::fromHex("ff")));
    report = ProjectSearch::run(request); QVERIFY(!report.complete); QVERIFY(!report.matches.isEmpty());
    request.query.text.clear(); QVERIFY(!ProjectSearch::run(request).complete);
}

void SearchTests::projectDialog()
{
    QTemporaryDir root;
    QVERIFY(write(root.filePath("A.md"), "# A\n"));
    QVERIFY(write(root.filePath("B.md"), "# Б\r\nfirst needle\r\n"));
    QSettings settings(root.filePath("settings.ini"), QSettings::IniFormat);
    MainWindow window(settings); window.show();
    auto* action = window.findChild<QAction*>("projectSearchAction"); QVERIFY(action && !action->isEnabled());
    QVERIFY(window.openWorkspace(root.path())); QVERIFY(action->isEnabled());
    QVERIFY(window.openDocument(root.filePath("A.md"))); window.editor()->insertPlainText("unsaved ");
    for (bool cancel : {true, false}) {
        action->trigger(); auto* dialog = window.findChild<ProjectSearchDialog*>(); QVERIFY(dialog);
        dialog->findChild<QLineEdit*>("projectSearchInput")->setText("needle");
        dialog->findChild<QPushButton*>("startProjectSearch")->click();
        QTRY_VERIFY_WITH_TIMEOUT(!dialog->isSearching(), 15000);
        auto* results = dialog->findChild<QTreeWidget*>("projectSearchResults");
        QCOMPARE(results->topLevelItemCount(), 1); QCOMPARE(results->topLevelItem(0)->text(1), QString("2"));
        results->setCurrentItem(results->topLevelItem(0));
        if (cancel) {
            QTimer::singleShot(0, &window, [] {
                auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
                QVERIFY(box); box->button(QMessageBox::Cancel)->click();
            });
        }
        const auto screenshot = qEnvironmentVariable("MDGUI_PROJECT_SEARCH_SCREENSHOT");
        if (!screenshot.isEmpty()) { QVERIFY(dialog->grab().save(screenshot)); }
        dialog->findChild<QPushButton*>("locateProjectMatch")->click();
        if (cancel) {
            QCOMPARE(window.session()->filePath(), root.filePath("A.md"));
            QVERIFY(window.session()->isModified()); window.editor()->undo();
        }
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }
    QCOMPARE(window.session()->filePath(), root.filePath("B.md"));
    QCOMPARE(window.editor()->textCursor().selectedText(), QString("needle"));
    QCOMPARE(window.editor()->textCursor().selectionStart(), 10);
    QVERIFY(!window.session()->isModified());
}

void SearchTests::staleAndChangedScope()
{
    QTemporaryDir root; QVERIFY(write(root.filePath("A.md"), "needle"));
    QSettings settings(root.filePath("settings.ini"), QSettings::IniFormat);
    MainWindow window(settings); QVERIFY(window.openWorkspace(root.path()));
    QVERIFY(window.openDocument(root.filePath("A.md")));
    window.findChild<QAction*>("projectSearchAction")->trigger();
    auto* dialog = window.findChild<ProjectSearchDialog*>();
    auto* query = dialog->findChild<QLineEdit*>("projectSearchInput"); query->setText("needle");
    auto* search = dialog->findChild<QPushButton*>("startProjectSearch"); search->click();
    QTRY_VERIFY_WITH_TIMEOUT(!dialog->isSearching(), 15000);
    auto* results = dialog->findChild<QTreeWidget*>("projectSearchResults");
    results->setCurrentItem(results->topLevelItem(0));
    window.editor()->insertPlainText("changed ");
    const int position = window.editor()->textCursor().position();
    dialog->findChild<QPushButton*>("locateProjectMatch")->click();
    QCOMPARE(window.editor()->textCursor().position(), position);
    QVERIFY(window.statusBar()->currentMessage().contains("изменился"));
    window.editor()->undo(); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    window.findChild<QAction*>("projectSearchAction")->trigger(); dialog = window.findChild<ProjectSearchDialog*>();
    query = dialog->findChild<QLineEdit*>("projectSearchInput"); query->setText("needle");
    search = dialog->findChild<QPushButton*>("startProjectSearch"); search->click();
    QTRY_VERIFY_WITH_TIMEOUT(!dialog->isSearching(), 15000);
    results = dialog->findChild<QTreeWidget*>("projectSearchResults");
    query->setText("other"); QCOMPARE(results->topLevelItemCount(), 0);
    query->setText("needle"); search->click(); QTRY_VERIFY_WITH_TIMEOUT(!dialog->isSearching(), 15000);
    QVERIFY(window.closeWorkspace()); QCOMPARE(results->topLevelItemCount(), 0);
    QVERIFY(!window.findChild<QAction*>("projectSearchAction")->isEnabled());
}

void SearchTests::cancelAndClose()
{
    QTemporaryDir root;
    for (int i = 0; i < 100; ++i) { QVERIFY(write(root.filePath(QString::number(i) + ".md"), "needle")); }
    QSettings settings(root.filePath("settings.ini"), QSettings::IniFormat);
    MainWindow window(settings); QVERIFY(window.openWorkspace(root.path()));
    window.findChild<QAction*>("projectSearchAction")->trigger();
    QPointer<ProjectSearchDialog> dialog = window.findChild<ProjectSearchDialog*>();
    dialog->findChild<QLineEdit*>("projectSearchInput")->setText("needle");
    dialog->findChild<QPushButton*>("startProjectSearch")->click();
    dialog->findChild<QPushButton*>("cancelProjectSearch")->click();
    QTRY_VERIFY_WITH_TIMEOUT(!dialog->isSearching(), 15000);
    QVERIFY(dialog->findChild<QLabel*>("projectSearchStatus")->text().contains("отменён"));
    dialog->findChild<QPushButton*>("startProjectSearch")->click(); dialog->close();
    QTRY_VERIFY(dialog.isNull());
    QCOMPARE(read(root.filePath("0.md")), QByteArray("needle"));
}

QTEST_MAIN(SearchTests)
#include "search_tests.moc"
