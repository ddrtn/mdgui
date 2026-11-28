#include "printing/print_document.h"
#include "app/main_window.h"
#include "document/document_session.h"
#include "editor/markdown_editor.h"
#include "preview/preview_markup.h"
#include <QAbstractTextDocumentLayout>
#include <QAction>
#include <QApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFile>
#include <QDir>
#include <QTextCursor>
#include <QImage>
#include <QPrinter>
#include <QMessageBox>
#include <QPrintPreviewWidget>
#include <QProcess>
#include <QProgressDialog>
#include <QXmlStreamReader>
#include <QPushButton>
#include <QSettings>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QTextBlock>
#include <QTextFragment>
#include <QTextImageFormat>
#include <QTextTable>
#include <QTimer>

namespace {
QString fakeRenderer()
{
    return qEnvironmentVariable("MDGUI_PRINT_TEST_RENDERER", QStringLiteral(MDGUI_FAKE_MERMAID));
}
QByteArray read(const QString& path)
{
    QFile file(path); return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}
bool write(const QString& path, const QByteArray& data)
{
    QFile file(path); return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
}
QByteArray tool(const QString& name, const QStringList& arguments)
{
    QProcess process; process.start(name, arguments);
    if (!process.waitForFinished(30000) || process.exitCode() != 0) { return {}; }
    return process.readAllStandardOutput();
}
}
class PrintTests : public QObject {
    Q_OBJECT
private slots:
    void pages();
    void prepared_data();
    void prepared();
    void cancelledPreparation();
    void failure();
    void pdfPages();
    void longDocument();
    void menuPreview();
    void menuPreparationCancellation();
    void pdfCancelled();
    void pdfConflict();
    void preview();
    void menuCancellation();
};
void PrintTests::pages()
{
    auto page = DocumentPrinting::pageLayout({});
    QCOMPARE(page.fullRect(QPageLayout::Millimeter).size(), QSizeF(210, 297));
    QCOMPARE(page.paintRect(QPageLayout::Millimeter).size(), QSizeF(160, 247));
    PageOptions custom; custom.paper = PageOptions::Paper::Custom;
    custom.widthMm = 180; custom.heightMm = 240; custom.landscape = true;
    custom.leftMm = 12; custom.rightMm = 18; custom.topMm = 20; custom.bottomMm = 15;
    page = DocumentPrinting::pageLayout(custom);
    QCOMPARE(page.fullRect(QPageLayout::Millimeter).size(), QSizeF(240, 180));
    QCOMPARE(page.paintRect(QPageLayout::Millimeter).size(), QSizeF(210, 145));
}
void PrintTests::prepared_data()
{
    QTest::addColumn<QString>("program");
    QTest::newRow("fake") << fakeRenderer();
    const auto real = qEnvironmentVariable("MDGUI_PRINT_REAL_MERMAID");
    if (!real.isEmpty()) { QTest::newRow("real") << real; }
}
void PrintTests::prepared()
{
    QFETCH(QString, program);
    QTemporaryDir directory;
    QImage image(200, 100, QImage::Format_RGB32); image.fill(Qt::red);
    QVERIFY(image.save(directory.filePath(QStringLiteral("рисунок с пробелом.png"))));
    const QString source = QStringLiteral("# Заголовок\n\nКириллица $x_1$ и **текст**.\n\n"
        "$$\\frac{a}{b}$$\n\n![Рисунок](<рисунок с пробелом.png>)\n\n"
        "| Поле | Значение |\n|---|---|\n| Код | Один |\n\n"
        "```cpp\nint value = 42;\n```\n\n```mermaid\nflowchart LR\nA --> B\n```\n\nКонец.\n");
    const auto path = directory.filePath("source.md"); QVERIFY(write(path, source.toUtf8()));
    ExportOptions options; options.paragraph.enabled = true; options.paragraph.firstLineMm = 5;
    options.pdfFont = "DejaVu Serif"; options.pdfMonoFont = "DejaVu Sans Mono";
    DocumentPrinting::Preparation worker(source, path, directory.path(), options, program);
    worker.start(); QVERIFY(worker.wait(30000));
    QVERIFY2(worker.document, qPrintable(worker.result.error));
    QCOMPARE(read(path), source.toUtf8());
    auto& document = *worker.document;
    QVERIFY(document.toPlainText().contains(QStringLiteral("Кириллица")));
    QVERIFY(document.toPlainText().contains(QStringLiteral("Конец.")));
    QVERIFY(!document.toPlainText().contains("flowchart LR"));
    int images = 0; bool code = false; bool paragraph = false;
    for (auto block = document.begin(); block.isValid(); block = block.next()) {
        if (block.text().startsWith(QStringLiteral("Кириллица"))) {
            paragraph = true; QVERIFY(qAbs(block.blockFormat().textIndent() - 5 / 25.4 * 96) < .1);
        }
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const auto fragment = it.fragment(); const auto format = fragment.charFormat();
            if (format.isImageFormat()) {
                ++images;
                QVERIFY(!qvariant_cast<QImage>(document.resource(QTextDocument::ImageResource,
                    QUrl(format.toImageFormat().name()))).isNull());
            }
            if (fragment.text().contains("int")) {
                code = true; QCOMPARE(format.foreground().color(), QColor("#7042a1"));
                QCOMPARE(format.fontFamilies().toStringList().first(), options.pdfMonoFont);
            }
        }
    }
    QCOMPARE(images, 4); QVERIFY(code && paragraph);
    auto* table = qobject_cast<QTextTable*>(document.rootFrame()->childFrames().first());
    QVERIFY(table); QVERIFY(table->format().border() > 0);
    const QString artifacts = qEnvironmentVariable("MDGUI_PRINT_ARTIFACTS");
    if (!artifacts.isEmpty()) {
        QVERIFY(QDir().mkpath(artifacts));
        QPrinter printer(QPrinter::HighResolution); printer.setOutputFormat(QPrinter::PdfFormat);
        printer.setOutputFileName(QDir(artifacts).filePath(QStringLiteral("mixed-%1.pdf").arg(QString::fromLatin1(QTest::currentDataTag()))));
        printer.setPageLayout(DocumentPrinting::pageLayout(options.page));
        QString error; QVERIFY2(DocumentPrinting::paint(document, printer, &error), qPrintable(error));
    }
}
void PrintTests::cancelledPreparation()
{
    QTemporaryDir dir;
    DocumentPrinting::Preparation worker("```mermaid\nSLOW\n```", {}, dir.path(), {}, fakeRenderer());
    worker.start(); QTest::qWait(100); worker.requestInterruption();
    QVERIFY(worker.wait(3000)); QVERIFY(!worker.document);
}
void PrintTests::failure()
{
    QTemporaryDir dir;
    DocumentPrinting::Preparation broken("$$x", {}, dir.path(), {});
    broken.start(); QVERIFY(broken.wait(30000)); QVERIFY(!broken.document); QVERIFY(!broken.result.error.isEmpty());
    DocumentPrinting::Preparation missing("![Missing](no-such-image.png)", dir.filePath("source.md"), dir.path(), {});
    missing.start(); QVERIFY(missing.wait(30000)); QVERIFY(!missing.document); QVERIFY(!missing.result.error.isEmpty());
    ExportOptions options; options.page.leftMm = 400;
    DocumentPrinting::Preparation invalid("Text", {}, dir.path(), options);
    invalid.start(); QVERIFY(invalid.wait(30000)); QVERIFY(!invalid.document); QVERIFY(!invalid.result.error.isEmpty());
}
void PrintTests::pdfPages()
{
    if (QStandardPaths::findExecutable("pdftotext").isEmpty()) { QSKIP("Requires Poppler pdftotext"); }
    QTemporaryDir dir;
    QString source;
    for (int i = 1; i <= 4; ++i) { source += QStringLiteral("# Page%1\n\nBody%1\n\n").arg(i); }
    DocumentPrinting::Preparation worker(source, {}, dir.path(), {});
    worker.start(); QVERIFY(worker.wait(30000)); QVERIFY(worker.document);
    int count = 0;
    for (auto block = worker.document->begin(); block.isValid(); block = block.next()) {
        if (block.blockFormat().headingLevel() && ++count > 1) {
            QTextCursor cursor(block); auto format = block.blockFormat();
            format.setPageBreakPolicy(QTextFormat::PageBreak_AlwaysBefore); cursor.setBlockFormat(format);
        }
    }
    QPrinter printer(QPrinter::HighResolution); printer.setOutputFormat(QPrinter::PdfFormat);
    printer.setOutputFileName(dir.filePath("all.pdf"));
    printer.setPageLayout(DocumentPrinting::pageLayout({}));
    QString error; QVERIFY2(DocumentPrinting::paint(*worker.document, printer, &error), qPrintable(error));
    QVERIFY(!printer.fullPage());
    auto text = tool("pdftotext", {printer.outputFileName(), "-"});
    QVERIFY(text.contains("Page1") && text.contains("Body4")); QCOMPARE(text.count('\f'), 4);
    QXmlStreamReader coordinates(tool("pdftotext", {"-bbox", printer.outputFileName(), "-"}));
    bool positioned = false;
    while (!coordinates.atEnd()) {
        coordinates.readNext();
        if (!coordinates.isStartElement() || coordinates.name() != QLatin1String("word")) { continue; }
        const auto attributes = coordinates.attributes();
        if (coordinates.readElementText() != QLatin1String("Page1")) { continue; }
        positioned = true;
        QVERIFY(qAbs(attributes.value("xMin").toDouble() - 25 / 25.4 * 72) < 1);
    }
    QVERIFY(positioned && !coordinates.hasError());
    printer.setOutputFileName(dir.filePath("range.pdf"));
    printer.setPrintRange(QPrinter::PageRange); printer.setFromTo(2, 3); printer.setPageOrder(QPrinter::LastPageFirst);
    printer.setCopyCount(2); printer.setCollateCopies(true);
    QVERIFY2(DocumentPrinting::paint(*worker.document, printer, &error), qPrintable(error));
    text = tool("pdftotext", {printer.outputFileName(), "-"});
    QVERIFY(!text.contains("Page1") && !text.contains("Page4"));
    QVERIFY(text.indexOf("Page3") < text.indexOf("Page2"));
    QCOMPARE(text.count("Page2"), printer.supportsMultipleCopies() ? 1 : 2);
    printer.setOutputFileName(dir.filePath("disjoint.pdf"));
    printer.setCopyCount(1); printer.setPageOrder(QPrinter::FirstPageFirst);
    printer.setPageRanges(QPageRanges::fromString(QStringLiteral("1,4")));
    QVERIFY2(DocumentPrinting::paint(*worker.document, printer, &error), qPrintable(error));
    text = tool("pdftotext", {printer.outputFileName(), "-"});
    QVERIFY(text.contains("Page1") && text.contains("Page4"));
    QVERIFY(!text.contains("Page2") && !text.contains("Page3"));
    printer.setOutputFileName(dir.filePath("empty.pdf")); printer.setFromTo(99, 100);
    QVERIFY(!DocumentPrinting::paint(*worker.document, printer, &error));
    QVERIFY(!QFile::exists(printer.outputFileName()));
}
void PrintTests::longDocument()
{
    if (QStandardPaths::findExecutable("pdftotext").isEmpty()) { QSKIP("Requires Poppler pdftotext"); }
    QTemporaryDir dir;
    QString source = QStringLiteral("# Большая таблица\n\n| Маркер | Описание | Формула |\n|---|---|---|\n");
    for (int row = 0; row < 120; ++row) {
        source += QStringLiteral("| Row%1 | Кириллица и переносимый текст строки | $x_{%1}+y$ |\n").arg(row, 3, 10, QLatin1Char('0'));
    }
    source += QStringLiteral("\n```cpp\nint FinalCode = 42;\n```\n\nFinalBodyMarker\n");
    DocumentPrinting::Preparation worker(source, {}, dir.path(), {});
    worker.start(); QVERIFY(worker.wait(30000)); QVERIFY2(worker.document, qPrintable(worker.result.error));
    QPrinter printer; printer.setOutputFormat(QPrinter::PdfFormat); printer.setOutputFileName(dir.filePath("long.pdf"));
    printer.setPageLayout(DocumentPrinting::pageLayout({})); QString error;
    QVERIFY2(DocumentPrinting::paint(*worker.document, printer, &error), qPrintable(error));
    const auto text = tool("pdftotext", {printer.outputFileName(), "-"});
    for (int row = 0; row < 120; ++row) { QVERIFY(text.contains(QStringLiteral("Row%1").arg(row, 3, 10, QLatin1Char('0')).toUtf8())); }
    QVERIFY(text.contains("FinalBodyMarker") && text.contains("FinalCode")); QVERIFY(text.count('\f') > 2);
    QXmlStreamReader xml(tool("pdftotext", {"-bbox", printer.outputFileName(), "-"}));
    int words = 0;
    while (!xml.atEnd()) {
        xml.readNext();
        if (!xml.isStartElement() || xml.name() != QLatin1String("word")) { continue; }
        const auto a = xml.attributes();
        QVERIFY(a.value("xMin").toDouble() >= 25 / 25.4 * 72 - 2);
        QVERIFY(a.value("xMax").toDouble() <= (210 - 25) / 25.4 * 72 + 2);
        QVERIFY(a.value("yMin").toDouble() >= 25 / 25.4 * 72 - 2);
        QVERIFY(a.value("yMax").toDouble() <= (297 - 25) / 25.4 * 72 + 2);
        ++words;
    }
    QVERIFY(!xml.hasError()); QVERIFY(words > 500);
    const auto artifacts = qEnvironmentVariable("MDGUI_PRINT_ARTIFACTS");
    if (!artifacts.isEmpty()) { QVERIFY(QFile::copy(printer.outputFileName(), QDir(artifacts).filePath("long.pdf"))); }
}
void PrintTests::menuPreview()
{
    QTemporaryDir dir; QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
    MainWindow window(settings); window.editor()->insertPlainText(QStringLiteral("# Документ\n\nТекст $x+1$.\n"));
    const auto source = window.session()->sourceText();
    bool seen = false; bool failed = false;
    QTimer watch;
    connect(&watch, &QTimer::timeout, &window, [&] {
        if (auto* settingsDialog = window.findChild<QDialog*>("printSettingsDialog")) {
            settingsDialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
        }
        if (auto* dialog = window.findChild<QDialog*>("documentPrintPreview")) {
            auto* view = dialog->findChild<QPrintPreviewWidget*>("printPreviewWidget");
            if (view && view->pageCount() > 0) {
                seen = true;
                const auto artifacts = qEnvironmentVariable("MDGUI_PRINT_ARTIFACTS");
                if (!artifacts.isEmpty()) { dialog->grab().save(QDir(artifacts).filePath("dialog.png")); }
                dialog->reject(); watch.stop();
            }
        }
    });
    watch.start(100);
    QTimer timeout;
    timeout.setSingleShot(true);
    connect(&timeout, &QTimer::timeout, &window, [&] {
        failed = true;
        if (auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget())) { dialog->reject(); }
    });
    timeout.start(15000);
    window.findChild<QAction*>("printPreviewAction")->trigger(); watch.stop(); timeout.stop();
    QVERIFY(seen && !failed); QCOMPARE(window.session()->sourceText(), source);
    QVERIFY(window.session()->isModified()); QVERIFY(window.editor()->document()->isUndoAvailable());
}
void PrintTests::menuPreparationCancellation()
{
    QTemporaryDir dir; QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
    MainWindow window(settings); window.editor()->insertPlainText("```mermaid\nSLOW\n```\n");
    const auto before = qgetenv("MDGUI_MERMAID_RENDERER"); qputenv("MDGUI_MERMAID_RENDERER", fakeRenderer().toUtf8());
    const auto source = window.session()->sourceText(); bool cancelled = false;
    QTimer watch;
    connect(&watch, &QTimer::timeout, &window, [&] {
        if (auto* dialog = window.findChild<QDialog*>("printSettingsDialog")) {
            auto* buttons = dialog->findChild<QDialogButtonBox*>(); buttons->button(QDialogButtonBox::Ok)->click();
        }
        if (auto* progress = window.findChild<QProgressDialog*>("printPreparationProgress"); progress && progress->isVisible()) {
            auto* cancel = progress->findChild<QPushButton*>();
            cancelled = true; cancel->click(); watch.stop();
        }
    });
    bool timedOut = false;
    QTimer timeout;
    timeout.setSingleShot(true);
    connect(&timeout, &QTimer::timeout, &window, [&] {
        timedOut = true;
        for (auto* widget : QApplication::topLevelWidgets()) {
            if (auto* dialog = qobject_cast<QDialog*>(widget); dialog && dialog->isVisible()) { dialog->reject(); }
        }
    });
    timeout.start(15000);
    watch.start(100);
    window.findChild<QAction*>("printPreviewAction")->trigger(); watch.stop(); timeout.stop();
    if (before.isNull()) { qunsetenv("MDGUI_MERMAID_RENDERER"); } else { qputenv("MDGUI_MERMAID_RENDERER", before); }
    QVERIFY(cancelled && !timedOut); QCOMPARE(window.session()->sourceText(), source);
    QVERIFY(!window.findChild<QDialog*>("documentPrintPreview"));
}
void PrintTests::pdfCancelled()
{
    QTemporaryDir dir; const auto path = dir.filePath("existing.pdf"); QVERIFY(write(path, "OLD"));
    DocumentPrinting::Preparation worker("# Text", {}, dir.path(), {});
    worker.start(); QVERIFY(worker.wait(30000)); QVERIFY(worker.document);
    QPrinter printer; printer.setOutputFormat(QPrinter::PdfFormat); printer.setOutputFileName(path);
    printer.setPageLayout(DocumentPrinting::pageLayout({})); QString error;
    int checks = 0;
    QVERIFY(!DocumentPrinting::paint(*worker.document, printer, &error, [&] { return ++checks >= 2; }));
    QCOMPARE(read(path), QByteArray("OLD")); QCOMPARE(printer.outputFileName(), path);
}
void PrintTests::pdfConflict()
{
    QTemporaryDir dir; const auto path = dir.filePath("existing.pdf"); QVERIFY(write(path, "OLD"));
    DocumentPrinting::Preparation worker("# Text", {}, dir.path(), {});
    worker.start(); QVERIFY(worker.wait(30000)); QVERIFY(worker.document);
    QPrinter printer; printer.setOutputFormat(QPrinter::PdfFormat); printer.setOutputFileName(path);
    printer.setPageLayout(DocumentPrinting::pageLayout({})); QString error; bool changed = false;
    QVERIFY(!DocumentPrinting::paint(*worker.document, printer, &error, [&] {
        if (!changed) { changed = true; write(path, "EXTERNAL"); } return false;
    }));
    QCOMPARE(read(path), QByteArray("EXTERNAL")); QVERIFY(error.contains(QStringLiteral("извне")));
}
void PrintTests::preview()
{
    QTemporaryDir dir;
    DocumentPrinting::Preparation worker("# Превью\n\nТекст $x+1$.\n", {}, dir.path(), {});
    worker.start(); QVERIFY(worker.wait(30000)); QVERIFY(worker.document);
    QPrinter printer; printer.setPageLayout(DocumentPrinting::pageLayout({}));
    QPrintPreviewWidget view(&printer); view.resize(600, 600);
    int paints = 0; QString error;
    connect(&view, &QPrintPreviewWidget::paintRequested, this, [&](QPrinter* device) {
        ++paints; QVERIFY2(DocumentPrinting::paint(*worker.document, *device, &error, {}, true), qPrintable(error));
    });
    view.show(); QTRY_VERIFY(paints > 0); QVERIFY(view.pageCount() >= 1);
    view.updatePreview(); QVERIFY(paints >= 2);
    const auto snapshot = view.grab();
    const auto image = snapshot.toImage();
    const auto white = [&](int x, int y) {
        const auto color = image.pixelColor(x, y);
        return color.red() > 248 && color.green() > 248 && color.blue() > 248;
    };
    // Locate the white paper on the grey preview canvas; compare its first ink
    // with the configured 25-mm left margin, independently of zoom and HiDPI.
    int left = 0; int right = 0; int run = 0;
    for (int x = 0; x < image.width(); ++x) {
        if (!white(x, image.height() / 2)) { run = 0; continue; }
        if (++run > right - left) { left = x - run + 1; right = x + 1; }
    }
    QVERIFY(right - left > image.width() / 4);
    int top = 0; int bottom = image.height() - 1;
    while (top < bottom && !white((left + right) / 2, top)) { ++top; }
    while (bottom > top && !white((left + right) / 2, bottom)) { --bottom; }
    int ink = right;
    for (int y = top + 5; y < bottom - 5; ++y) {
        for (int x = left + 5; x < right - 5; ++x) {
            if (image.pixelColor(x, y).lightness() < 100) { ink = qMin(ink, x); }
        }
    }
    QVERIFY2(qAbs(ink - left - (right - left) * 25.0 / 210) < 4,
        qPrintable(QStringLiteral("Preview left margin: ink=%1, paper=%2..%3").arg(ink).arg(left).arg(right)));
    const auto artifacts = qEnvironmentVariable("MDGUI_PRINT_ARTIFACTS");
    if (!artifacts.isEmpty()) { QVERIFY(QDir().mkpath(artifacts)); QVERIFY(snapshot.save(QDir(artifacts).filePath("preview.png"))); }
}
void PrintTests::menuCancellation()
{
    QTemporaryDir dir; QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
    MainWindow window(settings);
    window.editor()->insertPlainText(QStringLiteral("Несохранённый текст\n"));
    const auto source = window.session()->sourceText();
    const auto cursor = window.editor()->textCursor();
    for (const auto* name : {"printAction", "printPreviewAction"}) {
        auto* action = window.findChild<QAction*>(QString::fromLatin1(name)); QVERIFY(action);
        if (QString::fromLatin1(name) == "printAction") { QCOMPARE(action->shortcut(), QKeySequence(QKeySequence::Print)); }
        bool seen = false;
        QTimer::singleShot(0, &window, [&] {
            auto* dialog = window.findChild<QDialog*>("printSettingsDialog");
            if (dialog) { seen = true; dialog->reject(); }
        });
        action->trigger(); QVERIFY(seen);
        QCOMPARE(window.session()->sourceText(), source);
        QCOMPARE(window.editor()->textCursor().position(), cursor.position());
        QVERIFY(window.session()->isModified()); QVERIFY(window.editor()->document()->isUndoAvailable());
        QVERIFY(!window.findChild<QWidget*>("printPreparationProgress"));
    }
    QVERIFY(!settings.contains("export/pdfFont"));
}
QTEST_MAIN(PrintTests)
#include "print_tests.moc"
