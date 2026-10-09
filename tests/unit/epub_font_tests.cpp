#include "app/export_epub_text_widget.h"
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
#include <QDomDocument>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMap>
#include <QMessageBox>
#include <QPushButton>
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
#include <zip.h>

namespace {
const QString htmlNs = QStringLiteral("http://www.w3.org/1999/xhtml");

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

QMap<QString, QByteArray> entries(const QString& path)
{
    zip_t* archive = zip_open(QFile::encodeName(path).constData(), ZIP_RDONLY, nullptr);
    if (!archive) { return {}; }
    const auto close = qScopeGuard([&] { zip_discard(archive); });
    QMap<QString, QByteArray> result;
    const auto count = zip_get_num_entries(archive, 0);
    for (zip_int64_t index = 0; index < count; ++index) {
        zip_stat_t info;
        const auto number = static_cast<zip_uint64_t>(index);
        if (zip_stat_index(archive, number, 0, &info) != 0 || info.size > 20 * 1024 * 1024) { return {}; }
        zip_file_t* file = zip_fopen_index(archive, number, 0);
        if (!file) { return {}; }
        const auto closeFile = qScopeGuard([&] { zip_fclose(file); });
        QByteArray bytes(static_cast<qsizetype>(info.size), '\0');
        if (zip_fread(file, bytes.data(), info.size) != static_cast<zip_int64_t>(info.size)) { return {}; }
        result.insert(QString::fromUtf8(info.name), bytes);
    }
    return result;
}

bool parse(QDomDocument& document, const QByteArray& bytes)
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    return static_cast<bool>(document.setContent(bytes, QDomDocument::ParseOption::UseNamespaceProcessing));
#else
    return document.setContent(bytes, true);
#endif
}

QByteArray nodeBytes(const QDomNode& node)
{
    QDomDocument copy;
    copy.appendChild(copy.importNode(node, true));
    return copy.toByteArray(-1);
}

void unwrap(QDomDocument& document)
{
    const auto divs = document.elementsByTagNameNS(htmlNs, "div");
    for (int index = divs.size() - 1; index >= 0; --index) {
        auto element = divs.at(index).toElement();
        if (element.attribute("class") != "mdgui-paragraph") { continue; }
        auto parent = element.parentNode();
        while (!element.firstChild().isNull()) { parent.insertBefore(element.firstChild(), element); }
        parent.removeChild(element);
    }
}
} // namespace

class EpubFontTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void cleanupTestCase();
    void validationAndSettings();
    void headerIsScopedAndSafe();
    void widgetAndDialog();
    void rejectionPreservesTarget();
    void realEpub_data();
    void realEpub();
    void failureAndCancellation();
    void preparationFailureAndCancellation();
    void emptyDocument();
    void exportFromDialog_data();
    void exportFromDialog();

private:
    QByteArray m_renderer;
    bool m_rendererSet = false;
};

void EpubFontTests::initTestCase()
{
    m_renderer = qgetenv("MDGUI_MERMAID_RENDERER");
    m_rendererSet = qEnvironmentVariableIsSet("MDGUI_MERMAID_RENDERER");
    qputenv("MDGUI_MERMAID_RENDERER", QByteArray(MDGUI_FAKE_MERMAID));
}

void EpubFontTests::cleanupTestCase()
{
    if (m_rendererSet) { qputenv("MDGUI_MERMAID_RENDERER", m_renderer); }
    else { qunsetenv("MDGUI_MERMAID_RENDERER"); }
}

