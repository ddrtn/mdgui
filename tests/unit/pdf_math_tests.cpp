#include "app/main_window.h"
#include "document/document_session.h"
#include "export/export_preparation.h"
#include "export/export_service.h"
#include "export/math_pdf.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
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
#include <limits>

namespace {
QByteArray read(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

bool write(const QString& path, const QByteArray& bytes)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
}

bool completed(QSignalSpy& spy)
{
    return !spy.isEmpty() || spy.wait(60000);
}

QByteArray tool(const QString& name, const QStringList& args)
{
    QProcess process;
    process.start(name, args);
    if (!process.waitForFinished(30000) || process.exitCode() != 0) { return {}; }
    return process.readAllStandardOutput();
}

QString fixture()
{
    return QDir(qEnvironmentVariable("MDGUI_MATH_FIXTURE_DIR", QStringLiteral(MDGUI_FIXTURE_DIR)))
        .filePath("math-vector.md");
}

QString converter()
{
    return qEnvironmentVariable("MDGUI_PDF_MATH_CONVERTER", QStringLiteral(MDGUI_FAKE_CONVERTER));
}
} // namespace

class PdfMathTests : public QObject {
    Q_OBJECT
private slots:
    void canvas();
    void rejectsInvalidAndCancelled();
    void preparation_data();
    void preparation();
    void routing_data();
    void routing();
    void preservesTarget_data();
    void preservesTarget();
    void dialog_data();
    void dialog();
    void realExport_data();
    void realExport();
    void realCells_data();
    void realCells();
    void tooNarrow_data();
    void tooNarrow();
};

void PdfMathTests::canvas()
{
    const auto pdf = MathPdf::render("\\pi_{\\text{КодОбучения}}(R)+\\frac{a}{b}", true, 16, 110);
    QVERIFY2(pdf.error.isEmpty(), qPrintable(pdf.error));
    QVERIFY(pdf.data.startsWith("%PDF-") && pdf.data.contains("%%EOF"));
    QVERIFY(pdf.data.size() <= MathPdf::MaximumBytes);
    QVERIFY(pdf.size.width() > 0 && pdf.size.width() <= 110);
    QVERIFY(pdf.size.height() > 0 && pdf.descent >= 0 && pdf.descent <= pdf.size.height());
    QCOMPARE(pdf.size.width() * .75, qRound(pdf.size.width() * .75));
    QCOMPARE(pdf.size.height() * .75, qRound(pdf.size.height() * .75));
}

void PdfMathTests::rejectsInvalidAndCancelled()
{
    for (const auto width : {0., -1., std::numeric_limits<double>::quiet_NaN(),
                             std::numeric_limits<double>::infinity()}) {
        const auto pdf = MathPdf::render("x", false, 16, width);
        QVERIFY(!pdf.error.isEmpty() && pdf.data.isEmpty() && pdf.size.isEmpty());
    }
    const auto cancelled = MathPdf::render("x", false, 16, 100, [] { return true; });
    QVERIFY(!cancelled.error.isEmpty() && cancelled.data.isEmpty());
    const auto invalid = MathPdf::render("\\input{private}", true, 16, 100);
    QVERIFY(!invalid.error.isEmpty() && invalid.data.isEmpty());
}

void PdfMathTests::preparation_data()
{
    QTest::addColumn<bool>("vector");
    QTest::newRow("png") << false;
    QTest::newRow("pdf") << true;
}

void PdfMathTests::preparation()
{
    QFETCH(bool, vector);
    const auto source = QString::fromUtf8(read(fixture()));
    QVERIFY(!source.isEmpty());
    QTemporaryDir dir;
    ExportPreparation preparation(source, dir.path(), false, {}, {}, false,
        vector ? ExportPreparation::MathMode::VectorPdf : ExportPreparation::MathMode::Png);
    preparation.start();
    QVERIFY(preparation.wait(30000));
    const auto& result = preparation.result;
    QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
    QCOMPARE(result.mathManifest.count('\n'), 7);
    QCOMPARE(result.markdown.count(vector ? ".pdf>" : ".png>"), 7);
    const auto files = QDir(dir.path()).entryList(QDir::Files);
    QCOMPARE(files.size(), 7);
    for (const auto& file : files) {
        const auto bytes = read(dir.filePath(file));
        if (vector) {
            QVERIFY(bytes.startsWith("%PDF-"));
        } else {
            const auto image = QImage::fromData(bytes);
            QVERIFY(!image.isNull());
            QVERIFY(qAbs(image.dotsPerMeterX() - 11811) <= 1);
        }
    }
    QCOMPARE(QString::fromUtf8(read(fixture())), source);
}

