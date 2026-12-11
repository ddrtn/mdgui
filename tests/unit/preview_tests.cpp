#include "app/main_window.h"
#include "app/action_icons.h"
#include "document/document_session.h"
#include "editor/markdown_editor.h"
#include "export/export_preparation.h"
#include "preview/markdown_preview.h"
#include "preview/code_tokens.h"
#include "preview/mermaid_renderer.h"
#include "preview/svg_text.h"
#include "preview/svg_routes.h"
#include "preview/svg_groups.h"
#include "preview/preview_markup.h"
#include "preview/preview_worker.h"
#include "workspace/workspace_controller.h"
#include "workspace/workspace_model.h"

#include <QApplication>
#include <QAction>
#include <QElapsedTimer>
#include <QDialog>
#include <QDir>
#include <QDomDocument>
#include <QFile>
#include <QImage>
#include <QLabel>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPalette>
#include <QPainter>
#include <QProcess>
#include <QMenu>
#include <QMenuBar>
#include <QScopeGuard>
#include <QScrollBar>
#include <QScrollArea>
#include <QSettings>
#include <QSignalSpy>
#include <QSlider>
#include <QSvgRenderer>
#include <QTemporaryDir>
#include <QTest>
#include <QTextBlock>
#include <QTextDocument>
#include <QTextTable>
#include <QToolBar>
#include <QThread>
#include <QTimer>
#include <QTreeView>
#include <QXmlStreamReader>
#include <QtMath>

namespace {
class MermaidInputCapture {
public:
    explicit MermaidInputCapture(const QString& path)
        : m_original(qgetenv("MDGUI_TEST_MERMAID_INPUT")),
          m_present(qEnvironmentVariableIsSet("MDGUI_TEST_MERMAID_INPUT"))
    {
        qputenv("MDGUI_TEST_MERMAID_INPUT", path.toUtf8());
    }
    ~MermaidInputCapture()
    {
        if (m_present) { qputenv("MDGUI_TEST_MERMAID_INPUT", m_original); }
        else { qunsetenv("MDGUI_TEST_MERMAID_INPUT"); }
    }

private:
    QByteArray m_original;
    bool m_present;
};

QString largeSource(const QString& marker)
{
    return QStringLiteral("## Раздел\n\nАбзац **жирный** и `код`.\n\n").repeated(600)
           + QStringLiteral("\n# ") + marker;
}

int tokenAt(QTextDocument* document, const QString& word)
{
    QTextCursor cursor = document->find(word);
    return cursor.isNull() ? 0 : cursor.charFormat().property(PreviewMarkup::TokenProperty).toInt();
}

int diagramCount(QTextDocument* document)
{
    int result = 0;
    for (QTextBlock block = document->begin(); block.isValid(); block = block.next()) {
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const auto format = it.fragment().charFormat();
            if (format.isImageFormat()
                && format.toImageFormat().name().startsWith(QStringLiteral("mdgui-mermaid:"))) {
                ++result;
            }
        }
    }
    return result;
}

PreviewRequest diagramRequest(const QString& source, const QString& program)
{
    PreviewRequest request;
    request.width = 520;
    request.font = QApplication::font();
    request.source = source;
    request.mermaidProgram = program;
    return request;
}

QByteArray headingFixture(const QString& extension)
{
    QFile file(QStringLiteral(MDGUI_FIXTURE_DIR) + QStringLiteral("/mermaid-nested-heading.") + extension);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

QMap<QString, QString> elementAttributes(const QByteArray& svg, const QString& id)
{
    QXmlStreamReader xml(svg);
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isStartElement() && xml.attributes().value("id") == id) {
            QMap<QString, QString> result;
            for (const auto& attribute : xml.attributes()) {
                result.insert(attribute.qualifiedName().toString(), attribute.value().toString());
            }
            return result;
        }
    }
    return {};
}

int greenPixels(QSvgRenderer& svg, int scale)
{
    const QSizeF size = svg.viewBoxF().size() * scale;
    QImage image(qCeil(size.width()), qCeil(size.height()), QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    svg.render(&painter);
    painter.end();
    int pixels = 0;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const auto color = image.pixelColor(x, y);
            pixels += color.green() > 80 && color.red() < 50 && color.blue() < 50;
        }
    }
    return pixels;
}
} // namespace

class PreviewTests : public QObject {
    Q_OBJECT
private slots:
    void init();
    void newestLargeSnapshotWins();
    void smallSnapshotReplacesPendingLarge();
    void invalidationRejectsCompletion();
    void asynchronousImagesAndAnchors();
    void resizesAndThemeChanges();
    void resizingInvalidatedDocument();
    void keyboardFocusAndTreeOrder();
    void hiddenPreviewStopsAndRestarts();
    void editingWhileRenderingKeepsUndo();
    void destructionWhileRendering();
    void actionIcons();
    void tablesHaveBorders();
    void codeHighlighting();
    void codeLexicalStates();
    void fenceBoundariesAndContainers();
    void mermaidSourceSnapshot_data();
    void mermaidSourceSnapshot();
    void unfinishedMermaid_data();
    void unfinishedMermaid();
    void unfinishedMermaidBesideOtherFences();
    void mermaidFenceEditingKeepsUndo();
    void mermaidRealDiagrams_data();
    void mermaidRealDiagrams();
    void stateLoopLabelGeometry();
    void nativeStateLoopLabels();
    void flowchartBranchStubs();
    void mermaidErrorsAndLimits();
    void mermaidCancellationAndCache();
    void mermaidAsynchronousAndTheme();
    void mermaidZoomViewer_data();
    void mermaidZoomViewer();
    void mermaidMultilineLabels_data();
    void mermaidMultilineLabels();
    void svgUnsupportedTextIsPreserved();
    void outerHeadingGeometry_data();
    void outerHeadingGeometry();
    void unsupportedOuterHeadingIsPreserved();
    void mermaidOuterHeadingNative();
    void previewFeaturesScreenshots();
};

void PreviewTests::init()
{
    QTest::failOnWarning(QRegularExpression(QStringLiteral(
        ".*(QObject::|QThread:|QPixmap:|QXmlStreamWriter:|timer.*thread).*")));
}

void PreviewTests::newestLargeSnapshotWins()
{
    MarkdownPreview preview;
    preview.resize(520, 400);
    preview.show();
    QSignalSpy rendered(&preview, &MarkdownPreview::rendered);
    preview.render(largeSource(QStringLiteral("OldMarker")), {});
    QVERIFY(preview.isRendering());
    QTest::qWait(20);
    for (int version = 0; version < 10; ++version) {
        preview.render(largeSource(QStringLiteral("Version%1").arg(version)), {});
    }
    QTRY_VERIFY_WITH_TIMEOUT(!preview.isRendering(), 15000);
    QVERIFY(preview.toPlainText().endsWith(QStringLiteral("Version9")));
    QVERIFY(!preview.toPlainText().contains(QStringLiteral("OldMarker")));
    QCOMPARE(preview.document()->thread(), QApplication::instance()->thread());
    QCOMPARE(rendered.count(), 1);
}

void PreviewTests::smallSnapshotReplacesPendingLarge()
{
    MarkdownPreview preview;
    preview.render(largeSource(QStringLiteral("OldMarker")), {});
    QTest::qWait(20);
    preview.render(QStringLiteral("# LatestSmall"), {});
    QVERIFY(!preview.isRendering());
    QCOMPARE(preview.toPlainText(), QStringLiteral("LatestSmall"));
    QTest::qWait(600);
    QCOMPARE(preview.toPlainText(), QStringLiteral("LatestSmall"));
}

void PreviewTests::invalidationRejectsCompletion()
{
    MarkdownPreview preview;
    preview.render(QStringLiteral("# Previous"), {});
    QSignalSpy rendered(&preview, &MarkdownPreview::rendered);
    preview.render(largeSource(QStringLiteral("Invalidated")), {});
    QTest::qWait(20);
    preview.invalidate();
    QTest::qWait(600);
    QVERIFY(!preview.isRendering());
    QCOMPARE(rendered.count(), 0);
    QCOMPARE(preview.toPlainText(), QStringLiteral("Previous"));
}