void EpubFontTests::validationAndSettings()
{
    EpubTextOptions options;
    QVERIFY(options.isValid());
    QVERIFY(HtmlStyles::epubTextHeader(options).isEmpty());
    options.enabled = true;
    for (const QString& family : {QString(""), QString(" "), QString(" Bad"), QString("Bad\n"),
                                  QString("Bad{code}"), QString("Bad\\code"), QString(121, 'x'),
                                  QString("Bad's font"), QString("Bad; color:red"), QString("</style>"),
                                  QString("Bad\"font"), QString("Bad\tFont")}) {
        options.family = family;
        QString error;
        QVERIFY(!options.isValid(&error) && !error.isEmpty());
        QVERIFY(HtmlStyles::epubTextHeader(options).isEmpty());
    }
    options.family = QStringLiteral("Шрифт-123 +_.,");
    QVERIFY(options.isValid());
    for (const double size : {7.9, 36.1, std::numeric_limits<double>::quiet_NaN(),
                              std::numeric_limits<double>::infinity()}) {
        options.sizePt = size;
        QVERIFY(!options.isValid());
        QVERIFY(HtmlStyles::epubTextHeader(options).isEmpty());
    }
    QTemporaryDir dir;
    QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
    const HtmlTextOptions html{true, "DejaVu Sans", 15};
    const OdtTextOptions odt{true, "DejaVu Serif", 16};
    html.save(settings);
    odt.save(settings);
    settings.setValue("export/pdfFont", "Old PDF Font");
    for (const double size : {8.0, 18.5, 36.0}) {
        options = {true, "DejaVu Sans", size};
        options.save(settings);
        settings.sync();
        QSettings reopened(settings.fileName(), QSettings::IniFormat);
        QCOMPARE(EpubTextOptions::load(reopened), options);
        QCOMPARE(HtmlTextOptions::load(reopened), html);
        QCOMPARE(OdtTextOptions::load(reopened), odt);
        QCOMPARE(reopened.value("export/pdfFont").toString(), QString("Old PDF Font"));
    }
    for (const QString key : {"enabled", "family", "sizePt"}) {
        options.save(settings);
        settings.setValue("export/epubText/" + key, "invalid;code");
        QCOMPARE(EpubTextOptions::load(settings), EpubTextOptions{});
    }
    options.family = "Bad{code}";
    options.save(settings);
    QCOMPARE(EpubTextOptions::load(settings), EpubTextOptions{});
}

void EpubFontTests::headerIsScopedAndSafe()
{
    const QLocale locale;
    const auto restore = qScopeGuard([&] { QLocale::setDefault(locale); });
    QLocale::setDefault(QLocale(QLocale::German, QLocale::Germany));
    const QByteArray css = HtmlStyles::epubTextHeader({true, "Шрифт-123 +_.,", 18.5});
    QVERIFY(css.contains("div.mdgui-paragraph > p {"));
    QVERIFY(!css.contains("body >"));
    QVERIFY(css.contains(QStringLiteral("font-family: 'Шрифт-123 +_.,';").toUtf8()));
    QVERIFY(css.contains("font-size: 18.500pt;"));
    QVERIFY(!css.contains("!important") && !css.contains("@font-face") && !css.contains("@page"));
    QVERIFY(!css.contains("code {") && !css.contains("body {"));
}

