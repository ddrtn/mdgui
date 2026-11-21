#include "app/document_changes_bar.h"
#include "app/main_window.h"
#include "document/document_file_monitor.h"
#include "document/document_recovery.h"
#include "document/document_session.h"
#include "editor/markdown_editor.h"

#include <QAbstractButton>
#include <QApplication>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSaveFile>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTextDocument>
#include <QTimer>

namespace {
bool write(const QString& path, const QByteArray& bytes)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
}
bool replace(const QString& path, const QByteArray& bytes)
{
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
}
void answer(QMessageBox::StandardButton button)
{
    QTimer::singleShot(0, qApp, [button] {
        auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
        QVERIFY(box);
        QVERIFY(box->button(button));
        box->button(button)->click();
    });
}
} // namespace

class ExternalChangesTests : public QObject {
    Q_OBJECT
private slots:
    void atomicReplacementAndReappearance();
    void parentReappearance();
    void ownSave();
    void comparison();
    void reloadAndRetainedDraft();
    void failedDraftBlocksReload();
    void invalidUtf8KeepsEditor();
    void acknowledgementAndNewChange();
    void deletedCleanDocument();
};

void ExternalChangesTests::atomicReplacementAndReappearance()
{
    using State = DocumentSession::ExternalState;
    QTemporaryDir d;
    const QString path = d.filePath("doc.md");
    QVERIFY(write(path, "base"));
    DocumentSession session;
    QVERIFY(session.openFile(path));
    DocumentFileMonitor monitor(&session);
    QSignalSpy changes(&monitor, &DocumentFileMonitor::changed);
    QCOMPARE(monitor.status().state, State::Unchanged);
    QVERIFY(replace(path, "other"));
    QTRY_COMPARE_WITH_TIMEOUT(monitor.status().state, State::Modified, 3000);
    const auto first = monitor.status().fingerprint;
    QVERIFY(replace(path, "third"));
    QTRY_VERIFY_WITH_TIMEOUT(monitor.status().fingerprint != first, 3000);
    QVERIFY(changes.size() >= 2);
    QCOMPARE(session.sourceText(), QString("base"));
    QVERIFY(!session.isModified());
    QVERIFY(QFile::remove(path));
    QTRY_COMPARE_WITH_TIMEOUT(monitor.status().state, State::Missing, 3000);
    QVERIFY(session.isModified());
    QVERIFY(write(path, "base"));
    QTRY_COMPARE_WITH_TIMEOUT(monitor.status().state, State::Unchanged, 3000);
    QCOMPARE(session.sourceText(), QString("base"));
    QCOMPARE(session.saveFile(), DocumentSession::SaveResult::Saved);
    QVERIFY(!session.isModified());
}

void ExternalChangesTests::parentReappearance()
{
    using State = DocumentSession::ExternalState;
    QTemporaryDir d;
    QVERIFY(QDir().mkpath(d.filePath("a/b")));
    const QString path = d.filePath("a/b/doc.md");
    QVERIFY(write(path, "base"));
    DocumentSession session;
    QVERIFY(session.openFile(path));
    DocumentFileMonitor monitor(&session);
    QVERIFY(QDir(d.filePath("a")).removeRecursively());
    QTRY_COMPARE_WITH_TIMEOUT(monitor.status().state, State::Missing, 3000);
    QVERIFY(QDir().mkpath(d.filePath("a/b")));
    QVERIFY(write(path, "new"));
    QTRY_COMPARE_WITH_TIMEOUT(monitor.status().state, State::Modified, 3000);
    QCOMPARE(session.sourceText(), QString("base"));
}

