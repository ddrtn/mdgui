#include "app/main_window.h"
#include "document/document_session.h"
#include "editor/markdown_editor.h"
#include "editor/markdown_highlighter.h"
#include "preview/markdown_preview.h"

#include <QFile>
#include <QFileInfo>
#include <QElapsedTimer>
#include <QAction>
#include <QApplication>
#include <QImage>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QSignalSpy>
#include <QSplitter>
#include <QTemporaryDir>
#include <QTest>
#include <QTextBlock>
#include <QTextDocument>
#include <QTextLayout>
#include <QTimer>

namespace {
bool writeFile(const QString& path, const QByteArray& bytes)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
}

QByteArray readFile(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

int kindAt(const QTextBlock& block, int position)
{
    for (const auto& range : block.layout()->formats()) {
        if (range.start <= position && position < range.start + range.length) {
            return range.format.property(MarkdownHighlighter::KindProperty).toInt();
        }
    }
    return 0;
}
} // namespace

class EditorTests : public QObject {
    Q_OBJECT

private slots:
    void roundTrip_data();
    void roundTrip();
    void editedBomAndCrlf();
    void invalidUtf8DoesNotReplaceSession_data();
    void invalidUtf8DoesNotReplaceSession();
    void externalChangesRequireConfirmation();
    void deletedFileIsConflict();
    void saveAsDoesNotOverwriteAndFailureKeepsSession();
    void newDocumentCanSaveEmptyFile();
    void modesPreserveSourceCursorAndUndo();
    void previewIsLazyAndDebounced();
    void settingsRestoreModeAndSplitter();
    void invalidStoredModeFallsBackToSplit();
    void closeCancelKeepsModifiedWindow();
    void saveOnClosePreservesEdits();
    void discardOnCloseDoesNotWrite();
    void searchWrapsInSourceAndPreview();
    void fencedCodeStatesAndEscaping();
    void fenceEditsRehighlightFollowingBlocks();
    void syntaxAndSourcePreservation();
    void relativeImagesAndMarkdownLinks();
    void previewHeadingAnchorsAreUnique();
    void fixtureRendersTablesAndTasks();
    void fixtureWindowSmoke();
    void largeDocumentSmoke();
};

void EditorTests::roundTrip_data()
{
    QTest::addColumn<QByteArray>("bytes");
    QTest::newRow("empty") << QByteArray();
    QTest::newRow("utf8-lf") << QStringLiteral("# Заголовок\n\nТекст\n").toUtf8();
    QTest::newRow("no-final-newline") << QByteArray("# Header\nbody");
    QTest::newRow("bom-crlf") << QByteArray::fromHex("efbbbf") + QByteArray("# Header\r\nbody\r\n");
    QTest::newRow("legacy-cr") << QByteArray("# Header\rbody\r");
    QTest::newRow("mixed-unmodified") << QByteArray("one\r\ntwo\nthree\r");
    QTest::newRow("nonbreaking-space") << QStringLiteral("слово\u00a0слово\n").toUtf8();
}

void EditorTests::roundTrip()
{
    QFETCH(QByteArray, bytes);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString path = directory.filePath(QStringLiteral("source.md"));
    QVERIFY(writeFile(path, bytes));
    DocumentSession session;
    QString error;
    QVERIFY2(session.openFile(path, &error), qPrintable(error));
    QVERIFY(!session.isModified());
    QCOMPARE(session.saveFile({}, false, &error), DocumentSession::SaveResult::Saved);
    QCOMPARE(readFile(path), bytes);
}