void EpubFontTests::widgetAndDialog()
{
    QTemporaryDir dir;
    QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
    const EpubTextOptions profile{true, "DejaVu Sans", 18.5};
    const HtmlTextOptions html{true, "DejaVu Serif", 15};
    const OdtTextOptions odt{true, "DejaVu Serif", 16};
    profile.save(settings);
    html.save(settings);
    odt.save(settings);
    settings.setValue("export/format", 3);
    MainWindow window(settings);
    window.show();
    bool inspected = false;
    QTimer::singleShot(0, &window, [&] {
        auto* dialog = window.findChild<QDialog*>("exportOptions");
        if (!dialog) { return; }
        auto* font = dialog->findChild<ExportEpubTextWidget*>();
        auto* htmlFont = dialog->findChild<ExportHtmlTextWidget*>();
        auto* odtFont = dialog->findChild<ExportOdtTextWidget*>();
        auto* stack = dialog->findChild<QStackedWidget*>("exportTextProfiles");
        auto* tabs = dialog->findChild<QTabWidget*>("exportTabs");
        auto* formats = dialog->findChild<QComboBox*>("exportFormat");
        auto* enabled = dialog->findChild<QCheckBox*>("exportEpubTextEnabled");
        auto* family = dialog->findChild<QLineEdit*>("exportEpubTextFamily");
        auto* size = dialog->findChild<QDoubleSpinBox*>("exportEpubTextSize");
        auto* note = dialog->findChild<QLabel*>("exportEpubTextNote");
        auto* page = dialog->findChild<QDoubleSpinBox*>("exportPageWidth");
        auto* paper = dialog->findChild<QComboBox*>("exportPaper");
        auto* buttons = dialog->findChild<QDialogButtonBox*>();
        inspected = font && htmlFont && odtFont && stack && tabs && tabs->count() == 5
            && formats && enabled && family && size && note && page && paper && buttons;
        if (inspected) {
            tabs->setCurrentIndex(4);
            inspected &= stack->currentWidget() == font && font->options() == profile
                && family->isEnabled() && size->isEnabled() && note->text().contains("Читалка");
            paper->setCurrentIndex(static_cast<int>(PageOptions::Paper::Custom));
            page->setValue(70); // A stored narrow page is irrelevant to the ebook.
            inspected &= !page->isEnabled();
            family->setText("Bad{code}");
            inspected &= !buttons->button(QDialogButtonBox::Ok)->isEnabled();
            for (const int format : {0, 1, 2, 4}) {
                formats->setCurrentIndex(format);
                inspected &= !enabled->isEnabled() && !family->isEnabled();
                if (format == 1) { inspected &= stack->currentWidget() == odtFont; }
                if (format == 2) { inspected &= stack->currentWidget() == htmlFont; }
            }
            family->setText(profile.family);
            formats->setCurrentIndex(3);
            inspected &= stack->currentWidget() == font && font->options() == profile
                && family->isEnabled() && htmlFont->options() == html && odtFont->options() == odt;
            inspected &= buttons->button(QDialogButtonBox::Ok)->isEnabled()
                == window.exportService()->isAvailable(ExportService::Format::Epub);
            inspected &= dialog->width() <= 800 && dialog->height() <= 600;
            const QString screenshot = qEnvironmentVariable("MDGUI_EPUB_FONT_SCREENSHOT");
            if (!screenshot.isEmpty()) { inspected &= dialog->grab().save(screenshot); }
            enabled->setChecked(false);
            inspected &= !family->isEnabled() && !size->isEnabled();
            dialog->findChild<QPushButton*>("exportReset")->click();
            inspected &= font->options() == EpubTextOptions{} && htmlFont->options() == HtmlTextOptions{}
                && odtFont->options() == OdtTextOptions{};
        }
        dialog->reject();
    });
    auto* action = window.findChild<QAction*>("exportAction");
    QVERIFY(action);
    action->trigger();
    QVERIFY(inspected);
    QCOMPARE(EpubTextOptions::load(settings), profile);
    QCOMPARE(HtmlTextOptions::load(settings), html);
    QCOMPARE(OdtTextOptions::load(settings), odt);
}

void EpubFontTests::rejectionPreservesTarget()
{
    QTemporaryDir dir;
    const QString target = dir.filePath("previous.epub");
    QVERIFY(writeBytes(target, "previous"));
    ExportService service(nullptr, QString::fromUtf8(MDGUI_FAKE_CONVERTER), "xelatex");
    QSignalSpy started(&service, &ExportService::started);
    for (const auto format : {ExportService::Format::Html, ExportService::Format::Odt,
                              ExportService::Format::Epub, ExportService::Format::Fb2,
                              ExportService::Format::Pdf}) {
        ExportOptions options;
        options.overwrite = true;
        options.epubText = {true, "DejaVu Sans", 18.5};
        if (format == ExportService::Format::Epub) { options.epubText.family = "Bad'; color:red"; }
        QString error;
        QVERIFY(!service.start("Source", {}, target, format, options, &error));
        QVERIFY(!error.isEmpty() && !service.isBusy());
        QCOMPARE(readBytes(target), QByteArray("previous"));
    }
    QCOMPARE(started.size(), 0);
    for (const double size : {7.9, 36.1, std::numeric_limits<double>::quiet_NaN()}) {
        ExportOptions options;
        options.overwrite = true;
        options.epubText = {true, "DejaVu Sans", size};
        QString error;
        QVERIFY(!service.start("Source", {}, target, ExportService::Format::Epub, options, &error));
        QVERIFY(!error.isEmpty());
        QCOMPARE(readBytes(target), QByteArray("previous"));
    }
    QCOMPARE(started.size(), 0);
    QVERIFY(QDir(dir.path()).entryList({".mdgui-export-*"}, QDir::Dirs | QDir::Hidden).isEmpty());
}

void EpubFontTests::realEpub_data()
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

