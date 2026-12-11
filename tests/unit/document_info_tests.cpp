#include "app/main_window.h"
#include "document/document_session.h"
#include "document/document_statistics.h"
#include "editor/markdown_editor.h"
#include "mdgui_version.h"
#include "mdgui_build_id.h"

#include <QAction>
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QPointer>
#include <QScopeGuard>
#include <QSettings>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QTest>
#include <QTextDocument>

namespace {
bool write(const QString& path, const QByteArray& bytes)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly | QIODevice::NewOnly)
        && file.write(bytes) == bytes.size();
}

QString labelText(qsizetype words, qsizetype characters, qsizetype lines)
{
    return QStringLiteral("Слов: %1 · Символов: %2 · Строк: %3")
        .arg(words).arg(characters).arg(lines);
}
} // namespace

class DocumentInfoTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void statistics_data();
    void statistics();
    void largeDocument();
    void lifecycle();
    void about();
    void appearance_data();
    void appearance();
};

void DocumentInfoTests::initTestCase()
{
    QCoreApplication::setApplicationVersion(QStringLiteral(MDGUI_VERSION));
}

void DocumentInfoTests::statistics_data()
{
    QTest::addColumn<QString>("source");
    QTest::addColumn<int>("words");
    QTest::addColumn<int>("characters");
    QTest::addColumn<int>("lines");
    QTest::newRow("empty") << QString() << 0 << 0 << 1;
    QTest::newRow("whitespace") << QString(" \t\n\n") << 0 << 4 << 3;
    QTest::newRow("cyrillic") << QString("Привет, мир!") << 2 << 12 << 1;
    QTest::newRow("markdown-source") << QString("# Title\n\n**one** `2`") << 3 << 20 << 3;
    QTest::newRow("combining-mark") << QString("e\u0301 42") << 2 << 5 << 1;
    QTest::newRow("hyphen") << QString("foo-bar") << 2 << 7 << 1;
    QTest::newRow("non-bmp") << QString::fromUtf8("😀 𐐀猫") << 1 << 4 << 1;
    QTest::newRow("isolated-mark") << QString("!\u0301?") << 0 << 3 << 1;
    QTest::newRow("nbsp") << QString("one\u00a0two") << 2 << 7 << 1;
    QTest::newRow("trailing-line") << QString("one\n") << 1 << 4 << 2;
}

void DocumentInfoTests::statistics()
{
    QFETCH(QString, source);
    QFETCH(int, words);
    QFETCH(int, characters);
    QFETCH(int, lines);
    const auto result = DocumentStatistics::fromText(source);
    QCOMPARE(result.words, words);
    QCOMPARE(result.characters, characters);
    QCOMPARE(result.lines, lines);
}

void DocumentInfoTests::largeDocument()
{
    const QString text = QStringLiteral("one два\n").repeated(100000);
    const auto result = DocumentStatistics::fromText(text);
    QCOMPARE(result.words, 200000);
    QCOMPARE(result.characters, 800000);
    QCOMPARE(result.lines, 100001);
}

void DocumentInfoTests::lifecycle()
{
    QTemporaryDir dir;
    QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
    settings.setValue("window/mode", 0);
    MainWindow window(settings);
    auto* label = window.findChild<QLabel*>("documentStatistics");
    QVERIFY(label);
    QCOMPARE(label->text(), labelText(0, 0, 1));
    QVERIFY(!label->toolTip().isEmpty());
    const QString first = dir.filePath("Первый.md");
    const QString second = dir.filePath("empty.md");
    QVERIFY(write(first, QByteArray::fromHex("efbbbf") + QString("один\r\nдва\r\n").toUtf8()));
    QVERIFY(write(second, {}));
    QVERIFY(window.openDocument(first));
    QCOMPARE(label->text(), labelText(2, 9, 3));
    QVERIFY(!window.session()->isModified());
    window.editor()->moveCursor(QTextCursor::End);
    window.editor()->insertPlainText("три");
    QTRY_COMPARE(label->text(), labelText(3, 12, 3));
    window.editor()->undo();
    QTRY_COMPARE(label->text(), labelText(2, 9, 3));
    window.editor()->redo();
    QTRY_COMPARE(label->text(), labelText(3, 12, 3));
    window.editor()->selectAll();
    QCOMPARE(label->text(), labelText(3, 12, 3));
    for (const auto mode : {MainWindow::DisplayMode::Editor, MainWindow::DisplayMode::Preview,
                            MainWindow::DisplayMode::Split}) {
        window.setDisplayMode(mode);
        QCOMPARE(label->text(), labelText(3, 12, 3));
    }
    QVERIFY(!window.openDocument(dir.filePath("missing.md")));
    QCOMPARE(label->text(), labelText(3, 12, 3));
    QCOMPARE(window.session()->saveFile(), DocumentSession::SaveResult::Saved);
    QVERIFY(window.closeDocument());
    QCOMPARE(label->text(), labelText(0, 0, 1));
    QVERIFY(window.openDocument(second));
    QCOMPARE(label->text(), labelText(0, 0, 1));
    // A pending update must not resurrect the statistics of the previous file.
    window.editor()->insertPlainText("outdated words");
    QVERIFY(window.openDocument(first));
    QTest::qWait(300);
    QCOMPARE(label->text(), labelText(3, 12, 3));
    window.statusBar()->showMessage("test notification");
    QVERIFY(!label->isHidden());
    QVERIFY(!window.session()->isModified());
}

