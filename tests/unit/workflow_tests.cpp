#include "app/main_window.h"
#include "document/document_session.h"
#include "editor/markdown_editor.h"
#include "workspace/workspace_controller.h"
#include "workspace/workspace_model.h"

#include <QAction>
#include <QApplication>
#include <QAbstractButton>
#include <QFile>
#include <QMenu>
#include <QMessageBox>
#include <QSettings>
#include <QTemporaryDir>
#include <QTextDocument>
#include <QTextBlock>
#include <QPlainTextDocumentLayout>
#include <QTimer>
#include <QToolBar>
#include <QTreeView>
#include <QDir>
#include <QPalette>
#include <QScopeGuard>
#include <QTest>

namespace {
bool write(const QString& path, const QByteArray& bytes)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly | QIODevice::NewOnly) && file.write(bytes) == bytes.size();
}
QByteArray read(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}
void answer(MainWindow* window, QMessageBox::StandardButton choice)
{
    QTimer::singleShot(25, window, [choice] {
        auto* dialog = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
        QVERIFY(dialog);
        QVERIFY(dialog->button(choice));
        dialog->button(choice)->click();
    });
}
QString raw(QTextDocument* document)
{
    return document->toRawText().replace(QChar::ParagraphSeparator, QLatin1Char('\n'));
}
} // namespace

class WorkflowTests : public QObject {
    Q_OBJECT
private slots:
    void formatting_data();
    void formatting();
    void templates();
    void selectionBoundaries();
    void closeFile();
    void closeWorkspace();
    void layoutFailure();
    void recentFiles();
    void recentDirectories();
    void modesAndScreenshot_data();
    void modesAndScreenshot();
};

void WorkflowTests::formatting_data()
{
    using Format = MarkdownEditor::Format;
    QTest::addColumn<int>("format");
    QTest::addColumn<QString>("source");
    QTest::addColumn<QString>("expected");
    const auto row = [](const char* name, Format format, const QString& source,
                        const QString& expected) {
        QTest::newRow(name) << static_cast<int>(format) << source << expected;
    };
    row("h1", Format::Heading1, "title", "# title");
    row("h2", Format::Heading2, "title", "## title");
    row("h3-replace", Format::Heading3, "# title", "### title");
    row("bold", Format::Bold, "Русский\u00a0текст", "**Русский\u00a0текст**");
    row("italic", Format::Italic, "text", "*text*");
    row("strike", Format::Strike, "text", "~~text~~");
    row("inline-code", Format::InlineCode, "a`b", "``a`b``");
    row("inline-padding", Format::InlineCode, "`b`", "`` `b` ``");
    row("inline-spaces", Format::InlineCode, " a ", "`  a  `");
    row("code-fence", Format::CodeBlock, "one\n```\ntwo", "````\none\n```\ntwo\n````");
    row("code-newline", Format::CodeBlock, "one\n", "```\none\n```");
    row("quote", Format::Quote, "one\ntwo", "> one\n> two");
    row("bullet", Format::BulletList, "one\ntwo", "- one\n- two");
    row("ordered", Format::OrderedList, "one\ntwo", "1. one\n2. two");
    row("tasks", Format::TaskList, "one\ntwo", "- [ ] one\n- [ ] two");
    row("link", Format::Link, "label", "[label](https://)");
    row("image", Format::Image, "label", "![label](image.png)");
    row("table", Format::Table, "a|b\nx", "| Колонка 1 | Колонка 2 |\n| --- | --- |\n"
        "| a\\|b |  |\n| x |  |");
    row("rule", Format::Rule, "text", "text\n\n---");
}

void WorkflowTests::formatting()
{
    QFETCH(int, format);
    QFETCH(QString, source);
    QFETCH(QString, expected);
    for (bool reverse : {false, true}) {
        QTextDocument document;
        document.setDocumentLayout(new QPlainTextDocumentLayout(&document));
        MarkdownEditor editor;
        editor.attachDocument(&document);
        editor.setPlainText(source);
        document.setModified(false);
        auto cursor = editor.textCursor();
        cursor.setPosition(reverse ? source.size() : 0);
        cursor.setPosition(reverse ? 0 : source.size(), QTextCursor::KeepAnchor);
        editor.setTextCursor(cursor);
        editor.applyFormat(static_cast<MarkdownEditor::Format>(format));
        QCOMPARE(raw(&document), expected);
        QVERIFY(document.isModified());
        QVERIFY(document.isUndoAvailable());
        editor.undo();
        QCOMPARE(raw(&document), source);
        QVERIFY(!document.isUndoAvailable());
        editor.redo();
        QCOMPARE(raw(&document), expected);
    }
}

