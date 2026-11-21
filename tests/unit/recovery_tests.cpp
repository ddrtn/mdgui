#include "app/main_window.h"
#include "document/document_recovery.h"
#include "document/document_session.h"
#include "editor/markdown_editor.h"
#include "workspace/workspace_controller.h"

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QDir>
#include <QDialog>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QListWidget>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTextCursor>
#include <QTextDocument>
#include <QTimer>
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

void append(DocumentSession& session, const QString& text)
{
    QTextCursor cursor(session.document());
    cursor.movePosition(QTextCursor::End);
    cursor.insertText(text);
}

void answer(QMessageBox::StandardButton button)
{
    QTimer::singleShot(0, qApp, [button] {
        auto* dialog = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
        QVERIFY(dialog);
        QVERIFY(dialog->button(button));
        dialog->button(button)->click();
    });
}

QString seedDraft(const QString& root, const QString& text = QStringLiteral("Черновик\u00a0текста"))
{
    QString id;
    {
        DocumentSession session;
        DocumentRecovery recovery(&session, root);
        append(session, text);
        recovery.setCursorPosition(4);
        if (!recovery.checkpoint()) {
            return {};
        }
    }
    DocumentSession session;
    DocumentRecovery reader(&session, root);
    const auto entries = reader.pendingEntries();
    if (entries.size() == 1) {
        id = entries.first().id;
    }
    return id;
}
} // namespace

class RecoveryTests : public QObject {
    Q_OBJECT
private slots:
    void unnamedDocument();
    void mixedMarkdown();
    void unchangedBytes();
    void bomAndLineEndings_data();
    void bomAndLineEndings();
    void externalConflict_data();
    void externalConflict();
    void saveAndReplacement();
    void activeInstances();
    void continuousTyping();
    void damagedRecord_data();
    void damagedRecord();
    void storageFailure();
    void retriesAfterStorageRecovers();
    void failedCheckpointKeepsPrevious();
    void emptyDraftAndCursor();
    void invalidSnapshot();
    void crashRecovery();
    void cancelClose();
    void cancelLayoutClose();
    void restoreDialog();
    void laterAndDelete();
};

void RecoveryTests::unnamedDocument()
{
    QTemporaryDir directory;
    const QString id = seedDraft(directory.path());
    QVERIFY(!id.isEmpty());
    DocumentSession session;
    DocumentRecovery recovery(&session, directory.path());
    const auto entries = recovery.pendingEntries();
    QCOMPARE(entries.size(), 1);
    QVERIFY(entries.first().filePath.isEmpty());
    QVERIFY(recovery.restore(id));
    QCOMPARE(session.sourceText(), QStringLiteral("Черновик\u00a0текста"));
    QVERIFY(session.isModified());
    QVERIFY(session.filePath().isEmpty());
    QVERIFY(recovery.pendingEntries().isEmpty());
    QVERIFY(recovery.discard());
    QVERIFY(!QFile::exists(directory.filePath(id + ".json")));
}

void RecoveryTests::bomAndLineEndings_data()
{
    QTest::addColumn<QByteArray>("ending");
    QTest::addColumn<bool>("bom");
    for (bool bom : {false, true}) {
        for (const auto& ending : {QByteArray("\n"), QByteArray("\r\n"), QByteArray("\r")}) {
            QTest::newRow(qPrintable(QString::fromLatin1(ending.toHex())
                                    + (bom ? "-bom" : "-plain"))) << ending << bom;
        }
    }
}

void RecoveryTests::mixedMarkdown()
{
    QTemporaryDir directory;
    const QString source = QStringLiteral(
        "# Текст\u00a0и формулы\n\n$\\pi_{\\text{КодОбучения}}(Z)$\n\n"
        "```mermaid\nflowchart LR\n  A[Начало] --> B[Конец]\n```\n\n"
        "![Схема](<../images/Схема%20проекта.png>)\n\n"
        "| Поле | Значение |\n| --- | --- |\n| a | `b` |\n\n"
        "```cpp\n\tconst char* s = \"\\n\";\n```\n");
    const QString id = seedDraft(directory.path(), source);
    QVERIFY(!id.isEmpty());
    DocumentSession session;
    DocumentRecovery recovery(&session, directory.path());
    QVERIFY(recovery.restore(id));
    QCOMPARE(session.sourceText(), source);
    QVERIFY(session.isModified());
}

