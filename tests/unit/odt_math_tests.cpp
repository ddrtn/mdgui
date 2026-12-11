#include "app/main_window.h"
#include "document/document_session.h"
#include "document/markdown_math.h"
#include "export/export_preparation.h"
#include "export/export_service.h"
#include "export/odt_math.h"

#include <QAction>
#include <QApplication>
#include <QBuffer>
#include <QCheckBox>
#include <QComboBox>
#include <QCryptographicHash>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QMessageBox>
#include <QPushButton>
#include <QScopeGuard>
#include <QSettings>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QTextDocument>
#include <QTimer>
#include <QXmlStreamReader>
#include <zip.h>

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

QByteArray entry(const QString& path, const char* name)
{
    int error = 0;
    auto* archive = zip_open(QFile::encodeName(path).constData(), ZIP_RDONLY, &error);
    if (!archive) { return {}; }
    const auto close = qScopeGuard([&] { zip_discard(archive); });
    zip_stat_t info;
    if (zip_stat(archive, name, 0, &info) != 0 || info.size > 16 * 1024 * 1024) { return {}; }
    auto* file = zip_fopen(archive, name, 0);
    if (!file) { return {}; }
    const auto closeFile = qScopeGuard([&] { zip_fclose(file); });
    QByteArray bytes(static_cast<qsizetype>(info.size), '\0');
    return zip_fread(file, bytes.data(), info.size) == static_cast<zip_int64_t>(info.size) ? bytes : QByteArray();
}

bool package(const QString& path, const QMap<QByteArray, QByteArray>& entries)
{
    int error = 0;
    auto* archive = zip_open(QFile::encodeName(path).constData(), ZIP_CREATE | ZIP_TRUNCATE, &error);
    if (!archive) { return false; }
    for (auto it = entries.cbegin(); it != entries.cend(); ++it) {
        auto* source = zip_source_buffer(archive, it.value().constData(),
                                         static_cast<zip_uint64_t>(it.value().size()), 0);
        if (!source || zip_file_add(archive, it.key().constData(), source, 0) < 0) {
            if (source) { zip_source_free(source); }
            zip_discard(archive); return false;
        }
    }
    if (zip_close(archive) != 0) { zip_discard(archive); return false; }
    return true;
}

QByteArray png()
{
    QImage image(32, 16, QImage::Format_RGB32);
    image.fill(Qt::green);
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG");
    return bytes;
}

OdtMathFormula formula()
{
    return {"mdgui-math-abc-1", "formula-01", "x^2", "unused-url",
        QCryptographicHash::hash(png(), QCryptographicHash::Sha256), false};
}