void EditorTests::editedBomAndCrlf()
{
    QTemporaryDir directory;
    const QString path = directory.filePath(QStringLiteral("русский.md"));
    const QByteArray bom = QByteArray::fromHex("efbbbf");
    QVERIFY(writeFile(path, bom + QStringLiteral("# Текст\r\n").toUtf8()));
    DocumentSession session;
    QVERIFY(session.openFile(path));
    QTextCursor cursor(session.document());
    cursor.movePosition(QTextCursor::End);
    cursor.insertText(QStringLiteral("Новая\u00a0строка\n"));
    QVERIFY(session.isModified());
    QCOMPARE(session.saveFile(), DocumentSession::SaveResult::Saved);
    QCOMPARE(readFile(path), bom + QStringLiteral("# Текст\r\nНовая\u00a0строка\r\n").toUtf8());
    QVERIFY(!session.isModified());
}

void EditorTests::invalidUtf8DoesNotReplaceSession_data()
{
    QTest::addColumn<QByteArray>("bytes");
    QTest::newRow("invalid-sequence") << QByteArray::fromHex("fffe6162");
    QTest::newRow("truncated-sequence") << QByteArray::fromHex("61d0");
    QTest::newRow("embedded-null") << QByteArray("a\0b", 3);
}

void EditorTests::invalidUtf8DoesNotReplaceSession()
{
    QFETCH(QByteArray, bytes);
    QTemporaryDir directory;
    const QString valid = directory.filePath(QStringLiteral("valid.md"));
    const QString invalid = directory.filePath(QStringLiteral("invalid.md"));
    QVERIFY(writeFile(valid, QByteArray("original")));
    QVERIFY(writeFile(invalid, bytes));
    DocumentSession session;
    QVERIFY(session.openFile(valid));
    QTextCursor cursor(session.document());
    cursor.movePosition(QTextCursor::End);
    cursor.insertText(QStringLiteral(" modified"));
    QString error;
    QVERIFY(!session.openFile(invalid, &error));
    QVERIFY(!error.isEmpty());
    QCOMPARE(session.filePath(), valid);
    QCOMPARE(session.sourceText(), QStringLiteral("original modified"));
    QVERIFY(session.isModified());
    QVERIFY(session.document()->isUndoAvailable());
    QVERIFY(!session.openFile(directory.filePath(QStringLiteral("missing.md")), &error));
    QCOMPARE(session.sourceText(), QStringLiteral("original modified"));
}

void EditorTests::externalChangesRequireConfirmation()
{
    QTemporaryDir directory;
    const QString path = directory.filePath(QStringLiteral("conflict.md"));
    QVERIFY(writeFile(path, QByteArray("original")));
    DocumentSession session;
    QVERIFY(session.openFile(path));
    QTextCursor cursor(session.document());
    cursor.insertText(QStringLiteral("mine "));
    // A same-size edit is detected by contents, not only by timestamp or size.
    QVERIFY(writeFile(path, QByteArray("external")));
    QString error;
    QCOMPARE(session.saveFile({}, false, &error), DocumentSession::SaveResult::Conflict);
    QVERIFY(!error.isEmpty());
    QCOMPARE(readFile(path), QByteArray("external"));
    QVERIFY(session.isModified());
    QCOMPARE(session.saveFile({}, true, &error), DocumentSession::SaveResult::Saved);
    QCOMPARE(readFile(path), QByteArray("mine original"));
}

void EditorTests::deletedFileIsConflict()
{
    QTemporaryDir directory;
    const QString path = directory.filePath(QStringLiteral("gone.md"));
    QVERIFY(writeFile(path, QByteArray("text")));
    DocumentSession session;
    QVERIFY(session.openFile(path));
    QVERIFY(QFile::remove(path));
    QCOMPARE(session.saveFile(), DocumentSession::SaveResult::Conflict);
    QVERIFY(!QFile::exists(path));
    QCOMPARE(session.saveFile({}, true), DocumentSession::SaveResult::Saved);
    QCOMPARE(readFile(path), QByteArray("text"));
}

