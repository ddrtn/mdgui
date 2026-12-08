#include "app/interface_theme.h"
#include "app/main_window.h"
#include "app/action_icons.h"
#include "document/document_session.h"
#include "editor/markdown_editor.h"
#include "preview/markdown_preview.h"

#include <QAction>
#include <QApplication>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QScopeGuard>
#include <QSettings>
#include <QSignalSpy>
#include <QStyle>
#include <QTemporaryDir>
#include <QTest>
#include <QTextBlock>
#include <QTextLayout>
#include <QToolBar>
#include <QToolButton>
#include <QTreeView>
#include <cmath>

namespace {
double luminance(const QColor& color)
{
    const auto linear = [](double value) {
        return value <= 0.04045 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4);
    };
    return 0.2126 * linear(color.redF()) + 0.7152 * linear(color.greenF())
        + 0.0722 * linear(color.blueF());
}

double contrast(const QColor& foreground, const QColor& background)
{
    const double a = luminance(foreground);
    const double b = luminance(background);
    return (qMax(a, b) + 0.05) / (qMin(a, b) + 0.05);
}

QColor headingColor(QTextDocument* document)
{
    for (const auto& range : document->firstBlock().layout()->formats()) {
        if (range.format.foreground().style() != Qt::NoBrush) {
            return range.format.foreground().color();
        }
    }
    return {};
}

QByteArray read(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}
} // namespace

class ThemeTests : public QObject {
    Q_OBJECT

private slots:
    void cleanup();
    void savedTheme_data();
    void savedTheme();
    void switching();
    void liveChrome_data();
    void liveChrome();
    void systemPalette();
    void screenshots_data();
    void screenshots();
};

void ThemeTests::cleanup()
{
    InterfaceTheme::instance()->setTheme(InterfaceTheme::Theme::System);
    QCoreApplication::processEvents();
}

void ThemeTests::savedTheme_data()
{
    QTest::addColumn<QString>("saved");
    QTest::addColumn<QString>("expected");
    QTest::newRow("default") << QString() << QString("system");
    for (const char* id : {"system", "light", "dark", "acid"}) {
        QTest::newRow(id) << QString::fromLatin1(id) << QString::fromLatin1(id);
    }
    QTest::newRow("unknown") << QString("damaged") << QString("system");
    QTest::newRow("wrong-type") << QString("42") << QString("system");
}

void ThemeTests::savedTheme()
{
    QFETCH(QString, saved);
    QFETCH(QString, expected);
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath("settings.ini");
    {
        QSettings settings(path, QSettings::IniFormat);
        if (!saved.isNull()) {
            settings.setValue("interface/theme", saved);
        }
    }
    QSettings settings(path, QSettings::IniFormat);
    MainWindow window(settings);
    auto* menu = window.findChild<QMenu*>("themeMenu");
    QVERIFY(menu);
    QCOMPARE(menu->actions().size(), 4);
    int checked = 0;
    for (auto* action : menu->actions()) {
        QVERIFY(action->isCheckable());
        QVERIFY(!action->icon().isNull());
        QVERIFY(!action->icon().pixmap(24, 24).isNull());
        QVERIFY(action->isIconVisibleInMenu());
        QVERIFY(!action->toolTip().isEmpty());
        if (action->isChecked()) {
            ++checked;
            QCOMPARE(action->objectName(), QString("themeAction_%1").arg(expected));
        }
    }
    QCOMPARE(checked, 1);
    QCOMPARE(InterfaceTheme::id(InterfaceTheme::instance()->theme()), expected);
}

