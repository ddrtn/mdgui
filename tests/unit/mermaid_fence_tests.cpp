#include "app/main_window.h"
#include "document/document_session.h"
#include "document/markdown_fences.h"
#include "editor/markdown_editor.h"
#include "export/export_service.h"
#include "preview/markdown_preview.h"
#include "preview/preview_worker.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QProcess>
#include <QSettings>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>

namespace {
struct Example { const char* name; QString source; bool closed; };

QList<Example> examples()
{
    return {{"open-eof", QStringLiteral("```mermaid"), false},
        {"open-newline", QStringLiteral("```mermaid\n"), false},
        {"open-tildes", QStringLiteral("~~~mermaid"), false},
        {"open-quote", QStringLiteral("> ```mermaid\n\nOutsideMarker\n"), false},
        {"open-crlf", QStringLiteral("```mermaid\r\n \t\r\n"), false},
        {"open-list", QStringLiteral("- ```mermaid\n"), false},
        {"closed-backticks", QStringLiteral("```mermaid\n```\n"), true},
        {"closed-tildes", QStringLiteral("~~~mermaid\n \t\n~~~~\n"), true},
        {"closed-indent", QStringLiteral("  ```mermaid\n  \t \n  ```\n"), true},
        {"closed-quote", QStringLiteral("> ```mermaid\n> \n> ```\n"), true},
        {"closed-list", QStringLiteral("- ```mermaid\n  ```\n"), true},
        {"closed-crlf", QStringLiteral("```MERMAID\r\n\r\n```\r\n"), true}};
}

QString diagnostic(bool closed)
{
    return closed ? QStringLiteral("Mermaid: пустая диаграмма.")
                  : QStringLiteral("Mermaid: незакрытое ограждение.");
}

QString expandedTabs(const QString& text, qsizetype initialColumn)
{
    QString result;
    qsizetype column = initialColumn;
    for (const QChar character : text) {
        if (character == QLatin1Char('\t')) {
            const qsizetype width = 4 - column % 4;
            result += QString(width, QLatin1Char(' '));
            column += width;
        } else {
            result += character;
            column = character == QLatin1Char('\n') ? initialColumn : column + 1;
        }
    }
    return result;
}

class Environment {
public:
    Environment(QByteArray name, const QByteArray& value)
        : m_name(std::move(name)), m_previous(qgetenv(m_name.constData())),
          m_present(qEnvironmentVariableIsSet(m_name.constData()))
    {
        qputenv(m_name.constData(), value);
    }
    ~Environment()
    {
        if (m_present) { qputenv(m_name.constData(), m_previous); }
        else { qunsetenv(m_name.constData()); }
    }
private:
    QByteArray m_name;
    QByteArray m_previous;
    bool m_present;
};

int images(QTextDocument* document)
{
    int count = 0;
    for (auto block = document->begin(); block.isValid(); block = block.next()) {
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            count += it.fragment().charFormat().isImageFormat();
        }
    }
    return count;
}

QByteArray read(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

bool writeNew(const QString& path, const QByteArray& bytes)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly | QIODevice::NewOnly)
        && file.write(bytes) == bytes.size();
}

QJsonObject pandoc(const QString& source)
{
    QProcess process;
    process.start(QStandardPaths::findExecutable(QStringLiteral("pandoc")),
                  {QStringLiteral("-f"), QStringLiteral("gfm"), QStringLiteral("-t"),
                   QStringLiteral("json")});
    if (!process.waitForStarted(3000)) { return {}; }
    process.write(source.toUtf8());
    process.closeWriteChannel();
    if (!process.waitForFinished(15000) || process.exitCode() != 0) { return {}; }
    const auto bytes = process.readAllStandardOutput();
    return bytes.size() <= 256 * 1024 ? QJsonDocument::fromJson(bytes).object() : QJsonObject();
}

QStringList containerPath(const QJsonValue& value, const QString& kind, QString* body = nullptr)
{
    if (!value.isObject() && !value.isArray()) { return {}; }
    const auto object = value.toObject();
    const QString type = object.value("t").toString();
    if (type == kind) {
        const auto contents = object.value("c").toArray();
        if (body && kind == "CodeBlock" && contents.size() >= 2) {
            *body = contents.at(1).toString();
        }
        return {QStringLiteral("found")};
    }
    const auto children = value.isArray() ? value.toArray()
        : QJsonArray{object.value("blocks"), object.value("c")};
    for (const auto& child : children) {
        auto result = containerPath(child, kind, body);
        if (!result.isEmpty()) {
            if (type == "BulletList" || type == "OrderedList" || type == "BlockQuote") {
                result.prepend(type);
            }
            return result;
        }
    }
    return {};
}
} // namespace

class MermaidFenceTests : public QObject {
    Q_OBJECT
private slots:
    void init();
    void preview_data();
    void preview();
    void neighbours();
    void editing_data();
    void editing();
    void exportPolicy_data();
    void exportPolicy();
    void quotedList_data();
    void quotedList();
    void quotedListBoundaries();
    void listTabQuote_data();
    void listTabQuote();
    void listTabQuoteBoundaries();
    void mixedTabQuoteBoundaries();
    void tabbedQuote_data();
    void tabbedQuote();
    void tabbedQuoteBoundaries();
    void spacedQuoteBoundaries();
    void spacedQuoteClosing();
    void tabbedList_data();
    void tabbedList();
    void tabbedListBoundaries();
    void quotedTabList_data();
    void quotedTabList();
    void quotedTabListBoundaries();
    void outerTabListBoundaries();
    void excessiveListPadding();
    void spaceListPadding_data();
    void spaceListPadding();
};

void MermaidFenceTests::init()
{
    QTest::failOnWarning(QRegularExpression(
        QStringLiteral(".*(QObject::|QThread:|QXmlStreamWriter:|timer.*thread).*")));
}

void MermaidFenceTests::preview_data()
{
    QTest::addColumn<QString>("source");
    QTest::addColumn<bool>("closed");
    for (const auto& example : examples()) {
        QTest::newRow(example.name) << example.source << example.closed;
    }
}

void MermaidFenceTests::preview()
{
    QFETCH(QString, source);
    QFETCH(bool, closed);
    const auto blocks = MarkdownFences::parse(source);
    QCOMPARE(blocks.size(), 1);
    QCOMPARE(blocks.first().closed, closed);
    QVERIFY(blocks.first().source.trimmed().isEmpty());
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString capture = directory.filePath(QStringLiteral("input.txt"));
    Environment input("MDGUI_TEST_MERMAID_INPUT", capture.toUtf8());
    for (bool missing : {false, true}) {
        for (bool dark : {false, true}) {
            PreviewRequest request;
            request.source = source;
            request.width = 520;
            request.dark = dark;
            request.mermaidProgram = missing ? directory.filePath(QStringLiteral("missing"))
                                            : QStringLiteral(MDGUI_FAKE_MERMAID);
            const auto document = preparePreview(request, [] { return false; });
            QVERIFY(document);
            QCOMPARE(images(document.get()), 0);
            const QString text = document->toPlainText();
            QCOMPARE(text.count(diagnostic(closed)), 1);
            const auto message = document->find(diagnostic(closed));
            QVERIFY(!message.isNull());
            QCOMPARE(message.blockFormat().stringProperty(QTextFormat::BlockCodeLanguage).toLower(),
                     QStringLiteral("mermaid"));
            QVERIFY(!text.contains(QStringLiteral("mdgui-fence-")));
            QVERIFY(!text.contains(QStringLiteral("не найден")));
            if (source.contains("OutsideMarker")) { QVERIFY(text.endsWith("OutsideMarker")); }
            QCOMPARE(request.source, source);
            QVERIFY(!QFile::exists(capture));
        }
    }
}

void MermaidFenceTests::neighbours()
{
    QTemporaryDir directory;
    const QString capture = directory.filePath(QStringLiteral("input.txt"));
    Environment input("MDGUI_TEST_MERMAID_INPUT", capture.toUtf8());
    const QString body = QStringLiteral("flowchart LR\nA[Кириллица] --> B\n");
    PreviewRequest request;
    request.width = 520;
    request.mermaidProgram = QStringLiteral(MDGUI_FAKE_MERMAID);
    request.source = "BeforeMarker\n\n~~~mermaid\n~~~\n\n```cpp\n```\n\n```mermaid\n"
        + body + "```\n\nAfterMarker\n";
    const auto document = preparePreview(request, [] { return false; });
    QVERIFY(document);
    QCOMPARE(images(document.get()), 1);
    QCOMPARE(document->toPlainText().count(diagnostic(true)), 1);
    QVERIFY(document->toPlainText().startsWith("BeforeMarker"));
    QVERIFY(document->toPlainText().endsWith("AfterMarker"));
    QVERIFY(!document->toPlainText().contains("mdgui-fence-"));
    QCOMPARE(read(capture), body.toUtf8());
}

void MermaidFenceTests::editing_data()
{
    QTest::addColumn<QString>("prefix");
    QTest::addColumn<QString>("continuation");
    QTest::newRow("root") << QString() << QString();
    QTest::newRow("outer-tab-list") << QStringLiteral(">\t-\t")
        << QStringLiteral(">\t\t");
    QTest::newRow("nested-tab-list") << QStringLiteral(">\t> \t1)\t")
        << QStringLiteral(">\t>\t\t");
    QTest::newRow("list-tab-quote") << QStringLiteral("-\t>\t")
        << QStringLiteral("\t>\t");
    QTest::newRow("wide-list-tab-quotes") << QStringLiteral("123.\t>\t>\t")
        << QStringLiteral("\t\t>\t>\t");
    QTest::newRow("mixed-tab-quotes") << QStringLiteral(">\t-\t>\t")
        << QStringLiteral(">\t\t>\t");
    QTest::newRow("mixed-wide-tab-quotes") << QStringLiteral(">\t123.\t>\t")
        << QStringLiteral(">\t\t\t>\t");
}

void MermaidFenceTests::editing()
{
    QFETCH(QString, prefix);
    QFETCH(QString, continuation);
    Environment renderer("MDGUI_MERMAID_RENDERER", QByteArray(MDGUI_FAKE_MERMAID));
    Environment input("MDGUI_TEST_MERMAID_INPUT", {});
    QTemporaryDir directory;
    QSettings settings(directory.filePath(QStringLiteral("settings.ini")), QSettings::IniFormat);
    MainWindow window(settings);
    window.setDisplayMode(MainWindow::DisplayMode::Split);
    const QString opening = prefix + QStringLiteral("```mermaid\n");
    const QString closing = continuation + QStringLiteral("```\n");
    const QString body = continuation + QStringLiteral("flowchart LR\n")
        + continuation + QStringLiteral("A[Исходник] --> B\n");
    window.editor()->insertPlainText(opening);
    QTRY_VERIFY(window.preview()->toPlainText().contains(diagnostic(false)));
    QTextCursor cursor = window.editor()->textCursor();
    cursor.beginEditBlock();
    cursor.insertText(closing);
    cursor.endEditBlock();
    QTRY_VERIFY(window.preview()->toPlainText().contains(diagnostic(true)));
    QCOMPARE(window.session()->sourceText(), opening + closing);
    cursor.setPosition(opening.size());
    cursor.beginEditBlock();
    cursor.insertText(body);
    cursor.endEditBlock();
    QTRY_COMPARE(images(window.preview()->document()), 1);
    QCOMPARE(window.session()->sourceText(), opening + body + closing);
    window.editor()->undo();
    QTRY_VERIFY(window.preview()->toPlainText().contains(diagnostic(true)));
    QCOMPARE(images(window.preview()->document()), 0);
    QCOMPARE(window.session()->sourceText(), opening + closing);
    window.editor()->undo();
    QTRY_VERIFY(window.preview()->toPlainText().contains(diagnostic(false)));
    QCOMPARE(window.session()->sourceText(), opening);
    window.editor()->redo();
    QTRY_VERIFY(window.preview()->toPlainText().contains(diagnostic(true)));
    window.editor()->redo();
    QTRY_COMPARE(images(window.preview()->document()), 1);
    QCOMPARE(window.session()->sourceText(), opening + body + closing);
}

