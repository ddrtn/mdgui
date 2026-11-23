#include "app/document_navigation.h"
#include "app/main_window.h"
#include "document/document_index.h"
#include "document/document_session.h"
#include "editor/markdown_editor.h"
#include "preview/markdown_preview.h"

#include <QAbstractTextDocumentLayout>
#include <QAction>
#include <QDockWidget>
#include <QFile>
#include <QScrollBar>
#include <QSettings>
#include <QSignalSpy>
#include <QSplitter>
#include <QTemporaryDir>
#include <QTest>
#include <QTextBlock>
#include <QTextDocument>
#include <QTreeWidget>

namespace {
QString fixture()
{
    QString source = QStringLiteral("Вступление.\n\n");
    for (int section = 0; section < 16; ++section) {
        source += QStringLiteral("%1 Раздел %2\n\n")
            .arg(section % 3 == 0 ? "#" : "##").arg(section);
        for (int paragraph = 0; paragraph < 8; ++paragraph) {
            source += QStringLiteral("Абзац %1: ").arg(paragraph)
                + QStringLiteral("Текст для проверки переноса строки и положения панели. ").repeated(5)
                + QStringLiteral("\n\n");
        }
        if (section == 2) { source += "$$\nx^2 + y^2 = z^2\n$$\n\n```mermaid\n```\n\n"; }
    }
    return source;
}

bool open(MainWindow& window, const QTemporaryDir& directory, const QString& source)
{
    const QString path = directory.filePath("document.md");
    QFile file(path);
    const auto bytes = source.toUtf8();
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size()) { return false; }
    file.close();
    return window.openDocument(path);
}
} // namespace

class NavigationTests : public QObject {
    Q_OBJECT
private slots:
    void headings_data();
    void headings();
    void mathAndRanges();
    void navigation();
    void scroll_data();
    void scroll();
    void staleAndModes();
    void openingAnotherDocument();
    void deferredNavigation();
    void pendingAnchor();
    void noHeadingsScroll();
    void settings();
};

void NavigationTests::headings_data()
{
    QTest::addColumn<QString>("source");
    QTest::newRow("levels") << QString("# One\n## Two\n### Three\n#### Four\n##### Five\n###### Six\n");
    QTest::newRow("duplicates") << QString("# Повтор\n\n## Повтор\n\n# Повтор\n");
    QTest::newRow("setext") << QString("Заголовок\n=========\n\nПодраздел\n-----\n");
    QTest::newRow("multiline-setext") << QString("Первая строка\nвторая строка\n---\n");
    QTest::newRow("formats") << QString("# **Жирный** и `код` [ссылка](a.md)\n\n# A &amp; B\n");
    QTest::newRow("reference") << QString("# [ссылка][id]\n\n[id]: a.md\n");
    QTest::newRow("empty") << QString("#\n\n## \n\n### ###\n");
    QTest::newRow("closing") << QString(" # Название ###\n\n## A#\n\n####### Nope\n");
    QTest::newRow("fences") << QString("```md\n# Code\n```\n\n~~~\nTitle\n===\n~~~\n\n# Real\n");
    QTest::newRow("unclosed") << QString("# Before\n\n```\n# Inside\nTitle\n---\n");
    QTest::newRow("indent") << QString("    # Code\n\n\tTitle\n\t===\n\n# Real\n");
    QTest::newRow("list") << QString("- ## List\n\n  ### Nested\n\n    # Continued\n\n# Root\n");
    QTest::newRow("quote") << QString("> # Quote\n>\n> Title\n> -----\n\n> ```\n> # Code\n> ```\n");
    QTest::newRow("definitions") << QString("[id]: a.md\n---\n\n# Real\n");
    QTest::newRow("rules") << QString("---\n\ntext\n\n---\n\n# End\n");
    QTest::newRow("table") << QString("| A | B |\n| --- | --- |\n| # x | y |\n\n# After\n");
    QTest::newRow("table-before-setext") << QString("| A | B |\n| --- | --- |\n| x | y |\nTitle\n---\n");
    QTest::newRow("escaped") << QString("\\# Not a heading\n\nText\n\\---\n\n# Real\n");
    QTest::newRow("unicode") << QString("# Текст 👩‍💻\n\nТекст\u00a0ещё\n---\n");
    QTest::newRow("no-headings") << QString("Просто текст.\n\nАбзац.\n");
    QTest::newRow("empty-document") << QString();
}

