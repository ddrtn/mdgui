#include "app/main_window.h"
#include "app/attachment_dialog.h"
#include "app/project_search_dialog.h"
#include "app/project_replace_dialog.h"
#include "app/link_rewrite_dialog.h"
#include "app/document_navigation.h"
#include "document/document_manager.h"
#include "document/document_session.h"
#include "document/document_recovery.h"
#include "document/document_file_monitor.h"
#include "editor/markdown_editor.h"
#include "preview/markdown_preview.h"
#include "workspace/workspace_controller.h"
#include "workspace/workspace_model.h"
#include "workspace/project_replace.h"
#include "workspace/project_transaction.h"

#include <QAction>
#include <QApplication>
#include <QDir>
#include <QDialog>
#include <QFile>
#include <QFileDialog>
#include <QElapsedTimer>
#include <QLabel>
#include <QInputDialog>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollBar>
#include <QSettings>
#include <QSignalSpy>
#include <QTabBar>
#include <QTemporaryDir>
#include <QTest>
#include <QTextDocument>
#include <QTimer>
#include <QTreeWidget>
#include <QTreeView>

namespace {
bool write(const QString& path, const QByteArray& bytes)
{
    QFile file(path); return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
}
QByteArray read(const QString& path)
{
    QFile file(path); return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}
QString text(const QString& title)
{
    QString result = "# " + title + "\n\n";
    for (int i = 0; i < 180; ++i) { result += QString::number(i) + " " + QString(150, 'x') + "\n\n"; }
    return result;
}
void answer(QObject* parent, QMessageBox::StandardButton choice)
{
    QTimer::singleShot(0, parent, [choice] {
        auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
        QVERIFY(box); box->button(choice)->click();
    });
}
} // namespace

class DocumentTabsTests : public QObject {
    Q_OBJECT
private slots:
    void managerIdentityAndFailures();
    void independentUndoAndFormat();
    void positionsAndPreview();
    void inactivePreviewAndAsyncSwitch();
    void newAndClose();
    void cancelledWindowClose();
    void closeWorkspaceKeepsOutside();
    void workspaceTracksExistingTab_data();
    void workspaceTracksExistingTab();
    void independentRecovery();
    void externalInactiveDocument();
    void searchesUseAllBuffers();
    void writesProtectInactiveTabs();
    void renameInactiveDocument();
    void saveAsRejectsOpenPath();
};

void DocumentTabsTests::managerIdentityAndFailures()
{
    QTemporaryDir root;
    QVERIFY(write(root.filePath("A.md"), "A")); QVERIFY(write(root.filePath("B.md"), "B"));
    DocumentManager documents(root.filePath("drafts"));
    QCOMPARE(documents.documents().size(), 1);
    auto* initial = documents.active();
    QVERIFY(documents.open(root.filePath("A.md"))); QCOMPARE(documents.active(), initial);
    QTextCursor(initial->session->document()).insertText("dirty ");
    QVERIFY(documents.open(root.filePath("B.md"))); QCOMPARE(documents.documents().size(), 2);
    auto* second = documents.active();
    QVERIFY(!documents.open(root.filePath("absent.md"))); QCOMPARE(documents.active(), second);
    QCOMPARE(documents.documents().size(), 2);
    QVERIFY(documents.open(root.filePath("./A.md"))); QCOMPARE(documents.active(), initial);
    QCOMPARE(initial->session->sourceText(), QString("dirty A"));
    QCOMPARE(documents.sources().value(root.filePath("A.md")), QString("dirty A"));
    auto* blank = documents.create(); QVERIFY(blank != initial);
    QTextCursor(blank->session->document()).insertText("x"); blank->session->document()->undo();
    QVERIFY(blank->session->document()->isRedoAvailable());
    QVERIFY(documents.create() != blank); // An empty buffer with redo is not disposable.
    QCOMPARE(documents.documents().size(), 4);
}

