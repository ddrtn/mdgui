#include "app/main_window.h"
#include "document/document_links.h"
#include "document/document_save_as.h"
#include "document/document_session.h"
#include "editor/markdown_editor.h"
#include "preview/markdown_preview.h"

#include <QAction>
#include <QApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileDialog>
#include <QImage>
#include <QPushButton>
#include <QRadioButton>
#include <QSettings>
#include <QTemporaryDir>
#include <QTest>
#include <QTextCursor>
#include <QTextDocument>
#include <QTimer>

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
bool folders(const QTemporaryDir& directory)
{
    return QDir().mkpath(directory.filePath("old/images"))
        && QDir().mkpath(directory.filePath("new"));
}
} // namespace

class SaveAsTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void destinations_data();
    void destinations();
    void entities();
    void rebaseAndUndo();
    void copyCollisionsAndPreview();
    void referenceCopies();
    void preserveFormat();
    void conflictsAndMissingResources();
    void rollbackAfterTargetRace();
    void rollbackAfterCopyFailure();
    void cancellation();
    void symlinkDirectory();
    void sameDirectoryAndParentAlias();
    void invalidEdits();
    void dialog_data();
    void dialog();
};

void SaveAsTests::initTestCase()
{
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
}

void SaveAsTests::destinations_data()
{
    QTest::addColumn<QString>("source");
    QTest::addColumn<int>("count");
    QTest::addColumn<bool>("image");
    const auto row = [](const char* name, const QString& source, int count, bool image = false) {
        QTest::newRow(name) << source << count << image;
    };
    row("inline", "[text](notes/a.md#part)", 1);
    row("image", "![x](images/a.png \"caption\")", 1, true);
    row("angle", "![x](<images/Схема 1.png> 'caption')", 1, true);
    row("nested-path", "[x](a(b(c)).md)", 1);
    row("escaped-path", "[x](a\\(b\\).md)", 1);
    row("escaped-label", "![some \\[text\\] **bold**](a.png)", 1, true);
    row("reference", "![x][pic]\n\n[pic]: images/a.png \"caption\"\n", 1, true);
    row("unused-reference", "[unused]: images/a.png\n", 1);
    row("collapsed", "![pic][]\n\n[pic]: a.png\n", 1, true);
    row("shortcut", "![pic]\n\n[pic]: a.png\n", 1, true);
    row("fence", "```md\n![x](a.png)\n```\n", 0);
    row("quote-fence", "> ```md\n> [x](a.md)\n> ```\n", 0);
    row("inline-code", "`![x](a.png)`", 0);
    row("indented-code", "    [x](a.md)\n", 0);
    row("list", "- item\n\n    ![x](a.png)\n", 1, true);
    row("brackets-in-code-label", "[a `]` b](a.md)", 1);
    row("unmatched-tick", "`unclosed\n\n[x](a.md)\n\n`", 1);
    row("math", "$\\text{[x](a.md)}$", 0);
    row("math-function", "$[f](x)$", 0);
    row("many-formulas", QString("$[f](x)$ ").repeated(160) + "[doc](a.md)", 1);
    row("long-formula", "$" + QString("x+").repeated(2500) + "[f](x)$ [doc](a.md)", 1);
    row("math-path", "[x](a$x$.md)", 1);
    row("escaped-link", "\\[x](a.md)", 0);
    row("footnote", "[^1]: Some ordinary words.\n", 0);
    row("http", "[x](https://example.org/a)", 0);
    row("network", "![x](//example.org/a.png)", 0);
    row("absolute", "![x](/tmp/a.png)", 0);
    row("file-uri", "![x](file:///tmp/a.png)", 0);
    row("anchor", "[x](#part)", 0);
    row("query-only", "[x](?q=1#part)", 0);
    row("broken-space", "[x](a b)", 0);
    row("broken-angle", "[x](<a\nb>)", 0);
    row("comment", "<!-- [x](a.md) -->", 0);
    row("comment-token-in-code", "`<!--` [x](a.md)", 1);
    row("html-image", "<img src=\"images/a.png\" alt=\"x\">", 1, true);
    row("html-attributes", "<img data-src='ignored.png' src='a.png' alt=\"x href='fake.png'\">", 1, true);
    row("html-link", "<a href='notes/a.md'>text</a>", 1);
    row("html-comment", "<!-- <img src='a.png'> -->", 0);
    row("html-code", "`<img src='a.png'>`", 0);
    row("html-block-text", "<img src='a.png'>\n[x](literal.md)\n\n", 1, true);
    row("html-image-link", "[<img src='a.png'>](other.md)", 2);
    row("html-then-markdown", "<img src='a.png'>\n\n[x](other.md)\n", 2);
    row("html-no-src", "<img alt='x'>\n\n[x](other.md)\n", 1);
    row("unused-before-open-fence", "[pic]: a.png\n\n```md\nunclosed", 1);
}

