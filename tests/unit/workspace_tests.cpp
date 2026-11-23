#include "app/main_window.h"
#include "document/document_session.h"
#include "editor/markdown_editor.h"
#include "workspace/layout_store.h"
#include "workspace/workspace_controller.h"
#include "workspace/workspace_model.h"

#include <QAbstractItemModelTester>
#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageBox>
#include <QMimeData>
#include <QPersistentModelIndex>
#include <QPixmap>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTextDocument>
#include <QTimer>
#include <QTreeView>

namespace {
bool writeFile(const QString& path, const QByteArray& bytes = QByteArray("# Текст\n"))
{
    if (!QDir().mkpath(QFileInfo(path).absolutePath())) {
        return false;
    }
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
}

QByteArray readFile(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

QStringList names(const WorkspaceModel& model, const QModelIndex& parent = {})
{
    QStringList result;
    for (int i = 0; i < model.rowCount(parent); ++i) {
        result.append(model.data(model.index(i, 0, parent)).toString());
    }
    return result;
}
} // namespace

class WorkspaceTests : public QObject {
    Q_OBJECT

private slots:
    void filtersAndProtectsSymlinkCycles();
    void mixedOrderAndModelInvariants();
    void dragOnlyMovesSiblings();
    void layoutRoundTripAndExternalConflict();
    void invalidLayoutIsPreserved_data();
    void invalidLayoutIsPreserved();
    void localFallbackAndMetadataSymlink();
    void vanishedWorkspaceIsNotRecreated();
    void automaticSaveAndRestore();
    void newAndRemovedFilesPreserveOrder();
    void watcherFindsFilesInPreviouslyEmptyDirectory();
    void renameKeepsOrderAndExpandedState();
    void renamedDocumentKeepsUnsavedText();
    void failedWorkspaceSwitchKeepsCurrentState();
    void windowOpensTreeFilesAndRestoresState();
    void openingFileAndDirectoryKeepsEdits();
};

void WorkspaceTests::filtersAndProtectsSymlinkCycles()
{
    QTemporaryDir directory;
    QVERIFY(writeFile(directory.filePath("Alpha.MD")));
    QVERIFY(writeFile(directory.filePath("nested/B.markdown")));
    QVERIFY(writeFile(directory.filePath("nested/ignored.txt")));
    QVERIFY(writeFile(directory.filePath(".git/private.md")));
    QVERIFY(writeFile(directory.filePath(".mdgui/private.md")));
    QVERIFY(writeFile(directory.filePath("no-markdown/ignored.txt")));
    QVERIFY(QDir().mkpath(directory.filePath("empty")));
    QVERIFY(QFile::link(directory.path(), directory.filePath("cycle")));
    QVERIFY(QFile::link(directory.filePath("Alpha.MD"), directory.filePath("link.md")));
    auto scanned = WorkspaceModel::scan(directory.path());
    QVERIFY(scanned.watchDirectories.contains(directory.filePath("empty")));
    WorkspaceModel model;
    QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);
    model.replaceTree(directory.path(), std::move(scanned.root), {});
    QCOMPARE(names(model), QStringList({"Alpha.MD", "nested"}));
    const auto nested = model.indexForPath("nested");
    QCOMPARE(names(model, nested), QStringList({"B.markdown"}));
    QCOMPARE(model.parent(model.indexForPath("nested/B.markdown")), nested);
    QVERIFY(!model.indexForPath("cycle").isValid());
}

void WorkspaceTests::mixedOrderAndModelInvariants()
{
    QTemporaryDir directory;
    QVERIFY(writeFile(directory.filePath("A.md")));
    QVERIFY(writeFile(directory.filePath("B.md")));
    QVERIFY(writeFile(directory.filePath("Folder/inside.md")));
    auto scanned = WorkspaceModel::scan(directory.path());
    WorkspaceModel model;
    QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);
    model.replaceTree(directory.path(), std::move(scanned.root), {{".", {"B.md", "Folder", "A.md"}}});
    QCOMPARE(names(model), QStringList({"B.md", "Folder", "A.md"}));
    QPersistentModelIndex selected(model.indexForPath("A.md"));
    QVERIFY(model.moveSibling(selected, -1));
    QCOMPARE(selected.row(), 1);
    QCOMPARE(names(model), QStringList({"B.md", "A.md", "Folder"}));
    QVERIFY(model.moveSibling(selected, 1));
    QCOMPARE(selected.row(), 2);
    QVERIFY(!model.moveSibling(selected, 1));
    QVERIFY(!model.moveRows({}, 0, 2, {}, 3));
    QVERIFY(QFile::exists(directory.filePath("A.md")));
    QVERIFY(QFile::exists(directory.filePath("Folder/inside.md")));
}

