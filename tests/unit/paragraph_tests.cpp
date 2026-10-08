#include "app/export_paragraph_widget.h"
#include "app/main_window.h"
#include "export/export_service.h"
#include "export/html_styles.h"

#include <QCheckBox>
#include <QAction>
#include <QComboBox>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QLocale>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QSettings>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QTabWidget>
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
} // namespace

class ParagraphTests : public QObject {
    Q_OBJECT
private slots:
    void validation();
    void settings();
    void dialogKeepsProfileAndFitsScreen();
    void rejectionPreservesTarget();
    void realHtml_data();
    void realHtml();
};

void ParagraphTests::validation()
{
    ParagraphOptions paragraph;
    QVERIFY(paragraph.isValid());
    QVERIFY(HtmlStyles::paragraphHeader(paragraph).isEmpty());
    paragraph.enabled = true;
    for (const auto member : {&ParagraphOptions::firstLineMm, &ParagraphOptions::beforePt,
                              &ParagraphOptions::afterPt, &ParagraphOptions::lineSpacing}) {
        for (const double value : {-1.0, 100.0, std::numeric_limits<double>::infinity(),
                                   std::numeric_limits<double>::quiet_NaN()}) {
            auto invalid = paragraph;
            invalid.*member = value;
            QString error;
            QVERIFY(!invalid.isValid(&error));
            QVERIFY(!error.isEmpty());
            QVERIFY(HtmlStyles::paragraphHeader(invalid).isEmpty());
        }
    }
    for (const int value : {-1, 4}) {
        paragraph.alignment = static_cast<ParagraphOptions::Alignment>(value);
        QVERIFY(!paragraph.isValid());
    }
    paragraph = {};
    paragraph.enabled = true;
    paragraph.firstLineMm = 30;
    paragraph.beforePt = 72;
    paragraph.afterPt = 72;
    paragraph.lineSpacing = 3;
    QVERIFY(paragraph.isValid());
    paragraph.firstLineMm = paragraph.beforePt = paragraph.afterPt = 0;
    paragraph.lineSpacing = 1;
    QVERIFY(paragraph.isValid());
    paragraph.lineSpacing = 0.9;
    QVERIFY(!paragraph.isValid());
}

void ParagraphTests::settings()
{
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("settings.ini"));
    QSettings settings(path, QSettings::IniFormat);
    ExportParagraphWidget input(settings);
    QCOMPARE(input.options(), ParagraphOptions{});
    ParagraphOptions paragraph;
    paragraph.enabled = true;
    paragraph.alignment = ParagraphOptions::Alignment::Justify;
    paragraph.firstLineMm = 7.5;
    paragraph.beforePt = 3.5;
    paragraph.afterPt = 12;
    paragraph.lineSpacing = 1.6;
    input.setOptions(paragraph);
    input.save(settings);
    settings.sync();
    QSettings reloaded(path, QSettings::IniFormat);
    ExportParagraphWidget restored(reloaded);
    QCOMPARE(restored.options(), paragraph);
    auto* enabled = restored.findChild<QCheckBox*>(QStringLiteral("exportParagraphEnabled"));
    auto* alignment = restored.findChild<QComboBox*>(QStringLiteral("exportParagraphAlignment"));
    QVERIFY(enabled->isChecked() && alignment->isEnabled());
    restored.setSupported(false);
    QVERIFY(!enabled->isEnabled() && !alignment->isEnabled());
    QCOMPARE(restored.options(), paragraph);
    restored.setSupported(true);
    QVERIFY(enabled->isEnabled() && alignment->isEnabled());
    restored.setOptions({});
    QVERIFY(!enabled->isChecked() && !alignment->isEnabled());
    restored.save(reloaded);
    reloaded.sync();
    QSettings resetSettings(path, QSettings::IniFormat);
    ExportParagraphWidget reset(resetSettings);
    QCOMPARE(reset.options(), ParagraphOptions{});
    for (const auto& corruption : {qMakePair(QStringLiteral("enabled"), QVariant("broken")),
             qMakePair(QStringLiteral("alignment"), QVariant(42)),
             qMakePair(QStringLiteral("firstLineMm"), QVariant(-1)),
             qMakePair(QStringLiteral("beforePt"), QVariant("NaN")),
             qMakePair(QStringLiteral("afterPt"), QVariant(73)),
             qMakePair(QStringLiteral("lineSpacing"), QVariant("Inf"))}) {
        settings.clear();
        input.setOptions(paragraph);
        input.save(settings);
        settings.setValue(QStringLiteral("export/paragraph/") + corruption.first, corruption.second);
        ExportParagraphWidget corrupt(settings);
        QCOMPARE(corrupt.options(), ParagraphOptions{});
    }
}

