#include "app/export_odt_text_widget.h"
#include "app/main_window.h"
#include "document/document_session.h"
#include "export/export_service.h"
#include "export/odt_styles.h"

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
#include <QImage>
#include <QLineEdit>
#include <QLocale>
#include <QMap>
#include <QPushButton>
#include <QScopeGuard>
#include <QSettings>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QTextDocument>
#include <QTimer>
#include <limits>
#include <zip.h>

namespace {
const QString styleNs = QStringLiteral("urn:oasis:names:tc:opendocument:xmlns:style:1.0");
const QString textNs = QStringLiteral("urn:oasis:names:tc:opendocument:xmlns:text:1.0");
const QString foNs = QStringLiteral("urn:oasis:names:tc:opendocument:xmlns:xsl-fo-compatible:1.0");
const QString svgNs = QStringLiteral("urn:oasis:names:tc:opendocument:xmlns:svg-compatible:1.0");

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

bool parse(QDomDocument& document, const QByteArray& bytes)
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    return static_cast<bool>(document.setContent(bytes, QDomDocument::ParseOption::UseNamespaceProcessing));
#else
    return document.setContent(bytes, true);
#endif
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

bool replaceEntry(const QString& path, const char* name, const QByteArray& bytes)
{
    zip_t* archive = zip_open(QFile::encodeName(path).constData(), 0, nullptr);
    if (!archive) { return false; }
    const auto close = qScopeGuard([&] { if (archive) { zip_discard(archive); } });
    zip_source_t* source = zip_source_buffer(archive, bytes.constData(),
                                            static_cast<zip_uint64_t>(bytes.size()), 0);
    if (!source) { return false; }
    if (zip_file_replace(archive, static_cast<zip_uint64_t>(zip_name_locate(archive, name, 0)), source, 0) != 0) {
        zip_source_free(source);
        return false;
    }
    if (zip_close(archive) != 0) { return false; }
    archive = nullptr;
    return true;
}

QDomElement named(QDomDocument& document, const QString& tag, const QString& name)
{
    const auto nodes = document.elementsByTagNameNS(styleNs, tag);
    for (int index = 0; index < nodes.size(); ++index) {
        auto element = nodes.at(index).toElement();
        if (element.attributeNS(styleNs, "name") == name) { return element; }
    }
    return {};
}

bool completed(QSignalSpy& finished)
{
    return !finished.isEmpty() || finished.wait(15000);
}
} // namespace

class OdtFontTests : public QObject {
    Q_OBJECT
private slots:
    void validationAndSettings();
    void widgetAndDialog();
    void rejectionPreservesTarget();
    void realOdt_data();
    void realOdt();
    void malformedStyles_data();
    void malformedStyles();
    void failureAndCancellation();
    void emptyDocument();
    void exportFromDialog();
};

void OdtFontTests::validationAndSettings()
{
    OdtTextOptions options;
    QVERIFY(options.isValid());
    for (const QString& family : {QString(""), QString(" "), QString(" Bad"), QString("Bad\n"),
                                  QString("Bad{code}"), QString("Bad\\code"), QString(121, 'x'),
                                  QString("Bad's font"), QString("Bad; code")}) {
        options.family = family;
        QVERIFY(!options.isValid());
    }
    options.family = QStringLiteral("Шрифт-123 +_.,");
    QVERIFY(options.isValid());
    for (const double size : {7.9, 36.1, std::numeric_limits<double>::quiet_NaN(),
                              std::numeric_limits<double>::infinity()}) {
        options.sizePt = size;
        QString error;
        QVERIFY(!options.isValid(&error) && !error.isEmpty());
    }
    QTemporaryDir dir;
    QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
    for (const double size : {8.0, 18.5, 36.0}) {
        options = {true, "DejaVu Sans", size};
        options.save(settings);
        settings.sync();
        QSettings reopened(settings.fileName(), QSettings::IniFormat);
        QCOMPARE(OdtTextOptions::load(reopened), options);
    }
    for (const QString key : {"enabled", "family", "sizePt"}) {
        options.save(settings);
        settings.setValue("export/odtText/" + key, "invalid;code");
        QCOMPARE(OdtTextOptions::load(settings), OdtTextOptions{});
    }
    settings.clear();
    settings.setValue("export/pdfFont", "Old PDF Font");
    QCOMPARE(OdtTextOptions::load(settings), OdtTextOptions{});
    QCOMPARE(settings.value("export/pdfFont").toString(), QString("Old PDF Font"));
}