void DocumentTabsTests::independentUndoAndFormat()
{
    QTemporaryDir root;
    const auto a = root.filePath("A.md"), b = root.filePath("B.md");
    QVERIFY(write(a, QByteArray::fromHex("efbbbf") + "# A\r\n")); QVERIFY(write(b, "# B\n"));
    QSettings settings(root.filePath("settings.ini"), QSettings::IniFormat);
    MainWindow window(settings); window.show(); QVERIFY(window.openDocument(a));
    auto* first = window.session(); auto* firstDocument = first->document();
    window.editor()->moveCursor(QTextCursor::End); window.editor()->insertPlainText("one");
    QVERIFY(window.openDocument(b)); auto* second = window.session();
    window.editor()->moveCursor(QTextCursor::End); window.editor()->insertPlainText("two");
    QVERIFY(window.openDocument(a)); QCOMPARE(window.session(), first); QCOMPARE(first->document(), firstDocument);
    QCOMPARE(first->sourceText(), QString("# A\none"));
    window.editor()->undo(); QCOMPARE(first->sourceText(), QString("# A\n"));
    QVERIFY(first->document()->isRedoAvailable());
    QVERIFY(window.openDocument(b)); QCOMPARE(window.session(), second);
    QCOMPARE(second->sourceText(), QString("# B\ntwo")); window.editor()->undo();
    QCOMPARE(second->sourceText(), QString("# B\n"));
    QVERIFY(window.openDocument(a)); window.editor()->redo(); QCOMPARE(first->sourceText(), QString("# A\none"));
    QCOMPARE(first->saveFile(), DocumentSession::SaveResult::Saved);
    QCOMPARE(read(a), QByteArray::fromHex("efbbbf") + "# A\r\none");
    QCOMPARE(read(b), QByteArray("# B\n"));
    QCOMPARE(window.findChild<QTabBar*>("documentTabs")->count(), 2);
}

void DocumentTabsTests::positionsAndPreview()
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    QTest::failOnWarning(QRegularExpression(QStringLiteral("QBasicTimer::stop.*")));
#endif
    QTemporaryDir root;
    const auto a = root.filePath("A.md"), b = root.filePath("B.md");
    QVERIFY(write(a, text("A").toUtf8())); QVERIFY(write(b, text("B").toUtf8()));
    QSettings settings(root.filePath("settings.ini"), QSettings::IniFormat);
    MainWindow window(settings); window.show(); window.editor()->setLineWrapMode(QPlainTextEdit::NoWrap);
    QVERIFY(window.openDocument(a));
    QTRY_COMPARE_WITH_TIMEOUT(window.preview()->displayedSource(), window.session()->sourceText(), 30000);
    QTRY_VERIFY(window.preview()->verticalScrollBar()->maximum() > 100);
    auto cursor = window.editor()->textCursor(); cursor.setPosition(40); cursor.setPosition(15, QTextCursor::KeepAnchor);
    window.editor()->setTextCursor(cursor);
    window.editor()->verticalScrollBar()->setValue(70); window.editor()->horizontalScrollBar()->setValue(30);
    window.preview()->verticalScrollBar()->setValue(300);
    const int ev = window.editor()->verticalScrollBar()->value(), eh = window.editor()->horizontalScrollBar()->value();
    const int pv = window.preview()->verticalScrollBar()->value();
    QVERIFY(window.openDocument(b));
    QTRY_COMPARE_WITH_TIMEOUT(window.preview()->displayedSource(), window.session()->sourceText(), 30000);
    QCOMPARE(window.editor()->textCursor().position(), 0);
    window.editor()->moveCursor(QTextCursor::End); const int bPosition = window.editor()->textCursor().position();
    QVERIFY(window.openDocument(a));
    QTRY_COMPARE_WITH_TIMEOUT(window.preview()->displayedSource(), window.session()->sourceText(), 30000);
    QCOMPARE(window.editor()->textCursor().position(), 15); QCOMPARE(window.editor()->textCursor().anchor(), 40);
    QCOMPARE(window.editor()->verticalScrollBar()->value(), ev); QCOMPARE(window.editor()->horizontalScrollBar()->value(), eh);
    QCOMPARE(window.preview()->verticalScrollBar()->value(), pv);
    QVERIFY(!window.session()->isModified()); QVERIFY(!window.session()->document()->isUndoAvailable());
    auto* navigation = window.findChild<DocumentNavigation*>();
    QTRY_COMPARE(navigation->index().headings.first().title, QString("A"));
    QVERIFY(window.openDocument(b)); QCOMPARE(window.editor()->textCursor().position(), bPosition);
    const auto screenshot = qEnvironmentVariable("MDGUI_TABS_SCREENSHOT");
    if (!screenshot.isEmpty()) { QVERIFY(window.grab().save(screenshot)); }
}