void PreviewTests::asynchronousImagesAndAnchors()
{
    QTemporaryDir directory;
    QImage image(12, 12, QImage::Format_ARGB32);
    image.fill(Qt::green);
    QVERIFY(image.save(directory.filePath(QStringLiteral("image.png"))));
    MarkdownPreview preview;
    preview.resize(520, 400);
    preview.show();
    const QString source = QStringLiteral("![Image](image.png)\n\n")
        + largeSource(QStringLiteral("TargetAnchor"));
    preview.render(source, directory.filePath(QStringLiteral("source.md")));
    preview.navigateToAnchor(QStringLiteral("targetanchor"));
    QTRY_VERIFY_WITH_TIMEOUT(!preview.isRendering(), 15000);
    const QVariant resource = preview.document()->resource(QTextDocument::ImageResource,
                                                          QUrl(QStringLiteral("image.png")));
    QVERIFY(!resource.isNull());
    QVERIFY(resource.canConvert<QImage>());
    QVERIFY(preview.verticalScrollBar()->value() > 0);
    const auto last = preview.document()->lastBlock();
    QTextCursor cursor(last);
    cursor.movePosition(QTextCursor::NextCharacter, QTextCursor::KeepAnchor);
    QVERIFY(cursor.charFormat().anchorNames().contains(QStringLiteral("targetanchor")));
    QTemporaryDir other;
    preview.render(source, other.filePath(QStringLiteral("source.md")));
    QTRY_VERIFY_WITH_TIMEOUT(!preview.isRendering(), 15000);
    QVERIFY(preview.document()->resource(QTextDocument::ImageResource,
                                         QUrl(QStringLiteral("image.png"))).isNull());
}

void PreviewTests::resizesAndThemeChanges()
{
    MarkdownPreview preview;
    preview.resize(520, 400);
    preview.show();
    const QString source = largeSource(QStringLiteral("ResizeMarker"));
    preview.render(source, {});
    QTRY_VERIFY_WITH_TIMEOUT(!preview.isRendering(), 15000);
    QElapsedTimer timer;
    timer.start();
    preview.resize(360, 400);
    preview.resize(640, 400);
    QVERIFY2(timer.elapsed() < 250, "Resize must not lay out large Markdown in the GUI");
    QTRY_VERIFY_WITH_TIMEOUT(!preview.isRendering(), 15000);
    QCOMPARE(preview.document()->pageSize().width(), qreal(preview.viewport()->width()));
    QPalette dark = preview.palette();
    dark.setColor(QPalette::Base, QColor(QStringLiteral("#101010")));
    dark.setColor(QPalette::Text, Qt::white);
    preview.setPalette(dark);
    QTRY_VERIFY_WITH_TIMEOUT(!preview.isRendering(), 15000);
    QVERIFY(preview.document()->defaultStyleSheet().contains(QStringLiteral("#7dd3fc")));
    QVERIFY(preview.toPlainText().endsWith(QStringLiteral("ResizeMarker")));
}

void PreviewTests::hiddenPreviewStopsAndRestarts()
{
    QTemporaryDir directory;
    QSettings settings(directory.filePath(QStringLiteral("settings.ini")), QSettings::IniFormat);
    MainWindow window(settings);
    window.setDisplayMode(MainWindow::DisplayMode::Editor);
    window.editor()->insertPlainText(largeSource(QStringLiteral("HiddenMarker")));
    window.setDisplayMode(MainWindow::DisplayMode::Split);
    QVERIFY(window.preview()->isRendering());
    window.setDisplayMode(MainWindow::DisplayMode::Editor);
    QVERIFY(!window.preview()->isRendering());
    QTest::qWait(400);
    QVERIFY(!window.preview()->toPlainText().contains(QStringLiteral("HiddenMarker")));
    window.setDisplayMode(MainWindow::DisplayMode::Split);
    QTRY_VERIFY_WITH_TIMEOUT(!window.preview()->isRendering(), 15000);
    QVERIFY(window.preview()->toPlainText().contains(QStringLiteral("HiddenMarker")));
}

void PreviewTests::resizingInvalidatedDocument()
{
    MarkdownPreview preview;
    preview.resize(520, 400);
    preview.show();
    const QString source = largeSource(QStringLiteral("Previous"));
    preview.render(source, {});
    QTRY_VERIFY_WITH_TIMEOUT(!preview.isRendering(), 15000);
    preview.invalidate();
    QElapsedTimer timer;
    timer.start();
    preview.resize(320, 400);
    QVERIFY2(timer.elapsed() < 250, "Invalidated large layouts must not reflow in the GUI");
    preview.render(source + QStringLiteral("\n# Latest"), {});
    QTRY_VERIFY_WITH_TIMEOUT(!preview.isRendering(), 15000);
    QVERIFY(preview.toPlainText().endsWith(QStringLiteral("Latest")));
}

void PreviewTests::keyboardFocusAndTreeOrder()
{
    QTemporaryDir directory;
    for (const QString name : {QStringLiteral("A.md"), QStringLiteral("B.md")}) {
        QFile file(directory.filePath(name));
        QVERIFY(file.open(QIODevice::WriteOnly));
        QVERIFY(file.write("# Test\n") > 0);
    }
    QSettings settings(directory.filePath(QStringLiteral("settings.ini")), QSettings::IniFormat);
    MainWindow window(settings);
    QVERIFY(window.openWorkspace(directory.path()));
    window.show();
    window.activateWindow();
    window.editor()->setFocus();
    QTRY_VERIFY(window.editor()->hasFocus());
    QTest::keyClick(window.editor(), Qt::Key_2, Qt::ControlModifier | Qt::AltModifier);
    QCOMPARE(window.displayMode(), MainWindow::DisplayMode::Preview);
    QTRY_VERIFY(window.preview()->hasFocus());
    QTest::keyClick(window.preview(), Qt::Key_3, Qt::ControlModifier | Qt::AltModifier);
    QCOMPARE(window.displayMode(), MainWindow::DisplayMode::Split);
    QTRY_VERIFY(window.editor()->hasFocus());
    auto* tree = window.findChild<QTreeView*>(QStringLiteral("workspaceTree"));
    QVERIFY(tree);
    tree->setCurrentIndex(window.workspace()->model()->indexForPath(QStringLiteral("A.md")));
    tree->setFocus();
    QTRY_VERIFY(tree->hasFocus());
    QTest::keyClick(tree, Qt::Key_Down, Qt::AltModifier);
    QCOMPARE(window.workspace()->model()->indexForPath(QStringLiteral("A.md")).row(), 1);
    QTest::keyClick(tree, Qt::Key_Up, Qt::AltModifier);
    QCOMPARE(window.workspace()->model()->indexForPath(QStringLiteral("A.md")).row(), 0);
}

void PreviewTests::editingWhileRenderingKeepsUndo()
{
    QTemporaryDir directory;
    QSettings settings(directory.filePath(QStringLiteral("settings.ini")), QSettings::IniFormat);
    MainWindow window(settings);
    window.setDisplayMode(MainWindow::DisplayMode::Editor);
    const QString source = largeSource(QStringLiteral("BeforeEdit"));
    window.editor()->insertPlainText(source);
    window.setDisplayMode(MainWindow::DisplayMode::Split);
    auto* status = window.findChild<QLabel*>(QStringLiteral("previewStatus"));
    QVERIFY(status && !status->isHidden());
    bool edited = false;
    QTimer::singleShot(50, &window, [&] {
        QTextCursor cursor = window.editor()->textCursor();
        cursor.beginEditBlock();
        cursor.insertText(QStringLiteral("\n# AfterEdit"));
        cursor.endEditBlock();
        window.editor()->setTextCursor(cursor);
        edited = true;
    });
    QTRY_VERIFY_WITH_TIMEOUT(window.preview()->toPlainText().endsWith(QStringLiteral("AfterEdit")), 15000);
    QVERIFY(edited);
    QVERIFY(status->isHidden());
    QCOMPARE(window.session()->sourceText(), source + QStringLiteral("\n# AfterEdit"));
    window.editor()->undo();
    QCOMPARE(window.session()->sourceText(), source);
}

void PreviewTests::destructionWhileRendering()
{
    for (int attempt = 0; attempt < 4; ++attempt) {
        auto preview = std::make_unique<MarkdownPreview>();
        preview->render(largeSource(QStringLiteral("Closing")), {});
        if (attempt % 2) {
            QTest::qWait(20);
        }
        preview.reset();
        QCoreApplication::processEvents();
    }
}

