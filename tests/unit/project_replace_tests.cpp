#include "app/link_rewrite_dialog.h"
#include "app/main_window.h"
#include "app/project_replace_dialog.h"
#include "document/document_session.h"
#include "document/source_patch.h"
#include "editor/markdown_editor.h"
#include "workspace/link_rewrite.h"
#include "workspace/project_replace.h"
#include "workspace/project_transaction.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QDir>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QLockFile>
#include <QMessageBox>
#include <QPointer>
#include <QProcess>
#include <QPushButton>
#include <QSettings>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QTreeWidget>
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
ProjectReplace::Request request(const QTemporaryDir& root, const QString& replacement = "new")
{
    return {root.path(), {"needle", false, false}, replacement, {}};
}
bool crash(const QTemporaryDir& root, const QTemporaryDir& journals)
{
    QProcess child;
    child.start(QCoreApplication::applicationFilePath(), {"--crash-project-replace", root.path(), journals.path()});
    return child.waitForFinished(15000) && child.exitCode() == 91;
}
void answer(QMessageBox::StandardButton button, QObject* owner)
{
    QTimer::singleShot(0, owner, [button] {
        auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
        QVERIFY(box); box->button(button)->click();
    });
}
} // namespace

class ProjectReplaceTests : public QObject {
    Q_OBJECT
private slots:
    void literalSourceAndFormat();
    void emptyOutputAndNoop();
    void sourcePatchBoundaries();
    void limits_data();
    void limits();
    void cancelledOrInvalidPreparation();
    void conflicts_data();
    void conflicts();
    void activeDocument();
    void cancelRollsBack();
    void foreignWriteAndRecovery();
    void crashAndSharedRecovery();
    void dialogPreviewAndApply();
    void dialogInvalidationAndCancellation();
    void dialogRecovery();
};

void ProjectReplaceTests::literalSourceAndFormat()
{
    QTemporaryDir root, journals;
    const auto original = QByteArray::fromHex("efbbbf")
        + QByteArray("# Иголка\r\nиголка иголками\n`ИГОЛКА`\r$\\text{иголка}$\r\n");
    QVERIFY(write(root.filePath("A.md"), original));
    QVERIFY(QDir(root.path()).mkpath("sub"));
    QVERIFY(write(root.filePath("sub/B.MARKDOWN"), "[Иголка](Иголка.png)\n"));
    QVERIFY(write(root.filePath("asset.txt"), "Иголка"));
    for (const auto& dir : {".git", ".mdgui"}) {
        QVERIFY(QDir(root.path()).mkdir(dir));
        QVERIFY(write(root.filePath(QString(dir) + "/hidden.md"), "Иголка"));
    }
#ifndef Q_OS_WIN
    QVERIFY(QFile::link(root.filePath("A.md"), root.filePath("alias.md")));
#endif
    auto query = request(root); query.query = {"иголка", false, true}; query.replacement = "Нить";
    const auto plan = ProjectReplace::prepare(query);
    QVERIFY2(plan.error.isEmpty(), qPrintable(plan.error));
    QCOMPARE(plan.checked.size(), 2); QCOMPARE(plan.files.size(), 2); QCOMPARE(plan.changes.size(), 6);
    QCOMPARE(plan.changes[1].line, 2); QCOMPARE(plan.changes[1].column, 1);
    QCOMPARE(read(root.filePath("A.md")), original);
    QVERIFY(!QFile::exists(root.filePath(".mdgui/layout.json")));
    const auto result = ProjectTransaction::apply(plan, journals.path());
    QVERIFY2(result.success, qPrintable(result.error));
    QCOMPARE(read(root.filePath("A.md")), QByteArray::fromHex("efbbbf")
        + QByteArray("# Нить\r\nНить иголками\n`Нить`\r$\\text{Нить}$\r\n"));
    QCOMPARE(read(root.filePath("sub/B.MARKDOWN")), QByteArray("[Нить](Нить.png)\n"));
    QCOMPARE(read(root.filePath("asset.txt")), QByteArray("Иголка"));
    QCOMPARE(read(root.filePath(".git/hidden.md")), QByteArray("Иголка"));
    QVERIFY(ProjectTransaction::pending(journals.path()).isEmpty());
    query.query.caseSensitive = true;
    const auto sensitive = ProjectReplace::prepare(query);
    QVERIFY(sensitive.error.isEmpty()); QVERIFY(sensitive.files.isEmpty());
}