void DocumentTabsTests::inactivePreviewAndAsyncSwitch()
{
    QTemporaryDir root;
    const auto a = root.filePath("large.md"), b = root.filePath("small.md");
    QVERIFY(write(a, text("Large").toUtf8())); QVERIFY(write(b, "# Small\n"));
    QSettings settings(root.filePath("settings.ini"), QSettings::IniFormat);
    MainWindow window(settings); window.show(); QVERIFY(window.openDocument(a));
    auto* large = window.session(); QVERIFY(window.openDocument(b));
    QTRY_COMPARE(window.preview()->displayedSource(), QString("# Small\n"));
    QTest::qWait(250); // Let initial widget-width/resize updates settle.
    QSignalSpy rendered(window.preview(), &MarkdownPreview::rendered);
    QTextCursor(large->document()).insertText("changed ");
    QTest::qWait(500);
    // The first dirty marker may resize widgets. Further inactive edits must
    // not schedule a preview, even while the buffer continues changing.
    rendered.clear(); QTextCursor(large->document()).insertText("more "); QTest::qWait(500);
    QCOMPARE(window.preview()->displayedSource(), QString("# Small\n")); QCOMPARE(rendered.size(), 0);
    QCOMPARE(window.session()->sourceText(), QString("# Small\n"));
    QVERIFY(window.openDocument(a));
    QTRY_COMPARE_WITH_TIMEOUT(window.preview()->displayedSource(), large->sourceText(), 30000);
    QVERIFY(large->document()->isUndoAvailable());
    window.setDisplayMode(MainWindow::DisplayMode::Editor);
    QVERIFY(window.openDocument(b)); QVERIFY(!window.preview()->isRendering());
}

void DocumentTabsTests::newAndClose()
{
    QTemporaryDir root;
    QSettings settings(root.filePath("settings.ini"), QSettings::IniFormat);
    MainWindow window(settings); window.show(); window.editor()->insertPlainText("first");
    auto* first = window.session();
    window.findChild<QAction*>("newDocumentAction")->trigger();
    QCOMPARE(window.documents()->documents().size(), 2); QVERIFY(window.session() != first);
    QCOMPARE(first->sourceText(), QString("first"));
    window.editor()->insertPlainText("second");
    answer(&window, QMessageBox::Cancel); QVERIFY(!window.closeDocument());
    QCOMPARE(window.session()->sourceText(), QString("second"));
    answer(&window, QMessageBox::Discard); QVERIFY(window.closeDocument());
    QCOMPARE(window.session(), first); QCOMPARE(first->sourceText(), QString("first"));
    answer(&window, QMessageBox::Discard); QVERIFY(window.closeDocument());
    QCOMPARE(window.documents()->documents().size(), 1); QVERIFY(window.session()->sourceText().isEmpty());
    QVERIFY(!window.session()->isModified());
}