void OdtFontTests::widgetAndDialog()
{
    QTemporaryDir dir;
    QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
    const OdtTextOptions profile{true, "DejaVu Sans", 18.5};
    profile.save(settings);
    settings.setValue("export/format", 1);
    MainWindow window(settings);
    window.show();
    bool inspected = false;
    QTimer::singleShot(0, &window, [&] {
        auto* dialog = window.findChild<QDialog*>("exportOptions");
        if (!dialog) { return; }
        auto* font = dialog->findChild<ExportOdtTextWidget*>();
        auto* tabs = dialog->findChild<QTabWidget*>("exportTabs");
        auto* formats = dialog->findChild<QComboBox*>("exportFormat");
        auto* enabled = dialog->findChild<QCheckBox*>("exportOdtTextEnabled");
        auto* family = dialog->findChild<QLineEdit*>("exportOdtTextFamily");
        auto* size = dialog->findChild<QDoubleSpinBox*>("exportOdtTextSize");
        auto* buttons = dialog->findChild<QDialogButtonBox*>();
        inspected = font && tabs && tabs->count() == 5 && formats && enabled && family && size && buttons;
        if (inspected) {
            tabs->setCurrentIndex(4);
            inspected &= font->options() == profile && family->isEnabled() && size->isEnabled();
            family->setText("Bad{code}");
            inspected &= !buttons->button(QDialogButtonBox::Ok)->isEnabled();
            for (const int format : {0, 2, 3, 4}) {
                formats->setCurrentIndex(format);
                inspected &= !enabled->isEnabled() && !family->isEnabled();
            }
            family->setText(profile.family);
            formats->setCurrentIndex(1);
            inspected &= font->options() == profile && family->isEnabled();
            inspected &= dialog->width() <= 800 && dialog->height() <= 600;
            const QString screenshot = qEnvironmentVariable("MDGUI_ODT_FONT_SCREENSHOT");
            if (!screenshot.isEmpty()) { inspected &= dialog->grab().save(screenshot); }
            dialog->findChild<QPushButton*>("exportReset")->click();
            inspected &= font->options() == OdtTextOptions{} && !family->isEnabled();
        }
        dialog->reject();
    });
    auto* action = window.findChild<QAction*>("exportAction");
    QVERIFY(action);
    action->trigger();
    QVERIFY(inspected);
    QCOMPARE(OdtTextOptions::load(settings), profile);
}

void OdtFontTests::rejectionPreservesTarget()
{
    QTemporaryDir dir;
    const QString target = dir.filePath("previous.odt");
    QVERIFY(writeBytes(target, "previous"));
    ExportService service(nullptr, "/missing-pandoc", "xelatex");
    QSignalSpy started(&service, &ExportService::started);
    ExportOptions options;
    options.overwrite = true;
    options.odtText = {true, "Bad{code}", 12};
    QString error;
    QVERIFY(!service.start("Source", {}, target, ExportService::Format::Odt, options, &error));
    QVERIFY(!error.isEmpty());
    options.odtText = {true, "DejaVu Sans", 18.5};
    for (const auto format : {ExportService::Format::Pdf, ExportService::Format::Html,
                              ExportService::Format::Epub, ExportService::Format::Fb2}) {
        QVERIFY(!service.start("Source", {}, target, format, options, &error));
        QVERIFY(error.contains(QStringLiteral("только ODT")));
    }
    QVERIFY(started.isEmpty() && !service.isBusy());
    QCOMPARE(readBytes(target), QByteArray("previous"));
    QVERIFY(QDir(dir.path()).entryList({".mdgui-export-*"}, QDir::Dirs | QDir::Hidden).isEmpty());
}

void OdtFontTests::realOdt_data()
{
    QTest::addColumn<bool>("enabled");
    QTest::addColumn<QString>("family");
    QTest::addColumn<double>("size");
    QTest::addColumn<bool>("paragraph");
    QTest::newRow("disabled") << false << QString("DejaVu Serif") << 12.0 << false;
    QTest::newRow("serif-12") << true << QString("DejaVu Serif") << 12.0 << false;
    QTest::newRow("serif-18.5") << true << QString("DejaVu Serif") << 18.5 << false;
    QTest::newRow("sans-18.5") << true << QString("DejaVu Sans") << 18.5 << false;
    QTest::newRow("minimum-8") << true << QString("DejaVu Sans") << 8.0 << false;
    QTest::newRow("maximum-36") << true << QString("DejaVu Sans") << 36.0 << false;
    QTest::newRow("sans-18.5-paragraph") << true << QString("DejaVu Sans") << 18.5 << true;
}