void RecoveryTests::unchangedBytes()
{
    QTemporaryDir directory;
    const QString path = directory.filePath("source.md");
    const QByteArray original = QByteArray::fromHex("efbbbfefbbbf") + "a\r\nb\nc\r";
    QVERIFY(write(path, original));
    {
        DocumentSession session;
        QVERIFY(session.openFile(path));
        DocumentRecovery recovery(&session, directory.filePath("recovery"));
        session.document()->setModified(true);
        QVERIFY(recovery.checkpoint());
    }
    DocumentSession session;
    DocumentRecovery recovery(&session, directory.filePath("recovery"));
    const auto entries = recovery.pendingEntries();
    QCOMPARE(entries.size(), 1);
    QVERIFY(recovery.restore(entries.first().id));
    QCOMPARE(session.saveFile(), DocumentSession::SaveResult::Saved);
    QCOMPARE(read(path), original);
}

void RecoveryTests::bomAndLineEndings()
{
    QFETCH(QByteArray, ending);
    QFETCH(bool, bom);
    QTemporaryDir directory;
    const QString path = directory.filePath(QStringLiteral("Заметки с пробелами.md"));
    const QByteArray prefix = bom ? QByteArray::fromHex("efbbbf") : QByteArray();
    const QByteArray original = prefix + QStringLiteral("Первый\u00a0абзац").toUtf8() + ending;
    QVERIFY(write(path, original));
    {
        DocumentSession session;
        QVERIFY(session.openFile(path));
        DocumentRecovery recovery(&session, directory.filePath("recovery"));
        append(session, QStringLiteral("Новый\n"));
        recovery.setCursorPosition(3);
        QVERIFY(recovery.checkpoint());
        QCOMPARE(read(path), original);
    }
    DocumentSession session;
    DocumentRecovery recovery(&session, directory.filePath("recovery"));
    const auto entries = recovery.pendingEntries();
    QCOMPARE(entries.size(), 1);
    int position = -1;
    QVERIFY(recovery.restore(entries.first().id, &position));
    QCOMPARE(position, 3);
    QCOMPARE(session.filePath(), path);
    QCOMPARE(session.sourceText(), QStringLiteral("Первый\u00a0абзац\nНовый\n"));
    QVERIFY(session.isModified());
    QCOMPARE(session.saveFile(), DocumentSession::SaveResult::Saved);
    QCOMPARE(read(path), original + QStringLiteral("Новый").toUtf8() + ending);
    QVERIFY(!QFile::exists(directory.filePath("recovery/" + entries.first().id + ".json")));
}

void RecoveryTests::externalConflict_data()
{
    QTest::addColumn<bool>("removed");
    QTest::newRow("edited") << false;
    QTest::newRow("removed") << true;
}

void RecoveryTests::externalConflict()
{
    QFETCH(bool, removed);
    QTemporaryDir directory;
    const QString path = directory.filePath("source.md");
    QVERIFY(write(path, "original"));
    {
        DocumentSession session;
        QVERIFY(session.openFile(path));
        DocumentRecovery recovery(&session, directory.filePath("recovery"));
        append(session, " edits");
        QVERIFY(recovery.checkpoint());
    }
    QVERIFY(removed ? QFile::remove(path) : write(path, "external"));
    DocumentSession session;
    DocumentRecovery recovery(&session, directory.filePath("recovery"));
    const auto entries = recovery.pendingEntries();
    QCOMPARE(entries.size(), 1);
    QVERIFY(recovery.restore(entries.first().id));
    QCOMPARE(session.sourceText(), QStringLiteral("original edits"));
    QCOMPARE(session.saveFile(), DocumentSession::SaveResult::Conflict);
    QVERIFY(session.isModified());
    QCOMPARE(QFile::exists(path), !removed);
    if (!removed) {
        QCOMPARE(read(path), QByteArray("external"));
    }
    QVERIFY(QFile::exists(directory.filePath("recovery/" + entries.first().id + ".json")));
}