void EpubFontTests::realEpub()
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
    const QString source = QStringLiteral("# Первая глава\n\nFirstMarker **жирный** *курсив* and `InlineMarker`.\n\n"
        "SecondMarker Вторая строка.  \nNextLineMarker Продолжение.\n\n"
        "- ListMarker пункт\n\n  ListContinuation продолжение\n\n> QuoteMarker цитата\n\n"
        "| TableMarker | Value |\n| --- | --- |\n| A | Б |\n\n"
        "```cpp\n// CodeMarker Русский комментарий\nint value = 42;\n```\n\n"
        "![Ordinary](ordinary.png)\n\n[![Linked](ordinary.png)](https://example.org/)\n\n"
        "```mermaid\nWIDE\n```\n\n> ```mermaid\n> A\n> ```\n\n"
        "# Вторая глава\n\nLongStart ")
        + QStringLiteral("Длинный абзац без принудительных переносов. ").repeated(180)
        + QStringLiteral(" LongEnd\n\n*Диаграмма Mermaid 1*\n\nEndMarker Завершение.\n");
    ExportOptions baselineOptions;
    baselineOptions.paragraph.enabled = paragraph;
    baselineOptions.paragraph.firstLineMm = 7.5;
    baselineOptions.paragraph.lineSpacing = 1.6;
    ExportService service(nullptr, pandoc);
    QSignalSpy finished(&service, &ExportService::finished);
    const QString baselinePath = dir.filePath("baseline.epub");
    QVERIFY(service.start(source, sourcePath, baselinePath, ExportService::Format::Epub, baselineOptions));
    QVERIFY(completed(finished));
    QVERIFY2(finished.first().at(0).toBool(), qPrintable(finished.first().at(1).toString()));
    const int baselineWarnings = service.warnings().size();
    ExportOptions options = baselineOptions;
    options.epubText = {enabled, family, size};
    // Invalid paper settings must not constrain a reflowable book's font profile.
    options.page.paper = PageOptions::Paper::Custom;
    options.page.leftMm = 1000;
    const QString target = dir.filePath("Шрифт ' #%.epub");
    finished.clear();
    QVERIFY(service.start(source, sourcePath, target, ExportService::Format::Epub, options));
    QVERIFY(completed(finished));
    QVERIFY2(finished.first().at(0).toBool(), qPrintable(finished.first().at(1).toString()));
    QCOMPARE(service.warnings().size(), baselineWarnings + (enabled ? 1 : 0));
    if (enabled) {
        QVERIFY(service.warnings().last().contains(QStringLiteral("семейство и размер")));
    }
    const auto result = entries(target), baseline = entries(baselinePath);
    QVERIFY(!result.isEmpty());
    QCOMPARE(result.keys(), baseline.keys());
    int chapters = 0, marked = 0, markedChapters = 0, figures = 0;
    QByteArray bodies;
    for (auto it = result.cbegin(); it != result.cend(); ++it) {
        QVERIFY(!it.key().contains("fonts/"));
        if (it.key().endsWith(".css") || it.key().startsWith("EPUB/media/")) {
            QCOMPARE(it.value(), baseline[it.key()]);
        }
        if (!it.key().startsWith("EPUB/text/") || !it.key().endsWith(".xhtml")) { continue; }
        ++chapters;
        QDomDocument chapter, original;
        QVERIFY(parse(chapter, it.value()) && parse(original, baseline[it.key()]));
        const auto styleNodes = chapter.elementsByTagNameNS(htmlNs, "style");
        int headers = 0, paragraphHeaders = 0;
        for (int index = styleNodes.size() - 1; index >= 0; --index) {
            auto style = styleNodes.at(index).toElement();
            if (style.attribute("id") == "mdgui-paragraph-style") { ++paragraphHeaders; }
            if (style.attribute("id") != "mdgui-text-style") { continue; }
            ++headers;
            const auto css = HtmlStyles::epubTextHeader(options.epubText);
            const auto start = css.indexOf('\n') + 1, end = css.lastIndexOf("</style>");
            QCOMPARE(style.text().simplified(), QString::fromUtf8(css.mid(start, end - start)).simplified());
            style.parentNode().removeChild(style);
        }
        QCOMPARE(headers, enabled ? 1 : 0);
        QCOMPARE(paragraphHeaders, paragraph ? 1 : 0);
        QVERIFY(!it.value().contains("@page") && !it.value().contains("mdgui-print-page")
            && !it.value().contains("!important") && !it.value().contains("@font-face"));
        const auto divs = chapter.elementsByTagNameNS(htmlNs, "div");
        int chapterMarked = 0;
        for (int index = 0; index < divs.size(); ++index) {
            auto element = divs.at(index).toElement();
            const QString classes = element.attribute("class");
            if (classes.split(QLatin1Char(' ')).contains("mdgui-diagram")) { ++figures; }
            if (classes != "mdgui-paragraph") { continue; }
            ++chapterMarked;
            const auto para = element.firstChildElement();
            QCOMPARE(para.localName(), QString("p"));
            QVERIFY(para.text().startsWith("FirstMarker") || para.text().startsWith("SecondMarker")
                || para.text().startsWith("LongStart") || para.text().startsWith("EndMarker")
                || para.text() == QStringLiteral("Диаграмма Mermaid 1"));
        }
        marked += chapterMarked;
        markedChapters += chapterMarked > 0 ? 1 : 0;
        unwrap(chapter);
        unwrap(original);
        // The whole XHTML, including all remaining head styles and links, is preserved.
        QCOMPARE(chapter.toByteArray(-1), original.toByteArray(-1));
        bodies += nodeBytes(chapter.elementsByTagNameNS(htmlNs, "body").at(0));
    }
    QVERIFY(chapters >= 2 && figures > 2);
    QCOMPARE(marked, (enabled || paragraph) ? 5 : 0);
    QCOMPARE(markedChapters, (enabled || paragraph) ? 2 : 0);
    QVERIFY(bodies.contains("LongStart") && bodies.contains("LongEnd"));
    QVERIFY(bodies.contains(QStringLiteral("Русский комментарий").toUtf8()));
    QCOMPARE(readBytes(sourcePath), QByteArray("OriginalOnDisk"));
    QVERIFY(QDir(dir.path()).entryList({".mdgui-export-*"}, QDir::Dirs | QDir::Hidden).isEmpty());
    const QString artifacts = qEnvironmentVariable("MDGUI_EPUB_FONT_ARTIFACTS");
    if (!artifacts.isEmpty()) {
        const QString artifact = QDir(artifacts).filePath(QString::fromLatin1(QTest::currentDataTag()) + ".epub");
        QVERIFY(QFile::copy(target, artifact));
        if (QByteArray(QTest::currentDataTag()) == "sans-18.5") {
            QVERIFY(QFile::copy(baselinePath, QDir(artifacts).filePath("baseline.epub")));
        }
    }
}