void OdtFontTests::realOdt()
{
    QFETCH(bool, enabled);
    QFETCH(QString, family);
    QFETCH(double, size);
    QFETCH(bool, paragraph);
    const QString pandoc = QStandardPaths::findExecutable("pandoc");
    if (pandoc.isEmpty()) { QSKIP("Pandoc is required"); }
    const QLocale locale;
    const QByteArray renderer = qgetenv("MDGUI_MERMAID_RENDERER");
    const bool rendererSet = qEnvironmentVariableIsSet("MDGUI_MERMAID_RENDERER");
    const auto restore = qScopeGuard([&] {
        QLocale::setDefault(locale);
        if (rendererSet) { qputenv("MDGUI_MERMAID_RENDERER", renderer); }
        else { qunsetenv("MDGUI_MERMAID_RENDERER"); }
    });
    QLocale::setDefault(QLocale(QLocale::German, QLocale::Germany));
    qputenv("MDGUI_MERMAID_RENDERER", QByteArray(MDGUI_FAKE_MERMAID));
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
    const QString baselinePath = dir.filePath("baseline.odt");
    QVERIFY(service.start(source, sourcePath, baselinePath, ExportService::Format::Odt, baselineOptions));
    QVERIFY(completed(finished));
    QVERIFY2(finished.first().at(0).toBool(), qPrintable(finished.first().at(1).toString()));
    ExportOptions options = baselineOptions;
    options.odtText = {enabled, family, size};
    const QString target = dir.filePath("result.odt");
    finished.clear();
    QVERIFY(service.start(source, sourcePath, target, ExportService::Format::Odt, options));
    QVERIFY(completed(finished));
    QVERIFY2(finished.first().at(0).toBool(), qPrintable(finished.first().at(1).toString()));
    const auto actual = entries(target), baseline = entries(baselinePath);
    QVERIFY(!actual.isEmpty());
    QCOMPARE(actual.keys(), baseline.keys());
    for (auto it = actual.cbegin(); it != actual.cend(); ++it) {
        if (it.key() != "content.xml" && it.key() != "styles.xml" && it.key() != "meta.xml") {
            QCOMPARE(it.value(), baseline[it.key()]);
        }
    }
    QDomDocument content, original, styles, originalStyles;
    QVERIFY(parse(content, actual["content.xml"]) && parse(original, baseline["content.xml"]));
    QVERIFY(parse(styles, actual["styles.xml"]) && parse(originalStyles, baseline["styles.xml"]));
    const auto spans = content.elementsByTagNameNS(textNs, "span");
    int fonts = 0;
    for (int index = spans.size() - 1; index >= 0; --index) {
        auto span = spans.at(index).toElement();
        if (span.attributeNS(textNs, "style-name") != "MDGUIBodyText") { continue; }
        ++fonts;
        QVERIFY(span.text().startsWith("FirstMarker") || span.text().startsWith("SecondMarker")
            || span.text().startsWith("LongStart") || span.text() == QStringLiteral("Диаграмма Mermaid 1"));
        auto parent = span.parentNode();
        while (!span.firstChild().isNull()) { parent.insertBefore(span.firstChild(), span); }
        parent.removeChild(span);
    }
    QCOMPARE(fonts, enabled ? 4 : 0);
    QCOMPARE(content.toByteArray(-1), original.toByteArray(-1));
    auto font = named(styles, "style", "MDGUIBodyText");
    auto face = named(styles, "font-face", "MDGUIBodyFont");
    QCOMPARE(!font.isNull(), enabled);
    QCOMPARE(!face.isNull(), enabled);
    if (enabled) {
        QCOMPARE(font.attributeNS(styleNs, "family"), QString("text"));
        const auto properties = font.firstChildElement();
        QCOMPARE(properties.attributeNS(styleNs, "font-name"), QString("MDGUIBodyFont"));
        QCOMPARE(properties.attributeNS(foNs, "font-size"), QString::number(size, 'f', 3) + "pt");
        QCOMPARE(face.attributeNS(svgNs, "font-family"), "'" + family + "'");
        font.parentNode().removeChild(font);
        face.parentNode().removeChild(face);
    }
    QCOMPARE(styles.toByteArray(-1), originalStyles.toByteArray(-1));
    const auto before = entries(target);
    QVERIFY(OdtStyles::apply(target, options.page, 2, [] { return false; },
                             options.paragraph, options.odtText, enabled ? 4 : -1).isEmpty());
    QCOMPARE(entries(target), before); // Idempotent; no other ZIP entry is changed.
    QCOMPARE(readBytes(sourcePath), QByteArray("OriginalOnDisk"));
    QVERIFY(QDir(dir.path()).entryList({".mdgui-export-*"}, QDir::Dirs | QDir::Hidden).isEmpty());
    const QString artifacts = qEnvironmentVariable("MDGUI_ODT_FONT_ARTIFACTS");
    if (!artifacts.isEmpty()) {
        QVERIFY(QFile::copy(target, QDir(artifacts).filePath(QString::fromLatin1(QTest::currentDataTag()) + ".odt")));
        if (family == "DejaVu Sans" && size == 18.5 && !paragraph) {
            QVERIFY(QFile::copy(baselinePath, QDir(artifacts).filePath("baseline.odt")));
        }
    }
}