void NavigationTests::headings()
{
    QFETCH(QString, source);
    auto index = DocumentIndex::build(source);
    QTextDocument reference;
    auto features = QTextDocument::MarkdownFeatures(QTextDocument::MarkdownDialectGitHub);
    features.setFlag(QTextDocument::MarkdownNoHTML);
    reference.setMarkdown(source, features);
    QList<QPair<int, QString>> headings;
    for (auto block = reference.begin(); block.isValid(); block = block.next()) {
        if (block.blockFormat().headingLevel() > 0 && !block.text().trimmed().isEmpty()) {
            QString title = block.text();
            title.replace(QChar::LineSeparator, QLatin1Char(' '));
            headings.append({block.blockFormat().headingLevel(), title.simplified()});
        }
    }
    QCOMPARE(index.headings.size(), headings.size());
    index.bindPreview(reference);
    int previous = -1;
    for (int i = 0; i < headings.size(); ++i) {
        const auto& heading = index.headings[i];
        QCOMPARE(heading.level, headings[i].first);
        QCOMPARE(heading.title, headings[i].second);
        QVERIFY(heading.start > previous);
        QVERIFY(heading.end > heading.start);
        QVERIFY(heading.end <= source.size());
        QVERIFY(heading.previewPosition >= 0);
        QCOMPARE(index.sectionAt(heading.start), i);
        previous = heading.start;
    }
    QCOMPARE(index.source, source);
    int end = 0;
    for (const auto& block : index.blocks) {
        QCOMPARE(block.start, end);
        QVERIFY(block.end >= block.start);
        end = block.end;
    }
    QCOMPARE(end, source.size());
}

void NavigationTests::mathAndRanges()
{
    const QString source = "Начало\n\n$$\n# Not a heading\nTitle\n---\n$$\n\n"
                           "# $x^2$ и формула\n\nОдин\nдва\n---\n";
    const auto index = DocumentIndex::build(source);
    QCOMPARE(index.headings.size(), 2);
    QCOMPARE(index.headings[0].start, source.indexOf("# $x"));
    QCOMPARE(index.headings[1].start, source.indexOf("Один"));
    QCOMPARE(index.headings[1].end, source.size());
    QCOMPARE(index.sectionAt(0), -1);
    QCOMPARE(index.sectionAt(source.size()), 1);
}

