#include "app/attachment_dialog.h"
#include "app/link_rewrite_dialog.h"
#include "app/main_window.h"
#include "document/document_session.h"
#include "editor/markdown_editor.h"
#include "workspace/attachment_check.h"
#include "workspace/link_rewrite.h"
#include "workspace/project_job.h"

#include <QAction>
#include <QApplication>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QLockFile>
#include <QMessageBox>
#include <QPointer>
#include <QProcess>
#include <QPushButton>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QTreeWidget>
#include <atomic>
#include <cstdlib>

namespace {
bool write(const QString& path, const QByteArray& bytes)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
}
QByteArray read(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}
bool fixture(const QTemporaryDir& root)
{
    return write(root.filePath("A.md"), QByteArray::fromHex("efbbbf")
        + "# Текст\r\n![a](old.png)\n\n`[code](old.png)`\r\n")
        && write(root.filePath("B.md"), "[b](old.png?dl=1#part)\n")
        && write(root.filePath("new.png"), "asset");
}
bool crash(const QTemporaryDir& root, const QTemporaryDir& journals)
{
    QProcess child;
    child.start(QCoreApplication::applicationFilePath(), {"--crash-link-write", root.path(), journals.path()});
    return child.waitForFinished(15000) && child.exitCode() == 91;
}
} // namespace

class ProjectTasksTests : public QObject {
    Q_OBJECT
private slots:
    void snapshotAndCancellation();
    void backgroundJob();
    void scanDialogCancellation();
    void prepareAndApply();
    void conflictsAndActiveBuffer();
    void cancelRollsBack();
    void foreignWriteIsPreserved();
    void crashRecovery();
    void lockedAndInvalidJournal();
    void committedCleanupAndRecoveryDialog();
    void rewriteDialog();
};

void ProjectTasksTests::snapshotAndCancellation()
{
    QTemporaryDir root;
    for (int i = 0; i < 12; ++i) { QVERIFY(write(root.filePath(QString::number(i) + ".md"), "![x](missing.png)")); }
    bool stop = false;
    AttachmentCheck::Request request{root.path(), {}, {}, true, {}};
    const auto report = AttachmentCheck::run(request, [&] { return stop; }, [&](const QString&, int files) { stop = files == 3; });
    QVERIFY(report.cancelled); QVERIFY(!report.complete);
    QCOMPARE(report.checkedFiles, 3);
    QVERIFY(!report.issues.isEmpty());
    request = {{}, root.filePath("0.md"), "[snapshot](unsaved.pdf)", false, {}};
    const auto current = AttachmentCheck::run(request);
    QCOMPARE(current.issues.size(), 1);
    QCOMPARE(current.issues[0].address, QString("unsaved.pdf"));
    QCOMPARE(read(root.filePath("0.md")), QByteArray("![x](missing.png)"));
}

void ProjectTasksTests::backgroundJob()
{
    QObject owner;
    std::atomic_bool worker{false};
    auto* job = new ProjectJob([&](const auto& cancel, const auto& update) {
        worker = QThread::currentThread() != qApp->thread();
        for (int i = 0; i < 100 && !cancel(); ++i) { update("file", i); QThread::msleep(5); }
    }, &owner);
    QSignalSpy completed(job, &QThread::finished);
    job->start(QThread::LowPriority);
    bool heartbeat = false;
    QTimer::singleShot(0, &owner, [&] { heartbeat = true; });
    QTRY_VERIFY(heartbeat && worker.load());
    job->requestInterruption();
    QTRY_COMPARE(completed.size(), 1);
}