void PdfMathTests::routing_data()
{
    QTest::addColumn<QString>("engine");
    QTest::addColumn<bool>("enabled");
    QTest::addColumn<bool>("math");
    QTest::newRow("xelatex-vector") << "xelatex" << true << true;
    QTest::newRow("xelatex-default") << "xelatex" << false << true;
    QTest::newRow("typst-fallback") << "typst" << true << true;
    QTest::newRow("unknown-fallback") << "other-engine" << true << true;
    QTest::newRow("typst-no-math") << "typst" << true << false;
}

void PdfMathTests::routing()
{
    QFETCH(QString, engine);
    QFETCH(bool, enabled);
    QFETCH(bool, math);
    QTemporaryDir dir;
    const auto enginePath = dir.filePath(engine);
    QVERIFY(QFile::copy(converter(), enginePath));
    ExportService service(nullptr, converter(), enginePath);
    QSignalSpy finished(&service, &ExportService::finished);
    ExportOptions options;
    options.pdfVectorMath = enabled;
    const auto target = dir.filePath("result.pdf");
    QVERIFY(service.start(math ? "Before $x^2$ After" : "Plain", {}, target,
                          ExportService::Format::Pdf, options));
    QVERIFY(completed(finished));
    QVERIFY2(finished[0][0].toBool(), qPrintable(finished[0][1].toString()));
    const auto prepared = QJsonDocument::fromJson(read(target)).object()["input"].toString();
    if (math) { QVERIFY(prepared.contains(enabled && engine == "xelatex" ? ".pdf>" : ".png>")); }
    QCOMPARE(service.warnings().size(), enabled && math && engine != "xelatex" ? 1 : 0);
    if (!service.warnings().isEmpty()) { QVERIFY(service.warnings().first().contains("PNG")); }
}

void PdfMathTests::preservesTarget_data()
{
    QTest::addColumn<QString>("source");
    QTest::addColumn<bool>("cancel");
    QTest::newRow("parse-failure") << "$\\input{private}$" << false;
    QTest::newRow("converter-failure") << "FAIL $x$" << false;
    QTest::newRow("cancel-conversion") << "SLOW $x$" << true;
    QTest::newRow("target-conflict") << "SLOW $x$" << false;
}

void PdfMathTests::preservesTarget()
{
    QFETCH(QString, source);
    QFETCH(bool, cancel);
    QTemporaryDir dir;
    const auto engine = dir.filePath("xelatex");
    QVERIFY(QFile::copy(converter(), engine));
    const auto target = dir.filePath("previous.pdf");
    QVERIFY(write(target, "previous"));
    ExportService service(nullptr, converter(), engine);
    QSignalSpy finished(&service, &ExportService::finished);
    ExportOptions options;
    options.pdfVectorMath = true;
    options.overwrite = true;
    QVERIFY(service.start(source, {}, target, ExportService::Format::Pdf, options));
    if (source.startsWith("SLOW")) {
        QTimer::singleShot(100, &service, [&] {
            if (cancel) { service.cancel(); } else { QVERIFY(write(target, "external change")); }
        });
    }
    QVERIFY(completed(finished));
    QVERIFY(!finished[0][0].toBool());
    QCOMPARE(service.wasCancelled(), cancel);
    QCOMPARE(read(target), source.startsWith("SLOW") && !cancel ? "external change" : "previous");
    QVERIFY(QDir(dir.path()).entryList({".mdgui-export-*"},
        QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot).isEmpty());
}

void PdfMathTests::dialog_data()
{
    QTest::addColumn<QString>("engine");
    QTest::newRow("xelatex") << "xelatex";
    QTest::newRow("typst") << "typst";
}