void ParagraphTests::rejectionPreservesTarget()
{
    QTemporaryDir dir;
    const QString target = dir.filePath(QStringLiteral("old.html"));
    QVERIFY(writeBytes(target, "previous"));
    ExportService service(nullptr, QStringLiteral("/missing-pandoc"));
    QSignalSpy started(&service, &ExportService::started);
    ExportOptions options;
    options.overwrite = true;
    options.paragraph.enabled = true;
    for (const auto format : {ExportService::Format::Pdf, ExportService::Format::Odt,
                              ExportService::Format::Epub, ExportService::Format::Fb2}) {
        QString error;
        QVERIFY(!service.start("# Source", {}, target, format, options, &error));
        QVERIFY(error.contains(QStringLiteral("абзаца")));
    }
    for (const double invalid : {-1.0, 73.0, std::numeric_limits<double>::infinity(),
                                 std::numeric_limits<double>::quiet_NaN()}) {
        options.paragraph.afterPt = invalid;
        QString error;
        QVERIFY(!service.start("# Source", {}, target, ExportService::Format::Html, options, &error));
        QVERIFY(!error.isEmpty());
    }
    QVERIFY(started.isEmpty() && !service.isBusy());
    QCOMPARE(readBytes(target), QByteArray("previous"));
    QVERIFY(QDir(dir.path()).entryList({".mdgui-export-*"}, QDir::Dirs | QDir::Hidden).isEmpty());
}

void ParagraphTests::dialogKeepsProfileAndFitsScreen()
{
    QTemporaryDir dir;
    QSettings settings(dir.filePath(QStringLiteral("settings.ini")), QSettings::IniFormat);
    ExportParagraphWidget input(settings);
    ParagraphOptions paragraph;
    paragraph.enabled = true;
    paragraph.alignment = ParagraphOptions::Alignment::Justify;
    paragraph.firstLineMm = 7.5;
    paragraph.beforePt = 3.5;
    paragraph.afterPt = 12;
    paragraph.lineSpacing = 1.6;
    input.setOptions(paragraph);
    input.save(settings);
    MainWindow window(settings);
    window.show();
    bool verified = false;
    QTimer::singleShot(0, &window, [&] {
        auto* dialog = window.findChild<QDialog*>(QStringLiteral("exportOptions"));
        if (!dialog) { return; }
        auto* tabs = dialog->findChild<QTabWidget*>(QStringLiteral("exportTabs"));
        auto* formats = dialog->findChild<QComboBox*>(QStringLiteral("exportFormat"));
        // QWidget subclasses without Q_OBJECT cannot be used with findChild<T*>.
        // Locate the panel through its tab, whose order is part of this UI contract.
        if (tabs && tabs->count() == 4 && formats) {
            auto* panel = static_cast<ExportParagraphWidget*>(tabs->widget(2));
            auto* enabled = panel->findChild<QCheckBox*>(QStringLiteral("exportParagraphEnabled"));
            auto* alignment = panel->findChild<QComboBox*>(QStringLiteral("exportParagraphAlignment"));
            verified = panel->options() == paragraph && enabled && alignment
                && enabled->isEnabled() && alignment->isEnabled();
            formats->setCurrentIndex(0);
            verified &= !enabled->isEnabled() && !alignment->isEnabled() && panel->options() == paragraph;
            formats->setCurrentIndex(2);
            verified &= enabled->isEnabled() && alignment->isEnabled() && panel->options() == paragraph;
            tabs->setCurrentIndex(2);
            verified &= dialog->height() <= 600;
            const QString screenshot = qEnvironmentVariable("MDGUI_PARAGRAPH_SCREENSHOT");
            if (!screenshot.isEmpty()) { verified &= dialog->grab().save(screenshot); }
        }
        dialog->reject();
    });
    window.findChild<QAction*>(QStringLiteral("exportAction"))->trigger();
    QVERIFY(verified);
    QVERIFY(!window.exportService()->isBusy());
}

void ParagraphTests::realHtml_data()
{
    QTest::addColumn<int>("alignment");
    QTest::addColumn<bool>("enabled");
    QTest::newRow("disabled-original-styles") << 0 << false;
    QTest::newRow("left") << 0 << true;
    QTest::newRow("justify") << 1 << true;
    QTest::newRow("center") << 2 << true;
    QTest::newRow("right") << 3 << true;
}