void ExternalChangesTests::ownSave()
{
    QTemporaryDir d;
    const QString path = d.filePath("doc.md");
    QVERIFY(write(path, "base"));
    QSettings settings(d.filePath("settings.ini"), QSettings::IniFormat);
    MainWindow window(settings);
    QVERIFY(window.openDocument(path));
    window.editor()->insertPlainText("mine ");
    QCOMPARE(window.session()->saveFile(), DocumentSession::SaveResult::Saved);
    auto* monitor = window.findChild<DocumentFileMonitor*>();
    QVERIFY(monitor);
    QTest::qWait(400);
    QCOMPARE(monitor->status().state, DocumentSession::ExternalState::Unchanged);
    QVERIFY(window.findChild<DocumentChangesBar*>()->isHidden());
    QVERIFY(!window.session()->isModified());
}

void ExternalChangesTests::comparison()
{
    QTemporaryDir d;
    const QString path = d.filePath("doc.md");
    QVERIFY(write(path, "base"));
    QSettings settings(d.filePath("settings.ini"), QSettings::IniFormat);
    MainWindow window(settings);
    QVERIFY(window.openDocument(path));
    window.editor()->insertPlainText("mine ");
    QVERIFY(write(path, "disk version"));
    auto* bar = window.findChild<DocumentChangesBar*>();
    QTRY_VERIFY_WITH_TIMEOUT(!bar->isHidden(), 3000);
    QTimer::singleShot(0, &window, [&] {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        QVERIFY(dialog);
        QCOMPARE(dialog->objectName(), QString("compareDocumentDialog"));
        auto* editor = dialog->findChild<QPlainTextEdit*>("compareEditorText");
        auto* disk = dialog->findChild<QPlainTextEdit*>("compareDiskText");
        QVERIFY(editor && disk);
        QVERIFY(editor->isReadOnly() && disk->isReadOnly());
        QCOMPARE(editor->toPlainText(), QString("mine base"));
        QCOMPARE(disk->toPlainText(), QString("disk version"));
        const QString screenshot = qEnvironmentVariable("MDGUI_COMPARE_SCREENSHOT");
        if (!screenshot.isEmpty()) { QVERIFY(dialog->grab().save(screenshot)); }
        dialog->reject();
    });
    window.findChild<QPushButton*>("compareExternalButton")->click();
    QCOMPARE(window.session()->sourceText(), QString("mine base"));
    QVERIFY(window.session()->isModified());
    QVERIFY(window.session()->document()->isUndoAvailable());
}

void ExternalChangesTests::reloadAndRetainedDraft()
{
    QTemporaryDir d;
    const QString path = d.filePath("doc.md");
    QVERIFY(write(path, "base"));
    QSettings settings(d.filePath("settings.ini"), QSettings::IniFormat);
    MainWindow window(settings);
    QVERIFY(window.openDocument(path));
    window.editor()->insertPlainText("mine ");
    QVERIFY(write(path, "disk"));
    auto* bar = window.findChild<DocumentChangesBar*>();
    QTRY_VERIFY_WITH_TIMEOUT(!bar->isHidden(), 3000);
    auto* reload = window.findChild<QPushButton*>("reloadExternalButton");
    answer(QMessageBox::Cancel);
    reload->click();
    QCOMPARE(window.session()->sourceText(), QString("mine base"));
    answer(QMessageBox::Yes);
    reload->click();
    QCOMPARE(window.session()->sourceText(), QString("disk"));
    QVERIFY(!window.session()->isModified());
    QVERIFY(bar->isHidden());
    const auto drafts = window.recovery()->pendingEntries();
    QCOMPARE(drafts.size(), 1);
    DocumentSession recovered;
    DocumentRecovery recovery(&recovered, d.filePath("recovery"));
    QVERIFY(recovery.restore(drafts.first().id));
    QCOMPARE(recovered.sourceText(), QString("mine base"));
    QVERIFY(recovered.isModified());
    QCOMPARE(recovered.saveFile(), DocumentSession::SaveResult::Conflict);
}