void PdfMathTests::dialog()
{
    QFETCH(QString, engine);
    QTemporaryDir dir;
    QVERIFY(QFile::copy(converter(), dir.filePath("pandoc")));
    QVERIFY(QFile::copy(converter(), dir.filePath(engine)));
    const auto oldPath = qgetenv("PATH");
    const auto restorePath = qScopeGuard([&] { qputenv("PATH", oldPath); });
    qputenv("PATH", QFile::encodeName(dir.path()));
    QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
    settings.setValue("export/format", 0);
    settings.setValue("export/directory", dir.path());
    MainWindow window(settings);
    window.show();
    window.session()->document()->setPlainText("# Draft\n\nBefore $x_i$ After");
    const auto source = window.session()->sourceText();
    const auto undo = window.session()->document()->isUndoAvailable();
    QSignalSpy finished(window.exportService(), &ExportService::finished);
    bool inspected = false;
    QTimer::singleShot(0, &window, [&] {
        auto* dialog = window.findChild<QDialog*>("exportOptions");
        QVERIFY(dialog);
        const auto close = qScopeGuard([&] { dialog->reject(); });
        auto* check = dialog->findChild<QCheckBox*>("exportPdfVectorMath");
        auto* format = dialog->findChild<QComboBox*>("exportFormat");
        QVERIFY(check && format);
        QVERIFY(!check->isChecked());
        QCOMPARE(check->isEnabled(), engine == "xelatex");
        check->setChecked(true);
        format->setCurrentIndex(2);
        QVERIFY(check->isChecked() && !check->isEnabled());
        format->setCurrentIndex(0);
        QVERIFY(check->isChecked());
        QCOMPARE(check->isEnabled(), engine == "xelatex");
        QVERIFY(dialog->height() <= 600);
        const auto screenshot = qEnvironmentVariable("MDGUI_PDF_MATH_SCREENSHOT");
        if (!screenshot.isEmpty()) { QVERIFY(dialog->grab().save(screenshot + "-" + engine + ".png")); }
        inspected = true;
    });
    window.findChild<QAction*>("exportAction")->trigger();
    QVERIFY(inspected && !settings.contains("export/pdfVectorMath"));
    QCOMPARE(window.session()->sourceText(), source);
    QCOMPARE(window.session()->document()->isUndoAvailable(), undo);
    QVERIFY(!window.exportService()->isBusy());
    bool accepted = false, fileAccepted = false;
    const auto target = dir.filePath("document.pdf");
    QTimer responder;
    responder.setInterval(20);
    connect(&responder, &QTimer::timeout, &window, [&] {
        auto* modal = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if (!modal) { return; }
        if (modal->objectName() == "exportOptions") {
            auto* check = modal->findChild<QCheckBox*>("exportPdfVectorMath");
            QVERIFY(check);
            check->setChecked(true);
            modal->findChild<QPushButton*>("exportReset")->click();
            QVERIFY(!check->isChecked());
            check->setChecked(true);
            accepted = true;
            modal->accept();
        } else if (auto* file = qobject_cast<QFileDialog*>(modal)) {
            file->setOption(QFileDialog::DontUseNativeDialog);
            // Accept the initial filename. Qt 6.8 can reset an early selectFile()
            // while its directory model is still loading in the offscreen test.
            QCOMPARE(file->selectedFiles(), QStringList{target});
            fileAccepted = QMetaObject::invokeMethod(file, "accept", Qt::DirectConnection);
        } else if (auto* message = qobject_cast<QMessageBox*>(modal)) {
            QVERIFY(message->objectName() == "exportWarnings");
            QVERIFY(message->detailedText().contains("PNG"));
            message->accept();
        }
    });
    responder.start();
    window.findChild<QAction*>("exportAction")->trigger();
    QVERIFY(accepted && fileAccepted);
    QVERIFY(completed(finished));
    responder.stop();
    QVERIFY2(finished[0][0].toBool(), qPrintable(finished[0][1].toString()));
    settings.sync();
    QSettings reopened(settings.fileName(), QSettings::IniFormat);
    QVERIFY(reopened.value("export/pdfVectorMath").toBool());
    const auto prepared = QJsonDocument::fromJson(read(target)).object()["input"].toString();
    QVERIFY2(prepared.contains(engine == "xelatex" ? ".pdf>" : ".png>"),
        qPrintable(finished[0][1].toString() + "\n" + QString::fromUtf8(read(target))));
    QCOMPARE(window.session()->sourceText(), source);
    QCOMPARE(window.session()->document()->isUndoAvailable(), undo);
    bool restored = false;
    QTimer::singleShot(0, &window, [&] {
        auto* modal = window.findChild<QDialog*>("exportOptions");
        QVERIFY(modal);
        const auto close = qScopeGuard([&] { modal->reject(); });
        auto* check = modal->findChild<QCheckBox*>("exportPdfVectorMath");
        QVERIFY(check && check->isChecked());
        check->setChecked(false);
        restored = true;
    });
    window.findChild<QAction*>("exportAction")->trigger();
    QVERIFY(restored && settings.value("export/pdfVectorMath").toBool());
}