void NavigationTests::navigation()
{
    QTemporaryDir directory;
    QSettings settings(directory.filePath("settings.ini"), QSettings::IniFormat);
    MainWindow window(settings);
    window.show();
    const QString source = fixture() + "\n# Повтор\n\nтекст\n\n# Повтор\n\nконец\n";
    QVERIFY(open(window, directory, source));
    auto* navigation = window.findChild<DocumentNavigation*>();
    auto* tree = window.findChild<QTreeWidget*>("documentOutline");
    QVERIFY(navigation && tree);
    navigation->dock()->raise();
    QTRY_COMPARE_WITH_TIMEOUT(navigation->index().headings.size(), 18, 10000);
    QTRY_VERIFY_WITH_TIMEOUT(!window.preview()->isRendering(), 15000);
    QTRY_VERIFY_WITH_TIMEOUT(navigation->index().headings.last().previewPosition >= 0, 10000);
    auto* first = tree->topLevelItem(0);
    auto* second = first->child(0);
    QVERIFY(first && second);
    tree->setCurrentItem(second);
    QCOMPARE(window.editor()->textCursor().position(), navigation->index().headings[1].start);
    QVERIFY(window.preview()->verticalScrollBar()->value() > 0);
    QCOMPARE(window.session()->sourceText(), source);
    QVERIFY(!window.session()->isModified());
    QVERIFY(!window.session()->document()->isUndoAvailable());
    const auto repeated = tree->findItems("Повтор", Qt::MatchExactly | Qt::MatchRecursive);
    QCOMPARE(repeated.size(), 2);
    tree->setCurrentItem(repeated[0]);
    QCOMPARE(window.editor()->textCursor().position(), navigation->index().headings[16].start);
    tree->setCurrentItem(repeated[1]);
    QCOMPARE(window.editor()->textCursor().position(), navigation->index().headings[17].start);
    QVERIFY(navigation->index().headings[16].previewPosition
            != navigation->index().headings[17].previewPosition);
    auto cursor = window.editor()->textCursor();
    cursor.setPosition(navigation->index().headings[5].start);
    window.editor()->setTextCursor(cursor);
    QCOMPARE(tree->currentItem()->data(0, Qt::UserRole).toInt(), 5);
    const QString screenshot = qEnvironmentVariable("MDGUI_OUTLINE_SCREENSHOT");
    if (!screenshot.isEmpty()) {
        tree->setCurrentItem(first);
        tree->setCurrentItem(tree->findItems("Раздел 5", Qt::MatchExactly | Qt::MatchRecursive).value(0));
        QVERIFY(window.grab().save(screenshot));
    }
}

void NavigationTests::scroll_data()
{
    QTest::addColumn<bool>("reversed");
    QTest::addColumn<bool>("wrap");
    QTest::newRow("editor-left-wrap") << false << true;
    QTest::newRow("preview-left-wrap") << true << true;
    QTest::newRow("editor-left-no-wrap") << false << false;
    QTest::newRow("preview-left-no-wrap") << true << false;
}

void NavigationTests::scroll()
{
    QFETCH(bool, reversed);
    QFETCH(bool, wrap);
    QTemporaryDir directory;
    QSettings settings(directory.filePath("settings.ini"), QSettings::IniFormat);
    settings.setValue("window/previewOnLeft", reversed);
    settings.setValue("editor/wordWrap", wrap);
    MainWindow window(settings);
    window.resize(1100, 650);
    window.show();
    QVERIFY(open(window, directory, fixture()));
    auto* navigation = window.findChild<DocumentNavigation*>();
    QTRY_COMPARE_WITH_TIMEOUT(navigation->index().headings.size(), 16, 10000);
    QTRY_VERIFY_WITH_TIMEOUT(!window.preview()->isRendering(), 15000);
    QTRY_VERIFY_WITH_TIMEOUT(navigation->index().headings.last().previewPosition >= 0, 10000);
    auto cursor = window.editor()->textCursor();
    cursor.setPosition(1);
    cursor.setPosition(5, QTextCursor::KeepAnchor);
    window.editor()->setTextCursor(cursor);
    const QString selected = cursor.selectedText();
    QSignalSpy renders(window.preview(), &MarkdownPreview::rendered);
    QSignalSpy indexes(navigation, &DocumentNavigation::indexChanged);
    navigation->syncAction()->setChecked(true);
    auto* editorBar = window.editor()->verticalScrollBar();
    auto* previewBar = window.preview()->verticalScrollBar();
    const auto& heading = navigation->index().headings[6];
    window.editor()->scrollToSourcePosition(heading.start);
    const qreal target = window.preview()->document()->documentLayout()->blockBoundingRect(
        window.preview()->document()->findBlock(heading.previewPosition)).top();
    QTRY_VERIFY_WITH_TIMEOUT(qAbs(previewBar->value() - target) < 100, 3000);
    const auto& later = navigation->index().headings[10];
    const int y = qRound(window.preview()->document()->documentLayout()->blockBoundingRect(
        window.preview()->document()->findBlock(later.previewPosition)).top());
    previewBar->setValue(y);
    QTRY_VERIFY_WITH_TIMEOUT(qAbs(window.editor()->topSourcePosition() - later.start) < 100, 3000);
    editorBar->setValue(editorBar->maximum());
    QTRY_COMPARE(previewBar->value(), previewBar->maximum());
    previewBar->setValue(0);
    QTRY_COMPARE(editorBar->value(), 0);
    navigation->syncAction()->setChecked(false);
    editorBar->setValue(editorBar->maximum() / 2);
    QTest::qWait(100);
    QCOMPARE(previewBar->value(), 0);
    QCOMPARE(window.editor()->textCursor().selectedText(), selected);
    QCOMPARE(window.editor()->textCursor().position(), cursor.position());
    QVERIFY(!window.session()->isModified());
    QCOMPARE(renders.size(), 0);
    QCOMPARE(indexes.size(), 0);
}