void EditorTests::saveAsDoesNotOverwriteAndFailureKeepsSession()
{
    QTemporaryDir directory;
    const QString path = directory.filePath(QStringLiteral("exists.md"));
    QVERIFY(writeFile(path, QByteArray("keep me")));
    DocumentSession session;
    QTextCursor cursor(session.document());
    cursor.insertText(QStringLiteral("new text"));
    QCOMPARE(session.saveFile(path), DocumentSession::SaveResult::Conflict);
    QCOMPARE(readFile(path), QByteArray("keep me"));
    QCOMPARE(session.saveFile(directory.filePath(QStringLiteral("missing/fail.md"))),
             DocumentSession::SaveResult::Error);
    QVERIFY(session.filePath().isEmpty());
    QVERIFY(session.isModified());
    QCOMPARE(session.sourceText(), QStringLiteral("new text"));
    QCOMPARE(session.saveFile(path, true), DocumentSession::SaveResult::Saved);
    QCOMPARE(readFile(path), QByteArray("new text"));
}

void EditorTests::newDocumentCanSaveEmptyFile()
{
    QTemporaryDir directory;
    DocumentSession session;
    session.newDocument();
    const QString path = directory.filePath(QStringLiteral("empty.md"));
    QCOMPARE(session.saveFile(path), DocumentSession::SaveResult::Saved);
    QVERIFY(QFile::exists(path));
    QCOMPARE(QFileInfo(path).size(), 0);
}

void EditorTests::modesPreserveSourceCursorAndUndo()
{
    QTemporaryDir directory;
    QSettings settings(directory.filePath(QStringLiteral("settings.ini")), QSettings::IniFormat);
    MainWindow window(settings);
    window.show();
    window.editor()->insertPlainText(QStringLiteral("# Привет\n\nТекст"));
    QTextCursor cursor = window.editor()->textCursor();
    cursor.setPosition(2);
    cursor.setPosition(8, QTextCursor::KeepAnchor);
    window.editor()->setTextCursor(cursor);
    const QString source = window.session()->sourceText();
    for (auto mode : {MainWindow::DisplayMode::Editor, MainWindow::DisplayMode::Preview,
                      MainWindow::DisplayMode::Split}) {
        window.setDisplayMode(mode);
        QCOMPARE(window.editor()->isHidden(), mode == MainWindow::DisplayMode::Preview);
        QCOMPARE(window.preview()->isHidden(), mode == MainWindow::DisplayMode::Editor);
        QCOMPARE(window.session()->sourceText(), source);
        QCOMPARE(window.editor()->textCursor().position(), 8);
        QCOMPARE(window.editor()->textCursor().anchor(), 2);
        QVERIFY(window.session()->isModified());
        QVERIFY(window.session()->document()->isUndoAvailable());
    }
    window.editor()->undo();
    QCOMPARE(window.session()->sourceText(), QString());
    window.editor()->redo();
    QCOMPARE(window.session()->sourceText(), source);
}

void EditorTests::previewIsLazyAndDebounced()
{
    QTemporaryDir directory;
    QSettings settings(directory.filePath(QStringLiteral("settings.ini")), QSettings::IniFormat);
    MainWindow window(settings);
    window.setDisplayMode(MainWindow::DisplayMode::Editor);
    window.editor()->insertPlainText(QStringLiteral("# First"));
    QTest::qWait(300);
    QVERIFY(!window.preview()->toPlainText().contains(QStringLiteral("First")));
    window.setDisplayMode(MainWindow::DisplayMode::Split);
    QVERIFY(window.preview()->toPlainText().contains(QStringLiteral("First")));
    window.editor()->insertPlainText(QStringLiteral(" changed"));
    QVERIFY(!window.preview()->toPlainText().contains(QStringLiteral("changed")));
    QTRY_VERIFY(window.preview()->toPlainText().contains(QStringLiteral("changed")));
}