void DocumentTabsTests::cancelledWindowClose()
{
    QTemporaryDir root;
    QVERIFY(write(root.filePath("A.md"), "A")); QVERIFY(write(root.filePath("B.md"), "B"));
    QSettings settings(root.filePath("settings.ini"), QSettings::IniFormat);
    MainWindow window(settings); window.show(); QVERIFY(window.openDocument(root.filePath("A.md")));
    window.editor()->insertPlainText("first "); QVERIFY(window.recovery()->checkpoint());
    QVERIFY(window.openDocument(root.filePath("B.md"))); window.editor()->insertPlainText("second ");
    QVERIFY(window.recovery()->checkpoint());
    int asked = 0;
    QTimer timer; timer.setInterval(0);
    connect(&timer, &QTimer::timeout, &window, [&] {
        if (auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
            box->button(++asked == 1 ? QMessageBox::Discard : QMessageBox::Cancel)->click();
        }
    });
    timer.start(); QVERIFY(!window.close()); timer.stop(); QCOMPARE(asked, 2);
    QCOMPARE(window.documents()->documents().size(), 2);
    QCOMPARE(window.documents()->documents()[0]->session->sourceText(), QString("first A"));
    QCOMPARE(window.documents()->documents()[1]->session->sourceText(), QString("second B"));
    QCOMPARE(QDir(root.filePath("recovery")).entryList({"*.json"}, QDir::Files).size(), 2);
    QCOMPARE(read(root.filePath("A.md")), QByteArray("A")); QCOMPARE(read(root.filePath("B.md")), QByteArray("B"));
}

void DocumentTabsTests::closeWorkspaceKeepsOutside()
{
    QTemporaryDir root;
    QVERIFY(QDir(root.path()).mkdir("project")); const QString project = root.filePath("project");
    QVERIFY(write(project + "/A.md", "A")); QVERIFY(write(project + "/B.md", "B"));
    QVERIFY(write(root.filePath("outside.md"), "outside"));
    QSettings settings(root.filePath("settings.ini"), QSettings::IniFormat);
    MainWindow window(settings); QVERIFY(window.openWorkspace(project));
    QVERIFY(window.openDocument(project + "/A.md")); QVERIFY(window.openDocument(project + "/B.md"));
    QVERIFY(window.openDocument(root.filePath("outside.md"))); window.editor()->insertPlainText("draft ");
    auto* outside = window.session();
    QVERIFY(window.closeWorkspace()); QCOMPARE(window.documents()->documents().size(), 1);
    QCOMPARE(window.session(), outside); QCOMPARE(outside->sourceText(), QString("draft outside"));
    QVERIFY(window.workspace()->rootPath().isEmpty());
}

void DocumentTabsTests::workspaceTracksExistingTab_data()
{
    QTest::addColumn<bool>("outside");
    QTest::addColumn<bool>("savedSelection");
    QTest::newRow("already-open-project-file") << false << false;
    QTest::newRow("outside-file") << true << false;
    QTest::newRow("saved-project-file-wins") << false << true;
}

void DocumentTabsTests::workspaceTracksExistingTab()
{
    QFETCH(bool, outside);
    QFETCH(bool, savedSelection);
    QTemporaryDir root;
    const auto project = root.filePath(QStringLiteral("Проект с пробелами"));
    QVERIFY(QDir().mkpath(project));
    const auto a = QDir(project).filePath(QStringLiteral("А.md"));
    const auto b = QDir(project).filePath(QStringLiteral("Б.md"));
    const auto external = root.filePath(QStringLiteral("outside.md"));
    QVERIFY(write(a, "A"));
    QVERIFY(write(b, "B"));
    QVERIFY(write(external, "outside"));
    QSettings settings(root.filePath("settings.ini"), QSettings::IniFormat);
    if (savedSelection) {
        MainWindow seed(settings);
        QVERIFY(seed.openWorkspace(project));
        QVERIFY(seed.openDocument(b));
        QVERIFY(seed.workspace()->flush());
    }
    const auto initialPath = outside ? external : a;
    const auto expected = savedSelection ? b : outside ? QString() : a;
    {
        MainWindow window(settings);
        QVERIFY(window.openDocument(initialPath));
        auto* existing = window.session();
        window.editor()->insertPlainText("dirty ");
        const auto before = existing->sourceText();
        QVERIFY(window.openWorkspace(project));
        QCOMPARE(window.session()->filePath(), expected.isEmpty() ? initialPath : expected);
        QCOMPARE(existing->sourceText(), before);
        QVERIFY(existing->document()->isUndoAvailable());
        QCOMPARE(window.workspace()->layout().activeDocument,
                 expected.isEmpty() ? QString() : QFileInfo(expected).fileName());
        QVERIFY(window.workspace()->flush());
    }
    MainWindow restored(settings);
    QVERIFY(restored.openWorkspace(project));
    QCOMPARE(restored.session()->filePath(), expected);
    QCOMPARE(read(a), QByteArray("A"));
    QCOMPARE(read(b), QByteArray("B"));
    QCOMPARE(read(external), QByteArray("outside"));
}