void PdfMathTests::realExport_data()
{
    QTest::addColumn<bool>("vector");
    QTest::addColumn<bool>("mixed");
    QTest::newRow("png-default") << false << false;
    QTest::newRow("vector-formulas") << true << false;
    QTest::newRow("vector-mixed-long") << true << true;
}

void PdfMathTests::realExport()
{
    QFETCH(bool, vector);
    QFETCH(bool, mixed);
    for (const auto* name : {"pandoc", "xelatex", "pdfimages", "pdfinfo", "pdffonts", "pdftotext"}) {
        if (QStandardPaths::findExecutable(name).isEmpty()) { QSKIP("Requires Pandoc, XeLaTeX and Poppler"); }
    }
    QTemporaryDir dir;
    const auto original = read(fixture());
    QVERIFY(!original.isEmpty());
    auto source = QString::fromUtf8(original);
    const auto oldRenderer = qgetenv("MDGUI_MERMAID_RENDERER");
    const auto restoreRenderer = qScopeGuard([&] { qputenv("MDGUI_MERMAID_RENDERER", oldRenderer); });
    if (mixed) {
        const QString paragraph = QStringLiteral("Обычный текст до формулы. Проверяем перенос строк, "
            "сохранение индексов, шрифты и границы страницы в смешанном документе.\n\n");
        source = (paragraph.repeated(12) + source).repeated(4);
        qputenv("MDGUI_MERMAID_RENDERER", QFile::encodeName(qEnvironmentVariable(
            "MDGUI_EXPORT_TEST_RENDERER", QStringLiteral(MDGUI_FAKE_MERMAID))));
        QImage image(64, 32, QImage::Format_RGB32);
        image.fill(Qt::red);
        QVERIFY(image.save(dir.filePath("ordinary.png")));
        source += "\n\n![Ordinary image](ordinary.png)\n\n```mermaid\ngraph LR\nA-->B\n```\n\n"
            "| Column | Value |\n| --- | --- |\n| Text | 123 |\n\n```cpp\nint value = 42;\n```\n";
    }
    const auto sourcePath = dir.filePath("document.md");
    QVERIFY(write(sourcePath, source.toUtf8()));
    ExportService service(nullptr, QStandardPaths::findExecutable("pandoc"),
                          QStandardPaths::findExecutable("xelatex"));
    QSignalSpy finished(&service, &ExportService::finished);
    ExportOptions options;
    options.pdfVectorMath = vector;
    const auto target = dir.filePath("result.pdf");
    QVERIFY(service.start(source, sourcePath, target, ExportService::Format::Pdf, options));
    QVERIFY(completed(finished));
    QVERIFY2(finished[0][0].toBool(), qPrintable(finished[0][1].toString()));
    QVERIFY(service.warnings().isEmpty());
    const auto artifacts = qEnvironmentVariable("MDGUI_PDF_MATH_ARTIFACTS");
    const auto base = QDir(artifacts).filePath(QTest::currentDataTag());
    if (!artifacts.isEmpty()) {
        QVERIFY(QDir().mkpath(artifacts));
        QVERIFY(write(base + ".pdf", read(target)));
    }
    const auto images = tool("pdfimages", {"-list", target});
    int count = 0;
    for (const auto& line : images.split('\n')) {
        if (QRegularExpression("^\\s*\\d+\\s+\\d+\\s+image\\s").match(QString::fromUtf8(line)).hasMatch()) { ++count; }
    }
    QCOMPARE(count, vector ? (mixed ? 2 : 0) : 7);
    const auto fonts = tool("pdffonts", {target});
    if (vector) { QVERIFY(fonts.contains("cmmi10") && fonts.contains("wnr10")); }
    for (const auto& line : fonts.split('\n').mid(2)) {
        if (line.trimmed().isEmpty()) { continue; }
        QVERIFY2(QRegularExpression("\\s+yes\\s+(yes|no)\\s+(yes|no)\\s+\\d+\\s+\\d+\\s*$")
            .match(QString::fromUtf8(line)).hasMatch(), line.constData());
    }
    const auto bbox = tool("pdftotext", {"-bbox", target, "-"});
    const auto info = tool("pdfinfo", {target});
    QVERIFY(info.contains("595.28") && info.contains("841.89"));
    if (!artifacts.isEmpty()) {
        QVERIFY(write(base + "-bbox.html", bbox));
        QVERIFY(write(base + "-fonts.txt", fonts));
        QVERIFY(write(base + "-images.txt", images));
        QVERIFY(write(base + "-info.txt", info));
    }
    QVERIFY(bbox.contains("InlineBefore") && bbox.contains("InlineAfter"));
    QXmlStreamReader xml(bbox);
    QList<double> before, after;
    while (!xml.atEnd()) {
        xml.readNext();
        if (!xml.isStartElement() || xml.name() != QStringLiteral("word")) { continue; }
        const auto attrs = xml.attributes();
        const double x1 = attrs.value("xMin").toDouble(), x2 = attrs.value("xMax").toDouble();
        const double y1 = attrs.value("yMin").toDouble(), y2 = attrs.value("yMax").toDouble();
        const auto text = xml.readElementText();
        if (y1 > 772 && QRegularExpression("^\\d+$").match(text).hasMatch()) { continue; } // Footer.
        // Allow glyph bearings/TeX line fitting within 3pt of the text area.
        QVERIFY2(x1 >= 68 && x2 <= 527 && y1 >= 68 && y2 <= 774, qPrintable(text));
        if (text == "InlineBefore") { before.append(y1); }
        if (text.startsWith("InlineAfter")) { after.append(y1); }
    }
    QVERIFY(!xml.hasError());
    QCOMPARE(before.size(), mixed ? 8 : 2);
    QCOMPARE(after.size(), before.size());
    for (qsizetype i = 0; i < before.size(); ++i) { QVERIFY(qAbs(before[i] - after[i]) < 0.1); }
    QCOMPARE(read(sourcePath), source.toUtf8());
    QCOMPARE(read(fixture()), original);
}