void EditorTests::settingsRestoreModeAndSplitter()
{
    QTemporaryDir directory;
    QSettings settings(directory.filePath(QStringLiteral("settings.ini")), QSettings::IniFormat);
    {
        MainWindow window(settings);
        window.show();
        QCoreApplication::processEvents();
        auto* splitter = window.findChild<QSplitter*>(QStringLiteral("documentSplitter"));
        QVERIFY(splitter);
        splitter->setSizes({200, 600});
        window.setDisplayMode(MainWindow::DisplayMode::Editor);
        window.persistSettings();
    }
    MainWindow restored(settings);
    restored.show();
    QCoreApplication::processEvents();
    QCOMPARE(restored.displayMode(), MainWindow::DisplayMode::Editor);
    restored.setDisplayMode(MainWindow::DisplayMode::Split);
    auto* splitter = restored.findChild<QSplitter*>(QStringLiteral("documentSplitter"));
    const auto sizes = splitter->sizes();
    QVERIFY(sizes.at(1) > sizes.at(0) * 2);
    QVERIFY(sizes.at(0) > 0);
}

void EditorTests::invalidStoredModeFallsBackToSplit()
{
    QTemporaryDir directory;
    QSettings settings(directory.filePath(QStringLiteral("settings.ini")), QSettings::IniFormat);
    settings.setValue(QStringLiteral("window/mode"), 900);
    MainWindow window(settings);
    QCOMPARE(window.displayMode(), MainWindow::DisplayMode::Split);
}

void EditorTests::closeCancelKeepsModifiedWindow()
{
    QTemporaryDir directory;
    QSettings settings(directory.filePath(QStringLiteral("settings.ini")), QSettings::IniFormat);
    MainWindow window(settings);
    window.show();
    window.editor()->insertPlainText(QStringLiteral("unsaved"));
    QTimer::singleShot(0, &window, [] {
        auto* dialog = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
        QVERIFY(dialog);
        dialog->button(QMessageBox::Cancel)->click();
    });
    QVERIFY(!window.close());
    QVERIFY(window.isVisible());
    QVERIFY(window.session()->isModified());
    QCOMPARE(window.session()->sourceText(), QStringLiteral("unsaved"));
}

void EditorTests::saveOnClosePreservesEdits()
{
    QTemporaryDir directory;
    QSettings settings(directory.filePath(QStringLiteral("settings.ini")), QSettings::IniFormat);
    const QString path = directory.filePath(QStringLiteral("close.md"));
    QVERIFY(writeFile(path, QByteArray("source")));
    MainWindow window(settings);
    QVERIFY(window.openDocument(path));
    window.show();
    window.editor()->moveCursor(QTextCursor::End);
    window.editor()->insertPlainText(QStringLiteral(" changed"));
    QTimer::singleShot(0, &window, [] {
        auto* dialog = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
        QVERIFY(dialog);
        dialog->button(QMessageBox::Save)->click();
    });
    QVERIFY(window.close());
    QVERIFY(!window.session()->isModified());
    QCOMPARE(readFile(path), QByteArray("source changed"));
}

void EditorTests::discardOnCloseDoesNotWrite()
{
    QTemporaryDir directory;
    QSettings settings(directory.filePath(QStringLiteral("settings.ini")), QSettings::IniFormat);
    const QString path = directory.filePath(QStringLiteral("discard.md"));
    QVERIFY(writeFile(path, QByteArray("source")));
    MainWindow window(settings);
    QVERIFY(window.openDocument(path));
    window.show();
    window.editor()->insertPlainText(QStringLiteral("changed "));
    QTimer::singleShot(0, &window, [] {
        auto* dialog = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
        QVERIFY(dialog);
        dialog->button(QMessageBox::Discard)->click();
    });
    QVERIFY(window.close());
    QCOMPARE(readFile(path), QByteArray("source"));
}

