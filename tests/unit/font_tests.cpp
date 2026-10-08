#include "app/main_window.h"
#include "document/document_session.h"
#include "export/export_service.h"

#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QMap>
#include <QProcess>
#include <QPushButton>
#include <QRectF>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QSettings>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QTextDocument>
#include <QTimer>
#include <QXmlStreamReader>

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

QByteArray runTool(const QString& command, const QStringList& arguments)
{
    QProcess process;
    process.start(command, arguments);
    if (!process.waitForFinished(30000) || process.exitCode() != 0) { return {}; }
    return process.readAllStandardOutput();
}

QMap<QString, QRectF> wordBoxes(const QByteArray& bytes)
{
    QMap<QString, QRectF> result;
    QXmlStreamReader xml(bytes);
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isStartElement() && xml.name() == QStringLiteral("word")) {
            const auto attributes = xml.attributes();
            const QRectF box(QPointF(attributes.value("xMin").toDouble(), attributes.value("yMin").toDouble()),
                             QPointF(attributes.value("xMax").toDouble(), attributes.value("yMax").toDouble()));
            result.insert(xml.readElementText(), box);
        }
    }
    return xml.hasError() ? QMap<QString, QRectF>() : result;
}

bool completed(QSignalSpy& finished, int timeout = 45000)
{
    return !finished.isEmpty() || finished.wait(timeout);
}
} // namespace

class FontTests : public QObject {
    Q_OBJECT
private slots:
    void validationAndSettings();
    void arguments_data();
    void arguments();
    void rejectionPreservesTarget();
    void failureAndCancellation();
    void dialogPreservesProfile();
    void realPdf();
    void exportFromDialog();
};

void FontTests::validationAndSettings()
{
    QTemporaryDir dir;
    const QString path = dir.filePath("settings.ini");
    QSettings settings(path, QSettings::IniFormat);
    settings.setValue("export/pdfFont", "DejaVu Serif");
    settings.setValue("export/pdfMonoFont", "DejaVu Sans Mono");
    QCOMPARE(PdfTextOptions::load(settings), PdfTextOptions{});
    for (const int size : {0, 10, 11, 12}) {
        PdfTextOptions options{static_cast<PdfTextOptions::Size>(size)};
        QVERIFY(options.isValid());
        options.save(settings);
        settings.sync();
        QSettings reopened(path, QSettings::IniFormat);
        QCOMPARE(PdfTextOptions::load(reopened), options);
    }
    for (const QVariant& value : {QVariant(-1), QVariant(13), QVariant(11.5),
                                  QVariant(true), QVariant("10pt"), QVariant("12\n"),
                                  QVariant(" 11"), QVariant("NaN"), QVariant("12;code")}) {
        settings.setValue("export/pdfSizePt", value);
        QCOMPARE(PdfTextOptions::load(settings), PdfTextOptions{});
    }
    for (const int size : {-1, 1, 9, 13, 120}) {
        PdfTextOptions invalid{static_cast<PdfTextOptions::Size>(size)};
        QString error;
        QVERIFY(!invalid.isValid(&error));
        QVERIFY(!error.isEmpty());
        invalid.save(settings);
        QCOMPARE(PdfTextOptions::load(settings), PdfTextOptions{});
    }
    QCOMPARE(settings.value("export/pdfFont").toString(), QString("DejaVu Serif"));
    QCOMPARE(settings.value("export/pdfMonoFont").toString(), QString("DejaVu Sans Mono"));
}

void FontTests::arguments_data()
{
    QTest::addColumn<int>("size");
    QTest::newRow("default") << 0;
    QTest::newRow("10pt") << 10;
    QTest::newRow("11pt") << 11;
    QTest::newRow("12pt") << 12;
}