void RecoveryTests::saveAndReplacement()
{
    QTemporaryDir directory;
    DocumentSession session;
    DocumentRecovery recovery(&session, directory.filePath("recovery"));
    append(session, "draft");
    QVERIFY(recovery.checkpoint());
    const auto records = [&] { return QDir(directory.filePath("recovery"))
        .entryList({"*.json"}, QDir::Files).size(); };
    QCOMPARE(records(), 1);
    QVERIFY(!session.openFile(directory.filePath("missing.md")));
    QCOMPARE(records(), 1);
    QCOMPARE(session.saveFile(directory.filePath("source.md")), DocumentSession::SaveResult::Saved);
    QCOMPARE(records(), 0);
    append(session, " changes");
    QVERIFY(recovery.checkpoint());
    QCOMPARE(records(), 1);
    session.newDocument();
    QCOMPARE(records(), 0);
    append(session, "discarded");
    QVERIFY(recovery.checkpoint());
    QVERIFY(session.openFile(directory.filePath("source.md")));
    QCOMPARE(records(), 0);
    // Undoing back to the saved state also makes the checkpoint unnecessary.
    append(session, " undo");
    QVERIFY(recovery.checkpoint());
    session.document()->undo();
    QVERIFY(!session.isModified());
    QCOMPARE(records(), 0);
}

void RecoveryTests::activeInstances()
{
    QTemporaryDir directory;
    QString id;
    DocumentSession readerSession;
    DocumentRecovery reader(&readerSession, directory.path());
    {
        DocumentSession writerSession;
        DocumentRecovery writer(&writerSession, directory.path());
        append(writerSession, "live");
        QVERIFY(writer.checkpoint());
        const auto files = QDir(directory.path()).entryList({"*.json"}, QDir::Files);
        QCOMPARE(files.size(), 1);
        id = QFileInfo(files.first()).completeBaseName();
        QVERIFY(reader.pendingEntries().isEmpty());
        QVERIFY(!reader.restore(id));
        QVERIFY(!reader.removePending(id));
    }
    QCOMPARE(reader.pendingEntries().size(), 1);
    QVERIFY(reader.restore(id));
    DocumentSession secondSession;
    DocumentRecovery second(&secondSession, directory.path());
    QVERIFY(second.pendingEntries().isEmpty());
    QVERIFY(!second.restore(id));
    QVERIFY(!second.removePending(id));
    QVERIFY(!reader.removePending("../escape"));
}

void RecoveryTests::continuousTyping()
{
    QTemporaryDir directory;
    DocumentSession session;
    DocumentRecovery recovery(&session, directory.path());
    QTimer typing;
    typing.setInterval(80);
    connect(&typing, &QTimer::timeout, this, [&] { append(session, "x"); });
    append(session, "start");
    typing.start();
    QStringList records;
    QTRY_VERIFY_WITH_TIMEOUT(!(records = QDir(directory.path())
        .entryList({"*.json"}, QDir::Files)).isEmpty(), 6500);
    typing.stop();
    QCOMPARE(records.size(), 1);
    const auto object = QJsonDocument::fromJson(read(directory.filePath(records.first()))).object();
    QVERIFY(object.value("text").toString().size() > 10);
    QVERIFY(session.isModified());
}

void RecoveryTests::damagedRecord_data()
{
    QTest::addColumn<QString>("damage");
    for (const char* damage : {"json", "version", "base64", "baseline", "relative-path",
                               "bom", "cursor"}) {
        QTest::newRow(damage) << QString::fromLatin1(damage);
    }
}