void SaveAsTests::destinations()
{
    QFETCH(QString, source);
    QFETCH(int, count);
    QFETCH(bool, image);
    const auto links = DocumentLinks::relativeLinks(source);
    QCOMPARE(links.size(), count);
    if (count == 1) {
        QCOMPARE(links.first().image, image);
        QVERIFY(links.first().start >= 0);
        QVERIFY(links.first().length > 0);
    }
}

void SaveAsTests::entities()
{
    QCOMPARE(DocumentLinks::decoded("a&amp;b"), QString("a&b"));
    QCOMPARE(DocumentLinks::decoded("a\\&amp;b"), QString("a&amp;b"));
    QCOMPARE(DocumentLinks::decoded("a&copy.png"), QString("a&copy.png"));
    QCOMPARE(DocumentLinks::decoded("a&notit;b"), QString("a&notit;b"));
    QCOMPARE(DocumentLinks::decoded("a&#xA0;b"), QStringLiteral("a\u00a0b"));
    QCOMPARE(DocumentLinks::decoded("a\\(b\\)"), QString("a(b)"));
    const auto url = QUrl::fromEncoded("old?q=one%20two&x=3#part%201");
    const auto rewritten = DocumentLinks::encoded(url, QStringLiteral("a (1) &b's.png"));
    const auto decoded = QUrl::fromEncoded(DocumentLinks::decoded(rewritten).toUtf8());
    QCOMPARE(decoded.path(), QStringLiteral("a (1) &b's.png"));
    QCOMPARE(decoded.query(QUrl::FullyEncoded), url.query(QUrl::FullyEncoded));
    QCOMPARE(decoded.fragment(QUrl::FullyEncoded), url.fragment(QUrl::FullyEncoded));
}

void SaveAsTests::rebaseAndUndo()
{
    QTemporaryDir d;
    QVERIFY(folders(d));
    const QString old = d.filePath("old/doc.md"), target = d.filePath("new/doc.md");
    const QString original = "# Heading\n\n![x](images/a.png)\n[x](other.md?q=1#part)\n"
        "`![x](images/a.png)`\n\n```md\n[x](other.md)\n```\n";
    QVERIFY(write(old, original.toUtf8()));
    DocumentSession session;
    QVERIFY(session.openFile(old));
    append(session, "local edit");
    const QString before = session.sourceText();
    QString error;
    QCOMPARE(DocumentSaveAs::save(session, target, DocumentSaveAs::Mode::Rebase, false, &error),
             DocumentSession::SaveResult::Saved);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(read(old), original.toUtf8());
    QVERIFY(session.sourceText().contains("![x](../old/images/a.png)"));
    QVERIFY(session.sourceText().contains("[x](../old/other.md?q=1#part)"));
    QVERIFY(session.sourceText().contains("`![x](images/a.png)`"));
    QVERIFY(session.sourceText().contains("```md\n[x](other.md)\n```"));
    QCOMPARE(read(target), session.sourceText().toUtf8());
    QVERIFY(!session.isModified());
    session.document()->undo();
    QCOMPARE(session.sourceText(), before);
    QVERIFY(session.isModified());
    session.document()->undo();
    QCOMPARE(session.sourceText(), original);
}