void FontTests::arguments()
{
    QFETCH(int, size);
    const QLocale locale;
    const auto restore = qScopeGuard([&] { QLocale::setDefault(locale); });
    QLocale::setDefault(QLocale(QLocale::German, QLocale::Germany));
    QTemporaryDir dir;
    const QString helper = QString::fromUtf8(MDGUI_FAKE_CONVERTER);
    const QString engine = dir.filePath("xelatex");
    QVERIFY(QFile::link(helper, engine));
    ExportService service(nullptr, helper, engine);
    QSignalSpy finished(&service, &ExportService::finished);
    ExportOptions options;
    options.pdfText.size = static_cast<PdfTextOptions::Size>(size);
    const QString target = dir.filePath("result.pdf");
    QVERIFY(service.start("Unsaved snapshot", {}, target, ExportService::Format::Pdf, options));
    QVERIFY(completed(finished));
    QVERIFY2(finished.first().at(0).toBool(), qPrintable(finished.first().at(1).toString()));
    const auto json = QJsonDocument::fromJson(readBytes(target)).object();
    const auto arguments = json.value("arguments").toArray();
    int fontSizes = 0;
    for (const auto argument : arguments) {
        if (argument.toString().startsWith("--variable=fontsize:")) {
            ++fontSizes;
            QCOMPARE(argument.toString(), QString("--variable=fontsize:%1pt").arg(size));
        }
        QVERIFY(!argument.toString().contains("documentclass"));
    }
    QCOMPARE(fontSizes, size ? 1 : 0);
    QCOMPARE(json.value("input").toString(), QString("Unsaved snapshot"));
    QVERIFY(arguments.contains("--variable=mainfont:DejaVu Serif"));
    QVERIFY(arguments.contains("--variable=monofont:DejaVu Sans Mono"));
}

void FontTests::rejectionPreservesTarget()
{
    QTemporaryDir dir;
    const QString target = dir.filePath("previous.pdf");
    QVERIFY(writeBytes(target, "previous"));
    ExportOptions options;
    options.overwrite = true;
    for (const int size : {-1, 9, 13, 120}) {
        ExportService service(nullptr, "/missing-pandoc", "xelatex");
        QSignalSpy started(&service, &ExportService::started);
        options.pdfText.size = static_cast<PdfTextOptions::Size>(size);
        QString error;
        QVERIFY(!service.start("Source", {}, target, ExportService::Format::Pdf, options, &error));
        QVERIFY(error.contains(QStringLiteral("Кегль")));
        QVERIFY(started.isEmpty() && !service.isBusy());
    }
    options.pdfText.size = PdfTextOptions::Size::Pt12;
    for (const auto format : {ExportService::Format::Pdf, ExportService::Format::Html,
                              ExportService::Format::Odt, ExportService::Format::Epub,
                              ExportService::Format::Fb2}) {
        ExportService service(nullptr, "/missing-pandoc", "typst");
        QSignalSpy started(&service, &ExportService::started);
        QString error;
        QVERIFY(!service.start("Source", {}, target, format, options, &error));
        QVERIFY(error.contains("PDF/XeLaTeX"));
        QVERIFY(started.isEmpty() && !service.isBusy());
    }
    QCOMPARE(readBytes(target), QByteArray("previous"));
    QVERIFY(QDir(dir.path()).entryList({".mdgui-export-*"}, QDir::Dirs | QDir::Hidden).isEmpty());
}

void FontTests::failureAndCancellation()
{
    QTemporaryDir dir;
    const QString helper = QString::fromUtf8(MDGUI_FAKE_CONVERTER);
    const QString engine = dir.filePath("xelatex");
    QVERIFY(QFile::link(helper, engine));
    ExportService service(nullptr, helper, engine);
    const QString target = dir.filePath("previous.pdf");
    QVERIFY(writeBytes(target, "previous"));
    ExportOptions options;
    options.overwrite = true;
    options.pdfText.size = PdfTextOptions::Size::Pt12;
    for (const QString source : {QString("FAIL conversion"), QString("SLOW conversion")}) {
        QSignalSpy finished(&service, &ExportService::finished);
        QVERIFY(service.start(source, {}, target, ExportService::Format::Pdf, options));
        if (source.startsWith("SLOW")) { QTimer::singleShot(50, &service, &ExportService::cancel); }
        QVERIFY(completed(finished));
        QVERIFY(!finished.first().at(0).toBool());
        QCOMPARE(service.wasCancelled(), source.startsWith("SLOW"));
        QCOMPARE(readBytes(target), QByteArray("previous"));
        QVERIFY(QDir(dir.path()).entryList({".mdgui-export-*"}, QDir::Dirs | QDir::Hidden).isEmpty());
    }
}