void ProjectReplaceTests::emptyOutputAndNoop()
{
    QTemporaryDir root, journals;
    QVERIFY(write(root.filePath("A.md"), "needle"));
    QVERIFY(write(root.filePath("B.md"), "needleneedle"));
    auto plan = ProjectReplace::prepare(request(root, "needle"));
    QVERIFY(plan.error.isEmpty()); QVERIFY(plan.files.isEmpty()); QVERIFY(plan.changes.isEmpty());
    QVERIFY(!ProjectTransaction::apply(plan, journals.path()).success);
    plan = ProjectReplace::prepare(request(root, ""));
    QVERIFY(plan.error.isEmpty()); QCOMPARE(plan.changes.size(), 3);
    QVERIFY(plan.files[0].replacement.isEmpty());
    QVERIFY(ProjectTransaction::apply(plan, journals.path()).success);
    QVERIFY(QFile::exists(root.filePath("A.md"))); QCOMPARE(QFileInfo(root.filePath("A.md")).size(), 0);
    QCOMPARE(QFileInfo(root.filePath("B.md")).size(), 0);
    QVERIFY(write(root.filePath("A.md"), "needle"));
    plan = ProjectReplace::prepare(request(root, "needle needle"));
    QCOMPARE(plan.changes.size(), 1);
    QVERIFY(ProjectTransaction::apply(plan, journals.path()).success);
    QCOMPARE(read(root.filePath("A.md")), QByteArray("needle needle"));
}

void ProjectReplaceTests::sourcePatchBoundaries()
{
    const QByteArray bytes = QByteArray::fromHex("efbbbf") + "a\r\nb\nc\r";
    const auto patched = SourcePatch::apply(bytes, "a\nb\nc\n", {{2, 1, "x\ny"}}, "\r\n");
    QVERIFY(patched); QCOMPARE(*patched, QByteArray::fromHex("efbbbf") + "a\r\nx\r\ny\nc\r");
    QVERIFY(!SourcePatch::apply(bytes, "wrong", {{0, 1, "x"}}));
    QVERIFY(!SourcePatch::apply(bytes, "a\nb\nc\n", {{-1, 1, "x"}}));
    QVERIFY(!SourcePatch::apply(bytes, "a\nb\nc\n", {{0, 2, "x"}, {1, 1, "y"}}));
    QVERIFY(!SourcePatch::apply(bytes, "a\nb\nc\n", {{0, 100, "x"}}));
    QVERIFY(!SourcePatch::apply(QByteArray::fromHex("ff"), QString(QChar::ReplacementCharacter), {}));
    const QString emoji = QString::fromUtf8("😀");
    QVERIFY(!SourcePatch::apply(emoji.toUtf8(), emoji, {{1, 1, "x"}}));
    const auto empty = SourcePatch::apply("a", "a", {{0, 1, ""}});
    QVERIFY(empty); QVERIFY(empty->isEmpty());
    QVERIFY(!SourcePatch::apply("a", "a", {{0, 1, "too long"}}, "\n", 3));
    const auto reduced = SourcePatch::apply("aaaab", "aaaab", {{0, 4, ""}, {4, 1, "XYZ"}}, "\n", 3);
    QVERIFY(reduced); QCOMPARE(*reduced, QByteArray("XYZ"));
}

void ProjectReplaceTests::limits_data()
{
    QTest::addColumn<QString>("limit");
    for (const auto& name : {"files", "matches", "changedFiles", "bytes", "total", "backup", "output"}) {
        QTest::newRow(name) << QString(name);
    }
}
void ProjectReplaceTests::limits()
{
    QFETCH(QString, limit);
    QTemporaryDir root, journals;
    QVERIFY(write(root.filePath("A.md"), "needle needle"));
    QVERIFY(write(root.filePath("B.md"), "needle"));
    auto query = request(root);
    if (limit == "files") { query.limits.files = 1; }
    if (limit == "matches") { query.limits.matches = 1; }
    if (limit == "changedFiles") { query.limits.changedFiles = 1; }
    if (limit == "bytes") { query.limits.bytesPerFile = 3; }
    if (limit == "total") { query.limits.totalBytes = 14; }
    if (limit == "backup") { query.limits.backupBytes = 14; }
    if (limit == "output") { query.replacement = QString(3 * 1024 * 1024, 'x'); }
    const auto plan = ProjectReplace::prepare(query);
    QVERIFY2(!plan.error.isEmpty(), qPrintable(limit));
    QVERIFY(!ProjectTransaction::apply(plan, journals.path()).success);
    QCOMPARE(read(root.filePath("A.md")), QByteArray("needle needle"));
    QCOMPARE(read(root.filePath("B.md")), QByteArray("needle"));
    QVERIFY(ProjectTransaction::pending(journals.path()).isEmpty());
}