void DocumentTabsTests::independentRecovery()
{
    QTemporaryDir root;
    QVERIFY(write(root.filePath("A.md"), "A")); QVERIFY(write(root.filePath("B.md"), "B"));
    QSettings settings(root.filePath("settings.ini"), QSettings::IniFormat);
    {
        MainWindow window(settings); QVERIFY(window.openDocument(root.filePath("A.md")));
        window.editor()->insertPlainText("first "); QVERIFY(window.recovery()->checkpoint());
        QVERIFY(window.openDocument(root.filePath("B.md"))); window.editor()->insertPlainText("second ");
        QVERIFY(window.recovery()->checkpoint());
        QCOMPARE(window.recovery()->pendingEntries().size(), 0); // Both live records are locked.
    }
    MainWindow restored(settings);
    QCOMPARE(restored.recovery()->pendingEntries().size(), 2);
    for (int i = 0; i < 2; ++i) {
        QTimer::singleShot(0, &restored, [&] {
            auto* dialog = restored.findChild<QDialog*>("recoveryDialog"); QVERIFY(dialog);
            auto* list = dialog->findChild<QListWidget*>("recoveryEntries"); QVERIFY(list && list->count() > 0);
            dialog->accept();
        });
        restored.showRecoveryDialog();
    }
    QCOMPARE(restored.documents()->documents().size(), 2);
    QCOMPARE(restored.documents()->find(root.filePath("A.md"))->session->sourceText(), QString("first A"));
    QCOMPARE(restored.documents()->find(root.filePath("B.md"))->session->sourceText(), QString("second B"));
    QVERIFY(restored.recovery()->pendingEntries().isEmpty());
}

void DocumentTabsTests::externalInactiveDocument()
{
    QTemporaryDir root;
    QVERIFY(write(root.filePath("A.md"), "A")); QVERIFY(write(root.filePath("B.md"), "B"));
    QSettings settings(root.filePath("settings.ini"), QSettings::IniFormat);
    MainWindow window(settings); window.show(); QVERIFY(window.openDocument(root.filePath("A.md")));
    auto* a = window.documents()->active(); QVERIFY(window.openDocument(root.filePath("B.md")));
    QVERIFY(write(root.filePath("A.md"), "foreign")); a->monitor->checkNow();
    QCOMPARE(a->session->sourceText(), QString("A")); QCOMPARE(window.session()->sourceText(), QString("B"));
    window.documents()->activate(a);
    QVERIFY(window.findChild<QWidget*>("documentChangesBar")->isVisible());
    QCOMPARE(a->session->saveFile(), DocumentSession::SaveResult::Conflict);
    QVERIFY(window.openDocument(root.filePath("B.md"))); QVERIFY(QFile::remove(root.filePath("A.md")));
    a->monitor->checkNow(); QVERIFY(a->session->isModified()); QVERIFY(a->recovery->checkpoint());
    QCOMPARE(a->session->sourceText(), QString("A"));
}