void MermaidFenceTests::exportPolicy_data()
{
    QTest::addColumn<QString>("source");
    QTest::addColumn<bool>("closed");
    QTest::addColumn<bool>("keep");
    for (bool keep : {false, true}) {
        for (const auto& example : examples()) {
            const QByteArray name = QByteArray(keep ? "keep-" : "reject-") + example.name;
            QTest::newRow(name.constData()) << example.source << example.closed << keep;
        }
    }
}

void MermaidFenceTests::exportPolicy()
{
    QFETCH(QString, source);
    QFETCH(bool, closed);
    QFETCH(bool, keep);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString capture = directory.filePath(QStringLiteral("input.txt"));
    Environment input("MDGUI_TEST_MERMAID_INPUT", capture.toUtf8());
    Environment renderer("MDGUI_MERMAID_RENDERER", QByteArray(MDGUI_FAKE_MERMAID));
    const QString sourcePath = directory.filePath(QStringLiteral("Исходник.md"));
    const QString target = directory.filePath(QStringLiteral("result.html"));
    QVERIFY(writeNew(sourcePath, "OriginalOnDisk"));
    QVERIFY(writeNew(target, "PreviousResult"));
    ExportService service(nullptr, QStringLiteral(MDGUI_FAKE_CONVERTER));
    ExportOptions options;
    options.overwrite = true;
    options.diagrams.keepSourceOnError = keep;
    QSignalSpy finished(&service, &ExportService::finished);
    QVERIFY(service.start(source, sourcePath, target, ExportService::Format::Html, options));
    QVERIFY(!finished.isEmpty() || finished.wait(10000));
    QCOMPARE(finished.first().at(0).toBool(), keep);
    QVERIFY(finished.first().at(1).toString().contains(diagnostic(closed)));
    if (keep) {
        QCOMPARE(QJsonDocument::fromJson(read(target)).object().value("input").toString(), source);
    } else {
        QCOMPARE(read(target), QByteArray("PreviousResult"));
    }
    QCOMPARE(read(sourcePath), QByteArray("OriginalOnDisk"));
    QVERIFY(!QFile::exists(capture));
    QVERIFY(QDir(directory.path()).entryList({".mdgui-export-*"},
                                             QDir::Dirs | QDir::Hidden).isEmpty());
}

void MermaidFenceTests::quotedList_data()
{
    QTest::addColumn<QString>("prefix");
    QTest::addColumn<QString>("continuation");
    QTest::addColumn<QStringList>("path");
    const QStringList bullet{QStringLiteral("BulletList"), QStringLiteral("BlockQuote"),
                             QStringLiteral("found")};
    QTest::newRow("minus") << QStringLiteral("- > ") << QStringLiteral("  > ") << bullet;
    QTest::newRow("plus") << QStringLiteral("+ > ") << QStringLiteral("  > ") << bullet;
    QTest::newRow("star") << QStringLiteral("* > ") << QStringLiteral("  > ") << bullet;
    QTest::newRow("two-spaces") << QStringLiteral("-  > ") << QStringLiteral("   > ") << bullet;
    QTest::newRow("ordered") << QStringLiteral("1. > ") << QStringLiteral("   > ")
        << QStringList{QStringLiteral("OrderedList"), QStringLiteral("BlockQuote"),
                       QStringLiteral("found")};
    auto quoted = bullet;
    quoted.prepend(QStringLiteral("BlockQuote"));
    QTest::newRow("outer-quote") << QStringLiteral("> - > ") << QStringLiteral(">   > ") << quoted;
    quoted.prepend(QStringLiteral("BlockQuote"));
    QTest::newRow("two-outer-quotes")
        << QStringLiteral("> > - > ") << QStringLiteral("> >   > ") << quoted;
}

void MermaidFenceTests::quotedList()
{
    QFETCH(QString, prefix);
    QFETCH(QString, continuation);
    QFETCH(QStringList, path);
    const QString body = QStringLiteral(
        "flowchart LR\n%% > literal\n A[Кириллица] --> B  \n");
    QString source = "BeforeMarker\n\n" + prefix + "~~~~mermaid\n";
    const auto lines = body.split(QLatin1Char('\n'));
    for (qsizetype i = 0; i + 1 < lines.size(); ++i) {
        source += continuation + lines.at(i) + QLatin1Char('\n');
    }
    source += continuation + "~~~~~\n\nAfterMarker\n";
    QTextDocument original;
    original.setMarkdown(source, QTextDocument::MarkdownDialectGitHub);
    int qtFences = 0;
    for (auto block = original.begin(); block.isValid(); block = block.next()) {
        qtFences += block.blockFormat().stringProperty(QTextFormat::BlockCodeLanguage) == "mermaid";
    }
    QVERIFY(qtFences > 0);
    if (QStandardPaths::findExecutable(QStringLiteral("pandoc")).isEmpty()) {
        QSKIP("Pandoc is required to compare native GFM container paths");
    }
    QString nativeBody;
    QCOMPARE(containerPath(pandoc(source), QStringLiteral("CodeBlock"), &nativeBody), path);
    // Pandoc excludes the final line ending immediately before the closing fence.
    QCOMPARE(nativeBody, body.left(body.size() - 1));
    const auto blocks = MarkdownFences::parse(source);
    QCOMPARE(blocks.size(), 1);
    const auto& fence = blocks.first();
    QVERIFY(fence.closed);
    QCOMPARE(fence.source, body);
    QCOMPARE(fence.prefix, prefix);
    QCOMPARE(fence.continuationPrefix, continuation);
    QCOMPARE(source.mid(fence.infoStart, fence.infoEnd - fence.infoStart),
             QStringLiteral("mermaid"));
    QVERIFY(source.mid(fence.start, fence.end - fence.start).startsWith(prefix + "~~~~mermaid"));
    QVERIFY(source.mid(fence.end).startsWith(QStringLiteral("\nAfterMarker")));
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString inputPath = directory.filePath(QStringLiteral("preview-input.txt"));
    Environment input("MDGUI_TEST_MERMAID_INPUT", inputPath.toUtf8());
    PreviewRequest request;
    request.source = source;
    request.width = 520;
    request.mermaidProgram = QStringLiteral(MDGUI_FAKE_MERMAID);
    const auto document = preparePreview(request, [] { return false; });
    QVERIFY(document);
    QCOMPARE(images(document.get()), 1);
    QCOMPARE(read(inputPath), body.toUtf8());
    QVERIFY(document->toPlainText().startsWith("BeforeMarker"));
    QVERIFY(document->toPlainText().endsWith("AfterMarker"));
    QCOMPARE(request.source, source);
    for (bool vector : {false, true}) {
        const QString capture = directory.filePath(vector ? "svg-input.txt" : "png-input.txt");
        qputenv("MDGUI_TEST_MERMAID_INPUT", capture.toUtf8());
        ExportPreparation worker(source, directory.path(), vector,
                                 QStringLiteral(MDGUI_FAKE_MERMAID), {});
        QSignalSpy finished(&worker, &QThread::finished);
        worker.start();
        QVERIFY(!finished.isEmpty() || finished.wait(15000));
        worker.wait();
        QVERIFY2(worker.result.error.isEmpty(), qPrintable(worker.result.error));
        QCOMPARE(read(capture), body.toUtf8());
        QVERIFY(worker.result.markdown.startsWith("BeforeMarker"));
        QVERIFY(worker.result.markdown.endsWith("AfterMarker\n"));
        const auto converted = pandoc(worker.result.markdown);
        QCOMPARE(containerPath(converted, QStringLiteral("Image")), path);
        QCOMPARE(containerPath(converted, QStringLiteral("Emph")), path);
        QVERIFY(containerPath(converted, QStringLiteral("CodeBlock")).isEmpty());
        QVERIFY(worker.result.markdown.contains(continuation + "*Диаграмма Mermaid 1*"));
        const QString extension = vector ? QStringLiteral("*.svg") : QStringLiteral("*.png");
        QCOMPARE(QDir(directory.path()).entryList({extension}, QDir::Files).size(), 1);
    }
}