void RecoveryTests::damagedRecord()
{
    QFETCH(QString, damage);
    QTemporaryDir directory;
    const QString id = seedDraft(directory.path());
    QVERIFY(!id.isEmpty());
    const QString path = directory.filePath(id + ".json");
    auto object = QJsonDocument::fromJson(read(path)).object();
    if (damage == "version") { object["version"] = 100; }
    if (damage == "base64") { object["originalBytes"] = "%%%"; }
    if (damage == "baseline") { object["originalBytes"] = "/w=="; }
    if (damage == "relative-path") { object["filePath"] = "../source.md"; }
    if (damage == "bom") { object["hasBom"] = true; }
    if (damage == "cursor") { object["cursorPosition"] = -3; }
    const QByteArray bytes = damage == "json" ? QByteArray("{broken")
        : QJsonDocument(object).toJson();
    QVERIFY(write(path, bytes));
    DocumentSession session;
    append(session, "current");
    DocumentRecovery recovery(&session, directory.path());
    QStringList warnings;
    QVERIFY(recovery.pendingEntries(&warnings).isEmpty());
    QCOMPARE(warnings.size(), 1);
    QString error;
    QVERIFY(!recovery.restore(id, nullptr, &error));
    QVERIFY(!error.isEmpty());
    QCOMPARE(session.sourceText(), QStringLiteral("current"));
    QCOMPARE(read(path), bytes);
    QVERIFY(recovery.removePending(id));
}

void RecoveryTests::storageFailure()
{
    QTemporaryDir directory;
    const QString path = directory.filePath("not-a-directory");
    QVERIFY(write(path, "preserve"));
    DocumentSession session;
    DocumentRecovery recovery(&session, path);
    append(session, "unsaved");
    QString error;
    QVERIFY(!recovery.checkpoint(&error));
    QVERIFY(!error.isEmpty());
    QVERIFY(session.isModified());
    QCOMPARE(session.sourceText(), QStringLiteral("unsaved"));
    QCOMPARE(read(path), QByteArray("preserve"));
    QStringList warnings;
    QVERIFY(recovery.pendingEntries(&warnings).isEmpty());
    QCOMPARE(warnings.size(), 1);
}

void RecoveryTests::failedCheckpointKeepsPrevious()
{
    QTemporaryDir directory;
    const QString root = directory.filePath("recovery");
    const QString backup = directory.filePath("previous");
    DocumentSession session;
    DocumentRecovery recovery(&session, root);
    append(session, "first checkpoint");
    QVERIFY(recovery.checkpoint());
    const auto files = QDir(root).entryList({"*.json"}, QDir::Files);
    QCOMPARE(files.size(), 1);
    const QByteArray previous = read(root + '/' + files.first());
#ifndef Q_OS_WIN
    const auto permissions = QFileInfo(root + '/' + files.first()).permissions();
    QVERIFY(!(permissions & (QFile::ReadGroup | QFile::WriteGroup | QFile::ReadOther
                             | QFile::WriteOther)));
#endif
    if (!QDir().rename(root, backup)) {
        QSKIP("Файловая система не разрешает переименовать каталог с активной блокировкой.");
    }
    QVERIFY(write(root, "blocked"));
    append(session, " later text");
    QString error;
    QVERIFY(!recovery.checkpoint(&error));
    QVERIFY(!error.isEmpty());
    QCOMPARE(read(backup + '/' + files.first()), previous);
    QCOMPARE(session.sourceText(), QStringLiteral("first checkpoint later text"));
    QVERIFY(session.isModified());
    QVERIFY(QFile::remove(root));
    QVERIFY(QDir().rename(backup, root));
}

