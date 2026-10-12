#include "app/main_window.h"
#include "document/document_session.h"
#include "document/markdown_fences.h"
#include "editor/markdown_editor.h"
#include "export/export_service.h"
#include "preview/markdown_preview.h"
#include "preview/preview_worker.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSettings>
#include <QSignalSpy>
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
} // namespace

class MermaidFenceTests : public QObject {
    Q_OBJECT
private slots:
    void init();
    void preview_data();
    void preview();
    void neighbours();
    void editing();
    void exportPolicy_data();
    void exportPolicy();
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

void MermaidFenceTests::editing()
{
    Environment renderer("MDGUI_MERMAID_RENDERER", QByteArray(MDGUI_FAKE_MERMAID));
    Environment input("MDGUI_TEST_MERMAID_INPUT", {});
    QTemporaryDir directory;
    QSettings settings(directory.filePath(QStringLiteral("settings.ini")), QSettings::IniFormat);
    MainWindow window(settings);
    window.setDisplayMode(MainWindow::DisplayMode::Split);
    const QString opening = QStringLiteral("```mermaid\n");
    const QString closing = QStringLiteral("```\n");
    const QString body = QStringLiteral("flowchart LR\nA[Исходник] --> B\n");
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

QTEST_MAIN(MermaidFenceTests)
#include "mermaid_fence_tests.moc"
