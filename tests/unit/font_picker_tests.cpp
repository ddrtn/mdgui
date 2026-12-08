#include "app/export_epub_text_widget.h"
#include "app/export_html_text_widget.h"
#include "app/export_odt_text_widget.h"
#include "app/font_family_picker.h"
#include "app/main_window.h"
#include "document/document_session.h"
#include "editor/markdown_editor.h"
#include "export/export_service.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFontDatabase>
#include <QFontDialog>
#include <QLineEdit>
#include <QPushButton>
#include <QScopeGuard>
#include <QSettings>
#include <QSignalSpy>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QTextDocument>
#include <QTimer>

namespace {
QString installedFamily(bool monospaced)
{
    // systemFont(FixedFont) may return the "monospace" alias, not a family name.
    for (const auto& family : QFontDatabase::families()) {
        if (!monospaced || QFontDatabase::isFixedPitch(family)) { return family; }
    }
    return {};
}

bool choose(FontFamilyPicker* picker, const QString& family, bool accept,
            bool monospaced, const QString& screenshot = {})
{
    auto* button = picker->findChild<QPushButton*>();
    if (!button || !button->isEnabled()) { return false; }
    bool inspected = false;
    QTimer::singleShot(0, picker, [&] {
        auto* dialog = qobject_cast<QFontDialog*>(QApplication::activeModalWidget());
        if (!dialog) { return; }
        inspected = dialog->objectName() == QStringLiteral("fontFamilyDialog")
            && dialog->testOption(QFontDialog::MonospacedFonts) == monospaced
            && dialog->testOption(QFontDialog::DontUseNativeDialog);
        QFont font(family, 24, QFont::Bold, true);
        dialog->setCurrentFont(font);
        if (!screenshot.isEmpty()) {
            inspected &= dialog->grab().save(screenshot);
        }
        if (accept) { dialog->accept(); }
        else { dialog->reject(); }
    });
    button->click();
    return inspected;
}
} // namespace

class FontPickerTests : public QObject {
    Q_OBJECT
private slots:
    void selection_data();
    void selection();
    void profiles_data();
    void profiles();
    void exportDialog();
};

void FontPickerTests::selection_data()
{
    QTest::addColumn<bool>("accept");
    QTest::addColumn<bool>("monospaced");
    QTest::newRow("family-accepted") << true << false;
    QTest::newRow("family-cancelled") << false << false;
    QTest::newRow("mono-accepted") << true << true;
    QTest::newRow("mono-cancelled") << false << true;
}

void FontPickerTests::selection()
{
    QFETCH(bool, accept);
    QFETCH(bool, monospaced);
    const QString family = installedFamily(monospaced);
    QVERIFY(QFontDatabase::families().contains(family));
    FontFamilyPicker picker(QStringLiteral("testFont"), nullptr, monospaced);
    picker.setText(QStringLiteral("Font installed on another computer"));
    picker.show();
    QSignalSpy changed(&picker, &FontFamilyPicker::textChanged);
    const auto initialFont = picker.font();
    QVERIFY(choose(&picker, family, accept, monospaced));
    QCOMPARE(picker.text(), accept ? family : QString("Font installed on another computer"));
    QCOMPARE(changed.count(), accept ? 1 : 0);
    QCOMPARE(picker.font(), initialFont);
    auto* edit = picker.findChild<QLineEdit*>("testFont");
    QVERIFY(edit);
    QCOMPARE(edit->text(), picker.text());
    edit->setText(QStringLiteral("Шрифт другого компьютера"));
    QCOMPARE(picker.text(), QStringLiteral("Шрифт другого компьютера"));
    picker.setEnabled(false);
    QVERIFY(!edit->isEnabled());
    QVERIFY(!picker.findChild<QPushButton*>()->isEnabled());
    picker.setEnabled(true);
    QVERIFY(edit->isEnabled() && picker.findChild<QPushButton*>()->isEnabled());
}