void EpubFontTests::failureAndCancellation()
{
    QTemporaryDir dir;
    const QString target = dir.filePath("previous.epub");
    QVERIFY(writeBytes(target, "previous"));
    ExportOptions options;
    options.overwrite = true;
    options.epubText.enabled = true;
    ExportService service(nullptr, QString::fromUtf8(MDGUI_FAKE_CONVERTER));
    for (const QString source : {QString("FAIL conversion"), QString("SLOW conversion")}) {
        QSignalSpy finished(&service, &ExportService::finished);
        QVERIFY(service.start(source, {}, target, ExportService::Format::Epub, options));
        if (source.startsWith("SLOW")) { QTimer::singleShot(50, &service, &ExportService::cancel); }
        QVERIFY(completed(finished));
        QVERIFY(!finished.first().at(0).toBool());
        QCOMPARE(service.wasCancelled(), source.startsWith("SLOW"));
        QCOMPARE(readBytes(target), QByteArray("previous"));
        QVERIFY(QDir(dir.path()).entryList({".mdgui-export-*"}, QDir::Dirs | QDir::Hidden).isEmpty());
    }
}

void EpubFontTests::preparationFailureAndCancellation()
{
    const QString pandoc = QStandardPaths::findExecutable("pandoc");
    if (pandoc.isEmpty()) { QSKIP("Pandoc is required"); }
    QTemporaryDir dir;
    const QString target = dir.filePath("previous.epub");
    QVERIFY(writeBytes(target, "previous"));
    ExportOptions options;
    options.overwrite = true;
    options.epubText.enabled = true;
    ExportService service(nullptr, pandoc);
    for (const QString diagram : {QString("FAIL"), QString("SLOW")}) {
        QSignalSpy finished(&service, &ExportService::finished);
        QVERIFY(service.start("```mermaid\n" + diagram + "\n```\n", {}, target,
                              ExportService::Format::Epub, options));
        if (diagram == "SLOW") { QTimer::singleShot(50, &service, &ExportService::cancel); }
        QVERIFY(completed(finished));
        QVERIFY(!finished.first().at(0).toBool());
        QCOMPARE(service.wasCancelled(), diagram == "SLOW");
        QCOMPARE(readBytes(target), QByteArray("previous"));
        QVERIFY(QDir(dir.path()).entryList({".mdgui-export-*"}, QDir::Dirs | QDir::Hidden).isEmpty());
    }
}