void ThemeTests::switching()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString filePath = dir.filePath("sample.md");
    const QByteArray original = QByteArray::fromHex("efbbbf") + QByteArray(
        "# Markdown\r\n\r\n| A | B |\r\n| --- | --- |\r\n| 1 | 2 |\r\n\r\n"
        "```cpp\r\nint value = 42;\r\n```\r\n");
    {
        QFile file(filePath);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::NewOnly));
        QCOMPARE(file.write(original), original.size());
    }
    QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
    settings.setValue("export/diagrams/dark", false);
    MainWindow window(settings);
    QVERIFY(window.openWorkspace(dir.path()));
    QVERIFY(window.openDocument(filePath));
    window.show();
    window.editor()->moveCursor(QTextCursor::End);
    window.editor()->insertPlainText("\nИзменение");
    auto cursor = window.editor()->textCursor();
    cursor.setPosition(2);
    cursor.setPosition(6, QTextCursor::KeepAnchor);
    window.editor()->setTextCursor(cursor);
    const QString source = window.session()->sourceText();
    const auto* document = window.session()->document();
    auto* controller = InterfaceTheme::instance();
    QSignalSpy changes(controller, &InterfaceTheme::themeChanged);
    QColor lightHeading;
    for (const char* id : {"light", "dark", "acid", "light", "system"}) {
        auto* action = window.findChild<QAction*>(QString("themeAction_%1").arg(id));
        QVERIFY(action);
        action->trigger();
        QCoreApplication::processEvents();
        QVERIFY(action->isChecked());
        QCOMPARE(InterfaceTheme::id(controller->theme()), QString::fromLatin1(id));
        QCOMPARE(settings.value("interface/theme").toString(), QString::fromLatin1(id));
        QSettings restored(settings.fileName(), QSettings::IniFormat);
        QCOMPARE(restored.value("interface/theme").toString(), QString::fromLatin1(id));
        QVERIFY(restored.contains("export/diagrams/dark"));
        QVERIFY(!restored.value("export/diagrams/dark").toBool());
        QCOMPARE(window.session()->document(), document);
        QCOMPARE(window.session()->sourceText(), source);
        QCOMPARE(window.session()->filePath(), filePath);
        QVERIFY(window.session()->isModified());
        QVERIFY(document->isUndoAvailable());
        QCOMPARE(window.editor()->textCursor().anchor(), cursor.anchor());
        QCOMPARE(window.editor()->textCursor().position(), cursor.position());
        QCOMPARE(read(filePath), original);
        const QPalette palette = QApplication::palette();
        if (QString::fromLatin1(id) != "system") {
            for (const auto group : {QPalette::Active, QPalette::Inactive}) {
                for (const auto roles : {qMakePair(QPalette::Text, QPalette::Base),
                         qMakePair(QPalette::WindowText, QPalette::Window),
                         qMakePair(QPalette::ButtonText, QPalette::Button),
                         qMakePair(QPalette::HighlightedText, QPalette::Highlight),
                         qMakePair(QPalette::ToolTipText, QPalette::ToolTipBase)}) {
                    QVERIFY(contrast(palette.color(group, roles.first),
                                     palette.color(group, roles.second)) >= 4.5);
                }
            }
        }
        for (auto* widget : {static_cast<QWidget*>(window.editor()),
                 static_cast<QWidget*>(window.preview()),
                 static_cast<QWidget*>(window.findChild<QTreeView*>("workspaceTree"))}) {
            QVERIFY(widget);
            QCOMPARE(widget->palette().color(QPalette::Base), palette.color(QPalette::Base));
            QCOMPARE(widget->palette().color(QPalette::Text), palette.color(QPalette::Text));
        }
        QDialog dialog(&window);
        QLineEdit input(&dialog);
        QCOMPARE(input.palette().color(QPalette::Base), palette.color(QPalette::Base));
        const auto icon = actionIcon("save").pixmap(24, 24).toImage();
        QVERIFY(!icon.isNull());
        bool colored = false;
        for (int y = 0; y < icon.height(); ++y) {
            for (int x = 0; x < icon.width(); ++x) {
                if (icon.pixelColor(x, y).alpha() > 128) {
                    // Unpremultiplying antialiased SVG edges rounds colour channels.
                    const QColor actual = icon.pixelColor(x, y);
                    const QColor expected = palette.color(QPalette::WindowText);
                    QVERIFY(qAbs(actual.red() - expected.red()) <= 2);
                    QVERIFY(qAbs(actual.green() - expected.green()) <= 2);
                    QVERIFY(qAbs(actual.blue() - expected.blue()) <= 2);
                    colored = true;
                }
            }
        }
        QVERIFY(colored);
        QTRY_VERIFY(headingColor(window.editor()->document()).isValid());
        const QColor heading = headingColor(window.editor()->document());
        if (QString::fromLatin1(id) == "light") {
            lightHeading = heading;
        } else if (QString::fromLatin1(id) == "dark" || QString::fromLatin1(id) == "acid") {
            QVERIFY(heading != lightHeading);
        }
        for (auto mode : {MainWindow::DisplayMode::Editor, MainWindow::DisplayMode::Preview,
                          MainWindow::DisplayMode::Split}) {
            window.setDisplayMode(mode);
            QCOMPARE(window.session()->sourceText(), source);
        }
        QTRY_VERIFY(!window.preview()->isRendering());
        QVERIFY(window.preview()->toPlainText().contains("Markdown"));
    }
    QCOMPARE(changes.count(), 5);
    window.editor()->undo();
    QCOMPARE(window.session()->sourceText().toUtf8(), original.mid(3).replace("\r\n", "\n"));
    QVERIFY(!document->isUndoAvailable());
    QVERIFY(!window.session()->isModified());
}