void WorkflowTests::templates()
{
    for (int i = 0; i <= static_cast<int>(MarkdownEditor::Format::Rule); ++i) {
        QTextDocument document;
        document.setDocumentLayout(new QPlainTextDocumentLayout(&document));
        MarkdownEditor editor;
        editor.attachDocument(&document);
        editor.applyFormat(static_cast<MarkdownEditor::Format>(i));
        QVERIFY(!raw(&document).isEmpty());
        editor.undo();
        QVERIFY(raw(&document).isEmpty());
        QVERIFY(!document.isUndoAvailable());
    }
}

void WorkflowTests::selectionBoundaries()
{
    QTextDocument document;
    document.setDocumentLayout(new QPlainTextDocumentLayout(&document));
    MarkdownEditor editor;
    editor.attachDocument(&document);
    editor.setPlainText("one\ntwo\nthree");
    auto cursor = editor.textCursor();
    cursor.setPosition(2);
    cursor.setPosition(8, QTextCursor::KeepAnchor);
    editor.setTextCursor(cursor);
    editor.applyFormat(MarkdownEditor::Format::Quote);
    QCOMPARE(raw(&document), QString("> one\n> two\nthree"));
    editor.undo();
    QCOMPARE(raw(&document), QString("one\ntwo\nthree"));
    editor.setPlainText("leftTEXT right");
    cursor = editor.textCursor();
    cursor.setPosition(4);
    cursor.setPosition(8, QTextCursor::KeepAnchor);
    editor.setTextCursor(cursor);
    editor.applyFormat(MarkdownEditor::Format::CodeBlock);
    QCOMPARE(raw(&document), QString("left\n\n```\nTEXT\n```\n\n right"));
    editor.undo();
    QCOMPARE(raw(&document), QString("leftTEXT right"));
    editor.setPlainText("text\n");
    editor.moveCursor(QTextCursor::End);
    editor.applyFormat(MarkdownEditor::Format::Rule);
    QTextDocument preview;
    preview.setMarkdown(raw(&document));
    QVERIFY(!preview.begin().blockFormat().hasProperty(QTextFormat::HeadingLevel));
    editor.setReadOnly(true);
    const auto previous = raw(&document);
    editor.applyFormat(MarkdownEditor::Format::Bold);
    QCOMPARE(raw(&document), previous);
}

void WorkflowTests::closeFile()
{
    QTemporaryDir dir;
    QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
    const QString file = dir.filePath("a.md");
    QVERIFY(write(file, "original"));
    MainWindow window(settings);
    QVERIFY(window.openDocument(file));
    window.editor()->moveCursor(QTextCursor::End);
    window.editor()->insertPlainText(" edited");
    answer(&window, QMessageBox::Cancel);
    QVERIFY(!window.closeDocument());
    QCOMPARE(window.session()->sourceText(), QString("original edited"));
    QVERIFY(window.session()->document()->isUndoAvailable());
    answer(&window, QMessageBox::Save);
    QVERIFY(window.closeDocument());
    QCOMPARE(read(file), QByteArray("original edited"));
    QVERIFY(window.session()->filePath().isEmpty());
    QVERIFY(window.session()->sourceText().isEmpty());
    QVERIFY(!window.session()->document()->isUndoAvailable());
    QVERIFY(!window.findChild<QAction*>("closeDocumentAction")->isEnabled());
    window.editor()->insertPlainText("draft");
    answer(&window, QMessageBox::Discard);
    QVERIFY(window.closeDocument());
    QVERIFY(window.session()->sourceText().isEmpty());
    QVERIFY(window.isEnabled());
}