void MermaidFenceTests::listTabQuote_data()
{
    QTest::addColumn<QString>("prefix");
    QTest::addColumn<QString>("continuation");
    QTest::addColumn<QString>("canonical");
    QTest::addColumn<int>("depth");
    QTest::addColumn<bool>("ordered");
    QTest::addColumn<bool>("crlf");
    QTest::addColumn<int>("outerDepth");
    QTest::newRow("minus-tab") << QStringLiteral("-\t> ") << QStringLiteral("\t> ")
        << QStringLiteral("    > ") << 1 << false << false << 0;
    QTest::newRow("plus-quote-tab") << QStringLiteral("+\t>\t") << QStringLiteral("    >\t")
        << QStringLiteral("    >   ") << 1 << false << false << 0;
    QTest::newRow("star-mixed") << QStringLiteral("*\t> \t") << QStringLiteral("\t>\t")
        << QStringLiteral("    >   ") << 1 << false << false << 0;
    QTest::newRow("ordered-period") << QStringLiteral("1.\t> ") << QStringLiteral("\t> ")
        << QStringLiteral("    > ") << 1 << true << false << 0;
    QTest::newRow("ordered-paren") << QStringLiteral("12)\t>\t") << QStringLiteral("\t>\t")
        << QStringLiteral("    >   ") << 1 << true << false << 0;
    QTest::newRow("wide-ordered") << QStringLiteral("123.\t>\t") << QStringLiteral("\t\t>\t")
        << QStringLiteral("        >   ") << 1 << true << false << 0;
    QTest::newRow("short-space-list") << QStringLiteral("- >\t") << QStringLiteral("  >\t")
        << QStringLiteral("  > ") << 1 << false << false << 0;
    QTest::newRow("indented-minus-quote") << QStringLiteral(" - > ")
        << QStringLiteral("   > ") << QStringLiteral("   > ") << 1 << false << false << 0;
    QTest::newRow("indented-ordered-quote") << QStringLiteral("  1. > ")
        << QStringLiteral("     > ") << QStringLiteral("     > ") << 1 << true << false << 0;
    QTest::newRow("three-space-star-quote") << QStringLiteral("   * > ")
        << QStringLiteral("     > ") << QStringLiteral("     > ") << 1 << false << false << 0;
    QTest::newRow("indented-minus-tab-quote") << QStringLiteral(" -\t> ")
        << QStringLiteral("\t> ") << QStringLiteral("    > ") << 1 << false << false << 0;
    QTest::newRow("indented-ordered-tab-quote") << QStringLiteral("  1.\t> ")
        << QStringLiteral("\t\t> ") << QStringLiteral("        > ") << 1 << true << false << 0;
    QTest::newRow("three-space-star-tab-quote") << QStringLiteral("   *\t> ")
        << QStringLiteral("\t\t> ") << QStringLiteral("        > ") << 1 << false << false << 0;
    QTest::newRow("two-quotes") << QStringLiteral("-\t> >\t") << QStringLiteral("\t> >\t")
        << QStringLiteral("    > > ") << 2 << false << false << 0;
    QTest::newRow("two-tabbed-quotes") << QStringLiteral("-\t>\t>\t")
        << QStringLiteral("\t>\t>\t") << QStringLiteral("    >   >   ") << 2 << false << false << 0;
    QTest::newRow("crlf") << QStringLiteral("-\t> ") << QStringLiteral("    > ")
        << QStringLiteral("    > ") << 1 << false << true << 0;
    QTest::newRow("mixed-list-gap") << QStringLiteral("- \t> ") << QStringLiteral("\t> ")
        << QStringLiteral("    > ") << 1 << false << false << 0;
    QTest::newRow("wide-space-list") << QStringLiteral("123. >\t") << QStringLiteral("\t >\t")
        << QStringLiteral("     >  ") << 1 << true << false << 0;
    QTest::newRow("mixed-outer-space") << QStringLiteral("> -\t>\t")
        << QStringLiteral("> \t>\t") << QStringLiteral(">   >   ") << 1 << false << false << 1;
    QTest::newRow("mixed-outer-tab") << QStringLiteral(">\t-\t>\t")
        << QStringLiteral(">\t\t>\t") << QStringLiteral(">       >   ") << 1 << false << false << 1;
    QTest::newRow("mixed-plus-space") << QStringLiteral(">\t+ > ")
        << QStringLiteral(">     > ") << QStringLiteral(">     > ") << 1 << false << false << 1;
    QTest::newRow("mixed-star-gap") << QStringLiteral("> \t*\t> \t")
        << QStringLiteral("> \t\t>\t") << QStringLiteral(">       >   ") << 1 << false << false << 1;
    QTest::newRow("mixed-ordered") << QStringLiteral(">\t12)\t>\t")
        << QStringLiteral(">       >\t") << QStringLiteral(">       >   ") << 1 << true << false << 1;
    QTest::newRow("mixed-wide") << QStringLiteral(">\t123.\t>\t")
        << QStringLiteral(">\t\t\t>\t") << QStringLiteral(">           >   ")
        << 1 << true << false << 1;
    QTest::newRow("mixed-two-outer") << QStringLiteral(">\t> -\t> ")
        << QStringLiteral(">\t>\t> ") << QStringLiteral(">   >   > ") << 1 << false << false << 2;
    QTest::newRow("mixed-two-inner") << QStringLiteral(">\t-\t>\t>\t")
        << QStringLiteral(">\t\t>\t>\t") << QStringLiteral(">       >   >   ")
        << 2 << false << false << 1;
    QTest::newRow("mixed-leading-space") << QStringLiteral(" >\t-\t>\t")
        << QStringLiteral(" >\t\t>\t") << QStringLiteral(" >      >   ")
        << 1 << false << false << 1;
    QTest::newRow("mixed-crlf") << QStringLiteral(">\t-\t>\t")
        << QStringLiteral(">       >\t") << QStringLiteral(">       >   ") << 1 << false << true << 1;
}

void MermaidFenceTests::listTabQuote()
{
    QFETCH(QString, prefix);
    QFETCH(QString, continuation);
    QFETCH(QString, canonical);
    QFETCH(int, depth);
    QFETCH(bool, ordered);
    QFETCH(bool, crlf);
    QFETCH(int, outerDepth);
    const QString body = QStringLiteral("flowchart LR\n%% literal\t>\n\t%% leading literal\n"
                                        " A[Кириллица] --> B  \n");
    QString source = "BeforeMarker\n\n" + prefix + "~~~~mermaid\n";
    const auto lines = body.split(QLatin1Char('\n'));
    for (qsizetype i = 0; i + 1 < lines.size(); ++i) {
        source += continuation + lines.at(i) + QLatin1Char('\n');
    }
    source += continuation + "~~~~~\n\nAfterMarker\n";
    if (crlf) { source.replace("\n", "\r\n"); }
    QTextDocument original;
    original.setMarkdown(source, QTextDocument::MarkdownDialectGitHub);
    bool qtFence = false;
    for (auto block = original.begin(); block.isValid(); block = block.next()) {
        qtFence |= block.blockFormat().stringProperty(QTextFormat::BlockCodeLanguage) == "mermaid";
    }
    QVERIFY(qtFence);
    if (QStandardPaths::findExecutable(QStringLiteral("pandoc")).isEmpty()) {
        QSKIP("Pandoc is required for a real GFM list/quote comparison");
    }
    QStringList path{ordered ? QStringLiteral("OrderedList") : QStringLiteral("BulletList")};
    for (int i = 0; i < outerDepth; ++i) { path.prepend(QStringLiteral("BlockQuote")); }
    for (int i = 0; i < depth; ++i) { path.append(QStringLiteral("BlockQuote")); }
    path.append(QStringLiteral("found"));
    QString nativeBody;
    QCOMPARE(containerPath(pandoc(source), QStringLiteral("CodeBlock"), &nativeBody), path);
    QCOMPARE(nativeBody, expandedTabs(body.left(body.size() - 1), canonical.size()));
    const auto blocks = MarkdownFences::parse(source);
    QCOMPARE(blocks.size(), 1);
    const auto& fence = blocks.first();
    QVERIFY(fence.closed);
    QCOMPARE(fence.source, body);
    QCOMPARE(fence.prefix, prefix);
    QCOMPARE(fence.continuationPrefix, canonical);
    QCOMPARE(source.mid(fence.infoStart, fence.infoEnd - fence.infoStart), QStringLiteral("mermaid"));
    QVERIFY(source.mid(fence.end).contains("AfterMarker"));
    QTemporaryDir directory;
    const QString capture = directory.filePath(QStringLiteral("preview-input.txt"));
    Environment input("MDGUI_TEST_MERMAID_INPUT", capture.toUtf8());
    PreviewRequest request;
    request.source = source;
    request.width = 520;
    request.mermaidProgram = QStringLiteral(MDGUI_FAKE_MERMAID);
    const auto document = preparePreview(request, [] { return false; });
    QVERIFY(document);
    QCOMPARE(images(document.get()), 1);
    QCOMPARE(read(capture), body.toUtf8());
    QCOMPARE(request.source, source);
    QVERIFY(document->toPlainText().endsWith("AfterMarker"));
    for (const bool vector : {false, true}) {
        const QString exportCapture = directory.filePath(vector ? "svg-input.txt" : "png-input.txt");
        qputenv("MDGUI_TEST_MERMAID_INPUT", exportCapture.toUtf8());
        ExportPreparation worker(source, directory.path(), vector,
                                 QStringLiteral(MDGUI_FAKE_MERMAID), {});
        QSignalSpy finished(&worker, &QThread::finished);
        worker.start();
        QVERIFY(!finished.isEmpty() || finished.wait(15000));
        worker.wait();
        QVERIFY2(worker.result.error.isEmpty(), qPrintable(worker.result.error));
        QCOMPARE(read(exportCapture), body.toUtf8());
        const auto converted = pandoc(worker.result.markdown);
        QCOMPARE(containerPath(converted, QStringLiteral("Image")), path);
        QCOMPARE(containerPath(converted, QStringLiteral("Emph")), path);
        QVERIFY(containerPath(converted, QStringLiteral("CodeBlock")).isEmpty());
        QVERIFY(worker.result.markdown.contains(canonical + "*Диаграмма Mermaid 1*"));
        QVERIFY(worker.result.markdown.endsWith(crlf ? "AfterMarker\r\n" : "AfterMarker\n"));
    }
}

void MermaidFenceTests::listTabQuoteBoundaries()
{
    const QString literal = QStringLiteral("~~~~text\n-\t>\t~~~mermaid\n\t>\tliteral\n~~~~\n");
    const auto code = MarkdownFences::parse(literal);
    QCOMPARE(code.size(), 1);
    QCOMPARE(code.first().source, QStringLiteral("-\t>\t~~~mermaid\n\t>\tliteral\n"));
    const QString indented = QStringLiteral(
        "    -\t>\t~~~mermaid\n\t\t>\tliteral\n\t\t>\t~~~\n");
    QVERIFY(MarkdownFences::parse(indented).isEmpty());
    const QString padding = QStringLiteral(
        "-\t   >\t~~~mermaid\n      >\tliteral\n      >\t~~~\n");
    QVERIFY(MarkdownFences::parse(padding).isEmpty());
    const QString extra = QStringLiteral("-\t>\t~~~text\n\t>\t> literal\n\t>\t~~~\n");
    const auto extraBlocks = MarkdownFences::parse(extra);
    QCOMPARE(extraBlocks.size(), 1);
    QVERIFY(extraBlocks.first().closed);
    QCOMPARE(extraBlocks.first().source, QStringLiteral("> literal\n"));
    const QString outside = QStringLiteral(
        "-\t>\t~~~mermaid\n\t>\tflowchart LR\n  > OutsideMarker\n");
    const auto open = MarkdownFences::parse(outside);
    QCOMPARE(open.size(), 1);
    QVERIFY(!open.first().closed);
    QCOMPARE(open.first().source, QStringLiteral("flowchart LR\n"));
    QVERIFY(outside.mid(open.first().end).startsWith("  > OutsideMarker"));
    const QString delimiters = QStringLiteral("-\t>\t~~~~text\n\t>\t~~~\n\t>\t~~~~ tail\n"
        "\t>\t\t~~~~\n\t>\t    ~~~~\n\t>\t~~~~\n");
    const auto closing = MarkdownFences::parse(delimiters);
    QCOMPARE(closing.size(), 1);
    QVERIFY(closing.first().closed);
    QCOMPARE(closing.first().source, QStringLiteral("~~~\n~~~~ tail\n\t~~~~\n    ~~~~\n"));
    QTemporaryDir directory;
    const QString capture = directory.filePath(QStringLiteral("input.txt"));
    Environment input("MDGUI_TEST_MERMAID_INPUT", capture.toUtf8());
    PreviewRequest request;
    request.width = 520;
    request.mermaidProgram = QStringLiteral(MDGUI_FAKE_MERMAID);
    for (const auto& source : {literal, indented, padding, extra, outside, delimiters}) {
        request.source = source;
        const auto document = preparePreview(request, [] { return false; });
        QVERIFY(document);
        QCOMPARE(images(document.get()), 0);
        QVERIFY(!QFile::exists(capture));
        for (const bool vector : {false, true}) {
            DiagramOptions options;
            options.keepSourceOnError = true;
            ExportPreparation worker(source, directory.path(), vector,
                                     QStringLiteral(MDGUI_FAKE_MERMAID), options);
            QSignalSpy finished(&worker, &QThread::finished);
            worker.start();
            QVERIFY(!finished.isEmpty() || finished.wait(15000));
            worker.wait();
            QVERIFY2(worker.result.error.isEmpty(), qPrintable(worker.result.error));
            QCOMPARE(worker.result.markdown, source);
            QVERIFY(!QFile::exists(capture));
        }
    }
    for (const bool closed : {false, true}) {
        const QString source = QStringLiteral("-\t>\t```mermaid\n\t>\t  \t\n")
            + (closed ? QStringLiteral("\t>\t```\n") : QStringLiteral("\nOutsideMarker\n"));
        const auto empty = MarkdownFences::parse(source);
        QCOMPARE(empty.size(), 1);
        QCOMPARE(empty.first().closed, closed);
        QVERIFY(empty.first().source.trimmed().isEmpty());
        request.source = source;
        const auto document = preparePreview(request, [] { return false; });
        QVERIFY(document);
        QCOMPARE(images(document.get()), 0);
        QCOMPARE(document->toPlainText().count(diagnostic(closed)), 1);
        QVERIFY(!QFile::exists(capture));
    }
}