void OdtFontTests::malformedStyles_data()
{
    QTest::addColumn<QString>("mutation");
    for (const char* name : {"duplicate-style", "wrong-family", "nested-style", "duplicate-properties",
                             "duplicate-font", "nested-font", "missing-declarations", "count-mismatch",
                             "disabled-profile", "cancelled", "nested-span", "caption-span",
                             "counter-overflow"}) { QTest::newRow(name) << QString(name); }
}

void OdtFontTests::malformedStyles()
{
    QFETCH(QString, mutation);
    const QString pandoc = QStandardPaths::findExecutable("pandoc");
    if (pandoc.isEmpty()) { QSKIP("Pandoc is required"); }
    QTemporaryDir dir;
    const QString target = dir.filePath("result.odt");
    ExportService service(nullptr, pandoc);
    ExportOptions options;
    options.odtText = {true, "DejaVu Sans", 18.5};
    QSignalSpy finished(&service, &ExportService::finished);
    QVERIFY(service.start("BodyMarker ordinary paragraph", {}, target, ExportService::Format::Odt, options));
    QVERIFY(completed(finished));
    QVERIFY2(finished.first().at(0).toBool(), qPrintable(finished.first().at(1).toString()));
    QDomDocument styles;
    QVERIFY(parse(styles, entries(target)["styles.xml"]));
    auto font = named(styles, "style", "MDGUIBodyText");
    auto face = named(styles, "font-face", "MDGUIBodyFont");
    QVERIFY(!font.isNull() && !face.isNull());
    int expected = 1;
    if (mutation == "duplicate-style") { font.parentNode().appendChild(font.cloneNode(true)); }
    else if (mutation == "wrong-family") { font.setAttributeNS(styleNs, "style:family", "paragraph"); }
    else if (mutation == "nested-style") { styles.documentElement().appendChild(font); }
    else if (mutation == "duplicate-properties") { font.appendChild(font.firstChild().cloneNode(true)); }
    else if (mutation == "duplicate-font") { face.parentNode().appendChild(face.cloneNode(true)); }
    else if (mutation == "nested-font") { styles.documentElement().appendChild(face); }
    else if (mutation == "missing-declarations") { face.parentNode().parentNode().removeChild(face.parentNode()); }
    else if (mutation == "count-mismatch") { expected = 2; }
    else if (mutation == "disabled-profile") { options.odtText.enabled = false; }
    else if (mutation == "counter-overflow") { expected = 100001; }
    else if (mutation == "nested-span" || mutation == "caption-span") {
        QDomDocument content;
        QVERIFY(parse(content, entries(target)["content.xml"]));
        auto span = content.elementsByTagNameNS(textNs, "span").at(0).toElement();
        QVERIFY(span.attributeNS(textNs, "style-name") == "MDGUIBodyText");
        if (mutation == "nested-span") {
            auto outer = content.createElementNS(textNs, "text:span");
            span.parentNode().insertBefore(outer, span);
            outer.appendChild(span);
        } else {
            span.parentNode().toElement().setAttributeNS(textNs, "text:style-name", "MDGUIDiagramCaption");
        }
        QVERIFY(replaceEntry(target, "content.xml", content.toByteArray(-1)));
    }
    QVERIFY(replaceEntry(target, "styles.xml", styles.toByteArray(-1)));
    const auto before = readBytes(target);
    QVERIFY(!OdtStyles::apply(target, options.page, 0, [&] { return mutation == "cancelled"; },
                              options.paragraph, options.odtText, expected).isEmpty());
    QCOMPARE(readBytes(target), before);
}