void WorkspaceTests::dragOnlyMovesSiblings()
{
    QTemporaryDir directory;
    QVERIFY(writeFile(directory.filePath("A.md")));
    QVERIFY(writeFile(directory.filePath("B.md")));
    QVERIFY(writeFile(directory.filePath("Folder/inside.md")));
    auto scanned = WorkspaceModel::scan(directory.path());
    WorkspaceModel model;
    QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);
    model.replaceTree(directory.path(), std::move(scanned.root), {});
    std::unique_ptr<QMimeData> mime(model.mimeData({model.indexForPath("A.md")}));
    QVERIFY(model.canDropMimeData(mime.get(), Qt::MoveAction, 2, 0, {}));
    QVERIFY(!model.canDropMimeData(mime.get(), Qt::CopyAction, 2, 0, {}));
    QVERIFY(!model.canDropMimeData(mime.get(), Qt::MoveAction, 0, 0, model.indexForPath("Folder")));
    QVERIFY(model.dropMimeData(mime.get(), Qt::MoveAction, 2, 0, {}));
    QCOMPARE(names(model).at(0), QString("B.md"));
    QVERIFY(QFile::exists(directory.filePath("A.md")));
    QVERIFY(!QFile::exists(directory.filePath("Folder/A.md")));
    WorkspaceModel other;
    QVERIFY(!other.canDropMimeData(mime.get(), Qt::MoveAction, 0, 0, {}));
    QMimeData urls;
    urls.setUrls({QUrl::fromLocalFile(directory.filePath("A.md"))});
    QVERIFY(!model.canDropMimeData(&urls, Qt::MoveAction, 0, 0, {}));
}

void WorkspaceTests::layoutRoundTripAndExternalConflict()
{
    QTemporaryDir directory;
    QTemporaryDir local;
    LayoutStore store(local.path());
    WorkspaceLayout layout;
    store.load(directory.path(), &layout);
    layout.order = {{".", {"B.md", "Folder", "A.md"}}, {"Folder", {"inside.md"}}};
    layout.expanded = {"Folder"};
    layout.selected = "Folder";
    layout.activeDocument = "Folder/inside.md";
    QString error;
    QVERIFY2(store.save(layout, &error), qPrintable(error));
    LayoutStore reopened(local.path());
    WorkspaceLayout restored;
    reopened.load(directory.path(), &restored);
    QCOMPARE(restored.order, layout.order);
    QCOMPARE(restored.expanded, layout.expanded);
    QCOMPARE(restored.selected, layout.selected);
    QCOMPARE(restored.activeDocument, layout.activeDocument);
    QVERIFY(writeFile(store.storagePath(), QByteArray("external")));
    QVERIFY(!store.save(layout, &error));
    QCOMPARE(readFile(store.storagePath()), QByteArray("external"));
}

void WorkspaceTests::invalidLayoutIsPreserved_data()
{
    QTest::addColumn<QByteArray>("bytes");
    QTest::newRow("broken-json") << QByteArray("{broken");
    QTest::newRow("future-version") << QByteArray(R"({"version":2,"order":{}})");
    QTest::newRow("parent-traversal") << QByteArray(R"({"version":1,"order":{"../outside":["file.md"]}})");
    QTest::newRow("bad-child") << QByteArray(R"({"version":1,"order":{".":["../file.md"]}})");
    QTest::newRow("duplicate-child") << QByteArray(R"({"version":1,"order":{".":["a.md","a.md"]}})");
}

