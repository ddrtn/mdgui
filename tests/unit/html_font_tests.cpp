#include "app/export_html_text_widget.h"
#include "app/export_odt_text_widget.h"
#include "app/main_window.h"
#include "document/document_session.h"
#include "export/export_service.h"
#include "export/html_styles.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QImage>
#include <QLineEdit>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QSettings>
#include <QSignalSpy>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QTextCursor>
#include <QTextDocument>
#include <QTimer>
#include <limits>

namespace {
QByteArray readBytes(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

bool writeBytes(const QString& path, const QByteArray& bytes)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
}

bool completed(QSignalSpy& finished)
{
    return !finished.isEmpty() || finished.wait(15000);
}

QString unwrappedBody(const QString& html)
{
    const QRegularExpression body(QStringLiteral("<body>[\\s\\S]*?</body>"));
    QString result = body.match(html).captured();
    const QRegularExpression wrapper(QStringLiteral(
        "<div class=\"mdgui-paragraph\">\\s*(<p>[\\s\\S]*?</p>)\\s*</div>"));
    result.replace(wrapper, QStringLiteral("\\1"));
    result.replace(QRegularExpression(QStringLiteral(">\\s+<")), QStringLiteral("><"));
    return result;
}
} // namespace

class HtmlFontTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void cleanupTestCase();
    void validationAndSettings();
    void headerIsScopedAndSafe();
    void widgetAndDialog();
    void rejectionPreservesTarget();
    void realHtml_data();
    void realHtml();
    void failureAndCancellation();
    void emptyDocument();
    void exportFromDialog_data();
    void exportFromDialog();

private:
    QByteArray m_renderer;
    bool m_rendererSet = false;
};

void HtmlFontTests::initTestCase()
{
    m_renderer = qgetenv("MDGUI_MERMAID_RENDERER");
    m_rendererSet = qEnvironmentVariableIsSet("MDGUI_MERMAID_RENDERER");
    qputenv("MDGUI_MERMAID_RENDERER", QByteArray(MDGUI_FAKE_MERMAID));
}

void HtmlFontTests::cleanupTestCase()
{
    if (m_rendererSet) { qputenv("MDGUI_MERMAID_RENDERER", m_renderer); }
    else { qunsetenv("MDGUI_MERMAID_RENDERER"); }
}

void HtmlFontTests::validationAndSettings()
{
    HtmlTextOptions options;
    QVERIFY(options.isValid());
    QVERIFY(HtmlStyles::textHeader(options).isEmpty());
    options.enabled = true;
    for (const QString& family : {QString(""), QString(" "), QString(" Bad"), QString("Bad\n"),
                                  QString("Bad{code}"), QString("Bad\\code"), QString(121, 'x'),
                                  QString("Bad's font"), QString("Bad; color:red"), QString("</style>"),
                                  QString("Bad\"font"), QString("Bad\tFont")}) {
        options.family = family;
        QString error;
        QVERIFY(!options.isValid(&error) && !error.isEmpty());
        QVERIFY(HtmlStyles::textHeader(options).isEmpty());
    }
    options.family = QStringLiteral("Шрифт-123 +_.,");
    QVERIFY(options.isValid());
    for (const double size : {7.9, 36.1, std::numeric_limits<double>::quiet_NaN(),
                              std::numeric_limits<double>::infinity()}) {
        options.sizePt = size;
        QVERIFY(!options.isValid());
        QVERIFY(HtmlStyles::textHeader(options).isEmpty());
    }
    QTemporaryDir dir;
    QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
    const OdtTextOptions odt{true, "DejaVu Sans", 16};
    odt.save(settings);
    settings.setValue("export/pdfFont", "Old PDF Font");
    for (const double size : {8.0, 18.5, 36.0}) {
        options = {true, "DejaVu Sans", size};
        options.save(settings);
        settings.sync();
        QSettings reopened(settings.fileName(), QSettings::IniFormat);
        QCOMPARE(HtmlTextOptions::load(reopened), options);
        QCOMPARE(OdtTextOptions::load(reopened), odt);
        QCOMPARE(reopened.value("export/pdfFont").toString(), QString("Old PDF Font"));
    }
    for (const QString key : {"enabled", "family", "sizePt"}) {
        options.save(settings);
        settings.setValue("export/htmlText/" + key, "invalid;code");
        QCOMPARE(HtmlTextOptions::load(settings), HtmlTextOptions{});
    }
    options.family = "Bad{code}";
    options.save(settings);
    QCOMPARE(HtmlTextOptions::load(settings), HtmlTextOptions{});
}