void WorkflowTests::closeWorkspace()
{
    QTemporaryDir dir;
    QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
    QVERIFY(QDir(dir.path()).mkdir("project"));
    const QString root = dir.filePath("project");
    const QString a = root + "/a.md";
    QVERIFY(write(a, "A"));
    QVERIFY(write(root + "/b.md", "B"));
    MainWindow window(settings);
    QVERIFY(window.openWorkspace(root));
    QVERIFY(window.openDocument(a));
    auto* model = window.workspace()->model();
    QVERIFY(model->moveSibling(model->indexForPath("b.md"), -1));
    window.editor()->insertPlainText("edit");
    answer(&window, QMessageBox::Cancel);
    QVERIFY(!window.closeWorkspace());
    QCOMPARE(window.workspace()->rootPath(), root);
    answer(&window, QMessageBox::Save);
    QVERIFY(window.closeWorkspace());
    QVERIFY(window.workspace()->rootPath().isEmpty());
    QCOMPARE(model->rowCount(), 0);
    QVERIFY(window.session()->filePath().isEmpty());
    QVERIFY(window.openWorkspace(root));
    QCOMPARE(model->relativePath(model->index(0, 0)), QString("b.md"));
    QCOMPARE(window.session()->filePath(), a);
    const QString outside = dir.filePath("outside.md");
    QVERIFY(write(outside, "outside"));
    QVERIFY(window.openDocument(outside));
    window.editor()->insertPlainText("unsaved ");
    QVERIFY(window.closeWorkspace());
    QCOMPARE(window.session()->filePath(), outside);
    QCOMPARE(window.session()->sourceText(), QString("unsaved outside"));
    QTest::qWait(350);
    QCOMPARE(model->rowCount(), 0);
}

void WorkflowTests::layoutFailure()
{
    QTemporaryDir dir;
    QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
    QVERIFY(QDir(dir.path()).mkdir("project"));
    const QString root = dir.filePath("project");
    QVERIFY(write(root + "/a.md", "A"));
    MainWindow window(settings);
    QVERIFY(window.openWorkspace(root));
    QVERIFY(window.openDocument(root + "/a.md"));
    QVERIFY(window.workspace()->flush());
    const QString layout = window.workspace()->storagePath();
    QFile file(layout);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    QVERIFY(file.write("changed externally") > 0);
    file.close();
    window.workspace()->setSelected({});
    QString error;
    QVERIFY(!window.closeWorkspace(&error));
    QVERIFY(!error.isEmpty());
    QCOMPARE(window.workspace()->rootPath(), root);
    QCOMPARE(window.session()->filePath(), root + "/a.md");
    QCOMPARE(read(layout), QByteArray("changed externally"));
}

void WorkflowTests::recentFiles()
{
    QTemporaryDir dir;
    QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
    MainWindow window(settings);
    QString last;
    for (int i = 0; i < 12; ++i) {
        last = dir.filePath(QString("%1&.md").arg(i));
        QVERIFY(write(last, QByteArray::number(i)));
        QVERIFY(window.openDocument(last));
    }
    auto paths = settings.value("files/recentFiles").toStringList();
    QCOMPARE(paths.size(), 10);
    QCOMPARE(paths.first(), last);
    QVERIFY(QFile::link(last, dir.filePath("alias.md")));
    QVERIFY(window.openDocument(dir.filePath("alias.md")));
    QCOMPARE(settings.value("files/recentFiles").toStringList(), paths);
    QVERIFY(!window.openDocument(dir.filePath("absent.md")));
    QCOMPARE(settings.value("files/recentFiles").toStringList(), paths);
    const QString older = paths.at(1);
    auto* menu = window.findChild<QMenu*>("recentFilesMenu");
    window.editor()->insertPlainText("changed");
    auto* dirty = window.session();
    menu->actions().at(1)->trigger();
    QTRY_COMPARE(window.session()->filePath(), older);
    QVERIFY(dirty->isModified()); QVERIFY(dirty->document()->isUndoAvailable());
    QCOMPARE(dirty->sourceText(), QString("changed11"));
    QVERIFY(QFile::remove(last));
    QTest::qWait(40);
    menu->actions().at(1)->trigger();
    QTRY_COMPARE(window.session(), dirty); // An open missing file retains its buffer.
    QCOMPARE(dirty->sourceText(), QString("changed11"));
    answer(&window, QMessageBox::Discard);
    QVERIFY(window.closeDocument());
    QTest::qWait(40);
    answer(&window, QMessageBox::Ok);
    menu->actions().first()->trigger(); // A closed missing file still reports an error.
    QCOMPARE(window.session()->filePath(), older);
    QVERIFY(window.openDocument(older));
    MainWindow restored(settings);
    QCOMPARE(restored.findChild<QMenu*>("recentFilesMenu")->actions().first()->data().toString(),
             older);
    restored.findChild<QMenu*>("recentFilesMenu")->actions().last()->trigger();
    QTRY_VERIFY(settings.value("files/recentFiles").toStringList().isEmpty());
}