void WorkspaceTests::invalidLayoutIsPreserved()
{
    QFETCH(QByteArray, bytes);
    QTemporaryDir directory;
    QTemporaryDir local;
    const QString primary = directory.filePath(".mdgui/layout.json");
    QVERIFY(writeFile(primary, bytes));
    LayoutStore store(local.path());
    WorkspaceLayout layout;
    QString warning;
    store.load(directory.path(), &layout, &warning);
    QVERIFY(!warning.isEmpty());
    QVERIFY(layout.order.isEmpty());
    QVERIFY(store.isLocalStorage());
    layout.order = {{".", {"a.md"}}};
    QVERIFY(store.save(layout));
    QCOMPARE(readFile(primary), bytes);
    QVERIFY(!QDir(directory.filePath(".mdgui")).entryList({"layout.json.invalid-*"}, QDir::Files).isEmpty());
    LayoutStore again(local.path());
    WorkspaceLayout restored;
    again.load(directory.path(), &restored);
    QCOMPARE(restored.order, layout.order);
}

void WorkspaceTests::localFallbackAndMetadataSymlink()
{
    QTemporaryDir directory;
    QTemporaryDir local;
    QTemporaryDir outside;
    // A regular file blocks creation of .mdgui, exercising failed primary writes.
    QVERIFY(writeFile(directory.filePath(".mdgui"), QByteArray("leave me")));
    LayoutStore store(local.path());
    WorkspaceLayout layout;
    store.load(directory.path(), &layout);
    layout.order = {{".", {"a.md"}}};
    QVERIFY(store.save(layout));
    QVERIFY(store.isLocalStorage());
    QCOMPARE(readFile(directory.filePath(".mdgui")), QByteArray("leave me"));
    LayoutStore again(local.path());
    WorkspaceLayout restored;
    again.load(directory.path(), &restored);
    QCOMPARE(restored.order, layout.order);
    QVERIFY(QFile::remove(directory.filePath(".mdgui")));
    QVERIFY(QFile::link(outside.path(), directory.filePath(".mdgui")));
    LayoutStore protectedStore(local.path());
    protectedStore.load(directory.path(), &restored);
    QVERIFY(protectedStore.isLocalStorage());
    QVERIFY(protectedStore.save(restored));
    QVERIFY(!QFile::exists(outside.filePath("layout.json")));
}

void WorkspaceTests::vanishedWorkspaceIsNotRecreated()
{
    QTemporaryDir directory;
    QTemporaryDir local;
    const QString root = directory.filePath("workspace");
    QVERIFY(QDir().mkpath(root));
    LayoutStore store(local.path());
    WorkspaceLayout layout;
    store.load(root, &layout);
    QVERIFY(QDir().rmdir(root));
    QVERIFY(store.save(layout));
    QVERIFY(!QFile::exists(root));
    QVERIFY(store.isLocalStorage());
}

void WorkspaceTests::automaticSaveAndRestore()
{
    QTemporaryDir directory;
    QTemporaryDir local;
    QVERIFY(writeFile(directory.filePath("A.md")));
    QVERIFY(writeFile(directory.filePath("B.md")));
    QVERIFY(writeFile(directory.filePath("Folder/inside.md")));
    {
        WorkspaceController controller(nullptr, local.path());
        QVERIFY(controller.openDirectory(directory.path()));
        QVERIFY(controller.model()->moveSibling(controller.model()->indexForPath("B.md"), -1));
        controller.setExpanded("Folder", true);
        controller.setSelected("B.md");
        controller.setActiveDocument(directory.filePath("B.md"));
        QTRY_VERIFY(QFile::exists(controller.storagePath()));
        QTRY_VERIFY(readFile(controller.storagePath()).contains("B.md"));
        QVERIFY(controller.flush());
    }
    WorkspaceController reopened(nullptr, local.path());
    QVERIFY(reopened.openDirectory(directory.path()));
    QCOMPARE(names(*reopened.model()), QStringList({"B.md", "A.md", "Folder"}));
    QCOMPARE(reopened.layout().expanded, QStringList({"Folder"}));
    QCOMPARE(reopened.layout().selected, QString("B.md"));
    QCOMPARE(reopened.layout().activeDocument, QString("B.md"));
}

void WorkspaceTests::newAndRemovedFilesPreserveOrder()
{
    QTemporaryDir directory;
    QTemporaryDir local;
    QVERIFY(writeFile(directory.filePath("B.md")));
    QVERIFY(writeFile(directory.filePath("C.md")));
    WorkspaceController controller(nullptr, local.path());
    QVERIFY(controller.openDirectory(directory.path()));
    QVERIFY(controller.model()->moveSibling(controller.model()->indexForPath("C.md"), -1));
    QVERIFY(writeFile(directory.filePath("A.md")));
    controller.refresh();
    QCOMPARE(names(*controller.model()), QStringList({"C.md", "B.md", "A.md"}));
    QVERIFY(QFile::remove(directory.filePath("B.md")));
    controller.refresh();
    QCOMPARE(names(*controller.model()), QStringList({"C.md", "A.md"}));
    QVERIFY(controller.flush());
    QVERIFY(!controller.layout().order.value(".").contains("B.md"));
}