void HtmlFontTests::headerIsScopedAndSafe()
{
    const QLocale locale;
    const auto restore = qScopeGuard([&] { QLocale::setDefault(locale); });
    QLocale::setDefault(QLocale(QLocale::German, QLocale::Germany));
    const QByteArray css = HtmlStyles::textHeader({true, "Шрифт-123 +_.,", 18.5});
    QVERIFY(css.contains("body > div.mdgui-paragraph > p {"));
    QVERIFY(css.contains(QStringLiteral("font-family: 'Шрифт-123 +_.,';").toUtf8()));
    QVERIFY(css.contains("font-size: 18.500pt;"));
    QVERIFY(!css.contains("!important") && !css.contains("@font-face") && !css.contains("@page"));
    QVERIFY(!css.contains("code {") && !css.contains("body {"));
}

void HtmlFontTests::widgetAndDialog()
{
    QTemporaryDir dir;
    QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
    const HtmlTextOptions profile{true, "DejaVu Sans", 18.5};
    const OdtTextOptions odt{true, "DejaVu Serif", 16};
    profile.save(settings);
    odt.save(settings);
    settings.setValue("export/format", 2);
    MainWindow window(settings);
    window.show();
    bool inspected = false;
    QTimer::singleShot(0, &window, [&] {
        auto* dialog = window.findChild<QDialog*>("exportOptions");
        if (!dialog) { return; }
        auto* font = dialog->findChild<ExportHtmlTextWidget*>();
        auto* odtFont = dialog->findChild<ExportOdtTextWidget*>();
        auto* stack = dialog->findChild<QStackedWidget*>("exportTextProfiles");
        auto* tabs = dialog->findChild<QTabWidget*>("exportTabs");
        auto* formats = dialog->findChild<QComboBox*>("exportFormat");
        auto* enabled = dialog->findChild<QCheckBox*>("exportHtmlTextEnabled");
        auto* family = dialog->findChild<QLineEdit*>("exportHtmlTextFamily");
        auto* size = dialog->findChild<QDoubleSpinBox*>("exportHtmlTextSize");
        auto* buttons = dialog->findChild<QDialogButtonBox*>();
        inspected = font && odtFont && stack && tabs && tabs->count() == 5 && formats
            && enabled && family && size && buttons;
        if (inspected) {
            tabs->setCurrentIndex(4);
            inspected &= stack->currentWidget() == font && font->options() == profile
                && family->isEnabled() && size->isEnabled();
            family->setText("Bad{code}");
            inspected &= !buttons->button(QDialogButtonBox::Ok)->isEnabled();
            for (const int format : {0, 1, 3, 4}) {
                formats->setCurrentIndex(format);
                inspected &= !enabled->isEnabled() && !family->isEnabled();
                if (format == 1) { inspected &= stack->currentWidget() == odtFont; }
            }
            family->setText(profile.family);
            formats->setCurrentIndex(2);
            inspected &= stack->currentWidget() == font && font->options() == profile
                && family->isEnabled() && odtFont->options() == odt;
            inspected &= dialog->width() <= 800 && dialog->height() <= 600;
            const QString screenshot = qEnvironmentVariable("MDGUI_HTML_FONT_SCREENSHOT");
            if (!screenshot.isEmpty()) { inspected &= dialog->grab().save(screenshot); }
            enabled->setChecked(false);
            inspected &= !family->isEnabled() && !size->isEnabled();
            dialog->findChild<QPushButton*>("exportReset")->click();
            inspected &= font->options() == HtmlTextOptions{} && odtFont->options() == OdtTextOptions{};
        }
        dialog->reject();
    });
    auto* action = window.findChild<QAction*>("exportAction");
    QVERIFY(action);
    action->trigger();
    QVERIFY(inspected);
    QCOMPARE(HtmlTextOptions::load(settings), profile);
    QCOMPARE(OdtTextOptions::load(settings), odt);
}

