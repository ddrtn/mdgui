#include "app/main_window.h"
#include "document/document_session.h"
#include "editor/markdown_editor.h"
#include "workspace/workspace_controller.h"
#include "workspace/workspace_model.h"
#include "workspace/workspace_links.h"

#include <QAbstractItemModelTester>
#include <QAction>
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QInputDialog>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTextDocument>
#include <QTimer>
#include <QTreeView>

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

class ProjectOperationsTests : public QObject {
    Q_OBJECT
private slots:
    void createAndRestore();
    void moveKeepsLayoutAndBuffer();
    void invalidPaths_data();
    void invalidPaths();
    void collisionsAndCycles();
    void layoutConflict();
    void rollback();
    void affectedLinks();
    void unreadableInspection();
    void dialogs();
};

void ProjectOperationsTests::createAndRestore()
{
    QTemporaryDir d, local;
    QVERIFY(write(d.filePath("A.md"), "# A\n"));
    QVERIFY(write(d.filePath("B.md"), "# B\n"));
    WorkspaceController controller(nullptr, local.path());
    QAbstractItemModelTester tester(controller.model(), QAbstractItemModelTester::FailureReportingMode::QtTest);
    QVERIFY(controller.openDirectory(d.path()));
    QVERIFY(controller.model()->moveSibling(controller.model()->indexForPath("B.md"), -1));
    QVERIFY(controller.createEntry(".", "Папка", true));
    QVERIFY(controller.model()->indexForPath("Папка").isValid());
    QCOMPARE(controller.layout().order.value("."), QStringList({"B.md", "A.md", "Папка"}));
    QVERIFY(controller.createEntry("Папка", "Новый.md", false));
    QVERIFY(QFileInfo::exists(d.filePath("Папка/Новый.md")));
    QCOMPARE(read(d.filePath("Папка/Новый.md")), QByteArray());
    QVERIFY(controller.createEntry(".", "Пустая", true));
    QVERIFY(controller.flush());
    WorkspaceController restored(nullptr, local.path());
    QVERIFY(restored.openDirectory(d.path()));
    QVERIFY(restored.model()->indexForPath("Пустая").isValid());
    QCOMPARE(restored.layout().order.value("."), QStringList({"B.md", "A.md", "Папка", "Пустая"}));
    QCOMPARE(restored.layout().order.value("Папка"), QStringList({"Новый.md"}));
}

void ProjectOperationsTests::moveKeepsLayoutAndBuffer()
{
    QTemporaryDir d;
    QVERIFY(write(d.filePath("Old/A.md"), "# A\n"));
    QVERIFY(write(d.filePath("Old/B.md"), "# B\n"));
    QSettings settings(d.filePath("settings.ini"), QSettings::IniFormat);
    MainWindow window(settings);
    QVERIFY(window.openWorkspace(d.path()));
    QVERIFY(window.openDocument(d.filePath("Old/B.md")));
    window.editor()->insertPlainText("unsaved ");
    const QString text = window.session()->sourceText();
    const int position = window.editor()->textCursor().position();
    auto* workspace = window.workspace();
    QVERIFY(workspace->model()->moveSibling(workspace->model()->indexForPath("Old/B.md"), -1));
    workspace->setExpanded("Old", true);
    QVERIFY(workspace->createEntry(".", "Dest", true));
    QSignalSpy renamed(workspace, &WorkspaceController::activeDocumentRenamed);
    QVERIFY(workspace->moveEntry("Old", "New"));
    QCOMPARE(renamed.size(), 1);
    QCOMPARE(workspace->layout().order.value("New"), QStringList({"B.md", "A.md"}));
    QVERIFY(workspace->layout().expanded.contains("New"));
    QVERIFY(workspace->moveEntry("New", "Dest/New"));
    QCOMPARE(renamed.size(), 2);
    QCOMPARE(workspace->layout().activeDocument, QString("Dest/New/B.md"));
    QCOMPARE(workspace->layout().order.value("Dest/New"), QStringList({"B.md", "A.md"}));
    QCOMPARE(window.session()->filePath(), d.filePath("Dest/New/B.md"));
    QCOMPARE(window.session()->sourceText(), text);
    QCOMPARE(window.editor()->textCursor().position(), position);
    QVERIFY(window.session()->isModified());
    QCOMPARE(read(d.filePath("Dest/New/B.md")), QByteArray("# B\n"));
    window.editor()->undo();
    QCOMPARE(window.session()->sourceText(), QString("# B\n"));
    QVERIFY(!window.session()->isModified());
}

void ProjectOperationsTests::invalidPaths_data()
{
    QTest::addColumn<QString>("name");
    for (const QString& name : {QString(), QString(".."), QString("../x"), QString("/tmp/x"),
         QString("a/b"), QString("a\\b"), QString(".git"), QString(".mdgui"),
         QString("bad."), QString("bad "), QString("a:b"), QString("x\ny")}) {
        QTest::newRow(qPrintable(name.isEmpty() ? "empty" : name)) << name;
    }
}