void ProjectTasksTests::scanDialogCancellation()
{
    QTemporaryDir root;
    for (int i = 0; i < 100; ++i) { QVERIFY(write(root.filePath(QString::number(i) + ".md"), "[x](missing.pdf)")); }
    QSettings settings(root.filePath("settings.ini"), QSettings::IniFormat);
    MainWindow window(settings);
    QVERIFY(window.openWorkspace(root.path()));
    window.findChild<QAction*>("checkProjectAttachments")->trigger();
    QPointer<AttachmentDialog> dialog = window.findChild<AttachmentDialog*>();
    QVERIFY(dialog && dialog->isScanning());
    dialog->findChild<QPushButton*>("cancelAttachmentScan")->click();
    QTRY_VERIFY_WITH_TIMEOUT(!dialog->isScanning(), 15000);
    QVERIFY(dialog->findChild<QLabel*>("attachmentCheckStatus")->text().contains("отменена"));
    dialog->findChild<QPushButton*>("refreshAttachments")->click();
    QVERIFY(dialog->isScanning());
    dialog->close();
    QTRY_VERIFY(dialog.isNull());
    QCOMPARE(read(root.filePath("0.md")), QByteArray("[x](missing.pdf)"));
}

void ProjectTasksTests::prepareAndApply()
{
    QTemporaryDir root, journals;
    QVERIFY(fixture(root));
    const auto before = read(root.filePath("A.md"));
    const auto plan = LinkRewrite::prepare(root.path(), "old.png", "new.png");
    QVERIFY2(plan.error.isEmpty(), qPrintable(plan.error));
    QCOMPARE(plan.files.size(), 2); QCOMPARE(plan.changes.size(), 2);
    QCOMPARE(read(root.filePath("A.md")), before);
    const auto result = LinkRewrite::apply(plan, journals.path());
    QVERIFY2(result.success, qPrintable(result.error));
    auto expected = before; expected.replace("![a](old.png)", "![a](new.png)");
    QCOMPARE(read(root.filePath("A.md")), expected);
    QCOMPARE(read(root.filePath("B.md")), QByteArray("[b](new.png?dl=1#part)\n"));
    QVERIFY(LinkRewrite::pending(journals.path()).isEmpty());
}

void ProjectTasksTests::conflictsAndActiveBuffer()
{
    QTemporaryDir root, journals;
    QVERIFY(fixture(root));
    const auto plan = LinkRewrite::prepare(root.path(), "old.png", "new.png");
    QVERIFY(LinkRewrite::touches(plan, root.filePath("A.md"), "unsaved"));
    QVERIFY(!LinkRewrite::apply(plan, journals.path(), root.filePath("A.md")).success);
    QVERIFY(write(root.filePath("extra.md"), "new doc"));
    QVERIFY(!LinkRewrite::apply(plan, journals.path()).success);
    QVERIFY(QFile::remove(root.filePath("extra.md")));
    QVERIFY(write(root.filePath("B.md"), "foreign"));
    QVERIFY(!LinkRewrite::apply(plan, journals.path()).success);
    QCOMPARE(read(root.filePath("B.md")), QByteArray("foreign"));
    QVERIFY(LinkRewrite::pending(journals.path()).isEmpty());
    QVERIFY(!LinkRewrite::prepare(root.path(), "../escape", "new.png").error.isEmpty());
    QVERIFY(!LinkRewrite::prepare(root.path(), "old.png", "absent.png").error.isEmpty());
    QVERIFY(write(journals.filePath("blocked"), "file"));
    const auto fresh = LinkRewrite::prepare(root.path(), "old.png", "new.png");
    QVERIFY(!LinkRewrite::apply(fresh, journals.filePath("blocked")).success);
}

void ProjectTasksTests::cancelRollsBack()
{
    QTemporaryDir root, journals;
    QVERIFY(fixture(root));
    const auto a = read(root.filePath("A.md")), b = read(root.filePath("B.md"));
    const auto plan = LinkRewrite::prepare(root.path(), "old.png", "new.png");
    bool stop = false;
    const auto result = LinkRewrite::apply(plan, journals.path(), {}, [&] { return stop; },
        [&](const QString&, int files) { stop = files == 1; });
    QVERIFY(!result.success);
    QCOMPARE(read(root.filePath("A.md")), a); QCOMPARE(read(root.filePath("B.md")), b);
    QVERIFY(LinkRewrite::pending(journals.path()).isEmpty());
}