void MermaidFenceTests::mixedTabQuoteBoundaries()
{
    const QString literal = QStringLiteral(
        "~~~~text\n>\t-\t>\t~~~mermaid\n>\t\t>\tliteral\n~~~~\n");
    const auto code = MarkdownFences::parse(literal);
    QCOMPARE(code.size(), 1);
    QVERIFY(code.first().source.contains(">\t-\t>\t~~~mermaid"));
    const QString indented = QStringLiteral(
        ">\t    -\t>\t~~~mermaid\n>\t\t\t>\tliteral\n>\t\t\t>\t~~~\n");
    QVERIFY(MarkdownFences::parse(indented).isEmpty());
    const QString extra = QStringLiteral(
        ">\t-\t>\t~~~text\n>\t\t>\t> literal\n>\t\t>\t~~~\n");
    const auto extraBlocks = MarkdownFences::parse(extra);
    QCOMPARE(extraBlocks.size(), 1);
    QVERIFY(extraBlocks.first().closed);
    QCOMPARE(extraBlocks.first().source, QStringLiteral("> literal\n"));
    const QString start = QStringLiteral(">\t-\t>\t~~~mermaid\n>\t\t>\tflowchart LR\n");
    for (const auto& outside : {QString("OutsideMarker\n"), QString("> OutsideMarker\n"),
                               QString(">\t\tOutsideMarker\n"),
                               QString("      > > OutsideMarker\n")}) {
        const QString source = start + outside;
        const auto blocks = MarkdownFences::parse(source);
        QCOMPARE(blocks.size(), 1);
        QVERIFY(!blocks.first().closed);
        QCOMPARE(blocks.first().source, QStringLiteral("flowchart LR\n"));
        QCOMPARE(source.mid(blocks.first().end), outside);
    }
    QTemporaryDir directory;
    const QString capture = directory.filePath(QStringLiteral("input.txt"));
    Environment input("MDGUI_TEST_MERMAID_INPUT", capture.toUtf8());
    PreviewRequest request;
    request.width = 520;
    request.mermaidProgram = QStringLiteral(MDGUI_FAKE_MERMAID);
    for (const auto& source : {literal, indented, extra, start + "> OutsideMarker\n"}) {
        request.source = source;
        const auto document = preparePreview(request, [] { return false; });
        QVERIFY(document);
        QCOMPARE(images(document.get()), 0);
        QVERIFY(!QFile::exists(capture));
        DiagramOptions options;
        options.keepSourceOnError = true;
        ExportPreparation worker(source, directory.path(), true,
                                 QStringLiteral(MDGUI_FAKE_MERMAID), options);
        QSignalSpy finished(&worker, &QThread::finished);
        worker.start();
        QVERIFY(!finished.isEmpty() || finished.wait(15000));
        worker.wait();
        QVERIFY(worker.result.error.isEmpty());
        QCOMPARE(worker.result.markdown, source);
        QVERIFY(!QFile::exists(capture));
    }
    for (const bool closed : {false, true}) {
        const QString source = QStringLiteral(">\t-\t>\t```mermaid\n>\t\t>\t  \t\n")
            + (closed ? QStringLiteral(">\t\t>\t```\n") : QStringLiteral("\nOutsideMarker\n"));
        const auto empty = MarkdownFences::parse(source);
        QCOMPARE(empty.size(), 1);
        QCOMPARE(empty.first().closed, closed);
        QVERIFY(empty.first().source.trimmed().isEmpty());
        request.source = source;
        const auto document = preparePreview(request, [] { return false; });
        QVERIFY(document);
        QCOMPARE(images(document.get()), 0);
        QCOMPARE(document->toPlainText().count(diagnostic(closed)), 1);
        QVERIFY(!QFile::exists(capture));
    }
}

void MermaidFenceTests::quotedListBoundaries()
{
    const QString literal = QStringLiteral("````text\n- > ```mermaid\n  > A\n  > ```\n````\n");
    const auto blocks = MarkdownFences::parse(literal);
    QCOMPARE(blocks.size(), 1);
    QCOMPARE(blocks.first().language, QStringLiteral("text"));
    QVERIFY(blocks.first().source.contains(QStringLiteral("- > ```mermaid")));
    QTemporaryDir directory;
    const QString capture = directory.filePath(QStringLiteral("input.txt"));
    Environment input("MDGUI_TEST_MERMAID_INPUT", capture.toUtf8());
    PreviewRequest request;
    request.source = literal;
    request.width = 520;
    request.mermaidProgram = QStringLiteral(MDGUI_FAKE_MERMAID);
    const auto document = preparePreview(request, [] { return false; });
    QVERIFY(document);
    QCOMPARE(images(document.get()), 0);
    QVERIFY(document->toPlainText().contains(QStringLiteral("- > ```mermaid")));
    QVERIFY(!QFile::exists(capture));
    const QString indented = QStringLiteral("    - > ```mermaid\n      > literal\n      > ```\n");
    QVERIFY(MarkdownFences::parse(indented).isEmpty());
    request.source = indented;
    const auto indentedPreview = preparePreview(request, [] { return false; });
    QVERIFY(indentedPreview);
    QCOMPARE(images(indentedPreview.get()), 0);
    QVERIFY(indentedPreview->toPlainText().contains(QStringLiteral("- > ```mermaid")));
    QVERIFY(!QFile::exists(capture));
    const QString escaped = QStringLiteral("- > ```mermaid\n  > A[Inside]\n> OutsideMarker\n");
    const auto escapedBlocks = MarkdownFences::parse(escaped);
    QCOMPARE(escapedBlocks.size(), 1);
    QVERIFY(!escapedBlocks.first().closed);
    QCOMPARE(escapedBlocks.first().source, QStringLiteral("A[Inside]\n"));
    QCOMPARE(escaped.mid(escapedBlocks.first().end), QStringLiteral("> OutsideMarker\n"));
    request.source = escaped;
    const auto escapedPreview = preparePreview(request, [] { return false; });
    QVERIFY(escapedPreview);
    QCOMPARE(images(escapedPreview.get()), 0);
    QVERIFY(escapedPreview->toPlainText().endsWith("OutsideMarker"));
    QVERIFY(!QFile::exists(capture));
    for (bool closed : {false, true}) {
        const QString source = QStringLiteral("- > ```mermaid\n")
            + (closed ? QStringLiteral("  > ```\n") : QStringLiteral("\nOutsideMarker\n"));
        const auto empty = MarkdownFences::parse(source);
        QCOMPARE(empty.size(), 1);
        QCOMPARE(empty.first().closed, closed);
        QVERIFY(empty.first().source.trimmed().isEmpty());
        request.source = source;
        const auto preview = preparePreview(request, [] { return false; });
        QVERIFY(preview);
        QCOMPARE(images(preview.get()), 0);
        QCOMPARE(preview->toPlainText().count(diagnostic(closed)), 1);
        QVERIFY(!QFile::exists(capture));
    }
}

void MermaidFenceTests::tabbedQuote_data()
{
    QTest::addColumn<QString>("prefix");
    QTest::addColumn<QString>("continuation");
    QTest::addColumn<int>("padding");
    QTest::addColumn<int>("depth");
    QTest::addColumn<bool>("crlf");
    QTest::newRow("space-opener-tab-body") << QStringLiteral("> ") << QStringLiteral(">\t")
        << 2 << 1 << false;
    QTest::newRow("tab-opener-tab-body") << QStringLiteral(">\t") << QStringLiteral(">\t")
        << 0 << 1 << false;
    QTest::newRow("tab-opener-spaces-body") << QStringLiteral(">\t") << QStringLiteral(">   ")
        << 0 << 1 << false;
    QTest::newRow("compact-nested") << QStringLiteral(">>\t") << QStringLiteral(">>\t")
        << 0 << 2 << false;
    QTest::newRow("spaced-nested") << QStringLiteral("> >\t") << QStringLiteral("> >\t")
        << 0 << 2 << false;
    QTest::newRow("leading-space") << QStringLiteral(" >\t") << QStringLiteral(" >\t")
        << 0 << 1 << false;
    QTest::newRow("crlf") << QStringLiteral(">\t") << QStringLiteral(">\t") << 0 << 1 << true;
    QTest::newRow("space-tab-gap") << QStringLiteral("> \t") << QStringLiteral("> \t")
        << 0 << 1 << false;
    QTest::newRow("space-tab-opener-tab-body") << QStringLiteral("> \t") << QStringLiteral(">\t")
        << 0 << 1 << false;
    QTest::newRow("space-tab-opener-spaces-body") << QStringLiteral("> \t")
        << QStringLiteral(">   ") << 0 << 1 << false;
    QTest::newRow("leading-space-gap") << QStringLiteral(" > \t") << QStringLiteral(" > \t")
        << 0 << 1 << false;
    QTest::newRow("compact-nested-gap") << QStringLiteral(">> \t") << QStringLiteral(">> \t")
        << 0 << 2 << false;
    QTest::newRow("between-quotes-gap") << QStringLiteral("> \t> ") << QStringLiteral("> \t> ")
        << 0 << 2 << false;
    QTest::newRow("gap-crlf") << QStringLiteral("> \t") << QStringLiteral("> \t")
        << 0 << 1 << true;
}