void WorkspaceTests::watcherFindsFilesInPreviouslyEmptyDirectory()
{
    QTemporaryDir directory;
    QTemporaryDir local;
    QVERIFY(QDir().mkpath(directory.filePath("empty")));
    WorkspaceController controller(nullptr, local.path());
    QVERIFY(controller.openDirectory(directory.path()));
    QVERIFY(!controller.model()->indexForPath("empty").isValid());
    QVERIFY(writeFile(directory.filePath("empty/Added.MD")));
    QTRY_VERIFY_WITH_TIMEOUT(controller.model()->indexForPath("empty/Added.MD").isValid(), 5000);
}

void WorkspaceTests::renameKeepsOrderAndExpandedState()
{
    QTemporaryDir directory;
    QTemporaryDir local;
    QVERIFY(writeFile(directory.filePath("A.md")));
    QVERIFY(writeFile(directory.filePath("Old/B.md")));
    QVERIFY(writeFile(directory.filePath("Old/C.md")));
    WorkspaceController controller(nullptr, local.path());
    QVERIFY(controller.openDirectory(directory.path()));
    QVERIFY(controller.model()->moveSibling(controller.model()->indexForPath("Old"), -1));
    QVERIFY(controller.model()->moveSibling(controller.model()->indexForPath("Old/C.md"), -1));
    controller.setExpanded("Old", true);
    controller.setSelected("Old/C.md");
    controller.setActiveDocument(directory.filePath("Old/C.md"));
    QSignalSpy renamed(&controller, &WorkspaceController::activeDocumentRenamed);
    QVERIFY(QDir(directory.path()).rename("Old", "New"));
    controller.refresh();
    QCOMPARE(names(*controller.model()), QStringList({"New", "A.md"}));
    QCOMPARE(names(*controller.model(), controller.model()->indexForPath("New")), QStringList({"C.md", "B.md"}));
    QCOMPARE(controller.layout().expanded, QStringList({"New"}));
    QCOMPARE(controller.layout().activeDocument, QString("New/C.md"));
    QCOMPARE(controller.layout().selected, QString("New/C.md"));
    QCOMPARE(renamed.count(), 1);
    QVERIFY(QFile::rename(directory.filePath("New/C.md"), directory.filePath("New/Z.md")));
    controller.refresh();
    QCOMPARE(names(*controller.model(), controller.model()->indexForPath("New")), QStringList({"Z.md", "B.md"}));
}

void WorkspaceTests::renamedDocumentKeepsUnsavedText()
{
    QTemporaryDir directory;
    QSettings settings(directory.filePath("settings.ini"), QSettings::IniFormat);
    const QString oldPath = directory.filePath("notes/A.md");
    const QString newPath = directory.filePath("notes/Renamed.md");
    QVERIFY(writeFile(oldPath, QByteArray("original")));
    MainWindow window(settings);
    QVERIFY(window.openWorkspace(directory.filePath("notes")));
    QVERIFY(window.openDocument(oldPath));
    window.editor()->moveCursor(QTextCursor::End);
    window.editor()->insertPlainText(" changed");
    QVERIFY(QFile::rename(oldPath, newPath));
    window.workspace()->refresh();
    QCOMPARE(window.session()->filePath(), newPath);
    QCOMPARE(window.session()->sourceText(), QString("original changed"));
    QVERIFY(window.session()->isModified());
    QVERIFY(window.session()->document()->isUndoAvailable());
    QCOMPARE(window.session()->saveFile(), DocumentSession::SaveResult::Saved);
    QCOMPARE(readFile(newPath), QByteArray("original changed"));
    QVERIFY(!QFile::exists(oldPath));
}