void OdtFontTests::failureAndCancellation()
{
    QTemporaryDir dir;
    const QString target = dir.filePath("previous.odt");
    QVERIFY(writeBytes(target, "previous"));
    ExportOptions options;
    options.overwrite = true;
    options.odtText.enabled = true;
    // This converter omits the filter's count file: no silently unstyled ODT is published.
    const QString helper = QString::fromUtf8(MDGUI_FAKE_CONVERTER);
    ExportService service(nullptr, helper);
    for (const QString source : {QString("Source"), QString("FAIL conversion"), QString("SLOW conversion")}) {
        QSignalSpy finished(&service, &ExportService::finished);
        QVERIFY(service.start(source, {}, target, ExportService::Format::Odt, options));
        if (source.startsWith("SLOW")) { QTimer::singleShot(50, &service, &ExportService::cancel); }
        QVERIFY(completed(finished));
        QVERIFY(!finished.first().at(0).toBool());
        QCOMPARE(service.wasCancelled(), source.startsWith("SLOW"));
        QCOMPARE(readBytes(target), QByteArray("previous"));
        QVERIFY(QDir(dir.path()).entryList({".mdgui-export-*"}, QDir::Dirs | QDir::Hidden).isEmpty());
    }
}

void OdtFontTests::emptyDocument()
{
    const QString pandoc = QStandardPaths::findExecutable("pandoc");
    if (pandoc.isEmpty()) { QSKIP("Pandoc is required"); }
    QTemporaryDir dir;
    ExportService service(nullptr, pandoc);
    ExportOptions options;
    options.odtText.enabled = true;
    const QString target = dir.filePath("heading.odt");
    QSignalSpy finished(&service, &ExportService::finished);
    QVERIFY(service.start("# Only a heading", {}, target, ExportService::Format::Odt, options));
    QVERIFY(completed(finished));
    QVERIFY2(finished.first().at(0).toBool(), qPrintable(finished.first().at(1).toString()));
    QVERIFY(!entries(target)["content.xml"].contains("MDGUIBodyText"));
}

void OdtFontTests::exportFromDialog()
{
    if (QStandardPaths::findExecutable("pandoc").isEmpty()) { QSKIP("Pandoc is required"); }
    QTemporaryDir dir;
    QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
    settings.setValue("export/format", 1);
    settings.setValue("export/directory", dir.path());
    const QString sourcePath = dir.filePath("source.md");
    QVERIFY(writeBytes(sourcePath, "OriginalOnDisk"));
    MainWindow window(settings);
    window.show();
    QVERIFY(window.openDocument(sourcePath));
    window.session()->document()->setPlainText(QStringLiteral("UnsavedMarker Кириллица.\n"));
    window.session()->document()->setModified(true);
    const QString target = dir.filePath("from-dialog.odt");
    bool inspected = false, fileAccepted = false;
    QTimer responder;
    responder.setInterval(20);
    connect(&responder, &QTimer::timeout, &window, [&] {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if (!dialog) { return; }
        if (dialog->objectName() == "exportOptions") {
            auto* font = dialog->findChild<ExportOdtTextWidget*>();
            if (!font) { dialog->reject(); return; }
            font->setOptions({true, "DejaVu Sans", 18.5});
            inspected = true;
            dialog->accept();
        } else if (auto* file = qobject_cast<QFileDialog*>(dialog)) {
            file->setOption(QFileDialog::DontUseNativeDialog);
            file->selectFile(target);
            fileAccepted = QMetaObject::invokeMethod(file, "accept", Qt::DirectConnection);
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
    QCOMPARE(OdtTextOptions::load(settings), (OdtTextOptions{true, "DejaVu Sans", 18.5}));
    QVERIFY(entries(target)["content.xml"].contains("MDGUIBodyText"));
    QVERIFY(entries(target)["content.xml"].contains("UnsavedMarker"));
    QCOMPARE(readBytes(sourcePath), QByteArray("OriginalOnDisk"));
    QVERIFY(window.session()->document()->isModified());
}

QTEST_MAIN(OdtFontTests)
#include "odt_font_tests.moc"