void HtmlFontTests::rejectionPreservesTarget()
{
    QTemporaryDir dir;
    const QString target = dir.filePath("previous.html");
    QVERIFY(writeBytes(target, "previous"));
    ExportService service(nullptr, QString::fromUtf8(MDGUI_FAKE_CONVERTER), "xelatex");
    QSignalSpy started(&service, &ExportService::started);
    for (const auto format : {ExportService::Format::Html, ExportService::Format::Odt,
                              ExportService::Format::Epub, ExportService::Format::Fb2,
                              ExportService::Format::Pdf}) {
        ExportOptions options;
        options.overwrite = true;
        options.htmlText = {true, "DejaVu Sans", 18.5};
        if (format == ExportService::Format::Html) { options.htmlText.family = "Bad'; color:red"; }
        QString error;
        QVERIFY(!service.start("Source", {}, target, format, options, &error));
        QVERIFY(!error.isEmpty() && !service.isBusy());
        QCOMPARE(readBytes(target), QByteArray("previous"));
    }
    QCOMPARE(started.size(), 0);
    QVERIFY(QDir(dir.path()).entryList({".mdgui-export-*"}, QDir::Dirs | QDir::Hidden).isEmpty());
}

void HtmlFontTests::realHtml_data()
{
    QTest::addColumn<bool>("enabled");
    QTest::addColumn<QString>("family");
    QTest::addColumn<double>("size");
    QTest::addColumn<bool>("paragraph");
    QTest::newRow("disabled-original") << false << QString("DejaVu Sans") << 18.5 << false;
    QTest::newRow("disabled-paragraph") << false << QString("DejaVu Sans") << 18.5 << true;
    QTest::newRow("serif-12") << true << QString("DejaVu Serif") << 12.0 << false;
    QTest::newRow("serif-18.5") << true << QString("DejaVu Serif") << 18.5 << false;
    QTest::newRow("sans-18.5") << true << QString("DejaVu Sans") << 18.5 << false;
    QTest::newRow("minimum-8") << true << QString("DejaVu Sans") << 8.0 << false;
    QTest::newRow("maximum-36") << true << QString("DejaVu Sans") << 36.0 << false;
    QTest::newRow("sans-18.5-paragraph") << true << QString("DejaVu Sans") << 18.5 << true;
    QTest::newRow("unicode-family") << true << QString("Шрифт-123 +_.,") << 12.5 << false;
}