void EditorTests::searchWrapsInSourceAndPreview()
{
    QTemporaryDir directory;
    QSettings settings(directory.filePath(QStringLiteral("settings.ini")), QSettings::IniFormat);
    MainWindow window(settings);
    window.show();
    window.editor()->insertPlainText(QStringLiteral("# alpha\n\nalpha"));
    for (QAction* action : window.findChildren<QAction*>()) {
        if (action->shortcut() == QKeySequence(QKeySequence::Find)) {
            action->trigger();
            break;
        }
    }
    auto* input = window.findChild<QLineEdit*>(QStringLiteral("searchInput"));
    QVERIFY(input && input->isVisible());
    input->setText(QStringLiteral("alpha"));
    QVERIFY(QMetaObject::invokeMethod(input, "returnPressed", Qt::DirectConnection));
    QCOMPARE(window.editor()->textCursor().selectionStart(), 2);
    QVERIFY(QMetaObject::invokeMethod(input, "returnPressed", Qt::DirectConnection));
    QCOMPARE(window.editor()->textCursor().selectionStart(), 9);
    window.setDisplayMode(MainWindow::DisplayMode::Preview);
    QVERIFY(QMetaObject::invokeMethod(input, "returnPressed", Qt::DirectConnection));
    QCOMPARE(window.preview()->textCursor().selectedText(), QStringLiteral("alpha"));
    QCOMPARE(window.session()->sourceText(), QStringLiteral("# alpha\n\nalpha"));
}

void EditorTests::fencedCodeStatesAndEscaping()
{
    DocumentSession session;
    MarkdownHighlighter highlighter(session.document());
    session.document()->setPlainText(QStringLiteral(
        "````cpp\n**not bold**\n```\n~~~\n````\n# Heading\n\\*escaped*\n`**code**`"));
    highlighter.rehighlight();
    auto block = session.document()->firstBlock();
    QCOMPARE(block.userState(), 8);
    QCOMPARE(kindAt(block, 0), int(MarkdownHighlighter::Fence));
    block = block.next();
    QCOMPARE(kindAt(block, 2), int(MarkdownHighlighter::Code));
    block = block.next();
    QCOMPARE(block.userState(), 8); // A shorter run cannot close the block.
    block = block.next();
    QCOMPARE(block.userState(), 8); // A different marker cannot close the block.
    block = block.next();
    QCOMPARE(block.userState(), -1);
    block = block.next();
    QCOMPARE(kindAt(block, 2), int(MarkdownHighlighter::Heading));
    block = block.next();
    QCOMPARE(kindAt(block, 3), 0);
    block = block.next();
    QCOMPARE(kindAt(block, 3), int(MarkdownHighlighter::Code));

    session.document()->setPlainText(QStringLiteral("~~~text\n# code\n~~~\n# heading"));
    highlighter.rehighlight();
    QCOMPARE(session.document()->firstBlock().userState(), 7);
    QCOMPARE(kindAt(session.document()->findBlockByNumber(1), 2), int(MarkdownHighlighter::Code));
    QCOMPARE(kindAt(session.document()->findBlockByNumber(3), 2), int(MarkdownHighlighter::Heading));
}

void EditorTests::fenceEditsRehighlightFollowingBlocks()
{
    DocumentSession session;
    MarkdownHighlighter highlighter(session.document());
    session.document()->setPlainText(QStringLiteral("```\n# code\n```\n# heading"));
    highlighter.rehighlight();
    QTextCursor cursor(session.document());
    cursor.setPosition(0);
    cursor.setPosition(3, QTextCursor::KeepAnchor);
    cursor.insertText(QStringLiteral("plain"));
    QCoreApplication::processEvents();
    highlighter.rehighlight();
    QCOMPARE(kindAt(session.document()->findBlockByNumber(1), 2), int(MarkdownHighlighter::Heading));
    QCOMPARE(kindAt(session.document()->findBlockByNumber(3), 2), int(MarkdownHighlighter::Code));
}