void NavigationTests::staleAndModes()
{
    QTemporaryDir directory;
    QSettings settings(directory.filePath("settings.ini"), QSettings::IniFormat);
    MainWindow window(settings);
    window.show();
    QVERIFY(open(window, directory, "# Old\n\ntext\n"));
    auto* navigation = window.findChild<DocumentNavigation*>();
    auto* tree = window.findChild<QTreeWidget*>("documentOutline");
    QTRY_COMPARE(navigation->index().headings.size(), 1);
    window.setDisplayMode(MainWindow::DisplayMode::Editor);
    QVERIFY(!navigation->syncAction()->isEnabled());
    window.editor()->selectAll();
    window.editor()->insertPlainText("## New\n\n### Nested\n");
    QVERIFY(!tree->isEnabled());
    QTRY_COMPARE(navigation->index().headings.size(), 2);
    QCOMPARE(navigation->index().headings[0].title, QString("New"));
    QCOMPARE(navigation->index().headings[0].previewPosition, -1);
    window.setDisplayMode(MainWindow::DisplayMode::Preview);
    QVERIFY(!navigation->syncAction()->isEnabled());
    QTRY_VERIFY(navigation->index().headings[0].previewPosition >= 0);
    window.setDisplayMode(MainWindow::DisplayMode::Split);
    QVERIFY(navigation->syncAction()->isEnabled());
    window.editor()->undo();
    QTRY_COMPARE(navigation->index().headings.size(), 1);
    QCOMPARE(window.session()->sourceText(), QString("# Old\n\ntext\n"));
    QVERIFY(!window.session()->isModified());
    QVERIFY(window.closeDocument());
    QTRY_VERIFY(navigation->index().headings.isEmpty());
    QCOMPARE(tree->topLevelItemCount(), 0);
}

void NavigationTests::settings()
{
    QTemporaryDir directory;
    QSettings settings(directory.filePath("settings.ini"), QSettings::IniFormat);
    {
        MainWindow window(settings);
        auto* navigation = window.findChild<DocumentNavigation*>();
        QVERIFY(!navigation->syncAction()->isChecked());
        navigation->syncAction()->setChecked(true);
        window.persistSettings();
    }
    MainWindow restored(settings);
    QVERIFY(restored.findChild<DocumentNavigation*>()->syncAction()->isChecked());
}

void NavigationTests::openingAnotherDocument()
{
    QTemporaryDir directory;
    QSettings settings(directory.filePath("settings.ini"), QSettings::IniFormat);
    MainWindow window(settings);
    QVERIFY(open(window, directory, "# First\n\nbody\n"));
    auto* navigation = window.findChild<DocumentNavigation*>();
    QTRY_COMPARE(navigation->index().headings.size(), 1);
    QCOMPARE(navigation->index().headings[0].title, QString("First"));
    QFile other(directory.filePath("other.md"));
    QVERIFY(other.open(QIODevice::WriteOnly));
    QCOMPARE(other.write("# Other\n\ntext\n"), 14); other.close();
    QVERIFY(window.openDocument(directory.filePath("other.md")));
    QTRY_COMPARE(navigation->index().headings[0].title, QString("Other"));
    QCOMPARE(navigation->index().source, window.session()->sourceText());
    QVERIFY(!window.session()->isModified());
}