void ProjectReplaceTests::cancelledOrInvalidPreparation()
{
    QTemporaryDir root, journals;
    QVERIFY(write(root.filePath("A.md"), "needle"));
    bool stop = false;
    auto plan = ProjectReplace::prepare(request(root), [&] { return stop; }, [&](const QString&, int) { stop = true; });
    QVERIFY(!plan.error.isEmpty()); QVERIFY(!ProjectTransaction::apply(plan, journals.path()).success);
    QVERIFY(write(root.filePath("Z.md"), QByteArray::fromHex("ff")));
    plan = ProjectReplace::prepare(request(root));
    QVERIFY(!plan.error.isEmpty()); QVERIFY(!plan.files.isEmpty());
    QVERIFY(!ProjectTransaction::apply(plan, journals.path()).success);
    auto empty = request(root); empty.query.text.clear();
    QVERIFY(!ProjectReplace::prepare(empty).error.isEmpty());
    empty = request(root); empty.root.clear(); QVERIFY(!ProjectReplace::prepare(empty).error.isEmpty());
    QCOMPARE(read(root.filePath("A.md")), QByteArray("needle"));
}

void ProjectReplaceTests::conflicts_data()
{
    QTest::addColumn<QString>("change");
    for (const auto& name : {"changed", "unchanged", "added", "removed", "journal"}) {
        QTest::newRow(name) << QString(name);
    }
}
void ProjectReplaceTests::conflicts()
{
    QFETCH(QString, change);
    QTemporaryDir root, journals;
    QVERIFY(write(root.filePath("A.md"), "needle"));
    QVERIFY(write(root.filePath("B.md"), "untouched"));
    const auto plan = ProjectReplace::prepare(request(root));
    QString storage = journals.path();
    if (change == "changed") { QVERIFY(write(root.filePath("A.md"), "foreign")); }
    if (change == "unchanged") { QVERIFY(write(root.filePath("B.md"), "foreign")); }
    if (change == "added") { QVERIFY(write(root.filePath("C.md"), "needle")); }
    if (change == "removed") { QVERIFY(QFile::remove(root.filePath("B.md"))); }
    if (change == "journal") { storage = journals.filePath("file"); QVERIFY(write(storage, "blocked")); }
    const auto beforeA = read(root.filePath("A.md")), beforeB = read(root.filePath("B.md"));
    QVERIFY(!ProjectTransaction::apply(plan, storage).success);
    QCOMPARE(read(root.filePath("A.md")), beforeA); QCOMPARE(read(root.filePath("B.md")), beforeB);
    QVERIFY(ProjectTransaction::pending(journals.path()).isEmpty());
}

void ProjectReplaceTests::activeDocument()
{
    QTemporaryDir root, journals, outside;
    QVERIFY(write(root.filePath("A.md"), "needle")); QVERIFY(write(root.filePath("B.md"), "untouched"));
    const auto plan = ProjectReplace::prepare(request(root));
    QVERIFY(ProjectReplace::touches(plan, root.filePath("A.md"), "unsaved"));
    QVERIFY(ProjectReplace::touches(plan, root.filePath("B.md"), "unsaved needle"));
    QVERIFY(!ProjectReplace::touches(plan, root.filePath("B.md"), "untouched"));
    QVERIFY(!ProjectReplace::touches(plan, outside.filePath("X.md"), "needle"));
    QVERIFY(!ProjectTransaction::apply(plan, journals.path(), root.filePath("A.md")).success);
    QCOMPARE(read(root.filePath("A.md")), QByteArray("needle"));
    QVERIFY(ProjectTransaction::apply(plan, journals.path(), root.filePath("B.md")).success);
}

void ProjectReplaceTests::cancelRollsBack()
{
    QTemporaryDir root, journals;
    QVERIFY(write(root.filePath("A.md"), "needle")); QVERIFY(write(root.filePath("B.md"), "needle"));
    const auto plan = ProjectReplace::prepare(request(root, ""));
    bool stop = false;
    const auto result = ProjectTransaction::apply(plan, journals.path(), {}, [&] { return stop; },
        [&](const QString& path, int files) {
            QCOMPARE(read(path), QByteArray()); stop = files == 1;
        });
    QVERIFY(!result.success);
    QCOMPARE(read(root.filePath("A.md")), QByteArray("needle"));
    QCOMPARE(read(root.filePath("B.md")), QByteArray("needle"));
    QVERIFY(ProjectTransaction::pending(journals.path()).isEmpty());
}