void EditorTests::syntaxAndSourcePreservation()
{
    DocumentSession session;
    MarkdownHighlighter highlighter(session.document());
    const QString text = QStringLiteral("**bold**\n*italic*\n~~strike~~\n[link](file.md)\n"
                                        "- [x] task\n| A | B |\n> quote\n***");
    QTextCursor cursor(session.document());
    cursor.insertText(text);
    highlighter.rehighlight();
    const int expected[] = {MarkdownHighlighter::Strong, MarkdownHighlighter::Emphasis,
                            MarkdownHighlighter::Strike, MarkdownHighlighter::Link,
                            MarkdownHighlighter::Marker, MarkdownHighlighter::Marker,
                            MarkdownHighlighter::Marker, MarkdownHighlighter::Marker};
    const int positions[] = {3, 3, 3, 3, 3, 0, 0, 0};
    for (int i = 0; i < 8; ++i) {
        QCOMPARE(kindAt(session.document()->findBlockByNumber(i), positions[i]), expected[i]);
    }
    highlighter.setDarkTheme(true);
    QCOMPARE(session.sourceText(), text);
    QVERIFY(session.document()->isUndoAvailable());
    QVERIFY(session.isModified());
}

void EditorTests::relativeImagesAndMarkdownLinks()
{
    QTemporaryDir directory;
    const QString imagePath = directory.filePath(QStringLiteral("image.png"));
    QImage image(8, 8, QImage::Format_ARGB32);
    image.fill(Qt::red);
    QVERIFY(image.save(imagePath));
    MarkdownPreview preview;
    preview.render(QStringLiteral("![image](image.png)\n\n[next](next.md#part)"),
                   directory.filePath(QStringLiteral("source.md")));
    const QVariant resource = preview.document()->resource(QTextDocument::ImageResource,
                                                           QUrl(QStringLiteral("image.png")));
    QVERIFY(!resource.isNull());
    QSignalSpy markdownSpy(&preview, &MarkdownPreview::markdownLinkRequested);
    QSignalSpy externalSpy(&preview, &MarkdownPreview::externalLinkRequested);
    QVERIFY(QMetaObject::invokeMethod(&preview, "anchorClicked", Qt::DirectConnection,
                                      Q_ARG(QUrl, QUrl(QStringLiteral("next.md#part")))));
    QCOMPARE(markdownSpy.count(), 1);
    QCOMPARE(markdownSpy.at(0).at(0).toString(), directory.filePath(QStringLiteral("next.md")));
    QCOMPARE(markdownSpy.at(0).at(1).toString(), QStringLiteral("part"));
    QVERIFY(QMetaObject::invokeMethod(&preview, "anchorClicked", Qt::DirectConnection,
                                      Q_ARG(QUrl, QUrl(QStringLiteral("https://example.org")))));
    QCOMPARE(externalSpy.count(), 1);
    // A new directory must not reuse a previous document's cached image.
    QTemporaryDir other;
    preview.render(QStringLiteral("![image](image.png)"), other.filePath(QStringLiteral("other.md")));
    QVERIFY(preview.document()->resource(QTextDocument::ImageResource,
                                        QUrl(QStringLiteral("image.png"))).isNull());
}

void EditorTests::fixtureRendersTablesAndTasks()
{
    DocumentSession session;
    QString error;
    QVERIFY2(session.openFile(QStringLiteral(MDGUI_FIXTURE_DIR "/sample.md"), &error),
             qPrintable(error));
    MarkdownPreview preview;
    preview.render(session.sourceText(), session.filePath());
    const QString html = preview.document()->toHtml();
    QVERIFY(html.contains(QStringLiteral("<table")));
    QVERIFY(preview.toPlainText().contains(QStringLiteral("Кириллица")));
    QVERIFY(preview.toPlainText().contains(QStringLiteral("Вложенный пункт")));
    QVERIFY(preview.toPlainText().contains(QStringLiteral("Готовая задача")));
}