void PreviewTests::actionIcons()
{
    QTemporaryDir directory;
    QSettings settings(directory.filePath(QStringLiteral("settings.ini")), QSettings::IniFormat);
    MainWindow window(settings);
    int count = 0;
    for (auto* menuAction : window.menuBar()->actions()) {
        for (auto* action : menuAction->menu()->actions()) {
            if (!action->isSeparator()) {
                QVERIFY2(!action->icon().isNull(), qPrintable(action->text()));
                QVERIFY(action->isIconVisibleInMenu());
                QVERIFY(!action->toolTip().isEmpty());
                QVERIFY(!action->icon().pixmap(24, 24).isNull());
                ++count;
            }
        }
    }
    // Menu commands grow with features; verify their presentation rather than
    // freezing the total number of actions in the application.
    QVERIFY(count > 0);
    for (const auto& name : {"outlineAction", "syncScrollAction"}) {
        auto* action = window.findChild<QAction*>(name);
        QVERIFY(action);
        QVERIFY(!action->icon().isNull());
    }
    for (auto* toolbar : window.findChildren<QToolBar*>()) {
        QCOMPARE(toolbar->toolButtonStyle(), Qt::ToolButtonIconOnly);
        for (auto* action : toolbar->actions()) {
            if (!action->isSeparator()) {
                QVERIFY(!action->icon().isNull());
            }
        }
    }
    QVERIFY(actionIcon(QStringLiteral("not-present")).isNull());
    const auto original = QApplication::palette();
    const auto restore = qScopeGuard([&] { QApplication::setPalette(original); });
    QPalette light = original;
    light.setColor(QPalette::WindowText, QColor("#202020"));
    QApplication::setPalette(light);
    const QImage lightIcon = actionIcon("save").pixmap(24, 24).toImage();
    QPalette dark = original;
    dark.setColor(QPalette::WindowText, QColor("#eeeeee"));
    QApplication::setPalette(dark);
    const QImage darkIcon = actionIcon("save").pixmap(24, 24).toImage();
    bool visible = false;
    for (int y = 0; y < lightIcon.height(); ++y) {
        for (int x = 0; x < lightIcon.width(); ++x) {
            if (lightIcon.pixelColor(x, y).alpha() > 128) {
                QVERIFY(lightIcon.pixelColor(x, y).lightness() < 80);
                QVERIFY(darkIcon.pixelColor(x, y).lightness() > 180);
                visible = true;
            }
        }
    }
    QVERIFY(visible);
}

void PreviewTests::tablesHaveBorders()
{
    MarkdownPreview preview;
    const QString source = QStringLiteral("| Имя | Число |\n|:---|---:|\n| Альфа | 42 |\n| Бета | 7 |\n");
    preview.render(source, {});
    const auto tableFor = [&]() -> QTextTable* {
        for (auto* frame : preview.document()->rootFrame()->childFrames()) {
            if (auto* table = qobject_cast<QTextTable*>(frame)) {
                return table;
            }
        }
        return nullptr;
    };
    QTextTable* table = tableFor();
    QVERIFY(table);
    QCOMPARE(table->rows(), 3);
    QCOMPARE(table->format().headerRowCount(), 1);
    QVERIFY(table->format().borderCollapse());
    for (int row = 0; row < table->rows(); ++row) {
        for (int column = 0; column < table->columns(); ++column) {
            const auto format = table->cellAt(row, column).format().toTableCellFormat();
            QCOMPARE(format.topBorder(), qreal(1));
            QCOMPARE(format.bottomBorder(), qreal(1));
            QCOMPARE(format.leftBorder(), qreal(1));
            QCOMPARE(format.rightBorder(), qreal(1));
            QCOMPARE(format.topBorderStyle(), QTextFrameFormat::BorderStyle_Solid);
            QVERIFY(format.topPadding() >= 4);
        }
    }
    const QColor border = table->format().borderBrush().color();
    QPalette dark = preview.palette();
    dark.setColor(QPalette::Base, QColor("#101010"));
    dark.setColor(QPalette::Text, Qt::white);
    preview.setPalette(dark);
    QVERIFY(tableFor());
    QVERIFY(tableFor()->format().borderBrush().color() != border);
    QVERIFY(preview.toPlainText().contains(QStringLiteral("Альфа")));
}

void PreviewTests::codeHighlighting()
{
    MarkdownPreview preview;
    const QString source = QStringLiteral("```cpp\nconst int count = 42; // note\nconst char* name = \"текст\";\n```\n\n"
        "```python\ndef hello():\n    return True\n```\n\n"
        "```json\n{\"enabled\": true, \"count\": 99}\n```\n\n"
        "```unknown\nplain_token\n```\n");
    preview.render(source, {});
    QCOMPARE(tokenAt(preview.document(), "const"), int(CodeTokens::Keyword));
    QCOMPARE(tokenAt(preview.document(), "42"), int(CodeTokens::Number));
    QCOMPARE(tokenAt(preview.document(), "note"), int(CodeTokens::Comment));
    QCOMPARE(tokenAt(preview.document(), QStringLiteral("текст")), int(CodeTokens::String));
    QCOMPARE(tokenAt(preview.document(), "def"), int(CodeTokens::Keyword));
    QCOMPARE(tokenAt(preview.document(), "True"), int(CodeTokens::Keyword));
    QCOMPARE(tokenAt(preview.document(), "enabled"), int(CodeTokens::String));
    QCOMPARE(tokenAt(preview.document(), "true"), int(CodeTokens::Keyword));
    QCOMPARE(tokenAt(preview.document(), "plain_token"), 0);
    const QColor original = preview.document()->find("const").charFormat().foreground().color();
    QPalette dark = preview.palette();
    dark.setColor(QPalette::Base, QColor("#101010"));
    preview.setPalette(dark);
    QVERIFY(preview.document()->find("const").charFormat().foreground().color() != original);
    QCOMPARE(tokenAt(preview.document(), "42"), int(CodeTokens::Number));
}

void PreviewTests::codeLexicalStates()
{
    CodeTokens::State state;
    auto spans = CodeTokens::highlightLine("/* first", "c++", state);
    QVERIFY(!state.terminator.isEmpty());
    QCOMPARE(spans.first().kind, CodeTokens::Comment);
    spans = CodeTokens::highlightLine("still */ return 5;", "cpp", state);
    QCOMPARE(spans.first().kind, CodeTokens::Comment);
    QCOMPARE(spans.at(1).kind, CodeTokens::Keyword);
    QVERIFY(state.terminator.isEmpty());
    spans = CodeTokens::highlightLine("\"\"\"hello", "py", state);
    QCOMPARE(spans.first().kind, CodeTokens::String);
    QVERIFY(!state.terminator.isEmpty());
    spans = CodeTokens::highlightLine("end\"\"\" # note", "python", state);
    QCOMPARE(spans.first().kind, CodeTokens::String);
    QCOMPARE(spans.last().kind, CodeTokens::Comment);
    QVERIFY(state.terminator.isEmpty());
    spans = CodeTokens::highlightLine("R\"tag(// not comment", "cpp", state);
    QCOMPARE(spans.first().kind, CodeTokens::String);
    QVERIFY(!state.terminator.isEmpty());
    spans = CodeTokens::highlightLine(")tag\"; return 1;", "cpp", state);
    QCOMPARE(spans.first().kind, CodeTokens::String);
    QCOMPARE(spans.at(1).kind, CodeTokens::Keyword);
    QVERIFY(state.terminator.isEmpty());
    spans = CodeTokens::highlightLine("select 'it''s fine' -- note", "sql", state);
    QCOMPARE(spans.first().kind, CodeTokens::Keyword);
    QCOMPARE(spans.at(1).kind, CodeTokens::String);
    QCOMPARE(spans.last().kind, CodeTokens::Comment);
    QCOMPARE(CodeTokens::canonicalLanguage("yml"), QStringLiteral("yaml"));
    QCOMPARE(CodeTokens::canonicalLanguage("ts"), QStringLiteral("typescript"));
}