void FontTests::dialogPreservesProfile()
{
    QTemporaryDir dir;
    QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
    PdfTextOptions{PdfTextOptions::Size::Pt11}.save(settings);
    MainWindow window(settings);
    window.show();
    auto* action = window.findChild<QAction*>("exportAction");
    QVERIFY(action);
    bool inspected = false;
    QTimer::singleShot(0, &window, [&] {
        auto* dialog = window.findChild<QDialog*>("exportOptions");
        if (!dialog) { return; }
        auto* format = dialog->findChild<QComboBox*>("exportFormat");
        auto* size = dialog->findChild<QComboBox*>("exportPdfSize");
        auto* reset = dialog->findChild<QPushButton*>("exportReset");
        inspected = format && size && reset && size->count() == 4
            && size->currentData().toInt() == 11;
        if (inspected) {
            const bool latex = QFileInfo(window.exportService()->pdfEngine()).baseName() == "xelatex";
            for (const int index : {0, 1, 2, 3, 4, 0}) {
                format->setCurrentIndex(index);
                inspected &= size->isEnabled() == (index == 0 && latex);
                inspected &= size->currentData().toInt() == 11;
            }
            size->setCurrentIndex(size->findData(12));
            inspected &= dialog->height() <= 600 && dialog->width() <= 800;
            const QString screenshot = qEnvironmentVariable("MDGUI_FONT_SCREENSHOT");
            if (!screenshot.isEmpty()) { inspected &= dialog->grab().save(screenshot); }
            reset->click();
            inspected &= size->currentData().toInt() == 0;
        }
        dialog->reject();
    });
    action->trigger();
    QVERIFY(inspected);
    QCOMPARE(PdfTextOptions::load(settings).size, PdfTextOptions::Size::Pt11); // Cancel never saves.
}

void FontTests::realPdf()
{
    const QString pandoc = QStandardPaths::findExecutable("pandoc");
    const QString latex = QStandardPaths::findExecutable("xelatex");
    const QString textTool = QStandardPaths::findExecutable("pdftotext");
    const QString infoTool = QStandardPaths::findExecutable("pdfinfo");
    if (pandoc.isEmpty() || latex.isEmpty() || textTool.isEmpty() || infoTool.isEmpty()) {
        QSKIP("Pandoc, XeLaTeX and Poppler are required");
    }
    QTemporaryDir dir;
    const QString sourcePath = dir.filePath("source.md");
    QVERIFY(writeBytes(sourcePath, "OriginalOnDisk"));
    const QString source = QStringLiteral("# Заголовок\n\n"
        "SizeMarker обычный текст.  \nNextMarker продолжение.\n\n"
        "- ListMarker пункт\n\n> QuoteMarker цитата\n\n"
        "| TableMarker | Значение |\n| --- | --- |\n| A | Б |\n\n"
        "```cpp\n// CodeMarker Русский комментарий\nint value = 42;\n```\n\n"
        "EndMarker завершение.\n");
    ExportService service(nullptr, pandoc, latex);
    QMap<int, QMap<QString, QRectF>> boxes;
    QString baselineText;
    const QString artifacts = qEnvironmentVariable("MDGUI_FONT_ARTIFACTS");
    for (const int size : {0, 10, 11, 12, 120}) {
        ExportOptions options;
        const bool paragraph = size == 120;
        options.pdfText.size = static_cast<PdfTextOptions::Size>(paragraph ? 12 : size);
        if (paragraph) {
            options.paragraph.enabled = true;
            options.paragraph.firstLineMm = 7.5;
            options.paragraph.lineSpacing = 1.6;
        }
        const QString filename = QString("size-%1.pdf").arg(size);
        const QString target = dir.filePath(filename);
        QSignalSpy finished(&service, &ExportService::finished);
        QVERIFY(service.start(source, sourcePath, target, ExportService::Format::Pdf, options));
        QVERIFY(completed(finished));
        QVERIFY2(finished.first().at(0).toBool(), qPrintable(finished.first().at(1).toString()));
        boxes[size] = wordBoxes(runTool(textTool, {"-bbox", target, "-"}));
        for (const QString marker : {"SizeMarker", "NextMarker", "ListMarker", "QuoteMarker",
                                      "TableMarker", "CodeMarker", "EndMarker"}) {
            QVERIFY2(boxes[size].contains(marker), qPrintable(marker));
        }
        const QString text = QString::fromUtf8(runTool(textTool, {"-raw", target, "-"})).simplified();
        QVERIFY(text.contains(QStringLiteral("Русский комментарий")));
        if (size == 0) { baselineText = text; }
        else { QCOMPARE(text, baselineText); }
        const QString info = QString::fromUtf8(runTool(infoTool, {target}));
        const auto match = QRegularExpression("Page size:\\s+([0-9.]+) x ([0-9.]+) pts").match(info);
        QVERIFY(match.hasMatch());
        QVERIFY(qAbs(match.captured(1).toDouble() - 210.0 / 25.4 * 72) < 0.1);
        QVERIFY(qAbs(match.captured(2).toDouble() - 297.0 / 25.4 * 72) < 0.1);
        if (!artifacts.isEmpty()) { QVERIFY(QFile::copy(target, QDir(artifacts).filePath(filename))); }
    }
    QCOMPARE(boxes[10], boxes[0]); // Explicit standard 10pt matches the current default template.
    for (const int size : {11, 12}) {
        const double ratio = boxes[size]["SizeMarker"].height() / boxes[10]["SizeMarker"].height();
        QVERIFY2(qAbs(ratio - static_cast<double>(size) / 10) < 0.01, qPrintable(QString::number(ratio)));
        const double widthRatio = boxes[size]["SizeMarker"].width() / boxes[10]["SizeMarker"].width();
        QVERIFY(qAbs(widthRatio - ratio) < 0.001);
    }
    QCOMPARE(boxes[120]["SizeMarker"].size(), boxes[12]["SizeMarker"].size());
    QVERIFY(qAbs(boxes[120]["SizeMarker"].left() - boxes[12]["SizeMarker"].left()
                  - 7.5 / 25.4 * 72) < 0.2);
    const double baselineGap = boxes[12]["NextMarker"].top() - boxes[12]["SizeMarker"].top();
    const double profileGap = boxes[120]["NextMarker"].top() - boxes[120]["SizeMarker"].top();
    QVERIFY(qAbs(profileGap / baselineGap - 1.6) < 0.02);
    QCOMPARE(readBytes(sourcePath), QByteArray("OriginalOnDisk"));
    QVERIFY(QDir(dir.path()).entryList({".mdgui-export-*"}, QDir::Dirs | QDir::Hidden).isEmpty());
}