void DocumentTabsTests::searchesUseAllBuffers()
{
    QTemporaryDir root;
    QVERIFY(write(root.filePath("A.md"), "A")); QVERIFY(write(root.filePath("B.md"), "B"));
    QSettings settings(root.filePath("settings.ini"), QSettings::IniFormat);
    MainWindow window(settings); window.show(); QVERIFY(window.openWorkspace(root.path()));
    QVERIFY(window.openDocument(root.filePath("A.md")));
    window.editor()->insertPlainText("needle [x](missing.png) "); auto* a = window.session();
    QVERIFY(window.openDocument(root.filePath("B.md"))); window.editor()->insertPlainText("dirty ");
    auto* b = window.session();
    window.findChild<QAction*>("projectSearchAction")->trigger();
    auto* search = window.findChild<ProjectSearchDialog*>(); QVERIFY(search);
    search->findChild<QLineEdit*>("projectSearchInput")->setText("needle");
    search->findChild<QPushButton*>("startProjectSearch")->click();
    QTRY_VERIFY_WITH_TIMEOUT(!search->isSearching(), 15000);
    auto* rows = search->findChild<QTreeWidget*>("projectSearchResults"); QCOMPARE(rows->topLevelItemCount(), 1);
    rows->setCurrentItem(rows->topLevelItem(0)); search->findChild<QPushButton*>("locateProjectMatch")->click();
    QCOMPARE(window.session(), a); QCOMPARE(window.editor()->textCursor().selectedText(), QString("needle"));
    QCOMPARE(b->sourceText(), QString("dirty B")); QVERIFY(b->document()->isUndoAvailable());
    QVERIFY(window.openDocument(root.filePath("B.md")));
    const auto direct = AttachmentCheck::run({root.path(), b->filePath(), b->sourceText(), true, {}, window.documents()->sources()});
    QCOMPARE(direct.issues.size(), 1);
    window.findChild<QAction*>("checkProjectAttachments")->trigger();
    auto* attachments = window.findChild<AttachmentDialog*>(); QVERIFY(attachments);
    QTRY_VERIFY_WITH_TIMEOUT(!attachments->isScanning(), 15000);
    QCOMPARE(attachments->findChild<QTreeWidget*>("attachmentResults")->topLevelItemCount(), 1);
}

void DocumentTabsTests::writesProtectInactiveTabs()
{
    QTemporaryDir root, journals;
    QVERIFY(write(root.filePath("A.md"), "needle [x](old.png)"));
    QVERIFY(write(root.filePath("B.md"), "untouched")); QVERIFY(write(root.filePath("new.png"), "asset"));
    QSettings settings(root.filePath("settings.ini"), QSettings::IniFormat);
    MainWindow window(settings); QVERIFY(window.openWorkspace(root.path()));
    QVERIFY(window.openDocument(root.filePath("A.md"))); auto* a = window.documents()->active();
    QVERIFY(window.openDocument(root.filePath("B.md")));
    const auto plan = ProjectReplace::prepare({root.path(), {"needle"}, "new", {}});
    QVERIFY(!ProjectTransaction::apply(plan, journals.path(), {}, {}, {}, {}, window.documents()->sources().keys()).success);
    window.findChild<QAction*>("replaceProjectText")->trigger();
    auto* replace = window.findChild<ProjectReplaceDialog*>();
    replace->findChild<QLineEdit*>("projectReplaceQuery")->setText("needle");
    auto* prepare = replace->findChild<QPushButton*>("prepareProjectReplacement");
    auto* apply = replace->findChild<QPushButton*>("applyProjectReplacement");
    prepare->click(); QTRY_VERIFY_WITH_TIMEOUT(!replace->isBusy(), 15000); QVERIFY(!apply->isEnabled());
    QVERIFY(window.documents()->remove(a));
    prepare->click(); QTRY_VERIFY_WITH_TIMEOUT(!replace->isBusy(), 15000); QVERIFY(apply->isEnabled()); replace->close();
    QVERIFY(window.openDocument(root.filePath("A.md"))); QVERIFY(window.openDocument(root.filePath("B.md")));
    window.findChild<QAction*>("rewriteProjectLinks")->trigger();
    auto* links = window.findChild<LinkRewriteDialog*>();
    links->findChild<QLineEdit*>("oldLinkPath")->setText("old.png");
    links->findChild<QLineEdit*>("newLinkPath")->setText("new.png");
    links->findChild<QPushButton*>("prepareLinkChanges")->click();
    QTRY_VERIFY_WITH_TIMEOUT(!links->isBusy(), 15000);
    QVERIFY(!links->findChild<QPushButton*>("applyLinkChanges")->isEnabled());
    QCOMPARE(read(root.filePath("A.md")), QByteArray("needle [x](old.png)"));
}