void FontPickerTests::profiles_data()
{
    QTest::addColumn<QString>("format");
    for (const char* format : {"Odt", "Html", "Epub"}) {
        QTest::newRow(format) << QString::fromLatin1(format);
    }
}

void FontPickerTests::profiles()
{
    QFETCH(QString, format);
    QTemporaryDir dir;
    QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
    ExportOdtTextWidget odt(settings);
    ExportHtmlTextWidget html(settings);
    ExportEpubTextWidget epub(settings);
    odt.setSupported(true);
    html.setSupported(true);
    epub.setSupported(true);
    QWidget* widget = format == "Odt" ? static_cast<QWidget*>(&odt)
        : format == "Html" ? static_cast<QWidget*>(&html) : static_cast<QWidget*>(&epub);
    const QString base = "export" + format + "Text";
    auto* enabled = widget->findChild<QCheckBox*>(base + "Enabled");
    auto* picker = widget->findChild<FontFamilyPicker*>(base + "FamilyPicker");
    auto* size = widget->findChild<QDoubleSpinBox*>(base + "Size");
    QVERIFY(enabled && picker && size);
    auto* button = picker->findChild<QPushButton*>();
    QVERIFY(!button->isEnabled());
    enabled->setChecked(true);
    QVERIFY(button->isEnabled());
    size->setValue(18.5);
    widget->show();
    const QString family = installedFamily(true);
    QVERIFY(!family.isEmpty());
    QVERIFY(choose(picker, family, true, false));
    QCOMPARE(size->value(), 18.5); // Font dialog size/style must not change the export profile.
    QCOMPARE(settings.allKeys().size(), 0);
    if (format == "Odt") {
        QCOMPARE(odt.options().family, family);
        odt.save(settings);
        QCOMPARE(OdtTextOptions::load(settings), odt.options());
        odt.setSupported(false);
        QVERIFY(!button->isEnabled());
        odt.setOptions({});
        QCOMPARE(odt.options(), OdtTextOptions{});
    } else if (format == "Html") {
        QCOMPARE(html.options().family, family);
        html.save(settings);
        QCOMPARE(HtmlTextOptions::load(settings), html.options());
        html.setSupported(false);
        QVERIFY(!button->isEnabled());
        html.setOptions({});
        QCOMPARE(html.options(), HtmlTextOptions{});
    } else {
        QCOMPARE(epub.options().family, family);
        epub.save(settings);
        QCOMPARE(EpubTextOptions::load(settings), epub.options());
        epub.setSupported(false);
        QVERIFY(!button->isEnabled());
        epub.setOptions({});
        QCOMPARE(epub.options(), EpubTextOptions{});
    }
    QVERIFY(!button->isEnabled());
}