void ProjectOperationsTests::invalidPaths()
{
    QFETCH(QString, name);
    QTemporaryDir d;
    WorkspaceController controller;
    QVERIFY(controller.openDirectory(d.path()));
    QString error;
    QVERIFY(!controller.createEntry(".", name, true, &error));
    QVERIFY(!error.isEmpty());
}

void ProjectOperationsTests::collisionsAndCycles()
{
    QTemporaryDir d, outside;
    QVERIFY(write(d.filePath("A.md"), "original"));
    QVERIFY(write(d.filePath("B.md"), "other"));
    QVERIFY(write(d.filePath("Folder/C.md"), "nested"));
    QVERIFY(QFile::link(outside.path(), d.filePath("alias")));
    WorkspaceController controller;
    QVERIFY(controller.openDirectory(d.path()));
    QVERIFY(!controller.createEntry(".", "A.md", false));
    QVERIFY(!controller.moveEntry("A.md", "B.md"));
    QVERIFY(!controller.moveEntry("Folder", "Folder/Inside"));
    QVERIFY(!controller.moveEntry("A.md", "alias/Escape.md"));
    QVERIFY(!controller.createEntry("alias", "Escape.md", false));
    QVERIFY(!controller.moveEntry(".", "Elsewhere"));
    QVERIFY(!controller.moveEntry("A.md", "A.txt"));
    QCOMPARE(read(d.filePath("A.md")), QByteArray("original"));
    QCOMPARE(read(d.filePath("B.md")), QByteArray("other"));
    QVERIFY(!QFile::exists(outside.filePath("Escape.md")));
}

void ProjectOperationsTests::layoutConflict()
{
    QTemporaryDir d;
    QVERIFY(write(d.filePath("A.md"), "original"));
    WorkspaceController controller;
    QVERIFY(controller.openDirectory(d.path()));
    QVERIFY(controller.flush());
    QVERIFY(write(controller.storagePath(), "external layout"));
    QString error;
    QVERIFY(!controller.createEntry(".", "New.md", false, &error));
    QVERIFY(!controller.moveEntry("A.md", "B.md", &error));
    QCOMPARE(read(d.filePath("A.md")), QByteArray("original"));
    QVERIFY(!QFile::exists(d.filePath("New.md")));
    QVERIFY(!QFile::exists(d.filePath("B.md")));
    QCOMPARE(read(controller.storagePath()), QByteArray("external layout"));
}

void ProjectOperationsTests::rollback()
{
#ifdef Q_OS_UNIX
    QTemporaryDir d, local;
    QVERIFY(write(d.filePath("A.md"), "original"));
    const QString blocked = local.filePath("not-a-directory");
    QVERIFY(write(blocked, "blocked"));
    WorkspaceController controller(nullptr, blocked);
    QVERIFY(controller.openDirectory(d.path()));
    QVERIFY(controller.flush());
    const QString metadata = d.filePath(".mdgui");
    const auto permissions = QFileInfo(metadata).permissions();
    QVERIFY(QFile::setPermissions(metadata, QFileDevice::ReadOwner | QFileDevice::ExeOwner));
    QString error;
    const bool created = controller.createEntry(".", "New.md", false, &error);
    const bool folderCreated = controller.createEntry(".", "NewFolder", true, &error);
    const bool moved = controller.moveEntry("A.md", "B.md", &error);
    QVERIFY(QFile::setPermissions(metadata, permissions));
    QVERIFY(!created);
    QVERIFY(!folderCreated);
    QVERIFY(!moved);
    QCOMPARE(read(d.filePath("A.md")), QByteArray("original"));
    QVERIFY(!QFile::exists(d.filePath("New.md")));
    QVERIFY(!QFileInfo::exists(d.filePath("NewFolder")));
    QVERIFY(!QFile::exists(d.filePath("B.md")));
    QVERIFY(controller.model()->indexForPath("A.md").isValid());
#endif
}

void ProjectOperationsTests::affectedLinks()
{
    QTemporaryDir d;
    QVERIFY(write(d.filePath("A.md"), "[inside](Folder/B.md#part)\n\n`[literal](Folder/B.md)`\n"));
    QVERIFY(write(d.filePath("Folder/B.md"), "![image](../images/a.png)\n\n[own](C.md)\n"));
    QVERIFY(write(d.filePath("Folder/C.md"), "# C\n"));
    QVERIFY(QDir().mkdir(d.filePath("Dest")));
    WorkspaceController controller;
    QVERIFY(controller.openDirectory(d.path()));
    const auto before = read(d.filePath("A.md"));
    auto report = WorkspaceLinks::inspectMove(controller, "Folder", "Dest/Folder");
    QVERIFY2(report.error.isEmpty(), qPrintable(report.error));
    QCOMPARE(report.affected, 2); // incoming link and outgoing image; own C.md stays valid
    QVERIFY(report.examples.join('\n').contains("Dest/Folder/B.md#part"));
    QVERIFY(report.examples.join('\n').contains("../../images/a.png"));
    DocumentSession active;
    QVERIFY(active.openFile(d.filePath("A.md")));
    QTextCursor cursor(active.document());
    cursor.movePosition(QTextCursor::End);
    cursor.insertText("\n[unsaved](Folder/C.md)\n");
    report = WorkspaceLinks::inspectMove(controller, "Folder", "Dest/Folder", &active);
    QCOMPARE(report.affected, 3);
    QCOMPARE(read(d.filePath("A.md")), before);
    QVERIFY(active.isModified());
    active.document()->undo();
    QVERIFY(!active.isModified());
}