void EditorTests::previewHeadingAnchorsAreUnique()
{
    MarkdownPreview preview;
    preview.render(QStringLiteral("# Привет, мир!\n\n# Привет, мир!\n\n# Привет мир-1"), {});
    QStringList names;
    for (QTextBlock block = preview.document()->begin(); block.isValid(); block = block.next()) {
        QTextCursor cursor(block);
        cursor.movePosition(QTextCursor::NextCharacter, QTextCursor::KeepAnchor);
        names.append(cursor.charFormat().anchorNames());
    }
    QVERIFY(names.contains(QStringLiteral("привет-мир")));
    QVERIFY(names.contains(QStringLiteral("привет-мир-1")));
    QVERIFY(names.contains(QStringLiteral("привет-мир-1-1")));
    QSignalSpy externalSpy(&preview, &MarkdownPreview::externalLinkRequested);
    QVERIFY(QMetaObject::invokeMethod(&preview, "anchorClicked", Qt::DirectConnection,
                                      Q_ARG(QUrl, QUrl(QStringLiteral("#привет-мир")))));
    QCOMPARE(externalSpy.count(), 0);
}

void EditorTests::largeDocumentSmoke()
{
    QTemporaryDir directory;
    QSettings settings(directory.filePath(QStringLiteral("settings.ini")), QSettings::IniFormat);
    MainWindow window(settings);
    window.setDisplayMode(MainWindow::DisplayMode::Editor);
    window.show();
    QCoreApplication::processEvents();
    const QString source = QStringLiteral("## Раздел\n\nТекст **жирный** и `код`.\n\n").repeated(2500);
    QElapsedTimer timer;
    timer.start();
    window.editor()->insertPlainText(source);
    const qint64 insertMs = timer.restart();
    window.editor()->highlighter()->rehighlight();
    const qint64 highlightMs = timer.restart();
    QElapsedTimer heartbeatClock;
    heartbeatClock.start();
    qint64 maximumGap = 0;
    int ticks = 0;
    QTimer heartbeat;
    heartbeat.setInterval(20);
    connect(&heartbeat, &QTimer::timeout, &window, [&] {
        maximumGap = qMax(maximumGap, heartbeatClock.restart());
        ++ticks;
    });
    heartbeat.start();
    window.setDisplayMode(MainWindow::DisplayMode::Split);
    const qint64 switchMs = timer.elapsed();
    QVERIFY2(switchMs < 250, "Showing a large preview must only enqueue work");
    QTRY_VERIFY_WITH_TIMEOUT(!window.preview()->isRendering(), 30000);
    const qint64 previewMs = timer.restart();
    QVERIFY(ticks >= 5);
    QVERIFY2(maximumGap < 250, qPrintable(QStringLiteral("GUI stalled for %1 ms").arg(maximumGap)));
    QCOMPARE(window.session()->sourceText(), source);
    QVERIFY(window.preview()->toPlainText().contains(QStringLiteral("Раздел")));
    window.editor()->undo();
    QCOMPARE(window.session()->sourceText(), QString());
    qInfo("Large document: insert=%lld ms, highlight=%lld ms, switch=%lld ms, preview=%lld ms, max GUI gap=%lld ms, undo=%lld ms",
          static_cast<long long>(insertMs), static_cast<long long>(highlightMs),
          static_cast<long long>(switchMs), static_cast<long long>(previewMs),
          static_cast<long long>(maximumGap), static_cast<long long>(timer.elapsed()));
}

void EditorTests::fixtureWindowSmoke()
{
    QTemporaryDir directory;
    QSettings settings(directory.filePath(QStringLiteral("settings.ini")), QSettings::IniFormat);
    MainWindow window(settings);
    QString error;
    QVERIFY2(window.openDocument(QStringLiteral(MDGUI_FIXTURE_DIR "/sample.md"), &error),
             qPrintable(error));
    window.show();
    QCoreApplication::processEvents();
    QVERIFY(window.editor()->isVisible());
    QVERIFY(window.preview()->isVisible());
    const QImage rendered = window.grab().toImage();
    QVERIFY(!rendered.isNull());
    QVERIFY(rendered.width() >= 800);
    const QString screenshot = qEnvironmentVariable("MDGUI_SCREENSHOT");
    if (!screenshot.isEmpty()) {
        QVERIFY2(rendered.save(screenshot), qPrintable(screenshot));
    }
}

QTEST_MAIN(EditorTests)
#include "editor_tests.moc"