void WorkspaceTests::failedWorkspaceSwitchKeepsCurrentState()
{
    QTemporaryDir directory;
    QTemporaryDir local;
    QVERIFY(writeFile(directory.filePath("A.md")));
    WorkspaceController controller(nullptr, local.path());
    QVERIFY(controller.openDirectory(directory.path()));
    QString error;
    QVERIFY(!controller.openDirectory(directory.filePath("missing"), &error));
    QVERIFY(!error.isEmpty());
    QCOMPARE(controller.rootPath(), directory.path());
    QCOMPARE(names(*controller.model()), QStringList({"A.md"}));
}

void WorkspaceTests::windowOpensTreeFilesAndRestoresState()
{
    QTemporaryDir directory;
    QSettings settings(directory.filePath("settings.ini"), QSettings::IniFormat);
    const QString root = directory.filePath("notes");
    QVERIFY(writeFile(root + "/A.md", QByteArray("# Alpha")));
    QVERIFY(writeFile(root + "/Folder/B.md", QByteArray("# Beta")));
    {
        MainWindow window(settings);
        window.show();
        QVERIFY(window.openWorkspace(root));
        auto* tree = window.findChild<QTreeView*>("workspaceTree");
        const auto file = window.workspace()->model()->indexForPath("Folder/B.md");
        QVERIFY(QMetaObject::invokeMethod(tree, "clicked", Qt::DirectConnection, Q_ARG(QModelIndex, file)));
        QCOMPARE(window.session()->sourceText(), QString("# Beta"));
        QVERIFY(tree->isExpanded(file.parent()));
        tree->setCurrentIndex(file.parent()); // Selected folder is separate from the active file.
        tree->collapse(file.parent());
        window.persistSettings();
        const QString screenshot = qEnvironmentVariable("MDGUI_WORKSPACE_SCREENSHOT");
        if (!screenshot.isEmpty()) {
            QVERIFY(window.grab().save(screenshot));
        }
    }
    MainWindow restored(settings);
    restored.show();
    QVERIFY(restored.openWorkspace(root));
    auto* tree = restored.findChild<QTreeView*>("workspaceTree");
    QCOMPARE(restored.session()->sourceText(), QString("# Beta"));
    QCOMPARE(restored.workspace()->model()->relativePath(tree->currentIndex()), QString("Folder"));
    QVERIFY(!tree->isExpanded(tree->currentIndex()));
    auto* up = restored.findChild<QAction*>("moveTreeUp");
    QVERIFY(up->isEnabled());
    up->trigger();
    QCOMPARE(names(*restored.workspace()->model()), QStringList({"Folder", "A.md"}));
    QVERIFY(restored.workspace()->flush());
}

void WorkspaceTests::openingFileAndDirectoryKeepsEdits()
{
    QTemporaryDir directory;
    QSettings settings(directory.filePath("settings.ini"), QSettings::IniFormat);
    const QString root = directory.filePath("notes");
    QVERIFY(writeFile(root + "/A.md", QByteArray("original")));
    QVERIFY(writeFile(root + "/B.md"));
    QVERIFY(QDir().mkpath(directory.filePath("other")));
    MainWindow window(settings);
    window.show();
    QVERIFY(window.openWorkspace(root));
    QVERIFY(window.openDocument(root + "/A.md"));
    window.editor()->insertPlainText("changed ");
    auto* first = window.session();
    QVERIFY(window.openWorkspace(directory.filePath("other")));
    QCOMPARE(window.session(), first);
    QCOMPARE(first->sourceText(), QString("changed original"));
    QVERIFY(first->isModified());
    QVERIFY(window.openWorkspace(root));
    auto* tree = window.findChild<QTreeView*>("workspaceTree");
    const auto otherFile = window.workspace()->model()->indexForPath("B.md");
    tree->setCurrentIndex(otherFile);
    QVERIFY(QMetaObject::invokeMethod(tree, "clicked", Qt::DirectConnection, Q_ARG(QModelIndex, otherFile)));
    QCOMPARE(window.session()->filePath(), root + "/B.md");
    QCOMPARE(first->sourceText(), QString("changed original"));
    QVERIFY(first->document()->isUndoAvailable());
    QCOMPARE(window.workspace()->model()->relativePath(tree->currentIndex()), QString("B.md"));
    QVERIFY(window.openDocument(root + "/A.md"));
    QCOMPARE(window.session(), first);

}

QTEST_MAIN(WorkspaceTests)
#include "workspace_tests.moc"