void SaveAsTests::copyCollisionsAndPreview()
{
    QTemporaryDir d;
    QVERIFY(folders(d));
    QVERIFY(QDir().mkpath(d.filePath("new/images")));
    QImage image(12, 8, QImage::Format_RGB32);
    image.fill(Qt::green);
    const QString filename = QStringLiteral("Схема (1).png");
    QVERIFY(image.save(d.filePath("old/images/" + filename)));
    QVERIFY(write(d.filePath("new/images/" + filename), "existing"));
    const QString old = d.filePath("old/doc.md"), target = d.filePath("new/doc.md");
    QVERIFY(write(old, QStringLiteral("![x](<images/Схема%20%281%29.png>)\n"
        "![again](<images/Схема%20%281%29.png>)\n[doc](other.md)\n").toUtf8()));
    DocumentSession session;
    QVERIFY(session.openFile(old));
    QString error;
    QCOMPARE(DocumentSaveAs::save(session, target, DocumentSaveAs::Mode::CopyAttachments, false, &error),
             DocumentSession::SaveResult::Saved);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(read(d.filePath("new/images/" + filename)), QByteArray("existing"));
    const QString copied = d.filePath(QStringLiteral("new/images/Схема (1)-2.png"));
    QCOMPARE(read(copied), read(d.filePath("old/images/" + filename)));
    QCOMPARE(QDir(d.filePath("new/images")).entryList(QDir::Files).size(), 2);
    QVERIFY(session.sourceText().contains("../old/other.md"));
    MarkdownPreview preview;
    preview.render(session.sourceText(), session.filePath());
    const auto links = DocumentLinks::relativeLinks(session.sourceText());
    QCOMPARE(links.size(), 3);
    for (const auto& link : links) {
        if (link.image) {
            QCOMPARE(QDir(d.filePath("new")).absoluteFilePath(link.url.path()), copied);
            QCOMPARE(preview.document()->resource(QTextDocument::ImageResource, link.url).value<QImage>(), image);
        }
    }
}

void SaveAsTests::referenceCopies()
{
    QTemporaryDir d;
    QVERIFY(folders(d));
    QVERIFY(write(d.filePath("old/images/a.png"), "image bytes"));
    QVERIFY(write(d.filePath("old/data.pdf"), "pdf bytes"));
    const QString old = d.filePath("old/doc.md"), target = d.filePath("new/doc.md");
    QVERIFY(write(old, "![pic][i]\n[download](data.pdf)\n\n[i]: images/a.png \"Title\"\n"));
    DocumentSession session;
    QVERIFY(session.openFile(old));
    QCOMPARE(DocumentSaveAs::save(session, target, DocumentSaveAs::Mode::CopyAttachments, false),
             DocumentSession::SaveResult::Saved);
    QCOMPARE(read(d.filePath("new/images/a.png")), QByteArray("image bytes"));
    QCOMPARE(read(d.filePath("new/attachments/data.pdf")), QByteArray("pdf bytes"));
    QVERIFY(session.sourceText().contains("[download](attachments/data.pdf)"));
    QVERIFY(session.sourceText().contains("[i]: images/a.png \"Title\""));
}

void SaveAsTests::preserveFormat()
{
    QTemporaryDir d;
    QVERIFY(folders(d));
    const QString old = d.filePath("old/doc.md"), target = d.filePath("new/doc.md");
    const QByteArray bom = QByteArray::fromHex("efbbbf");
    QVERIFY(write(old, bom + "[x](other.md)\r\ntext\r\n"));
    DocumentSession session;
    QVERIFY(session.openFile(old));
    QCOMPARE(DocumentSaveAs::save(session, target, DocumentSaveAs::Mode::Rebase, false),
             DocumentSession::SaveResult::Saved);
    QCOMPARE(read(target), bom + "[x](../old/other.md)\r\ntext\r\n");
    QCOMPARE(session.encodingDescription(), QStringLiteral("UTF-8 BOM · CRLF"));
}

void SaveAsTests::conflictsAndMissingResources()
{
    QTemporaryDir d;
    QVERIFY(folders(d));
    const QString old = d.filePath("old/doc.md"), target = d.filePath("new/doc.md");
    QVERIFY(write(old, "![x](missing.png)"));
    QVERIFY(write(target, "protected"));
    DocumentSession session;
    QVERIFY(session.openFile(old));
    const auto before = session.snapshot();
    QString error;
    QCOMPARE(DocumentSaveAs::save(session, target, DocumentSaveAs::Mode::CopyAttachments, false, &error),
             DocumentSession::SaveResult::Conflict);
    QCOMPARE(DocumentSaveAs::save(session, target, DocumentSaveAs::Mode::CopyAttachments, true, &error),
             DocumentSession::SaveResult::Error);
    QVERIFY(!error.isEmpty());
    QCOMPARE(read(target), QByteArray("protected"));
    QCOMPARE(session.filePath(), before.filePath);
    QCOMPARE(session.sourceText(), before.text);
    QVERIFY(!QFile::exists(d.filePath("new/images")));
    QCOMPARE(DocumentSaveAs::save(session, target, DocumentSaveAs::Mode::Rebase, true),
             DocumentSession::SaveResult::Saved);
    QCOMPARE(session.sourceText(), QString("![x](../old/missing.png)"));
}