void MermaidFenceTests::tabbedQuote()
{
    QFETCH(QString, prefix);
    QFETCH(QString, continuation);
    QFETCH(int, padding);
    QFETCH(int, depth);
    QFETCH(bool, crlf);
    const QString payload =
        QStringLiteral("flowchart LR\n%% literal\t>\n A[Кириллица] --> B  \n");
    QString source = "BeforeMarker\n\n" + prefix + "~~~~mermaid\n";
    QString body;
    const auto lines = payload.split(QLatin1Char('\n'));
    for (qsizetype i = 0; i + 1 < lines.size(); ++i) {
        source += continuation + lines.at(i) + QLatin1Char('\n');
        body += QString(padding, QLatin1Char(' ')) + lines.at(i) + QLatin1Char('\n');
    }
    source += continuation + "~~~~~\n\nAfterMarker\n";
    if (crlf) {
        source.replace("\n", "\r\n");
    }
    QTextDocument original;
    original.setMarkdown(source, QTextDocument::MarkdownDialectGitHub);
    bool qtFence = false;
    for (auto block = original.begin(); block.isValid(); block = block.next()) {
        qtFence |= block.blockFormat().stringProperty(QTextFormat::BlockCodeLanguage) == "mermaid";
    }
    QVERIFY(qtFence);
    if (QStandardPaths::findExecutable(QStringLiteral("pandoc")).isEmpty()) {
        QSKIP("Pandoc is required for a real GFM tab comparison");
    }
    QString nativeBody;
    QStringList path;
    for (int i = 0; i < depth; ++i) {
        path.append(QStringLiteral("BlockQuote"));
    }
    path.append(QStringLiteral("found"));
    QCOMPARE(containerPath(pandoc(source), QStringLiteral("CodeBlock"), &nativeBody), path);
    // Pandoc expands tabs in literal code too; the renderer keeps those bytes.
    QString pandocBody = body.left(body.size() - 1);
    int column = 0;
    for (const auto character : continuation) {
        column += character == QLatin1Char('\t') ? 4 - column % 4 : 1;
    }
    const int literalWidth = 4 - (column + QStringLiteral("%% literal").size()) % 4;
    const QString literalPadding(literalWidth, QLatin1Char(' '));
    pandocBody.replace(QStringLiteral("literal\t>"),
                       QStringLiteral("literal") + literalPadding + ">");
    QCOMPARE(nativeBody, pandocBody);
    const auto blocks = MarkdownFences::parse(source);
    QCOMPARE(blocks.size(), 1);
    const auto& fence = blocks.first();
    QVERIFY(fence.closed);
    QCOMPARE(fence.source, body);
    QCOMPARE(fence.prefix, prefix);
    QCOMPARE(fence.continuationPrefix, prefix);
    QCOMPARE(source.mid(fence.infoStart, fence.infoEnd - fence.infoStart),
             QStringLiteral("mermaid"));
    QVERIFY(source.mid(fence.start, fence.end - fence.start).startsWith(prefix + "~~~~mermaid"));
    QVERIFY(source.mid(fence.end).contains("AfterMarker"));
    QTemporaryDir directory;
    const QString capture = directory.filePath(QStringLiteral("preview-input.txt"));
    Environment input("MDGUI_TEST_MERMAID_INPUT", capture.toUtf8());
    PreviewRequest request;
    request.source = source;
    request.width = 520;
    request.mermaidProgram = QStringLiteral(MDGUI_FAKE_MERMAID);
    const auto document = preparePreview(request, [] { return false; });
    QVERIFY(document);
    QCOMPARE(images(document.get()), 1);
    QCOMPARE(read(capture), body.toUtf8());
    QCOMPARE(request.source, source);
    QVERIFY(document->toPlainText().endsWith("AfterMarker"));
    for (bool vector : {false, true}) {
        const QString exportCapture =
            directory.filePath(vector ? "svg-input.txt" : "png-input.txt");
        qputenv("MDGUI_TEST_MERMAID_INPUT", exportCapture.toUtf8());
        ExportPreparation worker(source, directory.path(), vector,
                                 QStringLiteral(MDGUI_FAKE_MERMAID), {});
        QSignalSpy finished(&worker, &QThread::finished);
        worker.start();
        QVERIFY(!finished.isEmpty() || finished.wait(15000));
        worker.wait();
        QVERIFY2(worker.result.error.isEmpty(), qPrintable(worker.result.error));
        QCOMPARE(read(exportCapture), body.toUtf8());
        const auto converted = pandoc(worker.result.markdown);
        QCOMPARE(containerPath(converted, QStringLiteral("Image")), path);
        QCOMPARE(containerPath(converted, QStringLiteral("Emph")), path);
        QVERIFY(containerPath(converted, QStringLiteral("CodeBlock")).isEmpty());
        QVERIFY(worker.result.markdown.startsWith("BeforeMarker"));
        QVERIFY(worker.result.markdown.endsWith(crlf ? "AfterMarker\r\n" : "AfterMarker\n"));
    }
}

void MermaidFenceTests::tabbedQuoteBoundaries()
{
    const QString literal = QStringLiteral("````text\n>\t```mermaid\n>\tliteral\n````\n");
    const auto blocks = MarkdownFences::parse(literal);
    QCOMPARE(blocks.size(), 1);
    QCOMPARE(blocks.first().language, QStringLiteral("text"));
    QVERIFY(blocks.first().source.contains(QStringLiteral(">\t```mermaid")));
    const QString extraQuote = QStringLiteral("> ~~~~text\n> >\tliteral\n> ~~~~\n");
    const auto extra = MarkdownFences::parse(extraQuote);
    QCOMPARE(extra.size(), 1);
    QVERIFY(extra.first().closed);
    QCOMPARE(extra.first().source, QStringLiteral(">\tliteral\n"));
    const QString indented = QStringLiteral("\t~~~mermaid\n\tliteral\n\t~~~\n");
    QVERIFY(MarkdownFences::parse(indented).isEmpty());
    const QString quoteIndented = QStringLiteral(">\t  ~~~mermaid\n>\t  literal\n>\t  ~~~\n");
    QVERIFY(MarkdownFences::parse(quoteIndented).isEmpty());
    QTemporaryDir directory;
    const QString capture = directory.filePath(QStringLiteral("input.txt"));
    Environment input("MDGUI_TEST_MERMAID_INPUT", capture.toUtf8());
    PreviewRequest request;
    request.width = 520;
    request.mermaidProgram = QStringLiteral(MDGUI_FAKE_MERMAID);
    for (const auto& source : {literal, extraQuote, indented, quoteIndented}) {
        request.source = source;
        const auto document = preparePreview(request, [] { return false; });
        QVERIFY(document);
        QCOMPARE(images(document.get()), 0);
        QVERIFY(!QFile::exists(capture));
    }
    for (bool closed : {false, true}) {
        const QString source = QStringLiteral(">\t```mermaid\n")
            + (closed ? QStringLiteral(">\t```\n") : QStringLiteral("\nOutsideMarker\n"));
        const auto empty = MarkdownFences::parse(source);
        QCOMPARE(empty.size(), 1);
        QCOMPARE(empty.first().closed, closed);
        QVERIFY(empty.first().source.trimmed().isEmpty());
        request.source = source;
        const auto document = preparePreview(request, [] { return false; });
        QVERIFY(document);
        QCOMPARE(images(document.get()), 0);
        QCOMPARE(document->toPlainText().count(diagnostic(closed)), 1);
        QVERIFY(!QFile::exists(capture));
    }
}

void MermaidFenceTests::spacedQuoteBoundaries()
{
    const QString literal = QStringLiteral("> ~~~~text\n> \tliteral\n> ~~~~\n");
    const auto code = MarkdownFences::parse(literal);
    QCOMPARE(code.size(), 1);
    QVERIFY(code.first().closed);
    QCOMPARE(code.first().source, QStringLiteral("\tliteral\n"));
    const QString margin = QStringLiteral("> \t~~~~text\n> \t\tliteral\n> \t~~~~\n");
    const auto trimmed = MarkdownFences::parse(margin);
    QCOMPARE(trimmed.size(), 1);
    QVERIFY(trimmed.first().closed);
    QCOMPARE(trimmed.first().source, QStringLiteral("\tliteral\n"));
    const QString extra = QStringLiteral("> \t~~~~text\n> \t> \tliteral\n> \t~~~~\n");
    const auto quoted = MarkdownFences::parse(extra);
    QCOMPARE(quoted.size(), 1);
    QCOMPARE(quoted.first().source, QStringLiteral("> \tliteral\n"));
    const QString indented = QStringLiteral(
        "> > \t~~~mermaid\n> > \tliteral\n> > \t~~~\n");
    QVERIFY(MarkdownFences::parse(indented).isEmpty());
    const QString shortClose = QStringLiteral("> ~~~~text\n> \t~~~\n> ~~~~\n");
    const auto shortBlock = MarkdownFences::parse(shortClose);
    QCOMPARE(shortBlock.size(), 1);
    QVERIFY(shortBlock.first().closed);
    QCOMPARE(shortBlock.first().source, QStringLiteral("\t~~~\n"));
    const QString wrongClose = QStringLiteral("> ~~~~text\n> \t````\n> ~~~~\n");
    const auto wrongBlock = MarkdownFences::parse(wrongClose);
    QCOMPARE(wrongBlock.size(), 1);
    QVERIFY(wrongBlock.first().closed);
    QCOMPARE(wrongBlock.first().source, QStringLiteral("\t````\n"));
    const QString wideClose = QStringLiteral("> > ~~~~text\n> > \t~~~~\n> > ~~~~\n");
    const auto wideBlock = MarkdownFences::parse(wideClose);
    QCOMPARE(wideBlock.size(), 1);
    QVERIFY(wideBlock.first().closed);
    QCOMPARE(wideBlock.first().source, QStringLiteral("\t~~~~\n"));
    QTemporaryDir directory;
    const QString capture = directory.filePath(QStringLiteral("input.txt"));
    Environment input("MDGUI_TEST_MERMAID_INPUT", capture.toUtf8());
    PreviewRequest request;
    request.width = 520;
    request.mermaidProgram = QStringLiteral(MDGUI_FAKE_MERMAID);
    const QStringList samples = {literal, margin, extra, indented,
                                 shortClose, wrongClose, wideClose};
    for (const auto& source : samples) {
        request.source = source;
        const auto document = preparePreview(request, [] { return false; });
        QVERIFY(document);
        QCOMPARE(images(document.get()), 0);
        QVERIFY(!QFile::exists(capture));
    }
    for (bool closed : {false, true}) {
        const QString source = QStringLiteral("> \t```mermaid\n")
            + (closed ? QStringLiteral("> \t```\n") : QStringLiteral("\nOutsideMarker\n"));
        const auto empty = MarkdownFences::parse(source);
        QCOMPARE(empty.size(), 1);
        QCOMPARE(empty.first().closed, closed);
        QVERIFY(empty.first().source.trimmed().isEmpty());
        request.source = source;
        const auto document = preparePreview(request, [] { return false; });
        QVERIFY(document);
        QCOMPARE(images(document.get()), 0);
        QCOMPARE(document->toPlainText().count(diagnostic(closed)), 1);
        QVERIFY(!QFile::exists(capture));
    }
}