void WorkflowTests::recentDirectories()
{
    QTemporaryDir dir;
    QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
    MainWindow window(settings);
    for (int i = 0; i < 12; ++i) {
        const QString name = QString::number(i);
        QVERIFY(QDir(dir.path()).mkdir(name));
        QVERIFY(window.openWorkspace(dir.filePath(name)));
    }
    const auto paths = settings.value("files/recentDirectories").toStringList();
    QCOMPARE(paths.size(), 10);
    QVERIFY(window.openWorkspace(paths.at(1)));
    QCOMPARE(settings.value("files/recentDirectories").toStringList().first(), paths.at(1));
    MainWindow restored(settings);
    QCOMPARE(restored.findChild<QMenu*>("recentDirectoriesMenu")->actions().first()->data().toString(),
             paths.at(1));
    QVERIFY(!window.openWorkspace(dir.filePath("absent")));
    QCOMPARE(window.workspace()->rootPath(), paths.at(1));
    restored.findChild<QMenu*>("recentDirectoriesMenu")->actions().last()->trigger();
    QTRY_VERIFY(settings.value("files/recentDirectories").toStringList().isEmpty());
}

void WorkflowTests::modesAndScreenshot_data()
{
    QTest::addColumn<bool>("dark");
    QTest::newRow("light") << false;
    QTest::newRow("dark") << true;
}

void WorkflowTests::modesAndScreenshot()
{
    QFETCH(bool, dark);
    const auto original = QApplication::palette();
    const auto restore = qScopeGuard([&] { QApplication::setPalette(original); });
    if (dark) {
        QPalette palette = original;
        palette.setColor(QPalette::Window, QColor("#252525"));
        palette.setColor(QPalette::WindowText, QColor("#eeeeee"));
        palette.setColor(QPalette::Base, QColor("#202020"));
        palette.setColor(QPalette::Text, QColor("#eeeeee"));
        palette.setColor(QPalette::Button, QColor("#353535"));
        palette.setColor(QPalette::ButtonText, QColor("#eeeeee"));
        QApplication::setPalette(palette);
    }
    QTemporaryDir dir;
    QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
    MainWindow window(settings);
    window.show();
    auto* toolbar = window.findChild<QToolBar*>("formatToolBar");
    auto* bold = window.findChild<QAction*>("format-bold");
    QVERIFY(toolbar && bold);
    window.editor()->insertPlainText("Пример Markdown");
    window.editor()->selectAll();
    bold->trigger();
    QCOMPARE(window.session()->sourceText(), QString("**Пример Markdown**"));
    QVERIFY(!toolbar->isHidden());
    window.setDisplayMode(MainWindow::DisplayMode::Preview);
    QVERIFY(toolbar->isHidden());
    QVERIFY(!bold->isEnabled());
    bold->trigger();
    QCOMPARE(window.session()->sourceText(), QString("**Пример Markdown**"));
    window.setDisplayMode(MainWindow::DisplayMode::Editor);
    QVERIFY(!toolbar->isHidden());
    QVERIFY(bold->isEnabled());
    window.editor()->undo();
    QCOMPARE(window.session()->sourceText(), QString("Пример Markdown"));
    window.setDisplayMode(MainWindow::DisplayMode::Split);
    QTest::qWait(350);
    for (auto* action : window.findChild<QMenu*>("formatMenu")->actions()) {
        QVERIFY(!action->icon().isNull());
        QVERIFY(!action->icon().pixmap(24, 24).isNull());
    }
    const QString output = qEnvironmentVariable("MDGUI_UI_ARTIFACT_DIR");
    if (!output.isEmpty()) {
        QVERIFY(QDir().mkpath(output));
        QVERIFY(window.grab().save(output + (dark ? "/workflow-dark.png" : "/workflow-light.png")));
    }
}

QTEST_MAIN(WorkflowTests)
#include "workflow_tests.moc"