void ThemeTests::liveChrome_data()
{
    QTest::addColumn<bool>("classPalettes");
    QTest::addColumn<bool>("retainedPalette");
    QTest::newRow("default") << false << false;
    QTest::newRow("desktop-class-palettes") << true << false;
    QTest::newRow("retained-widget-palettes") << false << true;
}

void ThemeTests::liveChrome()
{
    QFETCH(bool, classPalettes);
    QFETCH(bool, retainedPalette);
    const QList<QByteArray> classes = {"QMenuBar", "QMenu", "QToolBar", "QToolButton"};
    QList<QPalette> originals;
    for (const auto& name : classes) {
        originals.append(QApplication::palette(name.constData()));
    }
    const auto restore = qScopeGuard([&] {
        for (qsizetype i = 0; i < classes.size(); ++i) {
            QApplication::setPalette(originals.at(i), classes.at(i).constData());
        }
    });
    if (classPalettes) {
        QPalette desktop = QApplication::palette();
        desktop.setColor(QPalette::Window, QColor("#c8b49a"));
        desktop.setColor(QPalette::Button, QColor("#c8b49a"));
        desktop.setColor(QPalette::WindowText, QColor("#31251e"));
        desktop.setColor(QPalette::ButtonText, QColor("#31251e"));
        for (const auto& name : classes) {
            QApplication::setPalette(desktop, name.constData());
        }
    }
    QTemporaryDir dir;
    QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
    MainWindow window(settings);
    window.show();
    QTest::qWait(100);
    QList<QWidget*> chrome = {window.menuBar()};
    for (auto* widget : window.findChildren<QToolBar*>()) chrome.append(widget);
    for (auto* widget : window.findChildren<QToolButton*>()) chrome.append(widget);
    for (auto* widget : window.findChildren<QMenu*>()) chrome.append(widget);
    QVERIFY(chrome.size() > 20);
    if (retainedPalette) {
        for (auto* widget : chrome) {
            // Model a palette pinned by desktop/style integration on an existing widget.
            QPalette pinned = widget->palette();
            for (const auto group : {QPalette::Active, QPalette::Inactive, QPalette::Disabled}) {
                for (const auto role : {QPalette::Window, QPalette::WindowText, QPalette::Button,
                                       QPalette::ButtonText, QPalette::Highlight}) {
                    pinned.setColor(group, role, pinned.color(group, role));
                }
            }
            widget->setPalette(pinned);
        }
    }
    auto* menu = window.findChild<QMenu*>("themeMenu");
    QVERIFY(menu);
    for (const char* id : {"light", "dark", "acid", "light", "dark", "system"}) {
        auto* action = window.findChild<QAction*>(QString("themeAction_%1").arg(id));
        QVERIFY(action);
        menu->popup(window.mapToGlobal(QPoint(200, 120)));
        QTest::qWait(20);
        if (QGuiApplication::platformName() == QStringLiteral("offscreen")) {
            // Some offscreen versions do not deliver popup pointer events.
            // Exercise QMenu activation without requiring a native mouse grab.
            menu->setActiveAction(action);
            QTest::keyClick(menu, Qt::Key_Return);
        } else {
            QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier,
                             menu->actionGeometry(action).center());
        }
        QCoreApplication::processEvents();
        QVERIFY(action->isChecked());
        const auto palette = QApplication::palette();
        for (auto* widget : chrome) {
            // System may intentionally have a different native palette per widget class.
            const auto expected = QString::fromLatin1(id) == "system"
                ? QApplication::palette(widget) : palette;
            for (const auto group : {QPalette::Active, QPalette::Inactive, QPalette::Disabled}) {
                for (const auto role : {QPalette::Window, QPalette::WindowText, QPalette::Button,
                                       QPalette::ButtonText, QPalette::Highlight}) {
                    QVERIFY2(widget->palette().color(group, role) == expected.color(group, role),
                        qPrintable(QString("%1/%2: %3 role %4: %5 != %6")
                            .arg(QString::fromLatin1(QTest::currentDataTag()), id,
                                 QString::fromLatin1(widget->metaObject()->className()))
                            .arg(static_cast<int>(role))
                            .arg(widget->palette().color(group, role).name(),
                                 expected.color(group, role).name())));
                }
            }
        }
        if (QString::fromLatin1(id) != "system") {
            QList<QWidget*> panels = {window.menuBar()};
            for (auto* toolbar : window.findChildren<QToolBar*>()) panels.append(toolbar);
            for (auto* panel : panels) {
                const auto image = panel->grab().toImage();
                QVERIFY(!image.isNull());
                const QColor background = image.pixelColor(image.width() - 16, image.height() / 2);
                const QColor expected = palette.color(QPalette::Window);
                QVERIFY(qAbs(background.red() - expected.red()) < 16);
                QVERIFY(qAbs(background.green() - expected.green()) < 16);
                QVERIFY(qAbs(background.blue() - expected.blue()) < 16);
            }
        }
        const QString output = qEnvironmentVariable("MDGUI_UI_ARTIFACT_DIR");
        if (!output.isEmpty()) {
            QVERIFY(QDir().mkpath(output));
            const QString name = QString("/live-%1-%2")
                .arg(QString::fromLatin1(QTest::currentDataTag()), id);
            QVERIFY(window.grab().save(output + name + ".png"));
            menu->popup(window.mapToGlobal(QPoint(200, 120)));
            QTest::qWait(20);
            QVERIFY(menu->grab().save(output + name + "-menu.png"));
            menu->hide();
        }
    }
}