void HtmlFontTests::realHtml()
{
    QFETCH(bool, enabled);
    QFETCH(QString, family);
    QFETCH(double, size);
    QFETCH(bool, paragraph);
    const QString pandoc = QStandardPaths::findExecutable("pandoc");
    if (pandoc.isEmpty()) { QSKIP("Pandoc is required"); }
    const QLocale locale;
    const auto restore = qScopeGuard([&] { QLocale::setDefault(locale); });
    QLocale::setDefault(QLocale(QLocale::German, QLocale::Germany));
    QTemporaryDir dir;
    const QString sourcePath = dir.filePath("source.md");
    QVERIFY(writeBytes(sourcePath, "OriginalOnDisk"));
    QImage image(24, 24, QImage::Format_RGB32);
    image.fill(Qt::blue);
    QVERIFY(image.save(dir.filePath("ordinary.png")));
    const QString source = QStringLiteral("# Заголовок\n\nFirstMarker **жирный** *курсив* and `InlineMarker`.\n\n"
        "SecondMarker строка.  \nNextMarker продолжение.\n\n- ListMarker пункт\n\n> QuoteMarker цитата\n\n"
        "| TableMarker | Значение |\n| --- | --- |\n| A | Б |\n\n"
        "```cpp\n// CodeMarker Русский комментарий\nint value = 42;\n```\n\n"
        "![Ordinary](ordinary.png)\n\n[![Linked](ordinary.png)](https://example.org/)\n\n"
        "```mermaid\nA\n```\n\n> ```mermaid\n> A\n> ```\n\n"
        "*Диаграмма Mermaid 1*\n\nLongStart ")
        + QStringLiteral("Длинный текст без принудительного разрыва абзаца. ").repeated(160)
        + QStringLiteral("LongEnd EndMarker.\n");
    ExportOptions baselineOptions;
    baselineOptions.paragraph.enabled = paragraph;
    baselineOptions.paragraph.firstLineMm = 7.5;
    baselineOptions.paragraph.lineSpacing = 1.6;
    ExportService service(nullptr, pandoc);
    QSignalSpy finished(&service, &ExportService::finished);
    const QString baselinePath = dir.filePath("baseline.html");
    QVERIFY(service.start(source, sourcePath, baselinePath, ExportService::Format::Html, baselineOptions));
    QVERIFY(completed(finished));
    QVERIFY2(finished.first().at(0).toBool(), qPrintable(finished.first().at(1).toString()));
    ExportOptions options = baselineOptions;
    options.htmlText = {enabled, family, size};
    const QString target = dir.filePath("Шрифт ' #%.html");
    finished.clear();
    QVERIFY(service.start(source, sourcePath, target, ExportService::Format::Html, options));
    QVERIFY(completed(finished));
    QVERIFY2(finished.first().at(0).toBool(), qPrintable(finished.first().at(1).toString()));
    const QString html = QString::fromUtf8(readBytes(target));
    const QString baseline = QString::fromUtf8(readBytes(baselinePath));
    const QRegularExpression wrapper(QStringLiteral(
        "<div class=\"mdgui-paragraph\">\\s*(<p>[\\s\\S]*?</p>)\\s*</div>"));
    auto matches = wrapper.globalMatch(html);
    int count = 0;
    while (matches.hasNext()) {
        const QString content = matches.next().captured(1);
        ++count;
        QVERIFY(content.contains("FirstMarker") || content.contains("SecondMarker")
            || content.contains("LongStart") || content == QStringLiteral("<p><em>Диаграмма Mermaid 1</em></p>"));
    }
    QCOMPARE(count, (enabled || paragraph) ? 4 : 0);
    QVERIFY(!unwrappedBody(html).isEmpty());
    QCOMPARE(unwrappedBody(html), unwrappedBody(baseline));
    const QRegularExpression defaultStyle(QStringLiteral("<style>[\\s\\S]*?</style>"));
    QVERIFY(defaultStyle.match(html).hasMatch());
    QCOMPARE(defaultStyle.match(html).captured(), defaultStyle.match(baseline).captured());
    const QRegularExpression style(QStringLiteral(
        "<style\\b[^>]*id=\"mdgui-text-style\"[^>]*>[\\s\\S]*?</style>"));
    if (enabled) {
        QVERIFY(style.match(html).hasMatch());
        QCOMPARE(style.match(html).captured().simplified(),
                 QString::fromUtf8(HtmlStyles::textHeader(options.htmlText)).simplified());
    } else { QVERIFY(!style.match(html).hasMatch()); }
    QCOMPARE(html.contains("mdgui-paragraph-style"), paragraph);
    QVERIFY(html.contains("data:image/png;base64,") && html.contains("data:image/svg+xml;base64,"));
    QVERIFY(html.contains("LongEnd EndMarker"));
    QCOMPARE(readBytes(sourcePath), QByteArray("OriginalOnDisk"));
    QVERIFY(QDir(dir.path()).entryList({".mdgui-export-*"}, QDir::Dirs | QDir::Hidden).isEmpty());
    const QString artifacts = qEnvironmentVariable("MDGUI_HTML_FONT_ARTIFACTS");
    if (!artifacts.isEmpty()) {
        const QString artifact = QDir(artifacts).filePath(QString::fromLatin1(QTest::currentDataTag()) + ".html");
        QVERIFY(!QFileInfo::exists(artifact));
        QVERIFY(writeBytes(artifact, html.toUtf8()));
        if (QByteArray(QTest::currentDataTag()) == "sans-18.5") {
            QVERIFY(writeBytes(QDir(artifacts).filePath("baseline.html"), baseline.toUtf8()));
        }
    }
}

void HtmlFontTests::failureAndCancellation()
{
    QTemporaryDir dir;
    const QString target = dir.filePath("previous.html");
    QVERIFY(writeBytes(target, "previous"));
    ExportOptions options;
    options.overwrite = true;
    options.htmlText.enabled = true;
    ExportService service(nullptr, QString::fromUtf8(MDGUI_FAKE_CONVERTER));
    for (const QString source : {QString("FAIL conversion"), QString("SLOW conversion")}) {
        QSignalSpy finished(&service, &ExportService::finished);
        QVERIFY(service.start(source, {}, target, ExportService::Format::Html, options));
        if (source.startsWith("SLOW")) { QTimer::singleShot(50, &service, &ExportService::cancel); }
        QVERIFY(completed(finished));
        QVERIFY(!finished.first().at(0).toBool());
        QCOMPARE(service.wasCancelled(), source.startsWith("SLOW"));
        QCOMPARE(readBytes(target), QByteArray("previous"));
        QVERIFY(QDir(dir.path()).entryList({".mdgui-export-*"}, QDir::Dirs | QDir::Hidden).isEmpty());
    }
}