void ParagraphTests::realHtml()
{
    QFETCH(int, alignment);
    QFETCH(bool, enabled);
    const QString pandoc = QStandardPaths::findExecutable(QStringLiteral("pandoc"));
    if (pandoc.isEmpty()) { QSKIP("Pandoc is required"); }
    const QLocale locale = QLocale();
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
    const QString sourcePath = dir.filePath(QStringLiteral("source.md"));
    QVERIFY(writeBytes(sourcePath, "OriginalOnDisk"));
    QImage image(24, 24, QImage::Format_RGB32);
    image.fill(Qt::blue);
    QVERIFY(image.save(dir.filePath(QStringLiteral("ordinary.png"))));
    const QString source = QStringLiteral("# Заголовок\n\nFirst **жирный** and `inline`.\n\nSecond paragraph.\n\n"
        "- List paragraph.\n\n  List continuation.\n\n> Quote paragraph.\n\n"
        "| Key | Value |\n| --- | --- |\n| A | Б |\n\n"
        "```cpp\n// Русский комментарий\nint value = 42;\n```\n\n"
        "![Ordinary](ordinary.png)\n\n![](ordinary.png)\n\n"
        "[![Linked](ordinary.png)](https://example.org/)\n\n```mermaid\nA\n```\n");
    ExportService service(nullptr, pandoc);
    QSignalSpy finished(&service, &ExportService::finished);
    const QString baselinePath = dir.filePath(QStringLiteral("baseline.html"));
    QVERIFY(service.start(source, sourcePath, baselinePath, ExportService::Format::Html));
    QVERIFY(!finished.isEmpty() || finished.wait(15000));
    QVERIFY2(finished.first().at(0).toBool(), qPrintable(finished.first().at(1).toString()));
    const QString baseline = QString::fromUtf8(readBytes(baselinePath));
    finished.clear();
    ExportOptions options;
    options.paragraph.enabled = enabled;
    options.paragraph.alignment = static_cast<ParagraphOptions::Alignment>(alignment);
    options.paragraph.firstLineMm = 7.5;
    options.paragraph.beforePt = 3.5;
    options.paragraph.afterPt = 12;
    options.paragraph.lineSpacing = 1.6;
    const QString target = dir.filePath(QStringLiteral("Абзац ' #%.html"));
    QVERIFY(service.start(source, sourcePath, target, ExportService::Format::Html, options));
    QVERIFY(!finished.isEmpty() || finished.wait(15000));
    QVERIFY2(finished.first().at(0).toBool(), qPrintable(finished.first().at(1).toString()));
    const QString html = QString::fromUtf8(readBytes(target));
    const QString artifacts = qEnvironmentVariable("MDGUI_PARAGRAPH_ARTIFACTS");
    if (!artifacts.isEmpty()) {
        const QString artifact = QDir(artifacts).filePath(
            QString::fromLatin1(QTest::currentDataTag()) + QStringLiteral(".html"));
        QVERIFY(!QFileInfo::exists(artifact));
        QVERIFY(writeBytes(artifact, html.toUtf8()));
    }
    const QRegularExpression body(QStringLiteral("<body>[\\s\\S]*?</body>"));
    QVERIFY(body.match(html).hasMatch() && body.match(baseline).hasMatch());
    QString content = body.match(html).captured();
    const QRegularExpression wrapper(QStringLiteral("<div class=\"mdgui-paragraph\">\\s*(<p>[\\s\\S]*?</p>)\\s*</div>"));
    auto matches = wrapper.globalMatch(content);
    int count = 0;
    while (matches.hasNext()) {
        const auto match = matches.next();
        ++count;
        QVERIFY(match.captured(1).contains(QStringLiteral("First"))
            || match.captured(1).contains(QStringLiteral("Second")));
    }
    QCOMPARE(count, enabled ? 2 : 0);
    content.replace(wrapper, QStringLiteral("\\1"));
    const QRegularExpression betweenTags(QStringLiteral(">\\s+<"));
    content.replace(betweenTags, QStringLiteral("><"));
    QString expectedContent = body.match(baseline).captured();
    expectedContent.replace(betweenTags, QStringLiteral("><"));
    QCOMPARE(content, expectedContent);
    const QRegularExpression defaultStyle(QStringLiteral("<style>[\\s\\S]*?</style>"));
    QVERIFY(defaultStyle.match(html).hasMatch());
    QCOMPARE(defaultStyle.match(html).captured(), defaultStyle.match(baseline).captured());
    const QByteArray css = HtmlStyles::paragraphHeader(options.paragraph);
    if (enabled) {
        const QStringList alignments = {"left", "justify", "center", "right"};
        QVERIFY(css.contains(("text-align: " + alignments[alignment] + ";").toUtf8()));
        QVERIFY(css.contains("text-indent: 7.500mm;") && css.contains("margin-top: 3.500pt;"));
        QVERIFY(css.contains("margin-bottom: 12.000pt;") && css.contains("line-height: 1.600;"));
        const QRegularExpression style(QStringLiteral(
            "<style\\b[^>]*id=\"mdgui-paragraph-style\"[^>]*>[\\s\\S]*?</style>"));
        const auto captured = style.match(html);
        QVERIFY(captured.hasMatch());
        // Pandoc indents header includes; whitespace is not a CSS value change.
        QCOMPARE(captured.captured().simplified(), QString::fromUtf8(css).simplified());
    } else {
        QVERIFY(!html.contains(QStringLiteral("mdgui-paragraph")));
    }
    QVERIFY(html.contains(QStringLiteral("data:image/png;base64,")));
    QVERIFY(html.contains(QStringLiteral("data:image/svg+xml")));
    QVERIFY(!html.contains(QStringLiteral(".mdgui-export-")));
    QCOMPARE(readBytes(sourcePath), QByteArray("OriginalOnDisk"));
    QVERIFY(QDir(dir.path()).entryList({".mdgui-export-*"}, QDir::Dirs | QDir::Hidden).isEmpty());
}

QTEST_MAIN(ParagraphTests)
#include "paragraph_tests.moc"