void ExternalChangesTests::failedDraftBlocksReload()
{
    QTemporaryDir d;
    const QString path = d.filePath("doc.md");
    QVERIFY(write(path, "base"));
    QSettings settings(d.filePath("settings.ini"), QSettings::IniFormat);
    MainWindow window(settings);
    QVERIFY(window.openDocument(path));
    window.editor()->insertPlainText("mine ");
    QVERIFY(write(path, "disk"));
    QVERIFY(write(d.filePath("recovery"), "blocked"));
    QTRY_VERIFY_WITH_TIMEOUT(!window.findChild<DocumentChangesBar*>()->isHidden(), 3000);
    QTimer::singleShot(0, &window, [] {
        auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
        QVERIFY(box);
        QTimer::singleShot(25, qApp, [] {
            auto* error = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            QVERIFY(error);
            QVERIFY(error->button(QMessageBox::Ok));
            error->button(QMessageBox::Ok)->click();
        });
        box->button(QMessageBox::Yes)->click();
    });
    window.findChild<QPushButton*>("reloadExternalButton")->click();
    QCOMPARE(window.session()->sourceText(), QString("mine base"));
    QVERIFY(window.session()->isModified());
    QVERIFY(window.session()->document()->isUndoAvailable());
}

void ExternalChangesTests::invalidUtf8KeepsEditor()
{
    QTemporaryDir d;
    const QString path = d.filePath("doc.md");
    QVERIFY(write(path, "base"));
    QSettings settings(d.filePath("settings.ini"), QSettings::IniFormat);
    MainWindow window(settings);
    QVERIFY(window.openDocument(path));
    QVERIFY(write(path, QByteArray::fromHex("fffe00")));
    QTRY_VERIFY_WITH_TIMEOUT(!window.findChild<DocumentChangesBar*>()->isHidden(), 3000);
    answer(QMessageBox::Ok);
    window.findChild<QPushButton*>("reloadExternalButton")->click();
    QCOMPARE(window.session()->sourceText(), QString("base"));
    QCOMPARE(window.session()->filePath(), path);
    QVERIFY(window.session()->isModified());
}

void ExternalChangesTests::acknowledgementAndNewChange()
{
    QTemporaryDir d;
    const QString path = d.filePath("doc.md");
    QVERIFY(write(path, "base"));
    QSettings settings(d.filePath("settings.ini"), QSettings::IniFormat);
    MainWindow window(settings);
    QVERIFY(window.openDocument(path));
    QVERIFY(write(path, "disk"));
    auto* bar = window.findChild<DocumentChangesBar*>();
    QTRY_VERIFY_WITH_TIMEOUT(!bar->isHidden(), 3000);
    window.findChild<QPushButton*>("keepExternalButton")->click();
    QVERIFY(bar->isHidden());
    QVERIFY(window.session()->isModified());
    QCOMPARE(window.session()->saveFile(), DocumentSession::SaveResult::Conflict);
    QVERIFY(write(d.filePath("unrelated.txt"), "noise"));
    QTest::qWait(300);
    QVERIFY(bar->isHidden());
    QVERIFY(replace(path, "next version"));
    QTRY_VERIFY_WITH_TIMEOUT(!bar->isHidden(), 3000);
    QCOMPARE(window.session()->sourceText(), QString("base"));
}

void ExternalChangesTests::deletedCleanDocument()
{
    QTemporaryDir d;
    const QString path = d.filePath("doc.md");
    QVERIFY(write(path, "base"));
    QSettings settings(d.filePath("settings.ini"), QSettings::IniFormat);
    MainWindow window(settings);
    QVERIFY(window.openDocument(path));
    QVERIFY(!window.session()->isModified());
    QVERIFY(QFile::remove(path));
    QTRY_VERIFY_WITH_TIMEOUT(window.session()->isModified(), 3000);
    QCOMPARE(window.session()->sourceText(), QString("base"));
    QVERIFY(window.recovery()->checkpoint());
    answer(QMessageBox::Cancel);
    QVERIFY(!window.close());
    QVERIFY(!QFile::exists(path));
    QVERIFY(!window.findChild<QPushButton*>("reloadExternalButton")->isEnabled());
}

QTEST_MAIN(ExternalChangesTests)
#include "external_changes_tests.moc"