void HtmlFontTests::emptyDocument()
{
    const QString pandoc = QStandardPaths::findExecutable("pandoc");
    if (pandoc.isEmpty()) { QSKIP("Pandoc is required"); }
    QTemporaryDir dir;
    ExportService service(nullptr, pandoc);
    ExportOptions options;
    options.htmlText.enabled = true;
    const QString target = dir.filePath("heading.html");
    QSignalSpy finished(&service, &ExportService::finished);
    QVERIFY(service.start("# Only a heading", {}, target, ExportService::Format::Html, options));
    QVERIFY(completed(finished));
    QVERIFY2(finished.first().at(0).toBool(), qPrintable(finished.first().at(1).toString()));
    QVERIFY(!readBytes(target).contains("<div class=\"mdgui-paragraph\">"));
}

void HtmlFontTests::exportFromDialog_data()
{
    QTest::addColumn<int>("format");
    QTest::newRow("html-applies-profile") << 2;
    QTest::newRow("odt-keeps-html-profile") << 1;
}

void HtmlFontTests::exportFromDialog()
{
    QFETCH(int, format);
    if (QStandardPaths::findExecutable("pandoc").isEmpty()) { QSKIP("Pandoc is required"); }
    QTemporaryDir dir;
    QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
    settings.setValue("export/format", format);
    settings.setValue("export/directory", dir.path());
    const HtmlTextOptions profile{true, "DejaVu Sans", 18.5};
    profile.save(settings);
    const OdtTextOptions odt{true, "DejaVu Serif", 16};
    odt.save(settings);
    const QString sourcePath = dir.filePath("source.md");
    QVERIFY(writeBytes(sourcePath, "OriginalOnDisk"));
    MainWindow window(settings);
    window.show();
    QVERIFY(window.openDocument(sourcePath));
    QTextCursor cursor(window.session()->document());
    cursor.select(QTextCursor::Document);
    cursor.insertText(QStringLiteral("UnsavedMarker Кириллица.\n"));
    const int undoSteps = window.session()->document()->availableUndoSteps();
    QVERIFY(undoSteps > 0);
    const QString target = dir.filePath(format == 2 ? "from-dialog.html" : "from-dialog.odt");
    bool inspected = false, fileAccepted = false;
    QTimer responder;
    responder.setInterval(20);
    connect(&responder, &QTimer::timeout, &window, [&] {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if (!dialog) { return; }
        if (dialog->objectName() == "exportOptions") {
            auto* font = dialog->findChild<ExportHtmlTextWidget*>();
            inspected = font && font->options() == profile;
            if (inspected) { dialog->accept(); } else { dialog->reject(); }
        } else if (auto* file = qobject_cast<QFileDialog*>(dialog)) {
            file->setOption(QFileDialog::DontUseNativeDialog);
            file->selectFile(target);
            fileAccepted = QMetaObject::invokeMethod(file, "accept", Qt::DirectConnection);
        } else if (qobject_cast<QMessageBox*>(dialog)) {
            // A failed export must fail assertions, not hang in its error dialog.
            dialog->reject();
        }
    });
    responder.start();
    QSignalSpy finished(window.exportService(), &ExportService::finished);
    auto* action = window.findChild<QAction*>("exportAction");
    QVERIFY(action);
    action->trigger();
    QVERIFY(inspected && fileAccepted);
    QVERIFY(completed(finished));
    responder.stop();
    QVERIFY2(finished.first().at(0).toBool(), qPrintable(finished.first().at(1).toString()));
    settings.sync();
    QSettings reopened(settings.fileName(), QSettings::IniFormat);
    QCOMPARE(HtmlTextOptions::load(reopened), profile);
    QCOMPARE(OdtTextOptions::load(reopened), odt);
    if (format == 2) {
        const QByteArray html = readBytes(target);
        QVERIFY(html.contains("mdgui-text-style") && html.contains("font-size: 18.500pt;"));
        QVERIFY(html.contains("<div class=\"mdgui-paragraph\">") && html.contains("UnsavedMarker"));
    }
    QCOMPARE(readBytes(sourcePath), QByteArray("OriginalOnDisk"));
    QVERIFY(window.session()->document()->isModified());
    QCOMPARE(window.session()->document()->availableUndoSteps(), undoSteps);
    window.session()->document()->undo();
    QCOMPARE(window.session()->sourceText(), QString("OriginalOnDisk"));
}

QTEST_MAIN(HtmlFontTests)
#include "html_font_tests.moc"