void RecoveryTests::retriesAfterStorageRecovers()
{
    QTemporaryDir directory;
    const QString root = directory.filePath("recovery");
    QVERIFY(write(root, "blocked"));
    DocumentSession session;
    DocumentRecovery recovery(&session, root);
    QSignalSpy warnings(&recovery, &DocumentRecovery::warning);
    append(session, "keep without further typing");
    QTRY_COMPARE_WITH_TIMEOUT(warnings.size(), 1, 6500);
    QVERIFY(QFile::remove(root));
    QStringList records;
    QTRY_VERIFY_WITH_TIMEOUT(!(records = QDir(root).entryList({"*.json"}, QDir::Files)).isEmpty(),
                             6500);
    QCOMPARE(warnings.size(), 1);
    const auto object = QJsonDocument::fromJson(read(root + '/' + records.first())).object();
    QCOMPARE(object.value("text").toString(), QStringLiteral("keep without further typing"));
    QVERIFY(session.isModified());
}

void RecoveryTests::emptyDraftAndCursor()
{
    QTemporaryDir directory;
    {
        DocumentSession session;
        DocumentRecovery recovery(&session, directory.path());
        append(session, "removed");
        QTextCursor cursor(session.document());
        cursor.select(QTextCursor::Document);
        cursor.removeSelectedText();
        QVERIFY(session.isModified());
        recovery.setCursorPosition(10000);
        QVERIFY(recovery.checkpoint());
    }
    DocumentSession session;
    DocumentRecovery recovery(&session, directory.path());
    const auto entries = recovery.pendingEntries();
    QCOMPARE(entries.size(), 1);
    QVERIFY(recovery.restore(entries.first().id));
    QVERIFY(session.sourceText().isEmpty());
    QVERIFY(session.isModified());
}

void RecoveryTests::invalidSnapshot()
{
    DocumentSession session;
    append(session, "keep");
    auto snapshot = session.snapshot();
    snapshot.lineEnding = "invalid";
    QVERIFY(!session.restoreSnapshot(snapshot));
    QCOMPARE(session.sourceText(), QStringLiteral("keep"));
    QVERIFY(session.isModified());
}

void RecoveryTests::crashRecovery()
{
    QTemporaryDir directory;
    const QString source = directory.filePath("source.md");
    QVERIFY(write(source, "original"));
    QProcess process;
    process.start(QCoreApplication::applicationFilePath(), {"--crash-fixture", directory.path()});
    QVERIFY(process.waitForFinished(10000));
    QCOMPARE(process.exitCode(), 73);
    QCOMPARE(read(source), QByteArray("original"));
    DocumentSession session;
    DocumentRecovery recovery(&session, directory.filePath("recovery"));
    const auto entries = recovery.pendingEntries();
    QCOMPARE(entries.size(), 1);
    QVERIFY(recovery.restore(entries.first().id));
    QCOMPARE(session.sourceText(), QStringLiteral("original unsaved"));
    QCOMPARE(session.filePath(), source);
    QVERIFY(session.isModified());
}

void RecoveryTests::cancelClose()
{
    QTemporaryDir directory;
    QSettings settings(directory.filePath("settings.ini"), QSettings::IniFormat);
    MainWindow window(settings);
    window.editor()->insertPlainText("keep");
    QVERIFY(window.recovery()->checkpoint());
    const auto records = [&] { return QDir(directory.filePath("recovery"))
        .entryList({"*.json"}, QDir::Files).size(); };
    QCOMPARE(records(), 1);
    answer(QMessageBox::Cancel);
    QVERIFY(!window.close());
    QCOMPARE(window.session()->sourceText(), QStringLiteral("keep"));
    QCOMPARE(records(), 1);
    answer(QMessageBox::Discard);
    QVERIFY(window.close());
    QCOMPARE(records(), 0);
}