void PdfMathTests::realCells_data()
{
    QTest::addColumn<bool>("vector"); QTest::addColumn<bool>("landscape"); QTest::addColumn<bool>("wide");
    QTest::newRow("png-portrait") << false << false << false;
    QTest::newRow("vector-portrait") << true << false << false;
    QTest::newRow("png-landscape") << false << true << false;
    QTest::newRow("vector-landscape") << true << true << false;
    QTest::newRow("png-landscape-wide") << false << true << true;
    QTest::newRow("vector-landscape-wide") << true << true << true;
}

void PdfMathTests::realCells()
{
    QFETCH(bool, vector); QFETCH(bool, landscape); QFETCH(bool, wide);
    for (const auto* name : {"pandoc", "xelatex", "mutool", "pdftotext", "pdfimages"}) {
        if (QStandardPaths::findExecutable(name).isEmpty()) { QSKIP("Requires Pandoc, XeLaTeX, MuPDF and Poppler"); }
    }
    QTemporaryDir dir;
    const auto fixtures = qEnvironmentVariable("MDGUI_MATH_FIXTURE_DIR", QStringLiteral(MDGUI_FIXTURE_DIR));
    const auto source = read(QDir(fixtures).filePath(wide ? "pdf-math-cells-wide.md" : "pdf-math-cells.md")); QVERIFY(!source.isEmpty());
    const auto sourcePath = dir.filePath("source.md"); QVERIFY(write(sourcePath, source));
    ExportOptions options; options.pdfVectorMath = vector; options.page.landscape = landscape;
    if (landscape) {
        options.pdfText.size = PdfTextOptions::Size::Pt12;
        options.paragraph = {true, ParagraphOptions::Alignment::Justify, 8, 2, 5, 1.5};
    }
    ExportService service(nullptr, QStandardPaths::findExecutable("pandoc"), QStandardPaths::findExecutable("xelatex"));
    QSignalSpy finished(&service, &ExportService::finished);
    const auto target = dir.filePath("result.pdf");
    QVERIFY(service.start(QString::fromUtf8(source), sourcePath, target, ExportService::Format::Pdf, options));
    QVERIFY(completed(finished)); QVERIFY2(finished[0][0].toBool(), qPrintable(finished[0][1].toString()));
    const auto bbox = tool("pdftotext", {"-bbox", target, "-"}); QVERIFY(!bbox.isEmpty());
    const auto tracePath = dir.filePath("trace.xml");
    tool("mutool", {"draw", "-F", "trace", "-o", tracePath, target}); QVERIFY(QFileInfo::exists(tracePath));
    const auto structuredPath = dir.filePath("text.xml");
    tool("mutool", {"draw", "-F", "stext", "-o", structuredPath, target}); QVERIFY(QFileInfo::exists(structuredPath));
    const auto artifacts = qEnvironmentVariable("MDGUI_PDF_MATH_ARTIFACTS");
    if (!artifacts.isEmpty()) {
        QVERIFY(QDir().mkpath(artifacts)); const auto base = QDir(artifacts).filePath(QTest::currentDataTag());
        QVERIFY(write(base + ".pdf", read(target))); QVERIFY(write(base + "-bbox.html", bbox));
        QVERIFY(write(base + "-trace.xml", read(tracePath))); QVERIFY(write(base + "-text.xml", read(structuredPath)));
    }
    QMap<QString, QRectF> words; QXmlStreamReader xml(bbox);
    while (!xml.atEnd()) {
        xml.readNext(); if (!xml.isStartElement() || xml.name() != QStringLiteral("word")) { continue; }
        const auto a = xml.attributes();
        const QRectF rect(QPointF(a.value("xMin").toDouble(), a.value("yMin").toDouble()),
                          QPointF(a.value("xMax").toDouble(), a.value("yMax").toDouble()));
        words.insert(xml.readElementText(), rect);
    }
    QVERIFY(!xml.hasError());
    for (const auto* text : {"LeftHeader", "MiddleHeader", "RightHeader", "RowA", "RowB", "RowC",
                             "RightA", "RightB", "RightC", "OutsideBefore", "OutsideAfter", "BodyEnd"}) {
        QVERIFY2(words.contains(QString::fromLatin1(text)), text);
    }
    const double left = words["MiddleHeader"].left() - 1;
    const double right = words["RightHeader"].left() - 12 + 1;
    const double top = words["MiddleHeader"].bottom();
    const double bottom = words["BodyEnd"].top();
    QVERIFY(right > left);
    const auto fits = [&](const QRectF& rect) {
        return rect.left() >= left && rect.right() <= right;
    };
    if (!vector) {
        QXmlStreamReader trace(read(tracePath)); QList<QRectF> images;
        while (!trace.atEnd()) {
            trace.readNext(); if (!trace.isStartElement() || trace.name() != QStringLiteral("fill_image")) { continue; }
            const auto v = trace.attributes().value("transform").toString().split(' ', Qt::SkipEmptyParts);
            QCOMPARE(v.size(), 6);
            images.append(QRectF(v[4].toDouble(), v[5].toDouble(), v[0].toDouble(), v[3].toDouble()).normalized());
        }
        QVERIFY(!trace.hasError()); QCOMPARE(images.size(), 4);
        const auto outside = images.takeFirst();
        for (const auto& image : images) {
            QVERIFY2(fits(image), qPrintable(QString("Formula %1..%2 outside cell %3..%4")
                .arg(image.left()).arg(image.right()).arg(left).arg(right)));
            QVERIFY(image.top() >= top && image.bottom() <= bottom);
            for (const auto* text : {"RightA", "RightB", "RightC"}) {
                QVERIFY(!image.intersects(words[QString::fromLatin1(text)]));
            }
        }
        QVERIFY(qAbs(outside.width() - images.last().width()) < .1);
        QVERIFY(qAbs(outside.height() - images.last().height()) < .1);
    } else {
        QVERIFY(!tool("pdfimages", {"-list", target}).contains(" image "));
        QXmlStreamReader text(read(structuredPath)); bool math = false; int glyphs = 0;
        while (!text.atEnd()) {
            text.readNext(); if (!text.isStartElement()) { continue; }
            if (text.name() == QStringLiteral("font")) {
                const auto name = text.attributes().value("name").toString().toLower();
                math = name.startsWith("cm") || name.startsWith("wnr");
            }
            if (!math || text.name() != QStringLiteral("char")) { continue; }
            const auto quad = text.attributes().value("quad").toString().split(' ', Qt::SkipEmptyParts);
            QCOMPARE(quad.size(), 8);
            const QRectF rect(QPointF(quad[0].toDouble(), quad[1].toDouble()),
                              QPointF(quad[6].toDouble(), quad[7].toDouble()));
            if (rect.center().y() < top || rect.center().y() > bottom) { continue; }
            ++glyphs;
            QVERIFY2(fits(rect.normalized()), qPrintable(QString("Vector glyph %1..%2 outside cell %3..%4")
                .arg(rect.left()).arg(rect.right()).arg(left).arg(right)));
        }
        QVERIFY(!text.hasError()); QVERIFY(glyphs >= (wide ? 70 : 50));
    }
    QVERIFY(qAbs(words["OutsideBefore"].top() - words["OutsideAfter"].top()) < .1);
    QCOMPARE(read(sourcePath), source);
}