void ProjectTasksTests::foreignWriteIsPreserved()
{
    QTemporaryDir root, journals;
    QVERIFY(fixture(root));
    const auto a = read(root.filePath("A.md")), b = read(root.filePath("B.md"));
    const auto plan = LinkRewrite::prepare(root.path(), "old.png", "new.png");
    const auto result = LinkRewrite::apply(plan, journals.path(), {}, {}, [&](const QString&, int files) {
        if (files == 1) { write(root.filePath("B.md"), "foreign version"); }
    });
    QVERIFY(!result.success);
    QCOMPARE(read(root.filePath("A.md")), a);
    QCOMPARE(read(root.filePath("B.md")), QByteArray("foreign version"));
    const auto pending = LinkRewrite::pending(journals.path());
    QCOMPARE(pending.size(), 1);
    QVERIFY(!LinkRewrite::recover(journals.path(), pending[0].id).success);
    QVERIFY(write(root.filePath("B.md"), b));
    QVERIFY(LinkRewrite::recover(journals.path(), pending[0].id).success);
}

void ProjectTasksTests::crashRecovery()
{
    QTemporaryDir root, journals;
    QVERIFY(fixture(root));
    const auto a = read(root.filePath("A.md")), b = read(root.filePath("B.md"));
    QVERIFY(crash(root, journals));
    QVERIFY(read(root.filePath("A.md")) != a);
    const auto pending = LinkRewrite::pending(journals.path());
    QCOMPARE(pending.size(), 1);
    const auto result = LinkRewrite::recover(journals.path(), pending[0].id);
    QVERIFY2(result.success, qPrintable(result.error));
    QCOMPARE(read(root.filePath("A.md")), a); QCOMPARE(read(root.filePath("B.md")), b);
    QVERIFY(LinkRewrite::pending(journals.path()).isEmpty());
}

void ProjectTasksTests::lockedAndInvalidJournal()
{
    QTemporaryDir root, journals;
    QVERIFY(fixture(root)); QVERIFY(crash(root, journals));
    const auto entry = LinkRewrite::pending(journals.path()).value(0);
    QVERIFY(!entry.id.isEmpty());
    const QString path = journals.filePath(entry.id + ".json");
    QLockFile lock(path + ".lock");
    QVERIFY(lock.tryLock(0));
    QVERIFY(!LinkRewrite::recover(journals.path(), entry.id).success);
    lock.unlock();
    auto json = QJsonDocument::fromJson(read(path)).object();
    json["version"] = 99;
    QVERIFY(write(path, QJsonDocument(json).toJson()));
    QVERIFY(!LinkRewrite::recover(journals.path(), entry.id).success);
    QVERIFY(QFile::exists(path));
    QVERIFY(!LinkRewrite::recover(journals.path(), "../other").success);
}