void RecoveryTests::cancelLayoutClose()
{
    QTemporaryDir directory;
    const QString root = directory.filePath("workspace");
    QVERIFY(QDir().mkpath(root));
    QVERIFY(write(root + "/source.md", "original"));
    QSettings settings(directory.filePath("settings.ini"), QSettings::IniFormat);
    MainWindow window(settings);
    QVERIFY(window.openWorkspace(root));
    QVERIFY(window.openDocument(root + "/source.md"));
    window.editor()->insertPlainText("edit");
    QVERIFY(window.recovery()->checkpoint());
    // A layout conflict forces a second confirmation after Discard was chosen.
    QVERIFY(window.workspace()->flush());
    QVERIFY(write(window.workspace()->storagePath(), "external layout"));
    window.workspace()->setSelected({});
    QTimer::singleShot(0, &window, [] {
        auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
        QVERIFY(box);
        QTimer::singleShot(25, qApp, [] {
            auto* layoutBox = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            QVERIFY(layoutBox);
            QVERIFY(layoutBox->button(QMessageBox::No));
            layoutBox->button(QMessageBox::No)->click();
        });
        box->button(QMessageBox::Discard)->click();
    });
    QVERIFY(!window.close());
    QVERIFY(window.session()->isModified());
    QCOMPARE(QDir(directory.filePath("recovery")).entryList({"*.json"}, QDir::Files).size(), 1);
}

void RecoveryTests::restoreDialog()
{
    QTemporaryDir directory;
    const QString id = seedDraft(directory.filePath("recovery"));
    QVERIFY(!id.isEmpty());
    QSettings settings(directory.filePath("settings.ini"), QSettings::IniFormat);
    MainWindow window(settings);
    auto* recoverAction = window.findChild<QAction*>("recoverDocumentAction");
    QVERIFY(recoverAction);
    QVERIFY(!recoverAction->icon().isNull());
    QTimer::singleShot(0, &window, [] {
        auto* dialog = QApplication::activeModalWidget();
        QVERIFY(dialog);
        auto* list = dialog->findChild<QListWidget*>("recoveryEntries");
        QVERIFY(list);
        QCOMPARE(list->count(), 1);
        const QString screenshot = qEnvironmentVariable("MDGUI_RECOVERY_SCREENSHOT");
        if (!screenshot.isEmpty()) {
            QVERIFY(dialog->grab().save(screenshot));
        }
        dialog->findChild<QPushButton*>("restoreDraftButton")->click();
    });
    window.showRecoveryDialog(true);
    QCOMPARE(window.session()->sourceText(), QStringLiteral("Черновик\u00a0текста"));
    QCOMPARE(window.editor()->textCursor().position(), 4);
    QVERIFY(window.session()->isModified());
    answer(QMessageBox::Discard);
    QVERIFY(window.close());
}

void RecoveryTests::laterAndDelete()
{
    QTemporaryDir directory;
    const QString id = seedDraft(directory.filePath("recovery"));
    QVERIFY(!id.isEmpty());
    const QString path = directory.filePath("recovery/" + id + ".json");
    QSettings settings(directory.filePath("settings.ini"), QSettings::IniFormat);
    MainWindow window(settings);
    QTimer::singleShot(0, &window, [] {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        QVERIFY(dialog);
        dialog->reject();
    });
    window.showRecoveryDialog(true);
    QVERIFY(QFile::exists(path));
    QVERIFY(!window.session()->isModified());
    QTimer::singleShot(0, &window, [] {
        auto* dialog = QApplication::activeModalWidget();
        QVERIFY(dialog);
        answer(QMessageBox::Yes);
        dialog->findChild<QPushButton*>("removeDraftButton")->click();
    });
    window.showRecoveryDialog();
    QVERIFY(!QFile::exists(path));
}

int main(int argc, char** argv)
{
    QApplication application(argc, argv);
    const auto arguments = application.arguments();
    if (arguments.size() == 3 && arguments.at(1) == "--crash-fixture") {
        const QString root = arguments.at(2);
        DocumentSession session;
        if (!session.openFile(root + "/source.md")) { return 70; }
        DocumentRecovery recovery(&session, root + "/recovery");
        append(session, " unsaved");
        if (!recovery.checkpoint()) { return 71; }
        std::_Exit(73); // Leave the actual lock file behind, as after a crash.
    }
    RecoveryTests tests;
    return QTest::qExec(&tests, argc, argv);
}

#include "recovery_tests.moc"