void DocumentTabsTests::renameInactiveDocument()
{
    QTemporaryDir root;
    QVERIFY(write(root.filePath("A.md"), "A")); QVERIFY(write(root.filePath("B.md"), "B"));
    QSettings settings(root.filePath("settings.ini"), QSettings::IniFormat);
    MainWindow window(settings); QVERIFY(window.openWorkspace(root.path()));
    QVERIFY(window.openDocument(root.filePath("A.md"))); auto* a = window.session(); window.editor()->insertPlainText("dirty ");
    QVERIFY(window.openDocument(root.filePath("B.md")));
    // Drive the same rename action used by the tree.
    auto* tree = window.findChild<QTreeView*>("workspaceTree");
    tree->setCurrentIndex(window.workspace()->model()->indexForPath("A.md"));
    QTimer::singleShot(0, &window, [&] {
        auto* dialog = window.findChild<QInputDialog*>("moveProjectEntryDialog"); QVERIFY(dialog);
        dialog->setTextValue("renamed.md"); dialog->accept();
    });
    window.findChild<QAction*>("renameProjectEntryAction")->trigger();
    QCOMPARE(a->filePath(), root.filePath("renamed.md")); QCOMPARE(a->sourceText(), QString("dirty A"));
    QVERIFY(a->document()->isUndoAvailable()); QVERIFY(window.openDocument(root.filePath("renamed.md")));
    QCOMPARE(window.session(), a); window.editor()->undo(); QCOMPARE(a->sourceText(), QString("A"));
}

void DocumentTabsTests::saveAsRejectsOpenPath()
{
    QTemporaryDir root;
    QVERIFY(write(root.filePath("A.md"), "A")); QVERIFY(write(root.filePath("B.md"), "B"));
    QSettings settings(root.filePath("settings.ini"), QSettings::IniFormat);
    MainWindow window(settings); window.show(); QVERIFY(window.openDocument(root.filePath("A.md")));
    auto* a = window.session(); QVERIFY(window.openDocument(root.filePath("B.md")));
    window.editor()->insertPlainText("dirty ");
    bool selected = false, rejected = false, timedOut = false;
    QElapsedTimer elapsed; elapsed.start(); QTimer driver; driver.setInterval(25);
    connect(&driver, &QTimer::timeout, &window, [&] {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if (elapsed.elapsed() > 10000) { timedOut = true; if (dialog) { dialog->reject(); } return; }
        if (auto* file = qobject_cast<QFileDialog*>(dialog)) {
            // QFileSystemModel may restore the initial selection after loading.
            if (file->selectedFiles() != QStringList{root.filePath("A.md")}) {
                auto* name = file->findChild<QLineEdit*>("fileNameEdit");
                QVERIFY(name); name->setFocus(); name->setText(root.filePath("A.md")); selected = true;
            } else {
                QMetaObject::invokeMethod(file, "accept", Qt::DirectConnection);
            }
        } else if (auto* box = qobject_cast<QMessageBox*>(dialog)) {
            rejected = box->text().contains("другой вкладке"); box->accept();
        }
    });
    driver.start(); window.findChild<QAction*>("saveAsAction")->trigger(); driver.stop();
    QVERIFY(!timedOut); QVERIFY(selected); QVERIFY(rejected);
    QCOMPARE(window.session()->filePath(), root.filePath("B.md"));
    QCOMPARE(window.session()->sourceText(), QString("dirty B")); QVERIFY(window.session()->document()->isUndoAvailable());
    QCOMPARE(a->sourceText(), QString("A")); QCOMPARE(read(root.filePath("A.md")), QByteArray("A"));
}

QTEST_MAIN(DocumentTabsTests)
#include "document_tabs_tests.moc"
