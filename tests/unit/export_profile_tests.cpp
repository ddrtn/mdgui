#include "app/export_diagram_widget.h"
#include "app/export_epub_text_widget.h"
#include "app/export_html_text_widget.h"
#include "app/export_odt_text_widget.h"
#include "app/export_page_widget.h"
#include "app/export_paragraph_widget.h"
#include "app/main_window.h"
#include "document/document_session.h"
#include "export/export_profiles.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFile>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QScopeGuard>
#include <QSettings>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QTextDocument>
#include <QTimer>
#include <limits>

namespace {
constexpr auto key = "export/namedProfiles";

ExportProfile sample()
{
    ExportProfile p;
    p.name = "Печать лекций";
    auto& o = p.options;
    o.title = "Not reusable";
    o.author = "Document author";
    o.overwrite = true;
    o.pdfFont = "DejaVu Sans";
    o.pdfMonoFont = "Liberation Mono";
    o.pdfText.size = PdfTextOptions::Size::Pt12;
    o.pdfVectorMath = true;
    o.odtEditableMath = true;
    o.htmlEpubMathml = true;
    o.page = {PageOptions::Paper::Custom, true, 220, 310, 12, 14, 16, 18};
    o.paragraph = {true, ParagraphOptions::Alignment::Justify, 7.5, 3, 9, 1.5};
    o.odtText = {true, "Liberation Serif", 13.5};
    o.htmlText = {false, "DejaVu Sans", 17};
    o.epubText = {true, "DejaVu Serif", 18.5};
    o.diagrams.dpi = 300;
    o.diagrams.dark = true;
    o.diagrams.keepSourceOnError = true;
    o.diagrams.overflow = DiagramOptions::OverflowPolicy::Paginate;
    return p;
}

void compare(const ExportOptions& actual, const ExportOptions& expected)
{
    QCOMPARE(actual.pdfFont, expected.pdfFont);
    QCOMPARE(actual.pdfMonoFont, expected.pdfMonoFont);
    QCOMPARE(actual.pdfText, expected.pdfText);
    QCOMPARE(actual.pdfVectorMath, expected.pdfVectorMath);
    QCOMPARE(actual.odtEditableMath, expected.odtEditableMath);
    QCOMPARE(actual.htmlEpubMathml, expected.htmlEpubMathml);
    QCOMPARE(actual.page, expected.page);
    QCOMPARE(actual.paragraph, expected.paragraph);
    QCOMPARE(actual.odtText, expected.odtText);
    QCOMPARE(actual.htmlText, expected.htmlText);
    QCOMPARE(actual.epubText, expected.epubText);
    QCOMPARE(actual.diagrams.dpi, expected.diagrams.dpi);
    QCOMPARE(actual.diagrams.dark, expected.diagrams.dark);
    QCOMPARE(actual.diagrams.keepSourceOnError, expected.diagrams.keepSourceOnError);
    QCOMPARE(actual.diagrams.overflow, expected.diagrams.overflow);
    QCOMPARE(actual.diagrams.maximumWidthMm, 0);
    QCOMPARE(actual.diagrams.maximumHeightMm, 0);
}

void input(QObject* context, const QString& text, bool accept = true)
{
    QTimer::singleShot(0, context, [text, accept] {
        auto* dialog = qobject_cast<QInputDialog*>(QApplication::activeModalWidget());
        QVERIFY(dialog);
        dialog->setTextValue(text);
        if (accept) { dialog->accept(); } else { dialog->reject(); }
    });
}

void answer(QObject* context, QMessageBox::StandardButton choice)
{
    QTimer::singleShot(0, context, [choice] {
        auto* dialog = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
        QVERIFY(dialog);
        dialog->button(choice)->click();
    });
}
} // namespace

class ExportProfileTests : public QObject {
    Q_OBJECT
private slots:
    void roundTrip_data();
    void roundTrip();
    void namesAndCrud();
    void invalid_data();
    void invalid();
    void corrupt_data();
    void corrupt();
    void capacity();
    void legacyProfiles();
    void legacyProfiles_data();
    void inaccessibleSettings();
    void dialogWorkflow();
};