void SaveAsTests::rollbackAfterTargetRace()
{
    QTemporaryDir d;
    QVERIFY(folders(d));
    QVERIFY(write(d.filePath("old/images/a.png"), "resource"));
    const QString old = d.filePath("old/doc.md"), target = d.filePath("new/doc.md");
    QVERIFY(write(old, "![x](images/a.png)"));
    DocumentSession session;
    QVERIFY(session.openFile(old));
    append(session, " edit");
    const QString before = session.sourceText();
    QCOMPARE(DocumentSaveAs::save(session, target, DocumentSaveAs::Mode::CopyAttachments,
        false, nullptr, [&](int done, int total) {
            return done < total || write(target, "external");
        }), DocumentSession::SaveResult::Conflict);
    QCOMPARE(read(target), QByteArray("external"));
    QVERIFY(!QFile::exists(d.filePath("new/images/a.png")));
    QCOMPARE(session.filePath(), old);
    QCOMPARE(session.sourceText(), before);
    QVERIFY(session.isModified());
    QVERIFY(session.document()->isUndoAvailable());
}

void SaveAsTests::rollbackAfterCopyFailure()
{
    QTemporaryDir d;
    QVERIFY(folders(d));
    QVERIFY(write(d.filePath("old/images/a.png"), "resource"));
    QVERIFY(write(d.filePath("old/z.pdf"), "attachment"));
    QVERIFY(write(d.filePath("new/attachments"), "blocked"));
    const QString old = d.filePath("old/doc.md"), target = d.filePath("new/doc.md");
    QVERIFY(write(old, "![x](images/a.png) [pdf](z.pdf)"));
    DocumentSession session;
    QVERIFY(session.openFile(old));
    QCOMPARE(DocumentSaveAs::save(session, target, DocumentSaveAs::Mode::CopyAttachments, false),
             DocumentSession::SaveResult::Error);
    QVERIFY(!QFile::exists(target));
    QVERIFY(!QFile::exists(d.filePath("new/images")));
    QCOMPARE(read(d.filePath("new/attachments")), QByteArray("blocked"));
    QCOMPARE(session.filePath(), old);
}

void SaveAsTests::cancellation()
{
    QTemporaryDir d;
    QVERIFY(folders(d));
    QVERIFY(write(d.filePath("old/images/a.png"), "resource"));
    const QString old = d.filePath("old/doc.md"), target = d.filePath("new/doc.md");
    QVERIFY(write(old, "![x](images/a.png)"));
    DocumentSession session;
    QVERIFY(session.openFile(old));
    QString error;
    QCOMPARE(DocumentSaveAs::save(session, target, DocumentSaveAs::Mode::CopyAttachments,
        false, &error, [](int done, int total) { return done < total; }), DocumentSession::SaveResult::Error);
    QVERIFY(!error.isEmpty());
    QVERIFY(!QFile::exists(target));
    QVERIFY(!QFile::exists(d.filePath("new/images")));
    QCOMPARE(session.sourceText(), QString("![x](images/a.png)"));
}

void SaveAsTests::symlinkDirectory()
{
    QTemporaryDir d;
    QVERIFY(folders(d));
    QVERIFY(QDir().mkpath(d.filePath("outside")));
    if (!QFile::link(d.filePath("outside"), d.filePath("new/images"))) { QSKIP("No symlinks"); }
    QVERIFY(write(d.filePath("old/images/a.png"), "resource"));
    const QString old = d.filePath("old/doc.md");
    QVERIFY(write(old, "![x](images/a.png)"));
    DocumentSession session;
    QVERIFY(session.openFile(old));
    QCOMPARE(DocumentSaveAs::save(session, d.filePath("new/doc.md"),
        DocumentSaveAs::Mode::CopyAttachments, false), DocumentSession::SaveResult::Error);
    QVERIFY(!QFile::exists(d.filePath("outside/a.png")));
    QVERIFY(!QFile::exists(d.filePath("new/doc.md")));
}