void EpubFontTests::emptyDocument()
{
    const QString pandoc = QStandardPaths::findExecutable("pandoc");
    if (pandoc.isEmpty()) { QSKIP("Pandoc is required"); }
    QTemporaryDir dir;
    ExportService service(nullptr, pandoc);
    ExportOptions options;
    options.epubText.enabled = true;
    const QString target = dir.filePath("heading.epub");
    QSignalSpy finished(&service, &ExportService::finished);
    QVERIFY(service.start("# Only a heading", {}, target, ExportService::Format::Epub, options));
    QVERIFY(completed(finished));
    QVERIFY2(finished.first().at(0).toBool(), qPrintable(finished.first().at(1).toString()));
    const auto result = entries(target);
    QVERIFY(!result.isEmpty());
    for (auto it = result.cbegin(); it != result.cend(); ++it) {
        QVERIFY(!it.value().contains("<div class=\"mdgui-paragraph\">"));
    }
}

void EpubFontTests::exportFromDialog_data()
{
    QTest::addColumn<int>("format");
    QTest::newRow("epub-applies-profile") << 3;
    QTest::newRow("html-keeps-epub-profile") << 2;
}

void EpubFontTests::exportFromDialog()
{
    QFETCH(int, format);
    if (QStandardPaths::findExecutable("pandoc").isEmpty()) { QSKIP("Pandoc is required"); }
    QTemporaryDir dir;
    QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
    settings.setValue("export/format", format);
    settings.setValue("export/directory", dir.path());
    const EpubTextOptions profile{true, "DejaVu Sans", 18.5};
    const HtmlTextOptions html{true, "DejaVu Serif", 15};
    const OdtTextOptions odt{true, "DejaVu Serif", 16};
    profile.save(settings);
    html.save(settings);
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
    const QString target = dir.filePath(format == 3 ? "from-dialog.epub" : "from-dialog.html");
    bool inspected = false, fileAccepted = false;
    QTimer responder;
    responder.setInterval(20);
    connect(&responder, &QTimer::timeout, &window, [&] {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if (!dialog) { return; }
        if (dialog->objectName() == "exportOptions") {
            auto* font = dialog->findChild<ExportEpubTextWidget*>();
            inspected = font && font->options() == profile;
            if (inspected) { dialog->accept(); } else { dialog->reject(); }
        } else if (auto* file = qobject_cast<QFileDialog*>(dialog)) {
            file->setOption(QFileDialog::DontUseNativeDialog);
            file->selectFile(target);
            fileAccepted = QMetaObject::invokeMethod(file, "accept", Qt::DirectConnection);
        } else if (qobject_cast<QMessageBox*>(dialog)) {
            // Close error/warning dialogs so an assertion reports failure, not a hang.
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
    QCOMPARE(EpubTextOptions::load(reopened), profile);
    QCOMPARE(HtmlTextOptions::load(reopened), html);
    QCOMPARE(OdtTextOptions::load(reopened), odt);
    if (format == 3) {
        QByteArray chapters;
        const auto result = entries(target);
        for (auto it = result.cbegin(); it != result.cend(); ++it) {
            if (it.key().startsWith("EPUB/text/") && it.key().endsWith(".xhtml")) { chapters += it.value(); }
        }
        QVERIFY(chapters.contains("mdgui-text-style") && chapters.contains("font-size: 18.500pt;"));
        QVERIFY(chapters.contains("<div class=\"mdgui-paragraph\">") && chapters.contains("UnsavedMarker"));
        QVERIFY(window.exportService()->warnings().join('\n').contains(QStringLiteral("семейство и размер")));
    } else {
        const auto output = readBytes(target);
        QVERIFY(output.contains("font-size: 15.000pt;") && !output.contains("font-size: 18.500pt;"));
    }
    QCOMPARE(readBytes(sourcePath), QByteArray("OriginalOnDisk"));
    QVERIFY(window.session()->document()->isModified());
    QCOMPARE(window.session()->document()->availableUndoSteps(), undoSteps);
    window.session()->document()->undo();
    QCOMPARE(window.session()->sourceText(), QString("OriginalOnDisk"));
}

QTEST_MAIN(EpubFontTests)
#include "epub_font_tests.moc"