void FontTests::exportFromDialog()
{
    if (QStandardPaths::findExecutable("pandoc").isEmpty()
        || QStandardPaths::findExecutable("xelatex").isEmpty()
        || QStandardPaths::findExecutable("pdftotext").isEmpty()) { QSKIP("PDF tools are required"); }
    QTemporaryDir dir;
    QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
    settings.setValue("export/format", 0);
    settings.setValue("export/directory", dir.path());
    const QString sourcePath = dir.filePath("source.md");
    QVERIFY(writeBytes(sourcePath, "OriginalOnDisk"));
    MainWindow window(settings);
    if (QFileInfo(window.exportService()->pdfEngine()).baseName() != "xelatex") {
        QSKIP("The GUI selected another PDF engine");
    }
    window.show();
    QVERIFY(window.openDocument(sourcePath));
    window.session()->document()->setPlainText(QStringLiteral("UnsavedMarker Кириллица.\n"));
    window.session()->document()->setModified(true);
    const QString target = dir.filePath("from-dialog.pdf");
    bool inspected = false, fileAccepted = false, htmlInspected = false;
    QTimer responder;
    responder.setInterval(20);
    connect(&responder, &QTimer::timeout, &window, [&] {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if (!dialog) { return; }
        if (dialog->objectName() == "exportOptions") {
            auto* size = dialog->findChild<QComboBox*>("exportPdfSize");
            if (!size) { dialog->reject(); return; }
            auto* format = dialog->findChild<QComboBox*>("exportFormat");
            if (format && format->currentIndex() == 2) {
                htmlInspected = !size->isEnabled() && size->currentData().toInt() == 12;
            } else {
                inspected = size->isEnabled();
                size->setCurrentIndex(size->findData(12));
            }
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
    QVERIFY2(finished.first().at(0).toBool(), qPrintable(finished.first().at(1).toString()));
    responder.stop();
    const auto boxes = wordBoxes(runTool(QStandardPaths::findExecutable("pdftotext"), {"-bbox", target, "-"}));
    QVERIFY(boxes.contains("UnsavedMarker") && boxes["UnsavedMarker"].height() > 11);
    QCOMPARE(PdfTextOptions::load(settings).size, PdfTextOptions::Size::Pt12);
    settings.sync();
    QSettings reopened(settings.fileName(), QSettings::IniFormat);
    QCOMPARE(PdfTextOptions::load(reopened).size, PdfTextOptions::Size::Pt12);
    QCOMPARE(readBytes(sourcePath), QByteArray("OriginalOnDisk"));
    QVERIFY(window.session()->document()->isModified());
    QVERIFY(window.session()->sourceText().contains("UnsavedMarker"));
    // Exporting HTML preserves the stored PDF choice without trying to apply it.
    settings.setValue("export/format", 2);
    finished.clear();
    responder.start();
    action->trigger();
    QVERIFY(completed(finished));
    responder.stop();
    QVERIFY(htmlInspected);
    QVERIFY2(finished.first().at(0).toBool(), qPrintable(finished.first().at(1).toString()));
    QCOMPARE(PdfTextOptions::load(settings).size, PdfTextOptions::Size::Pt12);
}

QTEST_MAIN(FontTests)
#include "font_tests.moc"