void SaveAsTests::sameDirectoryAndParentAlias()
{
    QTemporaryDir d;
    QVERIFY(folders(d));
    const QString old = d.filePath("old/doc.md");
    QVERIFY(write(old, "![x](images/a.png)"));
    DocumentSession session;
    QVERIFY(session.openFile(old));
    QCOMPARE(DocumentSaveAs::save(session, d.filePath("old/copy.md"),
        DocumentSaveAs::Mode::CopyAttachments, false), DocumentSession::SaveResult::Saved);
    QCOMPARE(session.sourceText(), QString("![x](images/a.png)"));
    if (!QFile::link(d.filePath("new"), d.filePath("alias"))) { QSKIP("No symlinks"); }
    QCOMPARE(DocumentSaveAs::save(session, d.filePath("alias/doc.md"),
        DocumentSaveAs::Mode::Rebase, false), DocumentSession::SaveResult::Saved);
    QCOMPARE(session.filePath(), d.filePath("new/doc.md"));
    QCOMPARE(session.saveFile(), DocumentSession::SaveResult::Saved);
}

void SaveAsTests::invalidEdits()
{
    QTemporaryDir d;
    DocumentSession session;
    append(session, "text");
    const QString target = d.filePath("doc.md");
    QCOMPARE(session.saveFile(target, false, nullptr, {{2, 20, "bad"}}),
             DocumentSession::SaveResult::Error);
    QVERIFY(!QFile::exists(target));
    QCOMPARE(session.sourceText(), QString("text"));
    QVERIFY(session.isModified());
}

void SaveAsTests::dialog_data()
{
    QTest::addColumn<int>("choice");
    QTest::newRow("rebase") << 0;
    QTest::newRow("copy") << 1;
    QTest::newRow("cancel") << 2;
}

void SaveAsTests::dialog()
{
    QFETCH(int, choice);
    QTemporaryDir d;
    QVERIFY(folders(d));
    QVERIFY(write(d.filePath("old/images/a.png"), "resource"));
    const QString old = d.filePath("old/doc.md"), target = d.filePath("new/doc.md");
    QVERIFY(write(old, "![x](images/a.png)"));
    QSettings settings(d.filePath("settings.ini"), QSettings::IniFormat);
    MainWindow window(settings);
    QVERIFY(window.openDocument(old));
    // Native-dialog activation and QFileSystemModel loading differ between Qt
    // versions. Advance only when the expected modal widget is actually ready.
    bool selected = false, handled = false, timedOut = false;
    QElapsedTimer elapsed;
    elapsed.start();
    QTimer driver;
    driver.setInterval(25);
    connect(&driver, &QTimer::timeout, &window, [&] {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if (elapsed.elapsed() > 10000) {
            timedOut = true;
            if (dialog) { dialog->reject(); }
            return;
        }
        if (!dialog) { return; }
        if (auto* file = qobject_cast<QFileDialog*>(dialog)) {
            if (!selected) {
                file->selectFile(target);
                selected = true;
            } else if (file->selectedFiles() == QStringList{target}) {
                QMetaObject::invokeMethod(file, "accept", Qt::DirectConnection);
            }
            return;
        }
        if (dialog->objectName() != QStringLiteral("saveAsLinksDialog")) { return; }
        driver.stop();
        handled = true;
        const auto screenshot = qEnvironmentVariable("MDGUI_SAVEAS_SCREENSHOT");
        if (!screenshot.isEmpty()) { QVERIFY(dialog->grab().save(screenshot)); }
        if (choice == 2) { dialog->reject(); return; }
        if (choice == 1) { dialog->findChild<QRadioButton*>("saveAsCopy")->setChecked(true); }
        dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Save)->click();
    });
    driver.start();
    window.findChild<QAction*>("saveAsAction")->trigger();
    driver.stop();
    QVERIFY(!timedOut);
    QVERIFY(handled);
    if (choice == 2) {
        QVERIFY(!QFile::exists(target));
        QCOMPARE(window.session()->filePath(), old);
    } else {
        QVERIFY(QFile::exists(target));
        QCOMPARE(window.session()->filePath(), target);
        QCOMPARE(QFile::exists(d.filePath("new/images/a.png")), choice == 1);
    }
}

QTEST_MAIN(SaveAsTests)
#include "save_as_tests.moc"