void ExportProfileTests::roundTrip_data()
{
    QTest::addColumn<int>("format");
    for (int i = 0; i < 5; ++i) { QTest::newRow(qPrintable(QString::number(i))) << i; }
}

void ExportProfileTests::roundTrip()
{
    QFETCH(int, format);
    QTemporaryDir dir;
    auto profile = sample();
    profile.format = static_cast<ExportService::Format>(format);
    {
        QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
        settings.setValue("export/directory", "/previous/output");
        settings.setValue("export/author", "Previous author");
        settings.setValue("export/pdfFont", "Previous font");
        QString error;
        QVERIFY2(ExportProfiles::save(settings, profile, false, &error), qPrintable(error));
        QCOMPARE(settings.value("export/directory").toString(), "/previous/output");
        QCOMPARE(settings.value("export/author").toString(), "Previous author");
        QCOMPARE(settings.value("export/pdfFont").toString(), "Previous font");
        QVERIFY(!settings.value(key).toByteArray().contains("Document author"));
        QVERIFY(!settings.value(key).toByteArray().contains("Not reusable"));
        QVERIFY(!settings.value(key).toByteArray().contains("overwrite"));
    }
    QSettings reopened(dir.filePath("settings.ini"), QSettings::IniFormat);
    QString error;
    const auto profiles = ExportProfiles::load(reopened, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(profiles.size(), 1);
    QCOMPARE(profiles[0].name, profile.name);
    QCOMPARE(profiles[0].format, profile.format);
    compare(profiles[0].options, profile.options);
    QVERIFY(profiles[0].options.title.isEmpty() && profiles[0].options.author.isEmpty());
    QVERIFY(!profiles[0].options.overwrite);
}

void ExportProfileTests::namesAndCrud()
{
    QTemporaryDir dir;
    QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
    auto profile = sample();
    profile.name = "  Е\u0308ж / A4  ";
    QVERIFY(ExportProfiles::save(settings, profile, false));
    QCOMPARE(ExportProfiles::load(settings).first().name, "Ёж / A4");
    profile.name = "ёж / a4";
    const auto before = settings.value(key);
    QVERIFY(!ExportProfiles::save(settings, profile, false));
    QCOMPARE(settings.value(key), before);
    profile.options.page.paper = PageOptions::Paper::A5;
    QVERIFY(ExportProfiles::save(settings, profile, true));
    QVERIFY(ExportProfiles::rename(settings, profile.name, "Учебник"));
    profile.name = "Другой";
    QVERIFY(ExportProfiles::save(settings, profile, false));
    const auto two = settings.value(key);
    QVERIFY(!ExportProfiles::rename(settings, "Учебник", "другой"));
    QVERIFY(!ExportProfiles::rename(settings, "Учебник", "  "));
    QVERIFY(!ExportProfiles::remove(settings, "Нет"));
    profile.name = "Нет";
    QVERIFY(!ExportProfiles::save(settings, profile, true));
    QCOMPARE(settings.value(key), two);
    QVERIFY(ExportProfiles::rename(settings, "Учебник", "УЧЕБНИК"));
    QVERIFY(ExportProfiles::remove(settings, "учебник"));
    QCOMPARE(ExportProfiles::load(settings).size(), 1);
    QVERIFY(ExportProfiles::remove(settings, "Другой"));
    QVERIFY(ExportProfiles::load(settings).isEmpty());
}

void ExportProfileTests::invalid_data()
{
    QTest::addColumn<int>("mutation");
    for (int i = 0; i < 12; ++i) { QTest::newRow(qPrintable(QString::number(i))) << i; }
}

void ExportProfileTests::invalid()
{
    QFETCH(int, mutation);
    QTemporaryDir dir;
    QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
    auto p = sample();
    QVERIFY(ExportProfiles::save(settings, p, false));
    const auto before = settings.value(key);
    switch (mutation) {
    case 0: p.name = " "; break;
    case 1: p.name = QString(81, 'x'); break;
    case 2: p.name = "First\nSecond"; break;
    case 3: p.format = static_cast<ExportService::Format>(99); break;
    case 4: p.options.page.leftMm = 200; break;
    case 5: p.options.paragraph.lineSpacing = std::numeric_limits<double>::quiet_NaN(); break;
    case 6: p.options.pdfText.size = static_cast<PdfTextOptions::Size>(13); break;
    case 7: p.options.pdfFont = "bad\\font"; break;
    case 8: p.options.epubText.family = "bad\nfont"; break;
    case 9: p.options.diagrams.dpi = 600; break;
    case 10: p.options.diagrams.maximumWidthMm = 100; break;
    case 11: p.options.diagrams.overflow = static_cast<DiagramOptions::OverflowPolicy>(99); break;
    }
    QString error;
    QVERIFY(!ExportProfiles::save(settings, p, true, &error));
    QVERIFY(!error.isEmpty());
    QCOMPARE(settings.value(key), before);
}

void ExportProfileTests::corrupt_data()
{
    QTest::addColumn<int>("mutation");
    for (int i = 0; i < 14; ++i) { QTest::newRow(qPrintable(QString::number(i))) << i; }
}

void ExportProfileTests::corrupt()
{
    QFETCH(int, mutation);
    QTemporaryDir dir;
    QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
    QVERIFY(ExportProfiles::save(settings, sample(), false));
    auto object = QJsonDocument::fromJson(settings.value(key).toByteArray()).object();
    auto profiles = object["profiles"].toArray();
    auto p = profiles[0].toObject();
    if (mutation == 0) { object["version"] = 99; }
    if (mutation == 1) { p["format"] = "PDF"; }
    if (mutation == 2) { p["format"] = 0.5; }
    if (mutation == 3) { p.remove("page"); }
    if (mutation == 4) { p["converter"] = "/bin/other"; }
    if (mutation == 8) { p.remove("pdfVectorMath"); }
    if (mutation == 9) { p["pdfVectorMath"] = "true"; }
    if (mutation == 10) { p.remove("odtEditableMath"); }
    if (mutation == 11) { p["odtEditableMath"] = 1; }
    if (mutation == 12) { p.remove("htmlEpubMathml"); }
    if (mutation == 13) { p["htmlEpubMathml"] = "true"; }
    profiles[0] = p;
    if (mutation == 5) { profiles.append(p); }
    object["profiles"] = profiles;
    const auto broken = mutation == 6 ? QByteArray("{bad") : mutation == 7 ? QByteArray(262145, 'x')
        : QJsonDocument(object).toJson();
    settings.setValue(key, broken);
    settings.sync();
    QString error;
    QVERIFY(ExportProfiles::load(settings, &error).isEmpty());
    QVERIFY(!error.isEmpty());
    QVERIFY(!ExportProfiles::save(settings, sample(), false, &error));
    QVERIFY(!ExportProfiles::rename(settings, sample().name, "New", &error));
    QVERIFY(!ExportProfiles::remove(settings, sample().name, &error));
    QCOMPARE(settings.value(key).toByteArray(), broken);
}

void ExportProfileTests::legacyProfiles_data()
{
    QTest::addColumn<int>("version");
    QTest::newRow("v1") << 1;
    QTest::newRow("v2") << 2;
    QTest::newRow("v3") << 3;
}

void ExportProfileTests::legacyProfiles()
{
    QFETCH(int, version);
    QTemporaryDir dir;
    QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
    QVERIFY(ExportProfiles::save(settings, sample(), false));
    auto object = QJsonDocument::fromJson(settings.value(key).toByteArray()).object();
    auto profiles = object["profiles"].toArray();
    auto profile = profiles[0].toObject();
    if (version == 1) { profile.remove("pdfVectorMath"); }
    if (version < 3) { profile.remove("odtEditableMath"); }
    profile.remove("htmlEpubMathml");
    profiles[0] = profile;
    object["profiles"] = profiles;
    object["version"] = version;
    const auto legacy = QJsonDocument(object).toJson();
    settings.setValue(key, legacy);
    QString error;
    const auto loaded = ExportProfiles::load(settings, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(loaded.size(), 1);
    auto expected = sample();
    expected.options.pdfVectorMath = version >= 2;
    expected.options.odtEditableMath = version == 3;
    expected.options.htmlEpubMathml = false;
    compare(loaded.first().options, expected.options);
    QCOMPARE(settings.value(key).toByteArray(), legacy); // Reading must not migrate settings.
    QVERIFY(ExportProfiles::save(settings, loaded.first(), true, &error));
    QCOMPARE(QJsonDocument::fromJson(settings.value(key).toByteArray()).object()["version"].toInt(), 4);
    compare(ExportProfiles::load(settings).first().options, expected.options);
}

void ExportProfileTests::capacity()
{
    QTemporaryDir dir;
    QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
    auto p = sample();
    for (int i = 0; i < 64; ++i) {
        p.name = QString::number(i);
        QVERIFY(ExportProfiles::save(settings, p, false));
    }
    const auto before = settings.value(key);
    p.name = "65";
    QVERIFY(!ExportProfiles::save(settings, p, false));
    QCOMPARE(settings.value(key), before);
    p.name = "63";
    QVERIFY(ExportProfiles::save(settings, p, true));
    QCOMPARE(ExportProfiles::load(settings).size(), 64);
}

void ExportProfileTests::inaccessibleSettings()
{
    QTemporaryDir dir;
    QFile blocker(dir.filePath("file"));
    QVERIFY(blocker.open(QIODevice::WriteOnly));
    blocker.write("unchanged"); blocker.close();
    QSettings settings(dir.filePath("file/settings.ini"), QSettings::IniFormat);
    QString error;
    QVERIFY(!ExportProfiles::save(settings, sample(), false, &error));
    QVERIFY(!error.isEmpty());
    QVERIFY(!settings.contains(key));
    QVERIFY(blocker.open(QIODevice::ReadOnly));
    QCOMPARE(blocker.readAll(), "unchanged");
}

void ExportProfileTests::dialogWorkflow()
{
    QTemporaryDir dir;
    QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
    auto profile = sample();
    profile.format = ExportService::Format::Fb2;
    QVERIFY(ExportProfiles::save(settings, profile, false));
    MainWindow window(settings);
    window.show();
    window.session()->document()->setPlainText("# Несохранённый исходник\n");
    const auto source = window.session()->sourceText();
    const auto undo = window.session()->document()->isUndoAvailable();
    bool inspected = false;
    QTimer::singleShot(0, &window, [&] {
        auto* dialog = window.findChild<QDialog*>("exportOptions");
        QVERIFY(dialog);
        const auto cleanup = qScopeGuard([&] { dialog->reject(); });
        auto* names = dialog->findChild<QComboBox*>("exportNamedProfile");
        auto* apply = dialog->findChild<QPushButton*>("exportProfileApply");
        auto* tabs = dialog->findChild<QTabWidget*>("exportTabs");
        auto* title = dialog->findChild<QLineEdit*>("exportTitle");
        auto* author = dialog->findChild<QLineEdit*>("exportAuthor");
        auto* format = dialog->findChild<QComboBox*>("exportFormat");
        auto* vectorMath = dialog->findChild<QCheckBox*>("exportPdfVectorMath");
        auto* editableMath = dialog->findChild<QCheckBox*>("exportOdtEditableMath");
        auto* mathml = dialog->findChild<QCheckBox*>("exportHtmlEpubMathml");
        QVERIFY(mathml);
        QVERIFY(names && apply && tabs && title && author && format && vectorMath && editableMath);
        title->setText("Заголовок документа"); author->setText("Автор документа");
        names->setCurrentIndex(names->findData(profile.name));
        apply->click();
        QCOMPARE(title->text(), "Заголовок документа");
        QCOMPARE(author->text(), "Автор документа");
        QCOMPARE(format->currentData().toInt(), static_cast<int>(ExportService::Format::Fb2));
        QVERIFY(vectorMath->isChecked() && !vectorMath->isEnabled());
        QVERIFY(editableMath->isChecked() && !editableMath->isEnabled());
        QVERIFY(mathml->isChecked());
        auto* page = static_cast<ExportPageWidget*>(tabs->widget(1));
        auto* paragraph = static_cast<ExportParagraphWidget*>(tabs->widget(2));
        auto* diagrams = static_cast<ExportDiagramWidget*>(tabs->widget(3));
        QCOMPARE(page->options(), profile.options.page);
        QCOMPARE(paragraph->options(), profile.options.paragraph);
        auto* save = dialog->findChild<QAction*>("exportProfileSaveAs");
        auto* update = dialog->findChild<QAction*>("exportProfileUpdate");
        auto* rename = dialog->findChild<QAction*>("exportProfileRename");
        auto* remove = dialog->findChild<QAction*>("exportProfileDelete");
        QVERIFY(save && update && rename && remove);
        const auto before = settings.value(key);
        input(dialog, "Cancelled", false); save->trigger();
        QCOMPARE(settings.value(key), before);
        answer(dialog, QMessageBox::No); update->trigger();
        answer(dialog, QMessageBox::No); remove->trigger();
        QCOMPARE(settings.value(key), before);
        input(dialog, "Новый профиль"); save->trigger();
        QCOMPARE(ExportProfiles::load(settings).size(), 2);
        auto saved = ExportProfiles::load(settings).first();
        QCOMPARE(saved.name, "Новый профиль");
        compare(saved.options, profile.options); // Includes disabled page/text and pagination.
        format->setCurrentIndex(2); // HTML disables pagination, but saving must retain its preference.
        QVERIFY(editableMath->isChecked() && !editableMath->isEnabled());
        QVERIFY(mathml->isChecked());
        QVERIFY(vectorMath->isChecked() && !vectorMath->isEnabled());
        QCOMPARE(diagrams->options().overflow, DiagramOptions::OverflowPolicy::Warn);
        QCOMPARE(diagrams->storedOptions().overflow, DiagramOptions::OverflowPolicy::Paginate);
        answer(dialog, QMessageBox::Yes); update->trigger();
        saved = ExportProfiles::load(settings).first();
        QCOMPARE(saved.format, ExportService::Format::Html);
        compare(saved.options, profile.options);
        input(dialog, "Профиль HTML"); rename->trigger();
        QCOMPARE(names->currentData().toString(), "Профиль HTML");
        const QString screenshot = qEnvironmentVariable("MDGUI_EXPORT_PROFILES_SCREENSHOT");
        if (!screenshot.isEmpty()) { QVERIFY(dialog->grab().save(screenshot)); }
        QVERIFY(dialog->height() <= 600);
        answer(dialog, QMessageBox::Yes); remove->trigger();
        QCOMPARE(ExportProfiles::load(settings).size(), 1);
        QCOMPARE(page->options(), profile.options.page); // Delete does not reset the form.
        inspected = true;
    });
    window.findChild<QAction*>("exportAction")->trigger();
    QVERIFY(inspected);
    QCOMPARE(window.session()->sourceText(), source);
    QCOMPARE(window.session()->document()->isUndoAvailable(), undo);
    QVERIFY(!window.exportService()->isBusy());
    QVERIFY(!settings.contains("export/page/paper"));
    QVERIFY(!settings.contains("export/format"));
    QVERIFY(!settings.contains("export/pdfVectorMath"));
    QVERIFY(!settings.contains("export/odtEditableMath"));
    QVERIFY(!settings.contains("export/htmlEpubMathml"));
    QCOMPARE(ExportProfiles::load(settings).size(), 1); // Explicit saves survive Cancel.
}

QTEST_MAIN(ExportProfileTests)
#include "export_profile_tests.moc"