void FontPickerTests::exportDialog()
{
    QTemporaryDir dir;
    QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
    settings.setValue("export/format", 0);
    settings.setValue("export/pdfSizePt", 12);
    settings.setValue("export/pdfFont", "Original PDF font");
    settings.setValue("export/pdfMonoFont", "Original PDF mono font");
    MainWindow window(settings);
    window.editor()->insertPlainText(QStringLiteral("# Несохранённый текст\n"));
    const auto source = window.session()->sourceText();
    const auto undo = window.session()->document()->availableUndoSteps();
    QSignalSpy started(window.exportService(), &ExportService::started);
    bool inspected = false;
    QTimer::singleShot(0, &window, [&] {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if (!dialog) { return; }
        const auto close = qScopeGuard([&] { dialog->reject(); });
        auto* formats = dialog->findChild<QComboBox*>("exportFormat");
        auto* size = dialog->findChild<QComboBox*>("exportPdfSize");
        auto* tabs = dialog->findChild<QTabWidget*>("exportTabs");
        QVERIFY(formats && size && tabs);
        const QString general = installedFamily(false);
        const QString mono = installedFamily(true);
        QVERIFY(!general.isEmpty() && !mono.isEmpty());
        const QString artifactDir = qEnvironmentVariable("MDGUI_UI_ARTIFACT_DIR");
        const auto artifact = [&](const QString& name) {
            const QString prefix = dialog->devicePixelRatioF() > 1 ? "hidpi-" : "";
            return artifactDir.isEmpty() ? QString() : QDir(artifactDir).filePath(prefix + name);
        };
        auto* pdf = dialog->findChild<FontFamilyPicker*>("exportPdfFontPicker");
        auto* code = dialog->findChild<FontFamilyPicker*>("exportPdfMonoFontPicker");
        QVERIFY(pdf && code);
        QVERIFY(choose(pdf, general, true, false, artifact("font-family-dialog.png")));
        QVERIFY(choose(code, mono, true, true, artifact("font-code-dialog.png")));
        QCOMPARE(size->currentData().toInt(), 12);
        if (!artifactDir.isEmpty()) { QVERIFY(dialog->grab().save(artifact("font-pdf-options.png"))); }
        for (const int format : {1, 2, 3}) {
            formats->setCurrentIndex(format);
            tabs->setCurrentIndex(4);
            const QString base = format == 1 ? "exportOdtText"
                : format == 2 ? "exportHtmlText" : "exportEpubText";
            auto* enabled = dialog->findChild<QCheckBox*>(base + "Enabled");
            auto* picker = dialog->findChild<FontFamilyPicker*>(base + "FamilyPicker");
            QVERIFY(enabled && picker);
            QVERIFY(!picker->findChild<QPushButton*>()->isEnabled());
            enabled->setChecked(true);
            QVERIFY(choose(picker, mono, true, false));
            QVERIFY(!pdf->findChild<QPushButton*>()->isEnabled());
            QVERIFY(!code->findChild<QPushButton*>()->isEnabled());
            QCOMPARE(pdf->text(), general);
            QCOMPARE(code->text(), mono);
            if (format == 3 && !artifactDir.isEmpty()) {
                QVERIFY(dialog->grab().save(artifact("font-epub-options.png")));
            }
        }
        formats->setCurrentIndex(0);
        QVERIFY(pdf->findChild<QPushButton*>()->isEnabled());
        QVERIFY(code->findChild<QPushButton*>()->isEnabled());
        dialog->findChild<QPushButton*>("exportReset")->click();
        QCOMPARE(pdf->text(), QStringLiteral("DejaVu Serif"));
        QCOMPARE(code->text(), QStringLiteral("DejaVu Sans Mono"));
        QCOMPARE(size->currentData().toInt(), 0);
        QCOMPARE(dialog->findChild<ExportOdtTextWidget*>()->options(), OdtTextOptions{});
        QCOMPARE(dialog->findChild<ExportHtmlTextWidget*>()->options(), HtmlTextOptions{});
        QCOMPARE(dialog->findChild<ExportEpubTextWidget*>()->options(), EpubTextOptions{});
        inspected = true;
    });
    auto* action = window.findChild<QAction*>("exportAction");
    QVERIFY(action);
    action->trigger();
    QVERIFY(inspected);
    QCOMPARE(settings.value("export/pdfFont").toString(), QStringLiteral("Original PDF font"));
    QCOMPARE(settings.value("export/pdfMonoFont").toString(), QStringLiteral("Original PDF mono font"));
    QCOMPARE(settings.value("export/pdfSizePt").toInt(), 12);
    QCOMPARE(OdtTextOptions::load(settings), OdtTextOptions{});
    QCOMPARE(HtmlTextOptions::load(settings), HtmlTextOptions{});
    QCOMPARE(EpubTextOptions::load(settings), EpubTextOptions{});
    QCOMPARE(started.count(), 0);
    QCOMPARE(window.session()->sourceText(), source);
    QCOMPARE(window.session()->document()->availableUndoSteps(), undo);
    QVERIFY(window.session()->document()->isModified());
    window.editor()->undo();
    QVERIFY(window.session()->sourceText().isEmpty());
}

QTEST_MAIN(FontPickerTests)
#include "font_picker_tests.moc"