void MermaidFenceTests::spacedQuoteClosing()
{
    const QString source = QStringLiteral(
        "> ~~~~mermaid\n> flowchart LR\n> A --> B\n> \t~~~~\n\nAfterMarker\n");
    const QString body = QStringLiteral("flowchart LR\nA --> B\n");
    const QStringList path = {QStringLiteral("BlockQuote"), QStringLiteral("found")};
    if (QStandardPaths::findExecutable(QStringLiteral("pandoc")).isEmpty()) {
        QSKIP("Pandoc is required for a real GFM closing comparison");
    }
    QString nativeBody;
    QCOMPARE(containerPath(pandoc(source), QStringLiteral("CodeBlock"), &nativeBody), path);
    QCOMPARE(nativeBody, body.left(body.size() - 1));
    const auto blocks = MarkdownFences::parse(source);
    QCOMPARE(blocks.size(), 1);
    QVERIFY(blocks.first().closed);
    QCOMPARE(blocks.first().source, body);
    QVERIFY(source.mid(blocks.first().end).startsWith("\nAfterMarker"));
    QTemporaryDir directory;
    const QString capture = directory.filePath(QStringLiteral("preview-input.txt"));
    Environment input("MDGUI_TEST_MERMAID_INPUT", capture.toUtf8());
    PreviewRequest request;
    request.source = source;
    request.width = 520;
    request.mermaidProgram = QStringLiteral(MDGUI_FAKE_MERMAID);
    const auto document = preparePreview(request, [] { return false; });
    QVERIFY(document);
    QCOMPARE(images(document.get()), 1);
    QCOMPARE(read(capture), body.toUtf8());
    QCOMPARE(request.source, source);
    QVERIFY(document->toPlainText().endsWith("AfterMarker"));
    for (bool vector : {false, true}) {
        const QString exportCapture =
            directory.filePath(vector ? "svg-input.txt" : "png-input.txt");
        qputenv("MDGUI_TEST_MERMAID_INPUT", exportCapture.toUtf8());
        ExportPreparation worker(source, directory.path(), vector,
                                 QStringLiteral(MDGUI_FAKE_MERMAID), {});
        QSignalSpy finished(&worker, &QThread::finished);
        worker.start();
        QVERIFY(!finished.isEmpty() || finished.wait(15000));
        worker.wait();
        QVERIFY2(worker.result.error.isEmpty(), qPrintable(worker.result.error));
        QCOMPARE(read(exportCapture), body.toUtf8());
        const auto converted = pandoc(worker.result.markdown);
        QCOMPARE(containerPath(converted, QStringLiteral("Image")), path);
        QCOMPARE(containerPath(converted, QStringLiteral("Emph")), path);
        QVERIFY(containerPath(converted, QStringLiteral("CodeBlock")).isEmpty());
        QVERIFY(worker.result.markdown.endsWith("AfterMarker\n"));
    }
}

void MermaidFenceTests::tabbedList_data()
{
    QTest::addColumn<QString>("prefix");
    QTest::addColumn<QString>("continuation");
    QTest::addColumn<int>("indent");
    QTest::addColumn<bool>("ordered");
    QTest::addColumn<bool>("crlf");
    QTest::newRow("minus-spaces") << QStringLiteral("-\t") << QStringLiteral("    ")
        << 4 << false << false;
    QTest::newRow("plus-tab") << QStringLiteral("+\t") << QStringLiteral("\t")
        << 4 << false << false;
    QTest::newRow("star-mixed") << QStringLiteral("*\t") << QStringLiteral("  \t")
        << 4 << false << false;
    QTest::newRow("ordered-period") << QStringLiteral("1.\t") << QStringLiteral("\t")
        << 4 << true << false;
    QTest::newRow("ordered-paren") << QStringLiteral("12)\t") << QStringLiteral("    ")
        << 4 << true << false;
    QTest::newRow("eight-columns") << QStringLiteral("123.\t") << QStringLiteral("\t\t")
        << 8 << true << false;
    QTest::newRow("eight-columns-mixed") << QStringLiteral("123)\t")
        << QStringLiteral("  \t    ") << 8 << true << false;
    QTest::newRow("crlf") << QStringLiteral("-\t") << QStringLiteral("\t")
        << 4 << false << true;
}

void MermaidFenceTests::tabbedList()
{
    QFETCH(QString, prefix);
    QFETCH(QString, continuation);
    QFETCH(int, indent);
    QFETCH(bool, ordered);
    QFETCH(bool, crlf);
    const QString body =
        QStringLiteral("flowchart LR\n%% literal\t>\n\t%% leading literal\n"
                       " A[Кириллица] --> B  \n");
    QString source = "BeforeMarker\n\n" + prefix + "~~~~mermaid\n";
    const auto lines = body.split(QLatin1Char('\n'));
    for (qsizetype i = 0; i + 1 < lines.size(); ++i) {
        source += continuation + lines.at(i) + QLatin1Char('\n');
    }
    source += continuation + "~~~~~\n\nAfterMarker\n";
    if (crlf) {
        source.replace("\n", "\r\n");
    }
    QTextDocument original;
    original.setMarkdown(source, QTextDocument::MarkdownDialectGitHub);
    bool qtFence = false;
    for (auto block = original.begin(); block.isValid(); block = block.next()) {
        qtFence |= block.blockFormat().stringProperty(QTextFormat::BlockCodeLanguage) == "mermaid";
    }
    QVERIFY(qtFence);
    if (QStandardPaths::findExecutable(QStringLiteral("pandoc")).isEmpty()) {
        QSKIP("Pandoc is required for a real GFM list comparison");
    }
    const QString container =
        ordered ? QStringLiteral("OrderedList") : QStringLiteral("BulletList");
    const QStringList path = {container, QStringLiteral("found")};
    QString nativeBody;
    QCOMPARE(containerPath(pandoc(source), QStringLiteral("CodeBlock"), &nativeBody), path);
    QString pandocBody = body.left(body.size() - 1);
    pandocBody.replace(QStringLiteral("literal\t>"), QStringLiteral("literal  >"));
    pandocBody.replace(QStringLiteral("\n\t%%"), QStringLiteral("\n    %%"));
    QCOMPARE(nativeBody, pandocBody);
    const auto blocks = MarkdownFences::parse(source);
    QCOMPARE(blocks.size(), 1);
    const auto& fence = blocks.first();
    QVERIFY(fence.closed);
    QCOMPARE(fence.source, body);
    QCOMPARE(fence.prefix, prefix);
    QCOMPARE(fence.continuationPrefix, QString(indent, QLatin1Char(' ')));
    QCOMPARE(source.mid(fence.infoStart, fence.infoEnd - fence.infoStart),
             QStringLiteral("mermaid"));
    QVERIFY(source.mid(fence.start, fence.end - fence.start).startsWith(prefix + "~~~~mermaid"));
    QVERIFY(source.mid(fence.end).contains("AfterMarker"));
    QTemporaryDir directory;
    const QString capture = directory.filePath(QStringLiteral("preview-input.txt"));
    Environment input("MDGUI_TEST_MERMAID_INPUT", capture.toUtf8());
    PreviewRequest request;
    request.source = source;
    request.width = 520;
    request.mermaidProgram = QStringLiteral(MDGUI_FAKE_MERMAID);
    const auto document = preparePreview(request, [] { return false; });
    QVERIFY(document);
    QCOMPARE(images(document.get()), 1);
    QCOMPARE(read(capture), body.toUtf8());
    QCOMPARE(request.source, source);
    QVERIFY(document->toPlainText().endsWith("AfterMarker"));
    for (bool vector : {false, true}) {
        const QString exportCapture =
            directory.filePath(vector ? "svg-input.txt" : "png-input.txt");
        qputenv("MDGUI_TEST_MERMAID_INPUT", exportCapture.toUtf8());
        ExportPreparation worker(source, directory.path(), vector,
                                 QStringLiteral(MDGUI_FAKE_MERMAID), {});
        QSignalSpy finished(&worker, &QThread::finished);
        worker.start();
        QVERIFY(!finished.isEmpty() || finished.wait(15000));
        worker.wait();
        QVERIFY2(worker.result.error.isEmpty(), qPrintable(worker.result.error));
        QCOMPARE(read(exportCapture), body.toUtf8());
        const auto converted = pandoc(worker.result.markdown);
        QCOMPARE(containerPath(converted, QStringLiteral("Image")), path);
        QCOMPARE(containerPath(converted, QStringLiteral("Emph")), path);
        QVERIFY(containerPath(converted, QStringLiteral("CodeBlock")).isEmpty());
        QVERIFY(worker.result.markdown.startsWith("BeforeMarker"));
        QVERIFY(worker.result.markdown.endsWith(crlf ? "AfterMarker\r\n" : "AfterMarker\n"));
    }
}

void MermaidFenceTests::tabbedListBoundaries()
{
    const QString literal = QStringLiteral("````text\n-\t~~~mermaid\n\tliteral\n````\n");
    const auto blocks = MarkdownFences::parse(literal);
    QCOMPARE(blocks.size(), 1);
    QCOMPARE(blocks.first().source, QStringLiteral("-\t~~~mermaid\n\tliteral\n"));
    const QString indented = QStringLiteral("\t-\t~~~mermaid\n\t\tliteral\n\t\t~~~\n");
    QVERIFY(MarkdownFences::parse(indented).isEmpty());
    const QString outside = QStringLiteral("-\t~~~mermaid\n\tflowchart LR\nOutsideMarker\n");
    const auto open = MarkdownFences::parse(outside);
    QCOMPARE(open.size(), 1);
    QVERIFY(!open.first().closed);
    QCOMPARE(open.first().source, QStringLiteral("flowchart LR\n"));
    QVERIFY(outside.mid(open.first().end).startsWith("OutsideMarker"));
    QTemporaryDir directory;
    const QString capture = directory.filePath(QStringLiteral("input.txt"));
    Environment input("MDGUI_TEST_MERMAID_INPUT", capture.toUtf8());
    PreviewRequest request;
    request.width = 520;
    request.mermaidProgram = QStringLiteral(MDGUI_FAKE_MERMAID);
    for (const auto& source : {literal, indented, outside}) {
        request.source = source;
        const auto document = preparePreview(request, [] { return false; });
        QVERIFY(document);
        QCOMPARE(images(document.get()), 0);
        QVERIFY(!QFile::exists(capture));
    }
    for (bool closed : {false, true}) {
        const QString source = QStringLiteral("-\t```mermaid\n")
            + (closed ? QStringLiteral("\t```\n") : QStringLiteral("\nOutsideMarker\n"));
        const auto empty = MarkdownFences::parse(source);
        QCOMPARE(empty.size(), 1);
        QCOMPARE(empty.first().closed, closed);
        QVERIFY(empty.first().source.trimmed().isEmpty());
        request.source = source;
        const auto document = preparePreview(request, [] { return false; });
        QVERIFY(document);
        QCOMPARE(images(document.get()), 0);
        QCOMPARE(document->toPlainText().count(diagnostic(closed)), 1);
        QVERIFY(!QFile::exists(capture));
    }
}