void ProjectReplaceTests::foreignWriteAndRecovery()
{
    QTemporaryDir root, journals;
    QVERIFY(write(root.filePath("A.md"), "needle")); QVERIFY(write(root.filePath("B.md"), "needle"));
    const auto plan = ProjectReplace::prepare(request(root));
    const auto result = ProjectTransaction::apply(plan, journals.path(), {}, {}, [&](const QString&, int files) {
        if (files == 1) { write(root.filePath("B.md"), "foreign"); }
    });
    QVERIFY(!result.success);
    QCOMPARE(read(root.filePath("A.md")), QByteArray("needle"));
    QCOMPARE(read(root.filePath("B.md")), QByteArray("foreign"));
    const auto entry = ProjectTransaction::pending(journals.path()).value(0); QVERIFY(!entry.id.isEmpty());
    QVERIFY(!ProjectTransaction::recover(journals.path(), entry.id).success);
    QVERIFY(write(root.filePath("B.md"), "needle"));
    QVERIFY(ProjectTransaction::recover(journals.path(), entry.id).success);
    QVERIFY(ProjectTransaction::pending(journals.path()).isEmpty());
}

void ProjectReplaceTests::crashAndSharedRecovery()
{
    QTemporaryDir root, journals;
    QVERIFY(write(root.filePath("A.md"), "needle")); QVERIFY(write(root.filePath("B.md"), "needle"));
    QVERIFY(crash(root, journals));
    QCOMPARE(QFileInfo(root.filePath("A.md")).size(), 0);
    const auto entry = ProjectTransaction::pending(journals.path()).value(0); QVERIFY(!entry.id.isEmpty());
    QLockFile lock(journals.filePath(entry.id + ".json.lock"));
    QVERIFY(lock.tryLock(0)); QVERIFY(!ProjectTransaction::recover(journals.path(), entry.id).success); lock.unlock();
    // The same v1 journal can be recovered through the legacy link API.
    QVERIFY(LinkRewrite::recover(journals.path(), entry.id).success);
    QCOMPARE(read(root.filePath("A.md")), QByteArray("needle"));
    QCOMPARE(read(root.filePath("B.md")), QByteArray("needle"));
}

void ProjectReplaceTests::dialogPreviewAndApply()
{
    QTemporaryDir root;
    QVERIFY(write(root.filePath("A.md"), "# needle\r\nneedle\r\n"));
    QSettings settings(root.filePath("settings.ini"), QSettings::IniFormat);
    MainWindow window(settings); window.show();
    auto* action = window.findChild<QAction*>("replaceProjectText"); QVERIFY(action && !action->isEnabled());
    QVERIFY(window.openWorkspace(root.path())); QVERIFY(action->isEnabled()); action->trigger();
    auto* dialog = window.findChild<ProjectReplaceDialog*>(); QVERIFY(dialog);
    auto* query = dialog->findChild<QLineEdit*>("projectReplaceQuery"); query->setText("needle");
    dialog->findChild<QLineEdit*>("projectReplaceText")->setText("Новый текст");
    auto* prepare = dialog->findChild<QPushButton*>("prepareProjectReplacement");
    auto* apply = dialog->findChild<QPushButton*>("applyProjectReplacement");
    QVERIFY(window.openDocument(root.filePath("A.md"))); window.editor()->insertPlainText("draft ");
    prepare->click(); QTRY_VERIFY_WITH_TIMEOUT(!dialog->isBusy(), 15000);
    QVERIFY(!apply->isEnabled()); QVERIFY(window.session()->isModified());
    QCOMPARE(read(root.filePath("A.md")), QByteArray("# needle\r\nneedle\r\n"));
    window.editor()->undo(); QVERIFY(window.closeDocument());
    prepare->click(); QTRY_VERIFY_WITH_TIMEOUT(!dialog->isBusy(), 15000);
    QVERIFY(apply->isEnabled());
    auto* table = dialog->findChild<QTreeWidget*>("projectReplaceChanges"); QCOMPARE(table->topLevelItemCount(), 2);
    QCOMPARE(table->topLevelItem(1)->text(0), QString("A.md:2:1"));
    QCOMPARE(table->topLevelItem(0)->text(1), QString("# needle"));
    QCOMPARE(table->topLevelItem(0)->text(2), QString("# Новый текст"));
    const auto screenshot = qEnvironmentVariable("MDGUI_PROJECT_REPLACE_SCREENSHOT");
    if (!screenshot.isEmpty()) { QVERIFY(dialog->grab().save(screenshot)); }
    answer(QMessageBox::Cancel, dialog); apply->click(); QVERIFY(apply->isEnabled());
    QCOMPARE(read(root.filePath("A.md")), QByteArray("# needle\r\nneedle\r\n"));
    answer(QMessageBox::Yes, dialog); apply->click();
    QTRY_VERIFY_WITH_TIMEOUT(!dialog->isBusy(), 15000);
    QCOMPARE(read(root.filePath("A.md")), QByteArray("# Новый текст\r\nНовый текст\r\n"));
    QVERIFY(!apply->isEnabled()); QVERIFY(!window.session()->isModified()); dialog->close();
}