QMap<QByteArray, QByteArray> fixture()
{
    return {{"mimetype", "application/vnd.oasis.opendocument.text"},
        {"content.xml", R"(<office:document-content xmlns:office="urn:oasis:names:tc:opendocument:xmlns:office:1.0" xmlns:text="urn:oasis:names:tc:opendocument:xmlns:text:1.0" xmlns:draw="urn:oasis:names:tc:opendocument:xmlns:drawing:1.0" xmlns:xlink="http://www.w3.org/1999/xlink"><office:automatic-styles/><office:body><office:text><text:p>Before <text:bookmark-start text:name="mdgui-math-abc-1"/><draw:frame><draw:object xlink:href="Formula-0/"/></draw:frame><draw:frame><draw:image xlink:href="Pictures/1.png"/></draw:frame><text:bookmark-end text:name="mdgui-math-abc-1"/> After.</text:p><text:p><draw:frame><draw:image xlink:href="Pictures/ordinary.png"/></draw:frame></text:p></office:text></office:body></office:document-content>)"},
        {"meta.xml", R"(<office:document-meta xmlns:office="urn:oasis:names:tc:opendocument:xmlns:office:1.0"><office:meta/></office:document-meta>)"},
        {"META-INF/manifest.xml", R"(<manifest:manifest xmlns:manifest="urn:oasis:names:tc:opendocument:xmlns:manifest:1.0"><manifest:file-entry manifest:full-path="Formula-0/" manifest:media-type="application/vnd.oasis.opendocument.formula"/><manifest:file-entry manifest:full-path="Pictures/1.png" manifest:media-type="image/png"/></manifest:manifest>)"},
        {"Formula-0/content.xml", R"(<math xmlns="http://www.w3.org/1998/Math/MathML"><semantics><msup><mi>x</mi><mn>2</mn></msup><annotation encoding="StarMath 5.0">x^2</annotation></semantics></math>)"},
        {"Formula-0/settings.xml", R"(<office:document-settings xmlns:office="urn:oasis:names:tc:opendocument:xmlns:office:1.0" xmlns:config="urn:oasis:names:tc:opendocument:xmlns:config:1.0"><office:settings><config:config-item-set config:name="ooo:configuration-settings"/></office:settings></office:document-settings>)"},
        {"Pictures/1.png", png()}, {"Pictures/ordinary.png", png()}};
}

QByteArray hash() { return QCryptographicHash::hash("source", QCryptographicHash::Sha256).toHex(); }

bool completed(QSignalSpy& spy) { return !spy.isEmpty() || spy.wait(60000); }

QString converter()
{
    return qEnvironmentVariable("MDGUI_ODT_MATH_CONVERTER", QStringLiteral(MDGUI_FAKE_CONVERTER));
}
} // namespace

class OdtMathTests : public QObject {
    Q_OBJECT
private slots:
    void package_data();
    void package();
    void rejected_data();
    void rejected();
    void dialog();
    void realExport_data();
    void realExport();
    void realDialog();
    void malformedConverterPreservesTarget();
    void realAtomic_data();
    void realAtomic();
    void realPlain_data();
    void realPlain();
    void realWide_data();
    void realWide();
    void oversizedPreservesTarget();
};

void OdtMathTests::package_data()
{
    QTest::addColumn<bool>("editable");
    QTest::addColumn<bool>("display");
    QTest::addColumn<bool>("limited");
    QTest::newRow("inline-native") << true << false << false;
    QTest::newRow("display-native") << true << true << false;
    QTest::newRow("fallback") << false << false << false;
    QTest::newRow("width-limited") << false << true << true;
}

void OdtMathTests::package()
{
    QFETCH(bool, editable);
    QFETCH(bool, display);
    QFETCH(bool, limited);
    QTemporaryDir dir;
    const auto path = dir.filePath("test.odt");
    auto entries = fixture();
    entries["content.xml"].replace("</office:text>",
        "<text:p><text:span>Left</text:span> <text:span>Right</text:span></text:p></office:text>");
    if (!editable) { entries["Formula-0/content.xml"].replace("StarMath 5.0", "Unsupported"); }
    if (limited) {
        entries["content.xml"].replace("<draw:frame><draw:object xlink:href=\"Formula-0/\"/></draw:frame>", "");
        entries.remove("Formula-0/content.xml"); entries.remove("Formula-0/settings.xml");
    }
    QVERIFY(::package(path, entries));
    auto item = formula(); item.display = display;
    item.widthLimited = limited;
    QStringList warnings;
    const auto error = OdtMath::apply(path, {item}, hash(), &warnings, [] { return false; });
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(warnings.size(), editable ? 0 : 1);
    const auto content = entry(path, "content.xml");
    QVERIFY(content.contains("Before ") && content.contains(" After."));
    QXmlStreamReader textReader(content);
    QString text;
    while (!textReader.atEnd()) {
        textReader.readNext();
        if (textReader.isCharacters()) { text += textReader.text(); }
    }
    QVERIFY(!textReader.hasError() && text.contains("Left Right"));
    QVERIFY(content.contains("as-char") && !content.contains("bookmark"));
    QCOMPARE(content.count("draw:object"), editable ? 1 : 0);
    QCOMPARE(entry(path, "Pictures/ordinary.png"), png());
    if (editable) {
        QVERIFY(entry(path, "Pictures/1.png").isEmpty());
        const auto settings = entry(path, "Formula-0/settings.xml");
        QVERIFY(settings.contains("xmlns:ooo=") && settings.contains(">12</config:config-item>"));
        QVERIFY(settings.contains(display ? ">false</config:config-item>" : ">true</config:config-item>"));
        QVERIFY(entry(path, "Formula-0/content.xml").contains("application/x-tex"));
    } else {
        QCOMPARE(entry(path, "Pictures/1.png"), png());
        QVERIFY(entry(path, "Formula-0/content.xml").isEmpty());
    }
    QVERIFY(entry(path, "meta.xml").contains("original-export-source"));
    QVERIFY(entry(path, "meta.xml").contains(hash()));
    QCOMPARE(entry(path, "meta.xml").contains("page-width"), limited);
}

void OdtMathTests::rejected_data()
{
    QTest::addColumn<int>("mutation");
    for (int i = 0; i < 11; ++i) { QTest::newRow(qPrintable(QString::number(i))) << i; }
}

void OdtMathTests::rejected()
{
    QFETCH(int, mutation);
    QTemporaryDir dir;
    const auto path = dir.filePath("test.odt");
    auto entries = fixture(); auto item = formula();
    if (mutation == 0) { entries["content.xml"].replace("bookmark-end", "missing-end"); }
    if (mutation == 1) { item.pngSha256.fill('0'); }
    if (mutation == 2) { entries["content.xml"].replace("Formula-0/", "https://example.org/"); }
    if (mutation == 3) { entries["META-INF/manifest.xml"].replace("opendocument.formula", "opendocument.text"); }
    if (mutation == 4) { entries["Formula-0/content.xml"].prepend("<!DOCTYPE math [<!ENTITY x 'bad'>]>"); }
    if (mutation == 5) { entries["Formula-0/content.xml"].replace("<mi>", "<mi href='file:///private'>"); }
    if (mutation == 6) { entries["Formula-0/settings.xml"].replace("ooo:configuration-settings", "wrong"); }
    if (mutation == 7) { item.marker = "wrong"; }
    if (mutation == 9) {
        entries["content.xml"].replace(" After.", "<text:bookmark-end text:name=\"mdgui-math-abc-1\"/> After.");
    }
    if (mutation == 10) {
        entries["content.xml"].replace("<office:document-content ",
            "<office:document-content xmlns:office=\"urn:oasis:names:tc:opendocument:xmlns:office:1.0\" ");
    }
    QVERIFY(::package(path, entries));
    const auto original = read(path);
    QStringList warnings;
    QVERIFY(!OdtMath::apply(path, {item}, hash(), &warnings, [=] { return mutation == 8; }).isEmpty());
    QCOMPARE(read(path), original);
    QVERIFY(warnings.isEmpty());
}

void OdtMathTests::dialog()
{
    QTemporaryDir dir;
    QVERIFY(QFile::copy(converter(), dir.filePath("pandoc")));
    const auto oldPath = qgetenv("PATH");
    const auto restore = qScopeGuard([&] { qputenv("PATH", oldPath); });
    qputenv("PATH", QFile::encodeName(dir.path()));
    QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
    MainWindow window(settings); window.show();
    bool inspected = false;
    QTimer::singleShot(0, &window, [&] {
        auto* modal = window.findChild<QDialog*>("exportOptions");
        QVERIFY(modal);
        const auto close = qScopeGuard([&] { modal->reject(); });
        auto* check = modal->findChild<QCheckBox*>("exportOdtEditableMath");
        auto* formats = modal->findChild<QComboBox*>("exportFormat");
        QVERIFY(check && formats && !check->isChecked() && !check->isEnabled());
        formats->setCurrentIndex(1); QVERIFY(check->isEnabled());
        check->setChecked(true);
        formats->setCurrentIndex(2); QVERIFY(!check->isEnabled() && check->isChecked());
        formats->setCurrentIndex(1); QVERIFY(check->isEnabled() && check->isChecked());
        const auto screenshot = qEnvironmentVariable("MDGUI_ODT_MATH_SCREENSHOT");
        if (!screenshot.isEmpty()) { QVERIFY(modal->grab().save(screenshot)); }
        QVERIFY(modal->height() <= 600);
        modal->findChild<QPushButton*>("exportReset")->click();
        QVERIFY(!check->isChecked());
        check->setChecked(true); inspected = true;
    });
    window.findChild<QAction*>("exportAction")->trigger();
    QVERIFY(inspected && !settings.contains("export/odtEditableMath"));
}

void OdtMathTests::realExport_data()
{
    QTest::addColumn<bool>("editable");
    QTest::addColumn<bool>("mixed");
    QTest::newRow("raster") << false << false;
    QTest::newRow("editable") << true << false;
    QTest::newRow("mixed-profile") << true << true;
}

void OdtMathTests::realExport()
{
    QFETCH(bool, editable);
    QFETCH(bool, mixed);
    const auto pandoc = QStandardPaths::findExecutable("pandoc");
    if (pandoc.isEmpty()) { QSKIP("Requires Pandoc"); }
    const auto root = qEnvironmentVariable("MDGUI_MATH_FIXTURE_DIR", QStringLiteral(MDGUI_FIXTURE_DIR));
    const auto original = read(QDir(root).filePath("mathml.md"));
    QVERIFY(!original.isEmpty());
    auto source = QString::fromUtf8(original);
    QTemporaryDir dir;
    const auto oldRenderer = qgetenv("MDGUI_MERMAID_RENDERER");
    const auto restoreRenderer = qScopeGuard([&] { qputenv("MDGUI_MERMAID_RENDERER", oldRenderer); });
    if (mixed) {
        qputenv("MDGUI_MERMAID_RENDERER", QFile::encodeName(qEnvironmentVariable(
            "MDGUI_EXPORT_TEST_RENDERER", QStringLiteral(MDGUI_FAKE_MERMAID))));
        QImage image(32, 16, QImage::Format_RGB32); image.fill(Qt::red);
        QVERIFY(image.save(dir.filePath("ordinary.png")));
        source += "\n![Image](ordinary.png)\n\n| Value | Formula |\n|---|---|\n| A | $x_i$ |\n\n"
            "- List $x^2$\n\n> Quote $\\frac{a}{b}$\n\n```cpp\nint value = 42;\n```\n\n"
            "```mermaid\ngraph LR\nA-->B\n```\n";
    }
    const auto sourcePath = dir.filePath("source.md");
    QVERIFY(write(sourcePath, source.toUtf8()));
    ExportService service(nullptr, pandoc);
    QSignalSpy finished(&service, &ExportService::finished);
    ExportOptions options; options.odtEditableMath = editable;
    if (mixed) {
        options.page.paper = PageOptions::Paper::A5;
        options.page.leftMm = options.page.rightMm = 18;
        options.odtText = {true, "Liberation Serif", 13};
        options.paragraph = {true, ParagraphOptions::Alignment::Justify, 6, 2, 4, 1.2};
    }
    const auto target = dir.filePath("export.odt");
    QVERIFY(service.start(source, sourcePath, target, ExportService::Format::Odt, options));
    QVERIFY(completed(finished));
    QVERIFY2(finished[0][0].toBool(), qPrintable(finished[0][1].toString()));
    const auto content = entry(target, "content.xml");
    QCOMPARE(content.count("<draw:object "), editable ? (mixed ? 10 : 7) : 0);
    QCOMPARE(content.count("<draw:image "), editable ? (mixed ? 3 : 1) : 8);
    QCOMPARE(service.warnings().size(), editable ? 1 : 0);
    const auto metadata = entry(target, "meta.xml");
    QCOMPARE(metadata.contains("MDGUI.OriginalMath"), editable);
    if (editable) {
        QVERIFY(metadata.contains(QCryptographicHash::hash(source.toUtf8(), QCryptographicHash::Sha256).toHex()));
        QVERIFY(content.contains("mdgui-formula-02") && content.contains("as-char"));
    }
    QCOMPARE(read(sourcePath), source.toUtf8());
    const auto artifacts = qEnvironmentVariable("MDGUI_ODT_MATH_ARTIFACTS");
    if (!artifacts.isEmpty()) {
        QVERIFY(QDir().mkpath(artifacts));
        const auto base = QDir(artifacts).filePath(QTest::currentDataTag());
        QVERIFY(write(base + ".odt", read(target)));
        QVERIFY(write(base + "-content.xml", content));
        QVERIFY(write(base + "-source.md", source.toUtf8()));
    }
}

void OdtMathTests::realDialog()
{
    if (QStandardPaths::findExecutable("pandoc").isEmpty()) { QSKIP("Requires Pandoc"); }
    QTemporaryDir dir;
    QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
    settings.setValue("export/format", 1); settings.setValue("export/directory", dir.path());
    MainWindow window(settings); window.show();
    window.session()->document()->setPlainText("Before $x_i$ After.");
    const auto source = window.session()->sourceText();
    const auto undo = window.session()->document()->isUndoAvailable();
    bool selected = false, accepted = false;
    QTimer responder;
    connect(&responder, &QTimer::timeout, &window, [&] {
        auto* modal = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if (!modal) { return; }
        if (modal->objectName() == "exportOptions") {
            auto* check = modal->findChild<QCheckBox*>("exportOdtEditableMath");
            QVERIFY(check && check->isEnabled());
            check->setChecked(true); selected = true; modal->accept();
        } else if (auto* file = qobject_cast<QFileDialog*>(modal)) {
            accepted = QMetaObject::invokeMethod(file, "accept", Qt::DirectConnection);
        } else if (auto* message = qobject_cast<QMessageBox*>(modal)) {
            const auto close = qScopeGuard([&] { message->reject(); });
            QFAIL(qPrintable(message->detailedText()));
        }
    });
    responder.start(20);
    QSignalSpy finished(window.exportService(), &ExportService::finished);
    window.findChild<QAction*>("exportAction")->trigger();
    QVERIFY(selected && accepted && completed(finished));
    responder.stop();
    QVERIFY2(finished[0][0].toBool(), qPrintable(finished[0][1].toString()));
    QCOMPARE(entry(dir.filePath("document.odt"), "content.xml").count("<draw:object "), 1);
    settings.sync();
    QSettings reopened(settings.fileName(), QSettings::IniFormat);
    QVERIFY(reopened.value("export/odtEditableMath").toBool());
    QCOMPARE(window.session()->sourceText(), source);
    QCOMPARE(window.session()->document()->isUndoAvailable(), undo);
}

void OdtMathTests::malformedConverterPreservesTarget()
{
    QTemporaryDir dir;
    const auto path = dir.filePath("previous.odt");
    QVERIFY(write(path, "previous"));
    ExportService service(nullptr, converter());
    QSignalSpy finished(&service, &ExportService::finished);
    ExportOptions options; options.odtEditableMath = true; options.overwrite = true;
    QVERIFY(service.start("Before $x_i$ After", {}, path, ExportService::Format::Odt, options));
    QVERIFY(completed(finished));
    QVERIFY(!finished[0][0].toBool());
    QCOMPARE(read(path), "previous");
}

void OdtMathTests::realAtomic_data()
{
    QTest::addColumn<bool>("cancel");
    QTest::newRow("cancel-finalization") << true;
    QTest::newRow("conflict-finalization") << false;
}

void OdtMathTests::realAtomic()
{
    QFETCH(bool, cancel);
    const auto pandoc = QStandardPaths::findExecutable("pandoc");
    if (pandoc.isEmpty()) { QSKIP("Requires Pandoc"); }
    QTemporaryDir dir;
    const auto path = dir.filePath("previous.odt");
    QVERIFY(write(path, "previous"));
    ExportService service(nullptr, pandoc);
    bool finalized = false;
    connect(&service, &ExportService::progress, this, [&](const QString& stage) {
        if (!stage.startsWith("Проверка формул")) { return; }
        finalized = true;
        if (cancel) { service.cancel(); } else { QVERIFY(write(path, "external")); }
    });
    QSignalSpy finished(&service, &ExportService::finished);
    ExportOptions options; options.odtEditableMath = true; options.overwrite = true;
    QVERIFY(service.start("Before $x_i$ After", {}, path, ExportService::Format::Odt, options));
    QVERIFY(completed(finished));
    QVERIFY(finalized && !finished[0][0].toBool());
    QCOMPARE(service.wasCancelled(), cancel);
    QCOMPARE(read(path), cancel ? "previous" : "external");
}

void OdtMathTests::realPlain_data()
{
    QTest::addColumn<QString>("source");
    QTest::newRow("no-dollar") << "# Plain document\n\nBody text.";
    QTest::newRow("literal-dollar") << "# Plain document\n\nCode `$not_math$` remains code.";
}

void OdtMathTests::realPlain()
{
    QFETCH(QString, source);
    const auto pandoc = QStandardPaths::findExecutable("pandoc");
    if (pandoc.isEmpty()) { QSKIP("Requires Pandoc"); }
    QTemporaryDir dir;
    const auto path = dir.filePath("plain.odt");
    ExportService service(nullptr, pandoc);
    QSignalSpy finished(&service, &ExportService::finished);
    ExportOptions options; options.odtEditableMath = true;
    QVERIFY(service.start(source, {}, path, ExportService::Format::Odt, options));
    QVERIFY(completed(finished));
    QVERIFY2(finished[0][0].toBool(), qPrintable(finished[0][1].toString()));
    const auto content = entry(path, "content.xml");
    QVERIFY(!content.contains("draw:object") && !content.contains("draw:image"));
    QVERIFY(service.warnings().isEmpty());
    QVERIFY(!entry(path, "meta.xml").contains("MDGUI.OriginalMath"));
}

void OdtMathTests::realWide_data()
{
    QTest::addColumn<int>("profile");
    QTest::addColumn<int>("pngs");
    QTest::newRow("wide-a4") << 0 << 2;
    QTest::newRow("wide-a5") << 1 << 4;
    QTest::newRow("wide-landscape") << 2 << 0;
}

void OdtMathTests::realWide()
{
    QFETCH(int, profile);
    QFETCH(int, pngs);
    const auto pandoc = QStandardPaths::findExecutable("pandoc");
    if (pandoc.isEmpty()) { QSKIP("Requires Pandoc"); }
    const auto root = qEnvironmentVariable("MDGUI_MATH_FIXTURE_DIR", QStringLiteral(MDGUI_FIXTURE_DIR));
    const auto source = read(QDir(root).filePath("odt-math-wide.md"));
    QVERIFY(!source.isEmpty());
    const auto expressions = MarkdownMath::parse(QString::fromUtf8(source));
    QCOMPARE(expressions.size(), 6);
    QTemporaryDir dir;
    const auto path = dir.filePath("wide.odt");
    ExportService service(nullptr, pandoc);
    QSignalSpy finished(&service, &ExportService::finished);
    ExportOptions options; options.odtEditableMath = true;
    options.page.paper = profile == 1 ? PageOptions::Paper::A5 : PageOptions::Paper::A4;
    options.page.landscape = profile == 2;
    QVERIFY(service.start(QString::fromUtf8(source), {}, path, ExportService::Format::Odt, options));
    QVERIFY(completed(finished));
    QVERIFY2(finished[0][0].toBool(), qPrintable(finished[0][1].toString()));
    const auto content = entry(path, "content.xml");
    QCOMPARE(content.count("<draw:object "), 6 - pngs);
    QCOMPARE(content.count("<draw:image "), pngs);
    QCOMPARE(service.warnings().size(), pngs);
    for (const auto& warning : service.warnings()) { QVERIFY(warning.contains("уменьшенный PNG")); }
    QXmlStreamReader xml(entry(path, "meta.xml"));
    QJsonObject provenance;
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isStartElement() && xml.name() == QStringLiteral("user-defined")
            && xml.attributes().value("urn:oasis:names:tc:opendocument:xmlns:meta:1.0", "name")
                == QStringLiteral("MDGUI.OriginalMath")) {
            provenance = QJsonDocument::fromJson(xml.readElementText().toUtf8()).object();
        }
    }
    QVERIFY(!xml.hasError());
    const auto formulas = provenance["formulas"].toArray();
    QCOMPARE(formulas.size(), 6);
    for (int i = 0; i < 6; ++i) { QCOMPARE(formulas[i].toObject()["tex"].toString(), expressions[i].tex); }
    QCOMPARE(provenance["sourceSha256"].toString().toLatin1(),
             QCryptographicHash::hash(source, QCryptographicHash::Sha256).toHex());
}

void OdtMathTests::oversizedPreservesTarget()
{
    QTemporaryDir dir;
    const auto path = dir.filePath("previous.odt");
    QVERIFY(write(path, "previous"));
    ExportService service(nullptr, converter());
    QSignalSpy finished(&service, &ExportService::finished);
    ExportOptions options; options.odtEditableMath = true; options.overwrite = true;
    const auto source = "$" + QString("a_1+").repeated(80) + "a_1$";
    QVERIFY(service.start(source, {}, path, ExportService::Format::Odt, options));
    QVERIFY(completed(finished));
    QVERIFY(!finished[0][0].toBool());
    QVERIFY(finished[0][1].toString().contains("лимит"));
    QCOMPARE(read(path), "previous");
}

QTEST_MAIN(OdtMathTests)
#include "odt_math_tests.moc"