void PreviewTests::fenceBoundariesAndContainers()
{
    MarkdownPreview preview;
    preview.render(QStringLiteral("```cpp\n/* unclosed\n```\n```cpp\nreturn 1;\n```\n\n"
        "> ```py\n> def nested():\n>     pass\n> ```\n\n"
        "- item\n\n  ```js\n  const nested = true;\n  ```\n\n"
        "Paragraph outside the list.\n\n    ```python\n    literal\n    ```\n"), {});
    QCOMPARE(tokenAt(preview.document(), "return"), int(CodeTokens::Keyword));
    QCOMPARE(tokenAt(preview.document(), "def"), int(CodeTokens::Keyword));
    QCOMPARE(tokenAt(preview.document(), "const"), int(CodeTokens::Keyword));
    QVERIFY(preview.toPlainText().contains(QStringLiteral("```python")));
    QVERIFY(!preview.toPlainText().contains(QStringLiteral("mdgui-fence-")));
    preview.render(QStringLiteral("````text\n> ````\n```python\nraw\n```\n````\n\n"
                                  "    - ```python\n    literal\n    ```\n"), {});
    QVERIFY(preview.toPlainText().contains(QStringLiteral("```python")));
    QVERIFY(!preview.toPlainText().contains(QStringLiteral("mdgui-fence-")));
}

void PreviewTests::mermaidSourceSnapshot_data()
{
    QTest::addColumn<QString>("source");
    QTest::addColumn<QString>("expected");
    QTest::addColumn<bool>("vector");
    const QString body = QStringLiteral("flowchart LR\n\tA[\"Кириллица > &\"] --> B  \n\n");
    const QStringList sources{
        "BeforeMarker\n\n````mermaid\n" + body + "`````\n\nAfterMarker\n",
        "~~~MERMAID extra\n" + body + "~~~~\n",
        QStringLiteral("  ```mermaid\n  flowchart LR\n    A --> B  \n  \n  ```\n"),
        QStringLiteral("> ```mermaid\n> flowchart LR\n> > literal  \n> \n> ```\n"),
        QStringLiteral("- Item\n\n  ```mermaid\n  flowchart LR\n   A --> B  \n  \n  ```\n"),
        QString("```mermaid\n" + body + "```\n").replace("\n", "\r\n")};
    const QStringList expected{body, body, QStringLiteral("flowchart LR\n  A --> B  \n\n"),
        QStringLiteral("flowchart LR\n> literal  \n\n"),
        QStringLiteral("flowchart LR\n A --> B  \n\n"), body};
    const QStringList names{QStringLiteral("backticks"), QStringLiteral("tildes"),
        QStringLiteral("indent"), QStringLiteral("quote"), QStringLiteral("list"),
        QStringLiteral("crlf")};
    for (bool vector : {false, true}) {
        for (int i = 0; i < sources.size(); ++i) {
            const QString name = names.at(i) + (vector ? "-svg" : "-png");
            QTest::newRow(qPrintable(name)) << sources.at(i) << expected.at(i) << vector;
        }
    }
}

void PreviewTests::mermaidSourceSnapshot()
{
    QFETCH(QString, source);
    QFETCH(QString, expected);
    QFETCH(bool, vector);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString previewPath = directory.filePath(QStringLiteral("preview-input.txt"));
    MermaidInputCapture capture(previewPath);
    auto request = diagramRequest(source, QStringLiteral(MDGUI_FAKE_MERMAID));
    auto document = preparePreview(request, [] { return false; });
    QVERIFY(document);
    QCOMPARE(diagramCount(document.get()), 1);
    QCOMPARE(request.source, source);
    QVERIFY(!document->toPlainText().contains(QStringLiteral("mdgui-fence-")));
    QFile previewInput(previewPath);
    QVERIFY(previewInput.open(QIODevice::ReadOnly));
    QCOMPARE(previewInput.readAll(), expected.toUtf8());

    const QString exportPath = directory.filePath(QStringLiteral("export-input.txt"));
    qputenv("MDGUI_TEST_MERMAID_INPUT", exportPath.toUtf8());
    ExportPreparation worker(source, directory.path(), vector,
                             QStringLiteral(MDGUI_FAKE_MERMAID), {});
    QSignalSpy finished(&worker, &QThread::finished);
    worker.start();
    QVERIFY(!finished.isEmpty() || finished.wait(15000));
    worker.wait();
    QVERIFY2(worker.result.error.isEmpty(), qPrintable(worker.result.error));
    QFile exportInput(exportPath);
    QVERIFY(exportInput.open(QIODevice::ReadOnly));
    QCOMPARE(exportInput.readAll(), expected.toUtf8());
    const QString extension = vector ? QStringLiteral("*.svg") : QStringLiteral("*.png");
    QCOMPARE(QDir(directory.path()).entryList({extension}, QDir::Files).size(), 1);
}

void PreviewTests::unfinishedMermaid_data()
{
    QTest::addColumn<QString>("source");
    QTest::addColumn<bool>("missingProgram");
    const QString body = QStringLiteral("flowchart LR\n%% SLOW\nA[Кириллица] --> B\n");
    QTest::newRow("backticks") << "```mermaid\n" + body << false;
    QTest::newRow("tildes") << "~~~mermaid\n" + body << false;
    QTest::newRow("short-closing-run") << "````mermaid\n" + body + "```\n" << false;
    QTest::newRow("wrong-character") << "```mermaid\n" + body + "~~~\n" << false;
    QTest::newRow("closing-info") << "```mermaid\n" + body + "``` text\n" << false;
    QTest::newRow("quote-ended")
        << QStringLiteral("> ```mermaid\n> %% SLOW\n> A[Кириллица]\n\nOutsideMarker\n")
        << false;
    QTest::newRow("crlf") << QString("```mermaid\n" + body).replace("\n", "\r\n") << false;
    QTest::newRow("missing-program") << "```mermaid\n" + body << true;
}

void PreviewTests::unfinishedMermaid()
{
    QFETCH(QString, source);
    QFETCH(bool, missingProgram);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString capturePath = directory.filePath(QStringLiteral("renderer-input.txt"));
    MermaidInputCapture capture(capturePath);
    const QString program = missingProgram ? directory.filePath(QStringLiteral("missing-renderer"))
                                          : QStringLiteral(MDGUI_FAKE_MERMAID);
    auto document = preparePreview(diagramRequest(source, program), [] { return false; });
    QVERIFY(document);
    QCOMPARE(diagramCount(document.get()), 0);
    const QString text = document->toPlainText();
    QVERIFY(text.contains(QStringLiteral("Mermaid: незакрытое ограждение.")));
    QVERIFY(text.contains(QStringLiteral("SLOW")) && text.contains(QStringLiteral("Кириллица")));
    QVERIFY(!text.contains(QStringLiteral("не найден")));
    QVERIFY(!text.contains(QStringLiteral("mdgui-fence-")));
    QVERIFY(!QFile::exists(capturePath));
    if (source.contains(QStringLiteral("OutsideMarker"))) {
        QVERIFY(text.endsWith(QStringLiteral("OutsideMarker")));
    }
}

void PreviewTests::unfinishedMermaidBesideOtherFences()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString capturePath = directory.filePath(QStringLiteral("renderer-input.txt"));
    MermaidInputCapture capture(capturePath);
    const QString closedBody = QStringLiteral("flowchart LR\nA[ClosedMarker] --> B\n");
    const QString source = "BeforeMarker\n\n```mermaid\n" + closedBody
        + QStringLiteral("```\n\n```text\n```mermaid\nLiteralMarker\n```\n\n"
                         "~~~mermaid\n%% SLOW\nA[Кириллица]\n");
    auto document = preparePreview(diagramRequest(source, QStringLiteral(MDGUI_FAKE_MERMAID)),
                                   [] { return false; });
    QVERIFY(document);
    QCOMPARE(diagramCount(document.get()), 1);
    const QString text = document->toPlainText();
    QVERIFY(text.contains(QStringLiteral("BeforeMarker")));
    QVERIFY(text.contains(QStringLiteral("```mermaid")) && text.contains("LiteralMarker"));
    QVERIFY(text.contains(QStringLiteral("Mermaid: незакрытое ограждение.")));
    QVERIFY(text.contains("SLOW") && text.contains(QStringLiteral("Кириллица")));
    QFile input(capturePath);
    QVERIFY(input.open(QIODevice::ReadOnly));
    QCOMPARE(input.readAll(), closedBody.toUtf8());
}