void ThemeTests::systemPalette()
{
    auto* controller = InterfaceTheme::instance();
    const QPalette system = QApplication::palette();
    const QString style = QApplication::style()->objectName();
    controller->setTheme(InterfaceTheme::Theme::Dark);
    QVERIFY(QApplication::palette().color(QPalette::Base) != system.color(QPalette::Base));
    controller->setTheme(InterfaceTheme::Theme::System);
    QCOMPARE(QApplication::style()->objectName(), style);
    for (const auto role : {QPalette::Base, QPalette::Text, QPalette::Window,
                           QPalette::Button, QPalette::Highlight}) {
        QCOMPARE(QApplication::palette().color(role), system.color(role));
    }
    // Simulate a palette delivered by the desktop while System is selected.
    QPalette changed = system;
    changed.setColor(QPalette::Base, QColor("#16324a"));
    {
        QTemporaryDir dir;
        QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
        MainWindow window(settings);
        QApplication::setPalette(changed);
        QTRY_COMPARE(window.editor()->palette().color(QPalette::Base), QColor("#16324a"));
        QCOMPARE(controller->theme(), InterfaceTheme::Theme::System);
        QVERIFY(window.findChild<QAction*>("themeAction_system")->isChecked());
    }
    QApplication::setPalette(system);
}

void ThemeTests::screenshots_data()
{
    QTest::addColumn<QString>("id");
    for (const char* id : {"system", "light", "dark", "acid"}) {
        QTest::newRow(id) << QString::fromLatin1(id);
    }
}

void ThemeTests::screenshots()
{
    QFETCH(QString, id);
    QTemporaryDir dir;
    QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
    settings.setValue("interface/theme", id);
    MainWindow window(settings);
    window.editor()->insertPlainText(QStringLiteral(
        "# Тема интерфейса\n\n**Жирный**, *курсив*, `код` и [ссылка](https://example.org).\n\n"
        "> Цитата\n\n- [x] Проверка темы\n- [ ] Ещё задача\n\n"
        "| Возможность | Статус |\n| --- | --- |\n| Превью | Готово |\n\n"
        "```cpp\n// Пример подсветки\nint value = 42;\n```\n"));
    window.show();
    QTest::qWait(400);
    QTRY_VERIFY(!window.preview()->isRendering());
    QVERIFY(!window.editor()->isHidden());
    QVERIFY(!window.preview()->isHidden());
    const QString output = qEnvironmentVariable("MDGUI_UI_ARTIFACT_DIR");
    if (!output.isEmpty()) {
        QVERIFY(QDir().mkpath(output));
        QVERIFY(window.grab().save(output + QString("/theme-%1.png").arg(id)));
    }
}

QTEST_MAIN(ThemeTests)
#include "theme_tests.moc"