void DocumentInfoTests::about()
{
    const QString previousVersion = QCoreApplication::applicationVersion();
    const auto restore = qScopeGuard([&] { QCoreApplication::setApplicationVersion(previousVersion); });
    const QString version = QStringLiteral(MDGUI_VERSION) + QStringLiteral("<test>");
    QCoreApplication::setApplicationVersion(version);
    QTemporaryDir dir;
    QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
    MainWindow window(settings);
    window.editor()->insertPlainText("unsaved **text**");
    auto* menu = window.findChild<QMenu*>("helpMenu");
    auto* action = window.findChild<QAction*>("aboutAction");
    QVERIFY(menu && action);
    QVERIFY(menu->actions().contains(action));
    QCOMPARE(action->menuRole(), QAction::AboutRole);
    action->trigger();
    QPointer<QMessageBox> dialog = window.findChild<QMessageBox*>("aboutDialog");
    QVERIFY(dialog);
    QVERIFY(dialog->isVisible());
    QCOMPARE(dialog->textFormat(), Qt::RichText);
    QVERIFY(dialog->text().contains(QStringLiteral("Версия приложения:")));
    QVERIFY(dialog->text().contains(version.toHtmlEscaped()));
    QVERIFY(dialog->text().contains(QStringLiteral(MDGUI_BUILD_ID)));
    QVERIFY(!dialog->text().contains(version));
    QVERIFY(dialog->text().contains(QString::fromLatin1(qVersion())));
    QVERIFY(dialog->text().contains("https://gitflic.ru/project/egbobryshev/mdgui"));
    action->trigger();
    QCOMPARE(window.findChildren<QMessageBox*>("aboutDialog").size(), 1);
    dialog->accept();
    QTRY_VERIFY(dialog.isNull());
    action->trigger();
    dialog = window.findChild<QMessageBox*>("aboutDialog");
    QVERIFY(dialog);
    dialog->reject();
    QTRY_VERIFY(dialog.isNull());
    QCOMPARE(window.session()->sourceText(), QString("unsaved **text**"));
    QVERIFY(window.session()->isModified());
    QVERIFY(window.session()->document()->isUndoAvailable());
}

void DocumentInfoTests::appearance_data()
{
    QTest::addColumn<QString>("theme");
    for (const char* theme : {"system", "light", "dark", "acid"}) {
        QTest::newRow(theme) << QString::fromLatin1(theme);
    }
}

void DocumentInfoTests::appearance()
{
    QFETCH(QString, theme);
    QTemporaryDir dir;
    QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
    settings.setValue("interface/theme", theme);
    MainWindow window(settings);
    window.show();
    window.editor()->insertPlainText("# Статистика\n\nПример Markdown.");
    auto* label = window.findChild<QLabel*>("documentStatistics");
    QVERIFY(label);
    QTRY_COMPARE(label->text(), labelText(3, 30, 3));
    QTest::qWait(40);
    QVERIFY(label->isVisible());
    QVERIFY(label->width() >= label->sizeHint().width());
    QVERIFY(window.statusBar()->contentsRect().contains(label->geometry()));
    const QString output = qEnvironmentVariable("MDGUI_UI_ARTIFACT_DIR");
    if (!output.isEmpty()) {
        QVERIFY(QDir().mkpath(output));
        QVERIFY(window.grab().save(output + "/document-info-" + theme + ".png"));
    }
    window.findChild<QAction*>("aboutAction")->trigger();
    auto* dialog = window.findChild<QMessageBox*>("aboutDialog");
    QVERIFY(dialog);
    QVERIFY(dialog->text().contains(QStringLiteral(MDGUI_VERSION)));
    QTest::qWait(40);
    QVERIFY(dialog->isVisible());
    if (!output.isEmpty()) {
        QVERIFY(dialog->grab().save(output + "/about-" + theme + ".png"));
    }
    dialog->accept();
}

QTEST_MAIN(DocumentInfoTests)
#include "document_info_tests.moc"