void PreviewTests::mermaidFenceEditingKeepsUndo()
{
    const QByteArray original = qgetenv("MDGUI_MERMAID_RENDERER");
    const bool present = qEnvironmentVariableIsSet("MDGUI_MERMAID_RENDERER");
    const auto restore = qScopeGuard([&] {
        if (present) { qputenv("MDGUI_MERMAID_RENDERER", original); }
        else { qunsetenv("MDGUI_MERMAID_RENDERER"); }
    });
    qputenv("MDGUI_MERMAID_RENDERER", QByteArray(MDGUI_FAKE_MERMAID));
    QTemporaryDir directory;
    QSettings settings(directory.filePath(QStringLiteral("settings.ini")), QSettings::IniFormat);
    MainWindow window(settings);
    window.setDisplayMode(MainWindow::DisplayMode::Split);
    const QString unfinished = QStringLiteral("```mermaid\nflowchart LR\nA[Исходник] --> B\n");
    window.editor()->insertPlainText(unfinished);
    QTRY_VERIFY(window.preview()->toPlainText().contains(QStringLiteral("незакрытое ограждение")));
    QCOMPARE(diagramCount(window.preview()->document()), 0);
    QCOMPARE(window.session()->sourceText(), unfinished);
    QTextCursor cursor = window.editor()->textCursor();
    cursor.beginEditBlock();
    cursor.insertText(QStringLiteral("```\n"));
    cursor.endEditBlock();
    QTRY_COMPARE(diagramCount(window.preview()->document()), 1);
    QCOMPARE(window.session()->sourceText(), unfinished + QStringLiteral("```\n"));
    window.editor()->undo();
    QCOMPARE(window.session()->sourceText(), unfinished);
    QTRY_VERIFY(window.preview()->toPlainText().contains(QStringLiteral("незакрытое ограждение")));
    QCOMPARE(diagramCount(window.preview()->document()), 0);
    window.editor()->redo();
    QTRY_COMPARE(diagramCount(window.preview()->document()), 1);
    QCOMPARE(window.session()->sourceText(), unfinished + QStringLiteral("```\n"));
}

void PreviewTests::mermaidRealDiagrams_data()
{
    QTest::addColumn<QString>("diagram");
    QTest::newRow("flowchart-cyrillic") << QStringLiteral("flowchart LR\n A[Начало] --> B{Выбор}\n B -->|Да| C[Готово]");
    QTest::newRow("flowchart-subgraph") << QStringLiteral("graph TD\n subgraph Group\n A-->B\n end\n B-->C");
    QTest::newRow("sequence") << QStringLiteral("sequenceDiagram\n participant A as Клиент\n participant B as Сервер\n A->>B: Запрос\n B-->>A: Ответ");
    QTest::newRow("class") << QStringLiteral("classDiagram\n Animal <|-- Duck\n Animal : +int age");
    QTest::newRow("pie") << QStringLiteral("pie title Части\n \"Да\": 60\n \"Нет\": 40");
    QTest::newRow("er-cardinalities") << QStringLiteral("erDiagram\n SITE ||--o{ ROOM : contains\n ROOM {\n string name\n int capacity\n }\n");
    QTest::newRow("state-transitions") << QStringLiteral("stateDiagram-v2\n [*] --> New\n New --> Active : начать\n Active --> [*]\n");
    QTest::newRow("sequence-loop-alt") << QStringLiteral("sequenceDiagram\n participant A as Клиент\n participant B as Сервер\n loop Каждая запись\n A->>B: Данные\n alt Успех\n B-->>A: OK\n else Ошибка\n B-->>A: Fail\n end\n end\n");
    QTest::newRow("nested-subgraphs") << QStringLiteral("flowchart TB\n subgraph Process[Процесс]\n subgraph JVM[Виртуальная машина]\n A[Поток] --> B[Память]\n end\n end\n");
}

void PreviewTests::mermaidRealDiagrams()
{
    QFETCH(QString, diagram);
    const QString program = MermaidRenderer::findProgram();
    if (program.isEmpty()) {
        QSKIP("Optional native mmdr renderer is not installed");
    }
    MermaidRenderer renderer;
    const auto request = diagramRequest("# Before\n\n````mermaid\n" + diagram + "\n````\n\nAfter", program);
    auto document = preparePreview(request, [] { return false; }, &renderer);
    QVERIFY(document);
    QCOMPARE(diagramCount(document.get()), 1);
    QVERIFY(document->toPlainText().startsWith(QStringLiteral("Before")));
    QVERIFY(document->toPlainText().endsWith(QStringLiteral("After")));
}

void PreviewTests::stateLoopLabelGeometry()
{
    const QByteArray source = QByteArrayLiteral(
        "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"230\" height=\"200\" viewBox=\"0 0 230 200\">"
        "<rect x=\"0\" y=\"0\" width=\"230\" height=\"200\" fill=\"#303030\"/>"
        "<path data-edge-id=\"one\" d=\"M 150,40 L 150,80\"/>"
        "<rect data-edge-id=\"one\" data-label-kind=\"center\" x=\"80\" y=\"50\" width=\"120\" height=\"20\"/>"
        "<g data-edge-id=\"one\" data-label-kind=\"center\"><text x=\"140\" y=\"65\">forward</text></g>"
        "<path data-edge-id=\"loop\" d=\"M 100,100 L 8,100 L 8,30 L 120,30\"/>"
        "<rect data-edge-id=\"loop\" data-label-kind=\"center\" x=\"20\" y=\"52\" width=\"120\" height=\"20\"/>"
        "<g data-edge-id=\"loop\" data-label-kind=\"center\"><text x=\"80\" y=\"67\">backward</text></g>"
        "</svg>");
    const QByteArray repaired = SvgText::separateStateLoopLabels(source);
    QVERIFY(repaired != source);
    QSvgRenderer renderer(repaired);
    QVERIFY(renderer.isValid());
    QVERIFY(renderer.viewBoxF().left() < -100);
    QDomDocument xml;
    QVERIFY(xml.setContent(repaired));
    const auto rectangles = xml.elementsByTagName(QStringLiteral("rect"));
    QCOMPARE(rectangles.size(), 3);
    const auto background = rectangles.at(0).toElement();
    QCOMPARE(background.attribute(QStringLiteral("x")).toDouble(), renderer.viewBoxF().left());
    QCOMPARE(background.attribute(QStringLiteral("width")).toDouble(), renderer.viewBoxF().width());
    const auto forward = rectangles.at(1).toElement();
    const auto backward = rectangles.at(2).toElement();
    QVERIFY(backward.attribute(QStringLiteral("x")).toDouble()
            + backward.attribute(QStringLiteral("width")).toDouble()
        < forward.attribute(QStringLiteral("x")).toDouble());
    QCOMPARE(SvgText::separateStateLoopLabels(repaired), repaired);
    const QByteArray noLoop = QByteArray(source).replace("L 8,100 L 8,30 L 120,30", "L 120,100");
    QCOMPARE(SvgText::separateStateLoopLabels(noLoop), noLoop);
}

void PreviewTests::nativeStateLoopLabels()
{
    const QString program = MermaidRenderer::findProgram();
    if (program.isEmpty()) { QSKIP("Native mmdr is required"); }
    const QString source = QStringLiteral("stateDiagram-v2\n"
        "[*] --> ValidOld\n"
        "ValidOld --> Temporary: close old installation\n"
        "Temporary --> ValidNew: insert new + outbox\n"
        "Temporary --> ValidOld: rollback on failure\n"
        "ValidNew --> [*]: commit\n");
    MermaidRenderer renderer;
    for (const bool dark : {false, true}) {
        const auto result = renderer.render(source, program, dark, [] { return false; });
        QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
        QSvgRenderer image(result.svg);
        QVERIFY(image.isValid());
        QDomDocument xml;
        QVERIFY(xml.setContent(result.svg));
        const auto background = xml.documentElement().firstChildElement(QStringLiteral("rect"));
        QCOMPARE(background.attribute(QStringLiteral("x")).toDouble(), image.viewBoxF().left());
        QCOMPARE(background.attribute(QStringLiteral("width")).toDouble(), image.viewBoxF().width());
        QMap<QString, QRectF> labels;
        const auto rectangles = xml.elementsByTagName(QStringLiteral("rect"));
        for (int i = 0; i < rectangles.size(); ++i) {
            const auto rect = rectangles.at(i).toElement();
            if (rect.attribute(QStringLiteral("data-label-kind")) != QStringLiteral("center")) { continue; }
            labels.insert(rect.attribute(QStringLiteral("data-edge-id")),
                QRectF(rect.attribute(QStringLiteral("x")).toDouble(),
                       rect.attribute(QStringLiteral("y")).toDouble(),
                       rect.attribute(QStringLiteral("width")).toDouble(),
                       rect.attribute(QStringLiteral("height")).toDouble()));
        }
        QCOMPARE(labels.size(), 4);
        for (auto first = labels.cbegin(); first != labels.cend(); ++first) {
            auto second = first;
            for (++second; second != labels.cend(); ++second) {
                QVERIFY2(!first.value().intersects(second.value()), qPrintable(first.key() + ", " + second.key()));
            }
        }
        QVERIFY(image.viewBoxF().left() < 0);
    }
}