void PdfMathTests::tooNarrow_data()
{
    QTest::addColumn<bool>("vector");
    QTest::newRow("png") << false; QTest::newRow("vector") << true;
}
void PdfMathTests::tooNarrow()
{
    QFETCH(bool, vector);
    for (const auto* name : {"pandoc", "xelatex"}) {
        if (QStandardPaths::findExecutable(name).isEmpty()) { QSKIP("Requires Pandoc and XeLaTeX"); }
    }
    QTemporaryDir dir;
    const auto fixtures = qEnvironmentVariable("MDGUI_MATH_FIXTURE_DIR", QStringLiteral(MDGUI_FIXTURE_DIR));
    const auto source = read(QDir(fixtures).filePath("pdf-math-cells-wide.md")); QVERIFY(!source.isEmpty());
    const auto sourcePath = dir.filePath("source.md"); QVERIFY(write(sourcePath, source));
    const auto target = dir.filePath("previous.pdf"); QVERIFY(write(target, "previous"));
    ExportOptions options; options.pdfVectorMath = vector; options.overwrite = true;
    ExportService service(nullptr, QStandardPaths::findExecutable("pandoc"), QStandardPaths::findExecutable("xelatex"));
    QSignalSpy finished(&service, &ExportService::finished);
    QVERIFY(service.start(QString::fromUtf8(source), sourcePath, target, ExportService::Format::Pdf, options));
    QVERIFY(completed(finished)); QVERIFY(!finished[0][0].toBool());
    const auto message = finished[0][1].toString();
    QVERIFY2(message.contains(QStringLiteral("формулу")) && message.contains(QStringLiteral("вдвое")), qPrintable(message));
    QVERIFY(!service.wasCancelled()); QCOMPARE(read(target), QByteArray("previous"));
    QCOMPARE(read(sourcePath), source);
}

QTEST_MAIN(PdfMathTests)
#include "pdf_math_tests.moc"