void MermaidFenceTests::quotedTabList_data()
{
    QTest::addColumn<QString>("prefix");
    QTest::addColumn<QString>("continuation");
    QTest::addColumn<QString>("canonical");
    QTest::addColumn<int>("depth");
    QTest::addColumn<bool>("ordered");
    QTest::addColumn<bool>("crlf");
    QTest::newRow("minus-spaces") << QStringLiteral("> -\t") << QStringLiteral(">   ")
        << QStringLiteral(">   ") << 1 << false << false;
    QTest::newRow("plus-tab") << QStringLiteral("> +\t") << QStringLiteral(">\t")
        << QStringLiteral(">   ") << 1 << false << false;
    QTest::newRow("star-mixed") << QStringLiteral("> *\t") << QStringLiteral("> \t")
        << QStringLiteral(">   ") << 1 << false << false;
    QTest::newRow("ordered-period") << QStringLiteral("> 1.\t") << QStringLiteral("> \t\t")
        << QStringLiteral(">       ") << 1 << true << false;
    QTest::newRow("ordered-paren") << QStringLiteral("> 12)\t") << QStringLiteral(">       ")
        << QStringLiteral(">       ") << 1 << true << false;
    QTest::newRow("two-quotes") << QStringLiteral("> > -\t") << QStringLiteral("> > \t")
        << QStringLiteral("> >     ") << 2 << false << false;
    QTest::newRow("compact-quotes") << QStringLiteral(">> -\t") << QStringLiteral(">> \t\t")
        << QStringLiteral(">>      ") << 2 << false << false;
    QTest::newRow("leading-space") << QStringLiteral(" > -\t") << QStringLiteral(" > \t\t")
        << QStringLiteral(" >      ") << 1 << false << false;
    QTest::newRow("crlf") << QStringLiteral("> +\t") << QStringLiteral("> \t")
        << QStringLiteral(">   ") << 1 << false << true;
    QTest::newRow("outer-tab-minus-tabs") << QStringLiteral(">\t-\t")
        << QStringLiteral(">\t\t") << QStringLiteral(">       ") << 1 << false << false;
    QTest::newRow("outer-tab-plus-space") << QStringLiteral(">\t+ ")
        << QStringLiteral(">     ") << QStringLiteral(">     ") << 1 << false << false;
    QTest::newRow("outer-mixed-star-tab") << QStringLiteral("> \t*\t")
        << QStringLiteral("> \t\t") << QStringLiteral(">       ") << 1 << false << false;
    QTest::newRow("outer-tab-ordered-period") << QStringLiteral(">\t1.\t")
        << QStringLiteral(">\t    ") << QStringLiteral(">       ") << 1 << true << false;
    QTest::newRow("outer-tab-ordered-paren") << QStringLiteral(">\t12)\t")
        << QStringLiteral(">       ") << QStringLiteral(">       ") << 1 << true << false;
    QTest::newRow("outer-tab-nested-quotes") << QStringLiteral(">\t> -\t")
        << QStringLiteral(">\t>\t") << QStringLiteral(">   >   ") << 2 << false << false;
    QTest::newRow("inner-tab-nested-quotes") << QStringLiteral("> >\t-\t")
        << QStringLiteral("> >\t\t") << QStringLiteral("> >     ") << 2 << false << false;
    QTest::newRow("outer-tab-leading-space") << QStringLiteral(" >\t-\t")
        << QStringLiteral(" >\t\t") << QStringLiteral(" >      ") << 1 << false << false;
    QTest::newRow("outer-tab-crlf") << QStringLiteral(">\t+\t")
        << QStringLiteral(">       ") << QStringLiteral(">       ") << 1 << false << true;
    QTest::newRow("outer-spaces-tab") << QStringLiteral(">  \t-\t")
        << QStringLiteral(">\t\t") << QStringLiteral(">       ") << 1 << false << false;
    QTest::newRow("both-quotes-tab-ordered") << QStringLiteral(">\t> \t1)\t")
        << QStringLiteral(">\t>\t\t") << QStringLiteral(">   >       ") << 2 << true << false;
}

void MermaidFenceTests::quotedTabList()
{
    QFETCH(QString, prefix);
    QFETCH(QString, continuation);
    QFETCH(QString, canonical);
    QFETCH(int, depth);
    QFETCH(bool, ordered);
    QFETCH(bool, crlf);
    const QString body = QStringLiteral("flowchart LR\n%% literal\t>\n\t%% leading literal\n"
                                        " A[Кириллица] --> B  \n");
    QString source = "BeforeMarker\n\n" + prefix + "~~~~mermaid\n";
    const auto lines = body.split(QLatin1Char('\n'));
    for (qsizetype i = 0; i + 1 < lines.size(); ++i) {
        source += continuation + lines.at(i) + QLatin1Char('\n');
    }
    source += continuation + "~~~~~\n\nAfterMarker\n";
    if (crlf) {
        source.replace("\n", "\r\n");
    }
    QTextDocument original;
    original.setMarkdown(source, QTextDocument::MarkdownDialectGitHub);
    bool qtFence = false;
    for (auto block = original.begin(); block.isValid(); block = block.next()) {
        qtFence |= block.blockFormat().stringProperty(QTextFormat::BlockCodeLanguage) == "mermaid";
    }
    QVERIFY(qtFence);
    if (QStandardPaths::findExecutable(QStringLiteral("pandoc")).isEmpty()) {
        QSKIP("Pandoc is required for a real GFM quoted list comparison");
    }
    QStringList path;
    for (int i = 0; i < depth; ++i) {
        path.append(QStringLiteral("BlockQuote"));
    }
    path.append(ordered ? QStringLiteral("OrderedList") : QStringLiteral("BulletList"));
    path.append(QStringLiteral("found"));
    QString nativeBody;
    QCOMPARE(containerPath(pandoc(source), QStringLiteral("CodeBlock"), &nativeBody), path);
    // Pandoc expands literal tabs at global columns before removing containers.
    // The renderer deliberately keeps the author's original tabs instead.
    QCOMPARE(nativeBody, expandedTabs(body.left(body.size() - 1), canonical.size()));
    const auto blocks = MarkdownFences::parse(source);
    QCOMPARE(blocks.size(), 1);
    const auto& fence = blocks.first();
    QVERIFY(fence.closed);
    QCOMPARE(fence.source, body);
    QCOMPARE(fence.prefix, prefix);
    QCOMPARE(fence.continuationPrefix, canonical);
    QCOMPARE(source.mid(fence.infoStart, fence.infoEnd - fence.infoStart),
             QStringLiteral("mermaid"));
    QVERIFY(source.mid(fence.start, fence.end - fence.start).startsWith(prefix + "~~~~mermaid"));
    QVERIFY(source.mid(fence.end).contains("AfterMarker"));
    QTemporaryDir directory;
    const QString capture = directory.filePath(QStringLiteral("preview-input.txt"));
    Environment input("MDGUI_TEST_MERMAID_INPUT", capture.toUtf8());
    PreviewRequest request;
    request.source = source;
    request.width = 520;
    request.mermaidProgram = QStringLiteral(MDGUI_FAKE_MERMAID);
    const auto document = preparePreview(request, [] { return false; });
    QVERIFY(document);
    QCOMPARE(images(document.get()), 1);
    QCOMPARE(read(capture), body.toUtf8());
    QCOMPARE(request.source, source);
    QVERIFY(document->toPlainText().endsWith("AfterMarker"));
    for (bool vector : {false, true}) {
        const QString exportCapture =
            directory.filePath(vector ? "svg-input.txt" : "png-input.txt");
        qputenv("MDGUI_TEST_MERMAID_INPUT", exportCapture.toUtf8());
        ExportPreparation worker(source, directory.path(), vector,
                                 QStringLiteral(MDGUI_FAKE_MERMAID), {});
        QSignalSpy finished(&worker, &QThread::finished);
        worker.start();
        QVERIFY(!finished.isEmpty() || finished.wait(15000));
        worker.wait();
        QVERIFY2(worker.result.error.isEmpty(), qPrintable(worker.result.error));
        QCOMPARE(read(exportCapture), body.toUtf8());
        const auto converted = pandoc(worker.result.markdown);
        QCOMPARE(containerPath(converted, QStringLiteral("Image")), path);
        QCOMPARE(containerPath(converted, QStringLiteral("Emph")), path);
        QVERIFY(containerPath(converted, QStringLiteral("CodeBlock")).isEmpty());
        QVERIFY(worker.result.markdown.contains(canonical + "*Диаграмма Mermaid 1*"));
        QVERIFY(worker.result.markdown.endsWith(crlf ? "AfterMarker\r\n" : "AfterMarker\n"));
    }
}

void MermaidFenceTests::quotedTabListBoundaries()
{
    const QString literal = QStringLiteral("~~~~text\n> -\t~~~mermaid\n>\tliteral\n~~~~\n");
    const auto code = MarkdownFences::parse(literal);
    QCOMPARE(code.size(), 1);
    QCOMPARE(code.first().source, QStringLiteral("> -\t~~~mermaid\n>\tliteral\n"));
    const QString indented = QStringLiteral(">     -\t~~~mermaid\n>       literal\n>       ~~~\n");
    QVERIFY(MarkdownFences::parse(indented).isEmpty());
    const QString extra = QStringLiteral("> -\t~~~text\n> \t> literal\n> \t~~~\n");
    const auto extraBlocks = MarkdownFences::parse(extra);
    QCOMPARE(extraBlocks.size(), 1);
    QVERIFY(extraBlocks.first().closed);
    QCOMPARE(extraBlocks.first().source, QStringLiteral("> literal\n"));
    const QString outside = QStringLiteral(
        "> 1.\t~~~mermaid\n> \t\tflowchart LR\n> OutsideMarker\n");
    const auto open = MarkdownFences::parse(outside);
    QCOMPARE(open.size(), 1);
    QVERIFY(!open.first().closed);
    QCOMPARE(open.first().source, QStringLiteral("flowchart LR\n"));
    QVERIFY(outside.mid(open.first().end).startsWith("> OutsideMarker"));
    QTemporaryDir directory;
    const QString capture = directory.filePath(QStringLiteral("input.txt"));
    Environment input("MDGUI_TEST_MERMAID_INPUT", capture.toUtf8());
    PreviewRequest request;
    request.width = 520;
    request.mermaidProgram = QStringLiteral(MDGUI_FAKE_MERMAID);
    for (const auto& source : {literal, indented, extra, outside}) {
        request.source = source;
        const auto document = preparePreview(request, [] { return false; });
        QVERIFY(document);
        QCOMPARE(images(document.get()), 0);
        QVERIFY(!QFile::exists(capture));
    }
    for (bool closed : {false, true}) {
        const QString source = QStringLiteral("> 1.\t```mermaid\n")
            + (closed ? QStringLiteral("> \t\t```\n") : QStringLiteral("\nOutsideMarker\n"));
        const auto empty = MarkdownFences::parse(source);
        QCOMPARE(empty.size(), 1);
        QCOMPARE(empty.first().closed, closed);
        QVERIFY(empty.first().source.trimmed().isEmpty());
        request.source = source;
        const auto document = preparePreview(request, [] { return false; });
        QVERIFY(document);
        QCOMPARE(images(document.get()), 0);
        QCOMPARE(document->toPlainText().count(diagnostic(closed)), 1);
        QVERIFY(!QFile::exists(capture));
    }
}