void PreviewTests::flowchartBranchStubs()
{
    const QByteArray svg = QByteArrayLiteral(
        "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"230\" height=\"200\" viewBox=\"0 0 230 200\">"
        "<path id=\"down\" class=\"edgePath\" d=\"M 100,100 L 100,107 Q 100,112 105,112 L 112,112 Q 118,112 118,107 L 118,106 Q 118,100 124,101 L 200,101\"/>"
        "<path id=\"up\" class=\"edgePath\" d=\"M 100,100 L 100,93 Q 100,88 105,88 L 112,88 Q 118,88 118,93 L 118,94 Q 118,100 124,103 L 200,140\"/>"
        "<path id=\"ordinary\" class=\"edgePath\" d=\"M 0,0 L 20,0\"/>"
        "<path id=\"other\" d=\"M 100,100 L 100,107 Q 100,112 105,112 L 112,112 Q 118,112 118,107 L 118,106 Q 118,100 124,101 L 200,101\"/>"
        "</svg>");
    const QByteArray repaired = SvgRoutes::straightenBranchStubs(svg);
    QVERIFY(repaired != svg);
    QVERIFY(QSvgRenderer(repaired).isValid());
    QCOMPARE(elementAttributes(repaired, QStringLiteral("down")).value(QStringLiteral("d")),
             QStringLiteral("M 100,100 L 124,101 L 200,101"));
    QCOMPARE(elementAttributes(repaired, QStringLiteral("up")).value(QStringLiteral("d")),
             QStringLiteral("M 100,100 L 124,103 L 200,140"));
    QCOMPARE(elementAttributes(repaired, QStringLiteral("ordinary")).value(QStringLiteral("d")),
             QStringLiteral("M 0,0 L 20,0"));
    QCOMPARE(elementAttributes(repaired, QStringLiteral("other")).value(QStringLiteral("d")),
             elementAttributes(svg, QStringLiteral("other")).value(QStringLiteral("d")));
    QCOMPARE(SvgRoutes::straightenBranchStubs(repaired), repaired);
    const QByteArray largeBend = QByteArray(svg).replace("L 100,107", "L 100,150");
    QCOMPARE(elementAttributes(SvgRoutes::straightenBranchStubs(largeBend), QStringLiteral("down"))
                 .value(QStringLiteral("d")),
             elementAttributes(largeBend, QStringLiteral("down")).value(QStringLiteral("d")));
}

void PreviewTests::mermaidErrorsAndLimits()
{
    MermaidRenderer renderer;
    for (const QString marker : {QStringLiteral("FAIL"), QStringLiteral("INVALID"),
                                 QStringLiteral("UNSAFE"), QStringLiteral("HUGE"),
                                 QStringLiteral("EXTERNAL_STYLE"), QStringLiteral("EXTERNAL_FILL")}) {
        const QString source = "```mermaid\n" + marker + "\n```\n";
        auto document = preparePreview(diagramRequest(source, QStringLiteral(MDGUI_FAKE_MERMAID)),
                                       [] { return false; }, &renderer);
        QVERIFY(document);
        QCOMPARE(diagramCount(document.get()), 0);
        QVERIFY2(document->toPlainText().contains(QStringLiteral("Mermaid:")), qPrintable(marker));
        QVERIFY(document->toPlainText().contains(marker));
    }
    auto missing = preparePreview(diagramRequest("```mermaid\nflowchart LR; A-->B\n```", {}),
                                  [] { return false; }, &renderer);
    QVERIFY(missing->toPlainText().contains(QStringLiteral("не найден")));
    const auto tooLarge = renderer.render(QString(65537, QLatin1Char('x')),
        QStringLiteral(MDGUI_FAKE_MERMAID), false, [] { return false; });
    QVERIFY(tooLarge.svg.isEmpty());
    QVERIFY(tooLarge.error.contains(QStringLiteral("лимит")));
    auto adjacent = preparePreview(diagramRequest("```mermaid\nA\n```\n```mermaid\nB\n```",
        QStringLiteral(MDGUI_FAKE_MERMAID)), [] { return false; }, &renderer);
    QCOMPARE(diagramCount(adjacent.get()), 2);
    auto many = preparePreview(diagramRequest(QStringLiteral("```mermaid\nA\n```\n").repeated(33),
        QStringLiteral(MDGUI_FAKE_MERMAID)), [] { return false; }, &renderer);
    QCOMPARE(diagramCount(many.get()), 32);
    QVERIFY(many->toPlainText().contains(QStringLiteral("лимит 32")));
}

void PreviewTests::mermaidMultilineLabels_data()
{
    QTest::addColumn<bool>("dark");
    QTest::addColumn<int>("scale");
    QTest::newRow("light") << false << 1;
    QTest::newRow("dark") << true << 1;
    QTest::newRow("light-zoom") << false << 2;
    QTest::newRow("dark-zoom") << true << 2;
}

void PreviewTests::mermaidMultilineLabels()
{
    QFETCH(bool, dark);
    QFETCH(int, scale);
    if (!dark && scale == 1) {
        QProcess rawRenderer;
        rawRenderer.start(QStringLiteral(MDGUI_FAKE_MERMAID), QStringList());
        QVERIFY(rawRenderer.waitForStarted());
        rawRenderer.write("MULTILINE");
        rawRenderer.closeWriteChannel();
        QVERIFY(rawRenderer.waitForFinished());
        QSvgRenderer raw(rawRenderer.readAllStandardOutput());
        QImage before(200, 70, QImage::Format_ARGB32_Premultiplied);
        before.fill(Qt::white);
        QPainter painter(&before);
        raw.render(&painter);
        painter.end();
        int greenBelow = 0;
        for (int y = 35; y < before.height(); ++y) {
            for (int x = 0; x < before.width(); ++x) {
                const QColor color = before.pixelColor(x, y);
                greenBelow += color.green() > 60 && color.red() < 60;
            }
        }
        qInfo("Unnormalized QtSvg: %d second-line pixels below baseline", greenBelow);
    }
    MermaidRenderer renderer;
    const auto result = renderer.render("MULTILINE", QStringLiteral(MDGUI_FAKE_MERMAID),
                                        dark, [] { return false; });
    QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
    QVERIFY(!result.svg.contains("tspan"));
    QVERIFY(result.svg.contains("y=\"52\""));
    QXmlStreamReader xml(result.svg);
    QVERIFY(xml.readNextStartElement());
    QCOMPARE(xml.namespaceUri(), QStringLiteral("http://www.w3.org/2000/svg"));
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isStartElement() && xml.name() == QStringLiteral("text")) {
            QCOMPARE(xml.namespaceUri(), QStringLiteral("http://www.w3.org/2000/svg"));
        }
    }
    QVERIFY(!xml.hasError());
    QCOMPARE(SvgText::minimumExplicitFontSize(result.svg), 16.0);
    QSvgRenderer svg(result.svg);
    QVERIFY(svg.isValid());
    QImage image(200 * scale, 70 * scale, QImage::Format_ARGB32_Premultiplied);
    image.fill(dark ? Qt::black : Qt::white);
    QPainter painter(&image);
    svg.render(&painter);
    painter.end();
    int redAbove = 0;
    int greenBelow = 0;
    int outside = 0;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const QColor color = image.pixelColor(x, y);
            const bool red = color.red() > 150 && color.green() < 100;
            const bool green = color.green() > 60 && color.red() < 60;
            redAbove += red && y < 32 * scale;
            greenBelow += green && y > 34 * scale;
            outside += (red || green) && (x < 10 * scale || x > 190 * scale);
        }
    }
    QVERIFY(redAbove > 40);
    QVERIFY(greenBelow > 40);
    QCOMPARE(outside, 0);
    QCOMPARE(SvgText::normalizeLines(result.svg), result.svg);
}

void PreviewTests::outerHeadingGeometry_data()
{
    mermaidMultilineLabels_data();
}