void ProjectReplaceTests::dialogInvalidationAndCancellation()
{
    QTemporaryDir root;
    QVERIFY(write(root.filePath("A.md"), "needle"));
    QVERIFY(write(root.filePath("B.md"), "untouched"));
    QSettings settings(root.filePath("settings.ini"), QSettings::IniFormat);
    MainWindow window(settings); window.show(); QVERIFY(window.openWorkspace(root.path()));
    window.findChild<QAction*>("replaceProjectText")->trigger();
    QPointer<ProjectReplaceDialog> dialog = window.findChild<ProjectReplaceDialog*>(); QVERIFY(dialog);
    auto* query = dialog->findChild<QLineEdit*>("projectReplaceQuery"); query->setText("needle");
    auto* prepare = dialog->findChild<QPushButton*>("prepareProjectReplacement");
    auto* apply = dialog->findChild<QPushButton*>("applyProjectReplacement");
    prepare->click(); dialog->findChild<QPushButton*>("cancelProjectReplacement")->click();
    QTRY_VERIFY_WITH_TIMEOUT(!dialog->isBusy(), 15000);
    QVERIFY(!apply->isEnabled()); QVERIFY(dialog->findChild<QLabel*>("projectReplaceStatus")->text().contains("отменена"));
    prepare->click(); QTRY_VERIFY_WITH_TIMEOUT(!dialog->isBusy(), 15000); QVERIFY(apply->isEnabled());
    dialog->findChild<QCheckBox*>("projectReplaceWords")->setChecked(true); QVERIFY(!apply->isEnabled());
    prepare->click(); QTRY_VERIFY_WITH_TIMEOUT(!dialog->isBusy(), 15000); QVERIFY(apply->isEnabled());
    QVERIFY(window.openDocument(root.filePath("B.md"))); QVERIFY(!apply->isEnabled());
    prepare->click(); QTRY_VERIFY_WITH_TIMEOUT(!dialog->isBusy(), 15000); QVERIFY(apply->isEnabled());
    QTimer::singleShot(0, dialog, [&] {
        window.editor()->insertPlainText("dirty ");
        auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget()); QVERIFY(box);
        box->button(QMessageBox::Yes)->click();
    });
    apply->click(); QVERIFY(!dialog->isBusy());
    QCOMPARE(read(root.filePath("A.md")), QByteArray("needle")); window.editor()->undo();
    prepare->click(); QVERIFY(dialog->isBusy()); dialog->close(); QTRY_VERIFY(dialog.isNull());
    QCOMPARE(read(root.filePath("A.md")), QByteArray("needle"));
}

void ProjectReplaceTests::dialogRecovery()
{
    QTemporaryDir root, journals;
    QVERIFY(write(root.filePath("A.md"), "needle")); QVERIFY(crash(root, journals));
    QSettings settings(root.filePath("settings.ini"), QSettings::IniFormat);
    MainWindow window(settings); window.show();
    auto* dialog = new LinkRewriteDialog(window.workspace(), window.session(), journals.path(), true, &window);
    dialog->show();
    QVERIFY(dialog->windowTitle().contains("проекта"));
    auto* table = dialog->findChild<QTreeWidget*>("linkChanges"); QCOMPARE(table->topLevelItemCount(), 1);
    table->setCurrentItem(table->topLevelItem(0)); answer(QMessageBox::Yes, dialog);
    dialog->findChild<QPushButton*>("applyLinkChanges")->click();
    QTRY_VERIFY_WITH_TIMEOUT(!dialog->isBusy(), 15000);
    QCOMPARE(table->topLevelItemCount(), 0); QCOMPARE(read(root.filePath("A.md")), QByteArray("needle"));
    dialog->close();
}

int main(int argc, char** argv)
{
    QApplication application(argc, argv);
    const auto args = application.arguments();
    if (args.size() == 4 && args[1] == "--crash-project-replace") {
        const auto plan = ProjectReplace::prepare({args[2], {"needle"}, "", {}});
        ProjectTransaction::apply(plan, args[3], {}, {}, [](const QString&, int written) {
            if (written == 1) { std::_Exit(91); }
        });
        return 92;
    }
    ProjectReplaceTests tests;
    return QTest::qExec(&tests, argc, argv);
}
#include "project_replace_tests.moc"