void MermaidFenceTests::outerTabListBoundaries()
{
    const QString literal = QStringLiteral("~~~~text\n>\t-\t~~~mermaid\n>\t\tliteral\n~~~~\n");
    const auto code = MarkdownFences::parse(literal);
    QCOMPARE(code.size(), 1);
    QCOMPARE(code.first().source, QStringLiteral(">\t-\t~~~mermaid\n>\t\tliteral\n"));
    const QString indented = QStringLiteral(
        ">\t    -\t~~~mermaid\n>\t       literal\n>\t       ~~~\n");
    QVERIFY(MarkdownFences::parse(indented).isEmpty());
    const QString padding = QStringLiteral(
        ">\t-\t   ~~~mermaid\n>\t\t  literal\n>\t\t  ~~~\n");
    QVERIFY(MarkdownFences::parse(padding).isEmpty());
    const QString extra = QStringLiteral(
        ">\t-\t~~~text\n>\t\t> literal\n>\t\t~~~\n");
    const auto extraBlocks = MarkdownFences::parse(extra);
    QCOMPARE(extraBlocks.size(), 1);
    QVERIFY(extraBlocks.first().closed);
    QCOMPARE(extraBlocks.first().source, QStringLiteral("> literal\n"));
    const QString outside = QStringLiteral(
        ">\t1.\t~~~mermaid\n>\t\tflowchart LR\n> OutsideMarker\n");
    const auto open = MarkdownFences::parse(outside);
    QCOMPARE(open.size(), 1);
    QVERIFY(!open.first().closed);
    QCOMPARE(open.first().source, QStringLiteral("flowchart LR\n"));
    QVERIFY(outside.mid(open.first().end).startsWith("> OutsideMarker"));
    const QString delimiters = QStringLiteral(
        ">\t-\t~~~~text\n>\t\t~~~\n>\t\t~~~~ tail\n>\t\t\t~~~~\n>\t\t~~~~\n");
    const auto closing = MarkdownFences::parse(delimiters);
    QCOMPARE(closing.size(), 1);
    QVERIFY(closing.first().closed);
    QCOMPARE(closing.first().source, QStringLiteral("~~~\n~~~~ tail\n\t~~~~\n"));
    QTemporaryDir directory;
    const QString capture = directory.filePath(QStringLiteral("input.txt"));
    Environment input("MDGUI_TEST_MERMAID_INPUT", capture.toUtf8());
    PreviewRequest request;
    request.width = 520;
    request.mermaidProgram = QStringLiteral(MDGUI_FAKE_MERMAID);
    for (const auto& source : {literal, indented, padding, extra, outside, delimiters}) {
        request.source = source;
        const auto document = preparePreview(request, [] { return false; });
        QVERIFY(document);
        QCOMPARE(images(document.get()), 0);
        QVERIFY(!QFile::exists(capture));
        QCOMPARE(request.source, source);
        for (const bool vector : {false, true}) {
            DiagramOptions options;
            options.keepSourceOnError = true;
            ExportPreparation worker(source, directory.path(), vector,
                                     QStringLiteral(MDGUI_FAKE_MERMAID), options);
            QSignalSpy finished(&worker, &QThread::finished);
            worker.start();
            QVERIFY(!finished.isEmpty() || finished.wait(15000));
            worker.wait();
            QVERIFY2(worker.result.error.isEmpty(), qPrintable(worker.result.error));
            QCOMPARE(worker.result.markdown, source);
            QVERIFY(!QFile::exists(capture));
        }
    }
    for (const bool closed : {false, true}) {
        const QString source = QStringLiteral(">\t1.\t```mermaid\n>\t\t  \t\n")
            + (closed ? QStringLiteral(">\t\t```\n") : QStringLiteral("\nOutsideMarker\n"));
        const auto empty = MarkdownFences::parse(source);
        QCOMPARE(empty.size(), 1);
        QCOMPARE(empty.first().closed, closed);
        QVERIFY(empty.first().source.trimmed().isEmpty());
        request.source = source;
        const auto document = preparePreview(request, [] { return false; });
        QVERIFY(document);
        QCOMPARE(images(document.get()), 0);
        QCOMPARE(document->toPlainText().count(diagnostic(closed)), 1);
        QVERIFY(!QFile::exists(capture));
        for (const bool keep : {false, true}) {
            DiagramOptions options;
            options.keepSourceOnError = keep;
            ExportPreparation worker(source, directory.path(), true,
                                     QStringLiteral(MDGUI_FAKE_MERMAID), options);
            QSignalSpy finished(&worker, &QThread::finished);
            worker.start();
            QVERIFY(!finished.isEmpty() || finished.wait(15000));
            worker.wait();
            if (keep) {
                QVERIFY(worker.result.error.isEmpty());
                QCOMPARE(worker.result.markdown, source);
                QCOMPARE(worker.result.warnings.size(), 1);
            } else {
                QVERIFY(worker.result.error.contains(diagnostic(closed)));
            }
            QVERIFY(!QFile::exists(capture));
        }
    }
}

void MermaidFenceTests::excessiveListPadding()
{
    if (QStandardPaths::findExecutable(QStringLiteral("pandoc")).isEmpty()) {
        QSKIP("Pandoc is required to compare indented list code");
    }
    const QString root = QStringLiteral(
        "-\t   ~~~~mermaid\n      flowchart LR\n      ~~~~\n");
    const QString quote = QStringLiteral(
        "> 1.\t   ~~~~mermaid\n>          flowchart LR\n>          ~~~~\n");
    QTemporaryDir dir;
    const QString capture = dir.filePath(QStringLiteral("input.txt"));
    Environment input("MDGUI_TEST_MERMAID_INPUT", capture.toUtf8());
    for (const auto& source : {root, quote}) {
        QString nativeBody;
        QVERIFY(!containerPath(pandoc(source), QStringLiteral("CodeBlock"), &nativeBody).isEmpty());
        QVERIFY(nativeBody.contains("~~~~mermaid"));
        QVERIFY(MarkdownFences::parse(source).isEmpty());
        PreviewRequest request;
        request.source = source;
        request.width = 520;
        request.mermaidProgram = QStringLiteral(MDGUI_FAKE_MERMAID);
        const auto document = preparePreview(request, [] { return false; });
        QVERIFY(document);
        QCOMPARE(images(document.get()), 0);
        QVERIFY(document->toPlainText().contains("~~~~mermaid"));
        QVERIFY(!QFile::exists(capture));
        ExportPreparation worker(source, dir.path(), true,
                                 QStringLiteral(MDGUI_FAKE_MERMAID), {});
        QSignalSpy finished(&worker, &QThread::finished);
        worker.start();
        QVERIFY(!finished.isEmpty() || finished.wait(15000));
        worker.wait();
        QVERIFY2(worker.result.error.isEmpty(), qPrintable(worker.result.error));
        QCOMPARE(worker.result.markdown, source);
        QVERIFY(!QFile::exists(capture));
    }
    const QString valid = QStringLiteral("-\t ~~~~mermaid\n     flowchart LR\n     ~~~~\n");
    const auto blocks = MarkdownFences::parse(valid);
    QCOMPARE(blocks.size(), 1);
    QVERIFY(blocks.first().closed);
    QCOMPARE(blocks.first().source, QStringLiteral("flowchart LR\n"));
    QString body;
    QVERIFY(!containerPath(pandoc(valid), QStringLiteral("CodeBlock"), &body).isEmpty());
    QCOMPARE(body, QStringLiteral("flowchart LR"));
}

void MermaidFenceTests::spaceListPadding_data()
{
    QTest::addColumn<bool>("quoted");
    QTest::addColumn<int>("padding");
    QTest::newRow("root-five") << false << 5;
    QTest::newRow("quote-five") << true << 5;
    QTest::newRow("root-eight") << false << 8;
    QTest::newRow("quote-eight") << true << 8;
}

void MermaidFenceTests::spaceListPadding()
{
    QFETCH(bool, quoted);
    QFETCH(int, padding);
    if (QStandardPaths::findExecutable(QStringLiteral("pandoc")).isEmpty()) {
        QSKIP("Pandoc is required to compare indented list code");
    }
    const QString prefix = quoted ? QStringLiteral("> ") : QString();
    const QString marker = quoted ? QStringLiteral("1.") : QStringLiteral("-");
    const auto example = [&](int spaces) {
        const QString indent(marker.size() + spaces, QLatin1Char(' '));
        return prefix + marker + QString(spaces, QLatin1Char(' ')) + "~~~~mermaid\n"
            + prefix + indent + "flowchart LR\n" + prefix + indent + "~~~~\n";
    };
    const QString source = example(padding);
    QString nativeBody;
    QVERIFY(!containerPath(pandoc(source), QStringLiteral("CodeBlock"), &nativeBody).isEmpty());
    QVERIFY(nativeBody.contains("~~~~mermaid"));
    QTextDocument original;
    original.setMarkdown(source, QTextDocument::MarkdownDialectGitHub);
    QVERIFY(original.toPlainText().contains("~~~~mermaid"));
    QVERIFY(MarkdownFences::parse(source).isEmpty());
    QTemporaryDir dir;
    const QString capture = dir.filePath(QStringLiteral("input.txt"));
    Environment input("MDGUI_TEST_MERMAID_INPUT", capture.toUtf8());
    PreviewRequest request;
    request.source = source;
    request.width = 520;
    request.mermaidProgram = QStringLiteral(MDGUI_FAKE_MERMAID);
    const auto document = preparePreview(request, [] { return false; });
    QVERIFY(document);
    QCOMPARE(images(document.get()), 0);
    QVERIFY(document->toPlainText().contains("~~~~mermaid"));
    for (const bool vector : {false, true}) {
        ExportPreparation worker(source, dir.path(), vector,
                                 QStringLiteral(MDGUI_FAKE_MERMAID), {});
        QSignalSpy finished(&worker, &QThread::finished);
        worker.start();
        QVERIFY(!finished.isEmpty() || finished.wait(15000));
        worker.wait();
        QVERIFY2(worker.result.error.isEmpty(), qPrintable(worker.result.error));
        QCOMPARE(worker.result.markdown, source);
    }
    QVERIFY(!QFile::exists(capture));
    const QString valid = example(4);
    const auto blocks = MarkdownFences::parse(valid);
    QCOMPARE(blocks.size(), 1);
    QVERIFY(blocks.first().closed);
    QCOMPARE(blocks.first().source, QStringLiteral("flowchart LR\n"));
    QString body;
    QVERIFY(!containerPath(pandoc(valid), QStringLiteral("CodeBlock"), &body).isEmpty());
    QCOMPARE(body, QStringLiteral("flowchart LR"));
}

QTEST_MAIN(MermaidFenceTests)
#include "mermaid_fence_tests.moc"