void PreviewTests::outerHeadingGeometry()
{
    QFETCH(bool, dark);
    QFETCH(int, scale);
    QByteArray original = headingFixture(QStringLiteral("svg"));
    const QByteArray layout = headingFixture(QStringLiteral("json"));
    QVERIFY(!original.isEmpty() && !layout.isEmpty());
    if (dark) {
        original.replace("#ffffff", "#1f2937");
    }
    const QByteArray repaired = SvgGroups::reserveOuterHeading(original, layout);
    QVERIFY(repaired != original);
    QCOMPARE(SvgGroups::reserveOuterHeading(repaired, layout), repaired);
    for (const QString id : {QStringLiteral("child"), QStringLiteral("node-A"),
                              QStringLiteral("node-B"), QStringLiteral("edge")}) {
        QCOMPARE(elementAttributes(repaired, id), elementAttributes(original, id));
    }
    QSvgRenderer before(original);
    QSvgRenderer after(repaired);
    QVERIFY(before.isValid() && after.isValid());
    QCOMPARE(after.viewBoxF().width(), before.viewBoxF().width());
    QVERIFY(after.viewBoxF().height() > before.viewBoxF().height());
    QVERIFY(after.viewBoxF().height() < before.viewBoxF().height() + 40);
    QVERIFY(after.viewBoxF().contains(after.boundsOnElement(QStringLiteral("outer"))));
    const QRectF heading = after.boundsOnElement(QStringLiteral("heading"));
    const QRectF child = after.boundsOnElement(QStringLiteral("child"));
    QVERIFY(heading.bottom() < child.top() - 7);
    QVERIFY(after.boundsOnElement(QStringLiteral("outer")).contains(heading));
    QVERIFY(greenPixels(after, scale) > greenPixels(before, scale) + 40 * scale);
    const auto request = diagramRequest(QStringLiteral("```mermaid\nflowchart TB\n%% NESTED\n"
        "subgraph Root\nsubgraph Child\nA\nend\nB\nend\n```\n"), QStringLiteral(MDGUI_FAKE_MERMAID));
    MermaidRenderer renderer;
    auto document = preparePreview(request, [] { return false; }, &renderer);
    QVERIFY(document);
    QCOMPARE(diagramCount(document.get()), 1);
    QByteArray prefixed = original;
    prefixed.replace("<svg ", "<s:svg xmlns:s=\"http://www.w3.org/2000/svg\" ");
    prefixed.replace("</svg>", "</s:svg>");
    QXmlStreamReader xml(SvgGroups::reserveOuterHeading(prefixed, layout));
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isStartElement()) {
            QCOMPARE(xml.namespaceUri(), QStringLiteral("http://www.w3.org/2000/svg"));
        }
    }
    QVERIFY(!xml.hasError());
}

void PreviewTests::unsupportedOuterHeadingIsPreserved()
{
    const QByteArray original = headingFixture(QStringLiteral("svg"));
    const QByteArray layout = headingFixture(QStringLiteral("json"));
    QCOMPARE(SvgGroups::reserveOuterHeading(original, "{}"), original);
    QCOMPARE(SvgGroups::reserveOuterHeading(original, "not JSON"), original);
    for (int type = 0; type < 4; ++type) {
        QJsonObject metadata = QJsonDocument::fromJson(layout).object();
        if (type == 0) {
            metadata.insert("kind", "Sequence");
        } else if (type == 1) {
            auto nodes = metadata.value("nodes").toArray();
            nodes.append(QJsonObject{{"id", "unrelated"}, {"x", 10}, {"y", 10},
                                     {"width", 10}, {"height", 10}});
            metadata.insert("nodes", nodes);
        } else {
            auto groups = metadata.value("subgraphs").toArray();
            auto child = groups.at(1).toObject();
            if (type == 2) {
                child.insert("nodes", QJsonArray{"A", "B"});
            } else {
                child.insert("x", -100);
            }
            groups[1] = child;
            metadata.insert("subgraphs", groups);
        }
        QCOMPARE(SvgGroups::reserveOuterHeading(original, QJsonDocument(metadata).toJson()), original);
    }
    QByteArray transformed = original;
    transformed.replace("<svg ", "<svg transform=\"translate(10 10)\" ");
    QCOMPARE(SvgGroups::reserveOuterHeading(transformed, layout), transformed);
}

void PreviewTests::mermaidOuterHeadingNative()
{
    const QString program = MermaidRenderer::findProgram();
    if (program.isEmpty()) {
        QSKIP("Optional native mmdr is required");
    }
    const QString source = QStringLiteral("flowchart TB\nsubgraph Process[Процесс JVM]\n"
        "subgraph T1[Поток 1]\nA[Стек кадров]\nend\n"
        "subgraph T2[Поток 2]\nB[Стек кадров]\nend\nH[Куча]\n"
        "A -->|ссылки| H\nB -->|ссылки| H\nend\n");
    MermaidRenderer renderer;
    for (bool dark : {false, true}) {
        const auto result = renderer.render(source, program, dark, [] { return false; });
        QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
        QXmlStreamReader xml(result.svg);
        double titleY = 1000;
        QList<double> groupY;
        while (!xml.atEnd()) {
            xml.readNext();
            if (!xml.isStartElement()) {
                continue;
            }
            if (xml.name() == QStringLiteral("rect") && xml.attributes().value("rx") == QStringLiteral("10")) {
                groupY.append(xml.attributes().value("y").toDouble());
            } else if (xml.name() == QStringLiteral("text")) {
                const double y = xml.attributes().value("y").toDouble();
                if (xml.readElementText() == QStringLiteral("Процесс JVM")) {
                    titleY = y;
                }
            }
        }
        QVERIFY(!xml.hasError());
        QCOMPARE(groupY.size(), 3);
        QVERIFY(titleY + 16 * 0.3 + 8 <= qMin(groupY.at(1), groupY.at(2)) + 0.02);
        QSvgRenderer svg(result.svg);
        QVERIFY(svg.isValid());
        QVERIFY(svg.viewBoxF().top() < 0);
        QCOMPARE(renderer.render(source, program, dark, [] { return false; }).svg, result.svg);
    }
}

void PreviewTests::svgUnsupportedTextIsPreserved()
{
    // Mixed inline runs, coordinate lists and nested spans must not be flattened.
    for (const QByteArray text : {
             QByteArray("<text x=\"0\" y=\"20\">inline<tspan>run</tspan></text>"),
             QByteArray("<text x=\"1 2\"><tspan x=\"1\">list</tspan></text>"),
             QByteArray("<text><tspan x=\"1\"><tspan>nested</tspan></tspan></text>")}) {
        const QByteArray normalized = SvgText::normalizeLines("<svg>" + text + "</svg>");
        QVERIFY(normalized.contains("tspan"));
    }
    QCOMPARE(SvgText::minimumExplicitFontSize("<svg><text>text</text></svg>"), 0.0);
    const QByteArray prefixed = SvgText::normalizeLines(
        "<s:svg xmlns:s=\"http://www.w3.org/2000/svg\"><s:text x=\"20\" y=\"20\">"
        "<s:tspan x=\"20\" dy=\"0\">First</s:tspan>"
        "<s:tspan x=\"20\" dy=\"24\">Second</s:tspan></s:text></s:svg>");
    QXmlStreamReader xml(prefixed);
    int lines = 0;
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isStartElement() && xml.name() == QStringLiteral("text")) {
            QCOMPARE(xml.namespaceUri(), QStringLiteral("http://www.w3.org/2000/svg"));
            ++lines;
        }
    }
    QVERIFY(!xml.hasError());
    QCOMPARE(lines, 2);
}

void PreviewTests::mermaidCancellationAndCache()
{
    MermaidRenderer renderer;
    QElapsedTimer timer;
    timer.start();
    const auto cancelled = renderer.render("SLOW", QStringLiteral(MDGUI_FAKE_MERMAID), false,
                                          [&] { return timer.elapsed() > 100; });
    QVERIFY(cancelled.svg.isEmpty());
    QVERIFY(cancelled.error.isEmpty());
    QVERIFY(timer.elapsed() < 2000);
    const auto result = renderer.render("OK", QStringLiteral(MDGUI_FAKE_MERMAID), false,
                                        [] { return false; });
    QVERIFY(!result.svg.isEmpty());
    const auto cached = renderer.render("OK", QStringLiteral(MDGUI_FAKE_MERMAID), false,
                                        [] { return false; });
    QCOMPARE(cached.svg, result.svg);
}