void NavigationTests::deferredNavigation()
{
    QTemporaryDir directory;
    QSettings settings(directory.filePath("settings.ini"), QSettings::IniFormat);
    settings.setValue("window/mode", 0);
    MainWindow window(settings);
    window.show();
    QVERIFY(open(window, directory, fixture()));
    auto* navigation = window.findChild<DocumentNavigation*>();
    auto* tree = window.findChild<QTreeWidget*>("documentOutline");
    QTRY_COMPARE(navigation->index().headings.size(), 16);
    auto* item = tree->findItems("Раздел 10", Qt::MatchExactly | Qt::MatchRecursive).value(0);
    QVERIFY(item);
    tree->setCurrentItem(item);
    QCOMPARE(window.editor()->textCursor().position(), navigation->index().headings[10].start);
    window.setDisplayMode(MainWindow::DisplayMode::Preview);
    QTRY_VERIFY_WITH_TIMEOUT(!window.preview()->isRendering(), 15000);
    QTRY_VERIFY(navigation->index().headings[10].previewPosition >= 0);
    const auto block = window.preview()->document()->findBlock(navigation->index().headings[10].previewPosition);
    const int y = qRound(window.preview()->document()->documentLayout()->blockBoundingRect(block).top());
    QTRY_VERIFY(qAbs(window.preview()->verticalScrollBar()->value() - y) < 5);
    QVERIFY(!window.session()->isModified());
}

void NavigationTests::noHeadingsScroll()
{
    QTemporaryDir directory;
    QSettings settings(directory.filePath("settings.ini"), QSettings::IniFormat);
    MainWindow window(settings);
    window.show();
    QVERIFY(open(window, directory, QString("Абзац с обычным текстом.\n\n").repeated(180)));
    auto* navigation = window.findChild<DocumentNavigation*>();
    QTRY_COMPARE(navigation->index().source, window.session()->sourceText());
    QVERIFY(navigation->index().headings.isEmpty());
    navigation->syncAction()->setChecked(true);
    auto* editor = window.editor()->verticalScrollBar();
    auto* preview = window.preview()->verticalScrollBar();
    editor->setValue(editor->maximum() / 2);
    QTRY_VERIFY(preview->value() > 0 && preview->value() < preview->maximum());
    preview->setValue(preview->maximum());
    QTRY_COMPARE(editor->value(), editor->maximum());
}

void NavigationTests::pendingAnchor()
{
    QTemporaryDir directory;
    QSettings settings(directory.filePath("settings.ini"), QSettings::IniFormat);
    settings.setValue("navigation/syncScroll", true);
    MainWindow window(settings);
    window.show();
    QVERIFY(open(window, directory, fixture()));
    auto* navigation = window.findChild<DocumentNavigation*>();
    navigation->refresh();
    window.preview()->navigateToAnchor(QString::fromUtf8("раздел-10"));
    QTRY_VERIFY_WITH_TIMEOUT(!window.preview()->isRendering(), 15000);
    QTRY_VERIFY(navigation->index().headings[10].previewPosition >= 0);
    const auto block = window.preview()->document()->findBlock(navigation->index().headings[10].previewPosition);
    const int y = qRound(window.preview()->document()->documentLayout()->blockBoundingRect(block).top());
    QTRY_VERIFY(qAbs(window.preview()->verticalScrollBar()->value() - y) < 10);
    QTRY_VERIFY(qAbs(window.editor()->topSourcePosition() - navigation->index().headings[10].start) < 100);
    QVERIFY(!window.session()->isModified());
}

QTEST_MAIN(NavigationTests)
#include "navigation_tests.moc"