void ProjectOperationsTests::unreadableInspection()
{
    QTemporaryDir d;
    QVERIFY(write(d.filePath("A.md"), "ok"));
    QVERIFY(write(d.filePath("Bad.md"), QByteArray::fromHex("ff")));
    WorkspaceController controller;
    QVERIFY(controller.openDirectory(d.path()));
    QVERIFY(!WorkspaceLinks::inspectMove(controller, "A.md", "New.md").error.isEmpty());
}

void ProjectOperationsTests::dialogs()
{
    QTemporaryDir d;
    QVERIFY(write(d.filePath("A.md"), "# A\n"));
    QVERIFY(write(d.filePath("B.md"), "[a](A.md)\n"));
    QSettings settings(d.filePath("settings.ini"), QSettings::IniFormat);
    MainWindow window(settings);
    window.show();
    auto* create = window.findChild<QAction*>("createProjectFileAction");
    QVERIFY(create && !create->isEnabled());
    QVERIFY(window.openWorkspace(d.path()));
    QVERIFY(create->isEnabled());
    QTimer::singleShot(0, &window, [&] {
        auto* dialog = qobject_cast<QInputDialog*>(QApplication::activeModalWidget());
        QVERIFY(dialog); dialog->setTextValue("Created"); dialog->accept();
    });
    create->trigger();
    QVERIFY(QFile::exists(d.filePath("Created.md")));
    QTimer::singleShot(0, &window, [&] {
        auto* dialog = qobject_cast<QInputDialog*>(QApplication::activeModalWidget());
        QVERIFY(dialog); dialog->setTextValue("Cancelled.md"); dialog->reject();
    });
    create->trigger();
    QVERIFY(!QFile::exists(d.filePath("Cancelled.md")));
    auto* tree = window.findChild<QTreeView*>("workspaceTree");
    tree->setCurrentIndex(window.workspace()->model()->indexForPath("A.md"));
    for (bool accept : {false, true}) {
        QTimer::singleShot(0, &window, [&] {
            auto* dialog = qobject_cast<QInputDialog*>(QApplication::activeModalWidget());
            QVERIFY(dialog); dialog->setTextValue("Renamed.md"); dialog->accept();
            QTimer::singleShot(0, &window, [&] {
                auto* warning = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
                QVERIFY(warning);
                QCOMPARE(warning->objectName(), QString("projectLinksWarning"));
                QCOMPARE(warning->defaultButton(), warning->button(QMessageBox::Cancel));
                const auto screenshot = qEnvironmentVariable("MDGUI_PROJECT_SCREENSHOT");
                if (!screenshot.isEmpty()) { QVERIFY(warning->grab().save(screenshot)); }
                warning->button(accept ? QMessageBox::Yes : QMessageBox::Cancel)->click();
            });
        });
        window.findChild<QAction*>("renameProjectEntryAction")->trigger();
        QCOMPARE(QFile::exists(d.filePath("Renamed.md")), accept);
        QCOMPARE(QFile::exists(d.filePath("A.md")), !accept);
    }
    QCOMPARE(read(d.filePath("B.md")), QByteArray("[a](A.md)\n"));
    QTimer::singleShot(0, &window, [&] {
        auto* dialog = qobject_cast<QInputDialog*>(QApplication::activeModalWidget());
        QVERIFY(dialog); dialog->setTextValue("Dest"); dialog->accept();
    });
    window.findChild<QAction*>("createProjectDirectoryAction")->trigger();
    QVERIFY(QFileInfo(d.filePath("Dest")).isDir());
    tree->setCurrentIndex(window.workspace()->model()->indexForPath("Renamed.md"));
    QTimer::singleShot(0, &window, [&] {
        auto* dialog = qobject_cast<QInputDialog*>(QApplication::activeModalWidget());
        QVERIFY(dialog); dialog->setTextValue("Dest"); dialog->accept();
    });
    window.findChild<QAction*>("moveProjectEntryAction")->trigger();
    QVERIFY(QFile::exists(d.filePath("Dest/Renamed.md")));
    QVERIFY(!QFile::exists(d.filePath("Renamed.md")));
}

QTEST_MAIN(ProjectOperationsTests)
#include "project_operations_tests.moc"