void PreviewTests::mermaidAsynchronousAndTheme()
{
    const QByteArray original = qgetenv("MDGUI_MERMAID_RENDERER");
    const bool present = qEnvironmentVariableIsSet("MDGUI_MERMAID_RENDERER");
    const auto restore = qScopeGuard([&] {
        if (present) {
            qputenv("MDGUI_MERMAID_RENDERER", original);
        } else {
            qunsetenv("MDGUI_MERMAID_RENDERER");
        }
    });
    qputenv("MDGUI_MERMAID_RENDERER", QByteArray(MDGUI_FAKE_MERMAID));
    MarkdownPreview preview;
    preview.resize(520, 400);
    preview.show();
    QElapsedTimer timer;
    timer.start();
    preview.render("```mermaid\nSLOW\n```", {});
    QVERIFY(preview.isRendering());
    QVERIFY(timer.elapsed() < 250);
    QTest::qWait(100);
    preview.render("```mermaid\nOK\n```\n\nAfter", {});
    QTRY_VERIFY_WITH_TIMEOUT(!preview.isRendering(), 3000);
    QCOMPARE(diagramCount(preview.document()), 1);
    QVERIFY(preview.toPlainText().endsWith(QStringLiteral("After")));
    preview.resize(320, 400);
    QTRY_VERIFY_WITH_TIMEOUT(!preview.isRendering(), 3000);
    QCOMPARE(diagramCount(preview.document()), 1);
    QPalette dark = preview.palette();
    dark.setColor(QPalette::Base, QColor("#101010"));
    preview.setPalette(dark);
    QTRY_VERIFY_WITH_TIMEOUT(!preview.isRendering(), 3000);
    QCOMPARE(diagramCount(preview.document()), 1);
}

void PreviewTests::previewFeaturesScreenshots()
{
    if (MermaidRenderer::findProgram().isEmpty()) {
        QSKIP("Optional native mmdr renderer is not installed");
    }
    const auto original = QApplication::palette();
    const auto restore = qScopeGuard([&] { QApplication::setPalette(original); });
    const QString source = QStringLiteral("# Обновлённое превью\n\n"
        "| Возможность | Реализация |\n|:---|:---|\n| Иконки | SVG |\n| Таблицы | Видимые границы |\n\n"
        "## Mermaid\n\n```mermaid\nflowchart LR\n A[Markdown] --> B{Режим}\n"
        " B -->|Правка| C[Редактор]\n B -->|Просмотр| D[Превью]\n```\n\n"
        "## Подсветка кода\n\n```cpp\n// Исходник не меняется\nconst int count = 42;\n"
        "const char* title = \"Markdown\";\nif (count > 0) {\n    showPreview(title);\n}\n```\n");
    QTemporaryDir directory;
    QSettings settings(directory.filePath(QStringLiteral("settings.ini")), QSettings::IniFormat);
    MainWindow window(settings);
    window.resize(1150, 740);
    window.setDisplayMode(MainWindow::DisplayMode::Editor);
    window.editor()->insertPlainText(source);
    window.show();
    window.setDisplayMode(MainWindow::DisplayMode::Split);
    QTRY_VERIFY_WITH_TIMEOUT(!window.preview()->isRendering(), 15000);
    QCOMPARE(diagramCount(window.preview()->document()), 1);
    QCOMPARE(window.session()->sourceText(), source);
    const QString output = QCoreApplication::applicationDirPath();
    QVERIFY(window.grab().save(output + QStringLiteral("/preview-features-light.png")));
    QPalette dark = original;
    dark.setColor(QPalette::Window, QColor("#202830"));
    dark.setColor(QPalette::WindowText, QColor("#eeeeee"));
    dark.setColor(QPalette::Base, QColor("#161e26"));
    dark.setColor(QPalette::Text, QColor("#eeeeee"));
    dark.setColor(QPalette::Button, QColor("#2a3540"));
    dark.setColor(QPalette::ButtonText, QColor("#eeeeee"));
    QApplication::setPalette(dark);
    // Application palette propagation is queued; wait for the actual dark result,
    // not the previous completed light snapshot.
    QCoreApplication::processEvents();
    QTRY_VERIFY_WITH_TIMEOUT(!window.preview()->isRendering()
        && window.preview()->document()->defaultStyleSheet().contains(QStringLiteral("#7dd3fc")), 15000);
    QCOMPARE(diagramCount(window.preview()->document()), 1);
    QCOMPARE(window.session()->sourceText(), source);
    QVERIFY(window.grab().save(output + QStringLiteral("/preview-features-dark.png")));
}

void PreviewTests::mermaidZoomViewer_data()
{
    QTest::addColumn<QString>("marker");
    QTest::addColumn<int>("width");
    QTest::newRow("normal") << QStringLiteral("OK") << 520;
    QTest::newRow("wide-narrow-panel") << QStringLiteral("WIDE") << 320;
    QTest::newRow("wide-wide-panel") << QStringLiteral("WIDE") << 800;
    QTest::newRow("tall-narrow-panel") << QStringLiteral("TALL") << 320;
}

void PreviewTests::mermaidZoomViewer()
{
    QFETCH(QString, marker);
    QFETCH(int, width);
    MarkdownPreview preview;
    auto request = diagramRequest(QStringLiteral("```mermaid\n") + marker
        + QStringLiteral("\n```\n"), QStringLiteral(MDGUI_FAKE_MERMAID));
    request.width = width;
    request.pixelRatio = 1.5;
    auto document = preparePreview(request, [] { return false; });
    QVERIFY(document);
    QString imageUrl;
    QString svgUrl;
    QSizeF thumbnail;
    for (QTextBlock block = document->begin(); block.isValid(); block = block.next()) {
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const auto format = it.fragment().charFormat();
            if (format.isImageFormat()) {
                const auto image = format.toImageFormat();
                imageUrl = image.name();
                svgUrl = format.anchorHref();
                thumbnail = QSizeF(image.width(), image.height());
                QCOMPARE(QUrl(svgUrl).scheme(), QStringLiteral("mdgui-mermaid-svg"));
                QVERIFY(!document->resource(PreviewMarkup::DiagramSvgResource, QUrl(svgUrl)).toByteArray().isEmpty());
            }
        }
    }
    QVERIFY(!imageUrl.isEmpty());
    const QByteArray svgBytes = document->resource(PreviewMarkup::DiagramSvgResource, QUrl(svgUrl)).toByteArray();
    QSvgRenderer svg(svgBytes);
    QVERIFY(svg.isValid());
    const QSizeF natural = svg.viewBoxF().size();
    QVERIFY(thumbnail.width() <= width - 40);
    QVERIFY(thumbnail.height() <= 4096);
    QVERIFY(qAbs(thumbnail.width() / thumbnail.height() - natural.width() / natural.height()) < 0.01);
    const QImage raster = document->resource(QTextDocument::ImageResource, QUrl(imageUrl)).value<QImage>();
    QVERIFY(!raster.isNull());
    QVERIFY(raster.width() >= qFloor(thumbnail.width() * request.pixelRatio));
    QVERIFY(raster.height() >= qFloor(thumbnail.height() * request.pixelRatio));
    document->setParent(&preview);
    preview.setDocument(document.release());
    preview.anchorClicked(QUrl(svgUrl));
    auto* viewer = preview.findChild<QDialog*>(QStringLiteral("diagramViewer"));
    QVERIFY(viewer);
    QVERIFY(viewer->isVisible());
    auto* canvas = viewer->findChild<QWidget*>(QStringLiteral("diagramCanvas"));
    auto* zoom = viewer->findChild<QSlider*>(QStringLiteral("diagramZoom"));
    auto* scroll = viewer->findChild<QScrollArea*>();
    QVERIFY(canvas && zoom && scroll);
    const QSize initial = canvas->size();
    QCOMPARE(initial, natural.toSize());
    if (marker != QStringLiteral("OK")) {
        QTRY_VERIFY(scroll->horizontalScrollBar()->maximum() > 0
                    || scroll->verticalScrollBar()->maximum() > 0);
    }
    zoom->setValue(200);
    QCOMPARE(canvas->size(), initial * 2);
    viewer->close();
    QTRY_VERIFY(preview.findChildren<QDialog*>().isEmpty());
}

QTEST_MAIN(PreviewTests)
#include "preview_tests.moc"