void ProjectTasksTests::rewriteDialog()
{
    QTemporaryDir root;
    QVERIFY(fixture(root));
    const auto a = read(root.filePath("A.md"));
    QSettings settings(root.filePath("settings.ini"), QSettings::IniFormat);
    MainWindow window(settings); window.show();
    QVERIFY(window.openWorkspace(root.path()));
    window.findChild<QAction*>("rewriteProjectLinks")->trigger();
    auto* dialog = window.findChild<LinkRewriteDialog*>("linkRewriteDialog");
    QVERIFY(dialog);
    dialog->findChild<QLineEdit*>("oldLinkPath")->setText("old.png");
    dialog->findChild<QLineEdit*>("newLinkPath")->setText("new.png");
    QVERIFY(window.openDocument(root.filePath("A.md")));
    window.editor()->insertPlainText("unsaved ");
    dialog->findChild<QPushButton*>("prepareLinkChanges")->click();
    QTRY_VERIFY_WITH_TIMEOUT(!dialog->isBusy(), 15000);
    QCOMPARE(dialog->findChild<QTreeWidget*>("linkChanges")->topLevelItemCount(), 2);
    auto* apply = dialog->findChild<QPushButton*>("applyLinkChanges");
    QVERIFY(!apply->isEnabled());
    QVERIFY(window.session()->isModified());
    QCOMPARE(read(root.filePath("A.md")), a);
    window.editor()->undo();
    QVERIFY(window.closeDocument());
    dialog->findChild<QPushButton*>("prepareLinkChanges")->click();
    QTRY_VERIFY_WITH_TIMEOUT(!dialog->isBusy(), 15000);
    QVERIFY(apply->isEnabled());
    const auto screenshot = qEnvironmentVariable("MDGUI_LINK_REWRITE_SCREENSHOT");
    if (!screenshot.isEmpty()) { QVERIFY(dialog->grab().save(screenshot)); }
    for (auto answer : {QMessageBox::Cancel, QMessageBox::Yes}) {
        QTimer::singleShot(0, dialog, [answer] {
            auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            QVERIFY(box); box->button(answer)->click();
        });
        apply->click();
        QTRY_VERIFY_WITH_TIMEOUT(!dialog->isBusy(), 15000);
        if (answer == QMessageBox::Cancel) { QCOMPARE(read(root.filePath("A.md")), a); }
    }
    QVERIFY(read(root.filePath("A.md")) != a);
    QVERIFY(!window.session()->isModified());
}

void ProjectTasksTests::committedCleanupAndRecoveryDialog()
{
    QTemporaryDir root, journals;
    QVERIFY(fixture(root));
    const auto a = read(root.filePath("A.md"));
    QVERIFY(crash(root, journals));
    const auto entry = LinkRewrite::pending(journals.path()).value(0);
    const QString path = journals.filePath(entry.id + ".json");
    auto json = QJsonDocument::fromJson(read(path)).object();
    // Simulate death after all documents and the committed marker were saved.
    const auto plan = LinkRewrite::prepare(root.path(), "old.png", "new.png");
    for (const auto& file : plan.files) { QVERIFY(write(root.filePath(file.relative), file.replacement)); }
    json["state"] = "committed";
    QVERIFY(write(path, QJsonDocument(json).toJson()));
    const auto updated = read(root.filePath("A.md"));
    QVERIFY(updated != a);
    QVERIFY(LinkRewrite::recover(journals.path(), entry.id).success);
    QCOMPARE(read(root.filePath("A.md")), updated);
    QVERIFY(LinkRewrite::pending(journals.path()).isEmpty());

    QVERIFY(fixture(root)); QVERIFY(crash(root, journals));
    QSettings settings(root.filePath("settings.ini"), QSettings::IniFormat);
    MainWindow window(settings);
    auto* dialog = new LinkRewriteDialog(window.workspace(), window.session(), journals.path(), true, &window);
    dialog->show();
    auto* table = dialog->findChild<QTreeWidget*>("linkChanges");
    QCOMPARE(table->topLevelItemCount(), 1); table->setCurrentItem(table->topLevelItem(0));
    QTimer::singleShot(0, dialog, [] {
        auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
        QVERIFY(box); box->button(QMessageBox::Yes)->click();
    });
    dialog->findChild<QPushButton*>("applyLinkChanges")->click();
    QTRY_VERIFY_WITH_TIMEOUT(!dialog->isBusy(), 15000);
    QCOMPARE(read(root.filePath("A.md")), a);
    QCOMPARE(table->topLevelItemCount(), 0);
    dialog->close();
}

int main(int argc, char** argv)
{
    QApplication application(argc, argv);
    const auto args = application.arguments();
    if (args.size() == 4 && args[1] == "--crash-link-write") {
        const auto plan = LinkRewrite::prepare(args[2], "old.png", "new.png");
        LinkRewrite::apply(plan, args[3], {}, {}, [](const QString&, int written) {
            if (written == 1) { std::_Exit(91); }
        });
        return 92;
    }
    ProjectTasksTests tests;
    return QTest::qExec(&tests, argc, argv);
}
#include "project_tasks_tests.moc"
