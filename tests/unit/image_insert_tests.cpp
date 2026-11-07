#include "app/main_window.h"
#include "document/document_images.h"
#include "document/document_session.h"
#include "editor/markdown_editor.h"
#include "export/export_service.h"
#include "preview/markdown_preview.h"
#include "workspace/workspace_controller.h"

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QImage>
#include <QMenu>
#include <QMimeData>
#include <QProcess>
#include <QSettings>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QTextBlock>
#include <QTextDocument>
#include <QTextFragment>
#include <QTextImageFormat>
#include <QTimer>
#include <QXmlStreamReader>
#include <zip.h>

namespace {
bool write(const QString& path, const QByteArray& bytes)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
}

QByteArray read(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

QImage sample()
{
    QImage image(24, 18, QImage::Format_RGB32);
    image.fill(QColor("#25a55b"));
    image.setPixelColor(3, 5, Qt::red);
    return image;
}

QString imageReference(QTextDocument* document)
{
    for (auto block = document->begin(); block.isValid(); block = block.next()) {
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const auto format = it.fragment().charFormat();
            if (format.isImageFormat()) { return format.toImageFormat().name(); }
        }
    }
    return {};
}

QStringList imageDescriptions(QTextDocument* document)
{
    QStringList descriptions;
    for (auto block = document->begin(); block.isValid(); block = block.next()) {
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const auto fragment = it.fragment();
            const auto format = fragment.charFormat();
            if (!format.isImageFormat()) { continue; }
            for (int count = fragment.text().count(QChar::ObjectReplacementCharacter); count > 0; --count) {
                descriptions.append(format.property(QTextFormat::ImageAltText).toString());
            }
        }
    }
    return descriptions;
}

QList<QImage> zipImages(const QString& path)
{
    QList<QImage> images;
    int error = 0;
    auto* archive = zip_open(QFile::encodeName(path).constData(), ZIP_RDONLY, &error);
    if (!archive) { return images; }
    for (zip_int64_t i = 0; i < zip_get_num_entries(archive, 0); ++i) {
        zip_stat_t info;
        if (zip_stat_index(archive, i, 0, &info) != 0 || info.size > 4 * 1024 * 1024) { continue; }
        auto* file = zip_fopen_index(archive, i, 0);
        if (!file) { continue; }
        QByteArray bytes(static_cast<qsizetype>(info.size), Qt::Uninitialized);
        const auto size = zip_fread(file, bytes.data(), info.size);
        zip_fclose(file);
        if (size != static_cast<zip_int64_t>(info.size)) { continue; }
        const auto image = QImage::fromData(bytes);
        if (!image.isNull()) { images.append(image); }
    }
    zip_close(archive);
    return images;
}
} // namespace

class ImageInsertTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void copiedFileAndRelativePreview();
    void previewCopies_data();
    void previewCopies();
    void collisionsAndExistingAttachment();
    void standaloneClipboardImage();
    void failures();
    void outsideSymlink();
    void windowInsertionAndUndo();
    void clipboardActionsAndModes();
    void fileDialogAndCancellation();
    void unsavedSaveCancellation();
    void realExports_data();
    void realExports();
};

void ImageInsertTests::initTestCase()
{
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
}

void ImageInsertTests::copiedFileAndRelativePreview()
{
    QTemporaryDir directory;
    const QString root = directory.filePath(QStringLiteral("Проект #1"));
    QVERIFY(QDir().mkpath(root + "/notes/deep"));
    const QString document = root + "/notes/deep/doc.md";
    QVERIFY(write(document, "# Test\n"));
    const QString source = directory.filePath(QStringLiteral("Фото [тест] (#50%).PNG"));
    QVERIFY(sample().save(source));
    const auto result = DocumentImages::importFile(source, document, root);
    QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
    QCOMPARE(result.filePath, root + "/images/" + QFileInfo(source).fileName());
    QCOMPARE(read(result.filePath), read(source));
    QVERIFY(result.markdown.contains("../../images/"));
    QVERIFY(result.markdown.contains("%20") && result.markdown.contains("%23")
        && result.markdown.contains("%25"));
    QVERIFY(result.markdown.contains("\\[тест\\]"));
    MarkdownPreview preview;
    preview.render(result.markdown, document);
    const QString url = imageReference(preview.document());
    QVERIFY(!url.isEmpty());
    QCOMPARE(imageDescriptions(preview.document()).size(), 1);
    QCOMPARE(preview.document()->baseUrl().resolved(QUrl(url)).toLocalFile(), result.filePath);
    const auto loaded = preview.document()->resource(QTextDocument::ImageResource, QUrl(url)).value<QImage>();
    QCOMPARE(loaded, sample());
}

void ImageInsertTests::previewCopies_data()
{
    QTest::addColumn<QString>("source");
    QTest::addColumn<QStringList>("descriptions");
    QTest::newRow("reported-heading") << QStringLiteral("![\\#\\# 1\\. Введение](<image.png>)")
        << QStringList{QStringLiteral("## 1. Введение")};
    QTest::newRow("escaped-underscores") << QStringLiteral("![Снимок экрана\\_20261107\\_204358](<image.png>)")
        << QStringList{QStringLiteral("Снимок экрана_20261107_204358")};
    QTest::newRow("escaped-brackets") << QStringLiteral("![Фото \\[тест\\]](<image.png>)")
        << QStringList{QStringLiteral("Фото [тест]")};
    QTest::newRow("formatted") << QStringLiteral("![a **bold** b](image.png)")
        << QStringList{QStringLiteral("a bold b")};
    QTest::newRow("entities") << QStringLiteral("![a &amp; b](image.png)")
        << QStringList{QStringLiteral("a & b")};
    QTest::newRow("empty") << QStringLiteral("![](image.png)") << QStringList{QString()};
    QTest::newRow("code-caption") << QStringLiteral("![a `]` b](image.png)")
        << QStringList{QStringLiteral("a ] b")};
    QTest::newRow("separate-equal-images") << QStringLiteral("![x](image.png)![x](image.png)")
        << QStringList{QStringLiteral("x"), QStringLiteral("x")};
    QTest::newRow("intentional-five") << QStringLiteral("![x](image.png)").repeated(5)
        << QStringList{QStringLiteral("x"), QStringLiteral("x"), QStringLiteral("x"),
                       QStringLiteral("x"), QStringLiteral("x")};
    QTest::newRow("linked") << QStringLiteral("[![a \\_ b](image.png)](next.md)")
        << QStringList{QStringLiteral("a _ b")};
    QTest::newRow("reference") << QStringLiteral("![a \\_ b][id]\n\n[id]: image.png \"Title\"")
        << QStringList{QStringLiteral("a _ b")};
    QTest::newRow("collapsed-reference") << QStringLiteral("![a \\_ b][]\n\n[a \\_ b]: image.png")
        << QStringList{QStringLiteral("a _ b")};
    QTest::newRow("shortcut-reference") << QStringLiteral("![a \\_ b]\n\n[a \\_ b]: image.png")
        << QStringList{QStringLiteral("a _ b")};
    QTest::newRow("nested-caption") << QStringLiteral("![outer ![inner](image.png)](image.png)")
        << QStringList{QStringLiteral("outer inner")};
    QTest::newRow("inline-code") << QStringLiteral("`![a\\_b](image.png)`") << QStringList{};
    QTest::newRow("fenced-code") << QStringLiteral("```md\n![a\\_b](image.png)\n```\n") << QStringList{};
    QTest::newRow("indented-code") << QStringLiteral("    ![a\\_b](image.png)\n") << QStringList{};
    QTest::newRow("escaped-image") << QStringLiteral("\\![a\\_b](image.png)") << QStringList{};
    QTest::newRow("undefined-reference") << QStringLiteral("![a\\_b]") << QStringList{};
    QTest::newRow("incomplete-image") << QStringLiteral("![a\\_b](unfinished") << QStringList{};
    QTest::newRow("image-after-unclosed-label") << QStringLiteral("![unfinished\n\n![x](image.png)")
        << QStringList{QStringLiteral("x")};
    QTest::newRow("mixed-math") << QStringLiteral("![a \\_ b](image.png)\n\n$x_i$")
        << QStringList{QStringLiteral("a _ b"), QStringLiteral("x_i")};
    QTest::newRow("async-large") << (QStringLiteral("paragraph text\n\n").repeated(1200)
        + QStringLiteral("![a \\_ b](image.png)")) << QStringList{QStringLiteral("a _ b")};
    QTest::newRow("image-syntax-in-url") << QStringLiteral("![x](<folder/![unused].png>)")
        << QStringList{QStringLiteral("x")};
    QTest::newRow("multiline-caption") << QStringLiteral("![a\\_b\nc](image.png)")
        << QStringList{QStringLiteral("a_b c")};
    QTest::newRow("label-across-paragraphs") << QStringLiteral("![unfinished\n\ncaption](image.png)")
        << QStringList{};
}

void ImageInsertTests::previewCopies()
{
    QFETCH(QString, source);
    QFETCH(QStringList, descriptions);
    QTemporaryDir directory;
    QVERIFY(sample().save(directory.filePath("image.png")));
    const QString document = directory.filePath("doc.md");
    QVERIFY(write(document, source.toUtf8()));
    MarkdownPreview preview;
    preview.resize(600, 350);
    preview.show();
    const QString original = source;
    for (int i = 0; i < 3; ++i) {
        preview.render(source, document);
        QTRY_VERIFY(!preview.isRendering());
        QCOMPARE(imageDescriptions(preview.document()), descriptions);
        QVERIFY(!preview.document()->toPlainText().contains("MDGUIIMAGE"));
        for (const auto& description : imageDescriptions(preview.document())) {
            QVERIFY(!description.contains("MDGUIIMAGE"));
        }
        QVERIFY(!imageReference(preview.document()).contains("MDGUIIMAGE"));
    }
    QCOMPARE(source, original);
    QCOMPARE(read(document), source.toUtf8());
    if (descriptions.isEmpty()) {
        QTextDocument baseline;
        auto features = QTextDocument::MarkdownFeatures(QTextDocument::MarkdownDialectGitHub);
        features.setFlag(QTextDocument::MarkdownNoHTML);
        baseline.setMarkdown(source, features);
        QCOMPARE(preview.document()->toPlainText(), baseline.toPlainText());
    }
    const QString output = qEnvironmentVariable("MDGUI_UI_ARTIFACT_DIR");
    if (!output.isEmpty() && QByteArray(QTest::currentDataTag()) == "reported-heading") {
        QVERIFY(QDir().mkpath(output));
        QVERIFY(preview.grab().save(output + "/single-image-preview.png"));
    }
}

void ImageInsertTests::collisionsAndExistingAttachment()
{
    QTemporaryDir directory;
    QVERIFY(QDir().mkpath(directory.filePath("one")));
    QVERIFY(QDir().mkpath(directory.filePath("two")));
    const QString document = directory.filePath("doc.md");
    const QString first = directory.filePath("one/photo.png");
    const QString second = directory.filePath("two/photo.png");
    QVERIFY(sample().save(first));
    QImage other = sample();
    other.fill(Qt::blue);
    QVERIFY(other.save(second));
    const auto a = DocumentImages::importFile(first, document);
    const auto b = DocumentImages::importFile(second, document);
    QVERIFY(a.error.isEmpty() && b.error.isEmpty());
    QVERIFY(b.filePath.endsWith("/photo-2.png"));
    QCOMPARE(read(a.filePath), read(first));
    QCOMPARE(read(b.filePath), read(second));
    const auto reused = DocumentImages::importFile(a.filePath, document);
    QVERIFY(reused.error.isEmpty());
    QCOMPARE(reused.filePath, a.filePath);
    QCOMPARE(QDir(directory.filePath("images")).entryList(QDir::Files).size(), 2);
    QVERIFY(QDir(directory.filePath("images")).entryList({".mdgui-image-*"}, QDir::Files | QDir::Hidden).isEmpty());
}

void ImageInsertTests::standaloneClipboardImage()
{
    QTemporaryDir directory;
    QImage image(17, 13, QImage::Format_ARGB32);
    image.fill(QColor(80, 120, 230, 75));
    const auto result = DocumentImages::importImage(image, directory.filePath("doc.md"), {},
        QStringLiteral("Подпись [1]\nстрока $x$"));
    QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
    QVERIFY(result.filePath.startsWith(directory.filePath("images/")));
    QVERIFY(result.filePath.endsWith(".png"));
    QCOMPARE(QImage(result.filePath), image);
    QVERIFY(result.markdown.startsWith("![Подпись \\[1\\] строка \\$x\\$](<images/"));
}

void ImageInsertTests::failures()
{
    QTemporaryDir directory;
    const QString document = directory.filePath("doc.md");
    const QString invalid = directory.filePath("invalid.png");
    QVERIFY(write(invalid, "not an image"));
    const auto bad = DocumentImages::importFile(invalid, document);
    QVERIFY(!bad.error.isEmpty() && bad.markdown.isEmpty());
    QVERIFY(!QFileInfo::exists(directory.filePath("images")));
    QVERIFY(!DocumentImages::importFile(directory.filePath("missing.png"), document).error.isEmpty());
    QVERIFY(!DocumentImages::importImage({}, document).error.isEmpty());
    const QString valid = directory.filePath("source.png");
    QVERIFY(sample().save(valid));
    const auto originalBytes = read(valid);
    QVERIFY(!DocumentImages::importFile(valid, {}).error.isEmpty());
    QVERIFY(!QFileInfo::exists(directory.filePath("images")));
    QVERIFY(write(directory.filePath("images"), "keep me"));
    QVERIFY(!DocumentImages::importFile(valid, document).error.isEmpty());
    QCOMPARE(read(directory.filePath("images")), QByteArray("keep me"));
    QCOMPARE(read(valid), originalBytes);
}

void ImageInsertTests::outsideSymlink()
{
#ifdef Q_OS_UNIX
    QTemporaryDir directory;
    QVERIFY(QDir().mkpath(directory.filePath("root")));
    QVERIFY(QDir().mkpath(directory.filePath("outside")));
    QVERIFY(QFile::link(directory.filePath("outside"), directory.filePath("root/images")));
    const QString source = directory.filePath("source.png");
    QVERIFY(sample().save(source));
    const auto result = DocumentImages::importFile(source, directory.filePath("root/doc.md"));
    QVERIFY(!result.error.isEmpty());
    QVERIFY(QDir(directory.filePath("outside")).entryList(QDir::Files | QDir::Hidden).isEmpty());
#endif
}

void ImageInsertTests::windowInsertionAndUndo()
{
    QTemporaryDir directory;
    QVERIFY(QDir().mkpath(directory.filePath("root/notes")));
    const QString document = directory.filePath("root/notes/doc.md");
    const QString source = directory.filePath("source.png");
    QVERIFY(write(document, "Before caption after"));
    QVERIFY(sample().save(source));
    QSettings settings(directory.filePath("settings.ini"), QSettings::IniFormat);
    MainWindow window(settings);
    QVERIFY(window.openWorkspace(directory.filePath("root")));
    QVERIFY(window.openDocument(document));
    auto cursor = window.editor()->textCursor();
    cursor.setPosition(7);
    cursor.setPosition(14, QTextCursor::KeepAnchor);
    window.editor()->setTextCursor(cursor);
    QString error;
    QVERIFY2(window.insertImageFile(source, &error), qPrintable(error));
    const QString inserted = window.session()->sourceText();
    QCOMPARE(inserted, QStringLiteral("Before ![caption](<../images/source.png>) after"));
    QVERIFY(window.session()->isModified());
    QCOMPARE(read(document), QByteArray("Before caption after"));
    window.editor()->undo();
    QCOMPARE(window.session()->sourceText(), QStringLiteral("Before caption after"));
    window.editor()->redo();
    QCOMPARE(window.session()->sourceText(), inserted);
    QVERIFY(QFileInfo::exists(directory.filePath("root/images/source.png")));
    QTRY_VERIFY(!imageReference(window.preview()->document()).isEmpty());
    QCOMPARE(imageDescriptions(window.preview()->document()).size(), 1);
    const QString url = imageReference(window.preview()->document());
    QCOMPARE(window.preview()->document()->resource(QTextDocument::ImageResource, QUrl(url)).value<QImage>(), sample());
    QVERIFY(!window.insertImageFile(directory.filePath("missing.png"), &error));
    QCOMPARE(window.session()->sourceText(), inserted);
    window.session()->document()->setModified(false);
}

void ImageInsertTests::clipboardActionsAndModes()
{
    QTemporaryDir directory;
    const QString document = directory.filePath("doc.md");
    QVERIFY(write(document, ""));
    QSettings settings(directory.filePath("settings.ini"), QSettings::IniFormat);
    MainWindow window(settings);
    QVERIFY(window.openDocument(document));
    auto* action = window.findChild<QAction*>("insertClipboardImageAction");
    auto* fileAction = window.findChild<QAction*>("insertImageFileAction");
    auto* menu = window.findChild<QMenu*>("insertMenu");
    QVERIFY(action && fileAction && menu);
    QVERIFY(menu->actions().contains(action) && menu->actions().contains(fileAction));
    QApplication::clipboard()->setImage(sample());
    QVERIFY(action->isEnabled());
    action->trigger();
    QVERIFY(window.session()->sourceText().startsWith("![Изображение](<images/image-"));
    const auto stored = QDir(directory.filePath("images")).entryList({"*.png"}, QDir::Files);
    QCOMPARE(stored.size(), 1);
    QCOMPARE(QImage(directory.filePath("images/" + stored.first())), sample());
    const QString before = window.session()->sourceText();
    window.setDisplayMode(MainWindow::DisplayMode::Preview);
    QVERIFY(!action->isEnabled() && !fileAction->isEnabled());
    QString error;
    QVERIFY(!window.insertClipboardImage(&error));
    QCOMPARE(window.session()->sourceText(), before);
    window.setDisplayMode(MainWindow::DisplayMode::Split);
    QVERIFY(action->isEnabled());
    QApplication::clipboard()->setText("ordinary text");
    QVERIFY(!action->isEnabled());
    QVERIFY(!window.insertClipboardImage(&error));
    QCOMPARE(window.session()->sourceText(), before);
    const QString external = directory.filePath("external.png");
    QVERIFY(sample().save(external));
    auto* mime = new QMimeData;
    mime->setUrls({QUrl::fromLocalFile(external)});
    QApplication::clipboard()->setMimeData(mime);
    QVERIFY(action->isEnabled());
    action->trigger();
    QVERIFY(window.session()->sourceText().contains("images/external.png"));
    window.session()->document()->setModified(false);
    QApplication::clipboard()->clear();
}

void ImageInsertTests::fileDialogAndCancellation()
{
    QTemporaryDir directory;
    const QString document = directory.filePath("doc.md");
    const QString source = directory.filePath(QStringLiteral("Снимок [1].png"));
    QVERIFY(write(document, "unchanged"));
    QVERIFY(sample().save(source));
    QSettings settings(directory.filePath("settings.ini"), QSettings::IniFormat);
    MainWindow window(settings);
    QVERIFY(window.openDocument(document));
    auto* action = window.findChild<QAction*>("insertImageFileAction");
    QVERIFY(action);
    bool inspected = false;
    QTimer::singleShot(0, [&] {
        auto* dialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
        if (!dialog) { return; }
        inspected = dialog->acceptMode() == QFileDialog::AcceptOpen;
        dialog->reject();
    });
    action->trigger();
    QVERIFY(inspected);
    QCOMPARE(window.session()->sourceText(), QStringLiteral("unchanged"));
    QVERIFY(!QFileInfo::exists(directory.filePath("images")));
    QTimer::singleShot(0, [&] {
        if (auto* dialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget())) {
            dialog->selectFile(source);
            QMetaObject::invokeMethod(dialog, "accept", Qt::QueuedConnection);
        }
    });
    action->trigger();
    QVERIFY(window.session()->sourceText().contains("images/"));
    QVERIFY(QFileInfo::exists(directory.filePath(QStringLiteral("images/Снимок [1].png"))));
    window.session()->document()->setModified(false);
}

void ImageInsertTests::unsavedSaveCancellation()
{
    QTemporaryDir directory;
    QSettings settings(directory.filePath("settings.ini"), QSettings::IniFormat);
    MainWindow window(settings);
    QVERIFY(window.openWorkspace(directory.path()));
    window.editor()->insertPlainText("keep text");
    QApplication::clipboard()->setImage(sample());
    bool inspected = false;
    QTimer::singleShot(0, [&] {
        auto* dialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
        if (!dialog) { return; }
        inspected = dialog->acceptMode() == QFileDialog::AcceptSave
            && dialog->directory().absolutePath() == directory.path();
        dialog->reject();
    });
    auto* action = window.findChild<QAction*>("insertClipboardImageAction");
    QVERIFY(action);
    action->trigger();
    QVERIFY(inspected);
    QVERIFY(window.session()->filePath().isEmpty());
    QCOMPARE(window.session()->sourceText(), QStringLiteral("keep text"));
    QVERIFY(!QFileInfo::exists(directory.filePath("images")));
    window.session()->document()->setModified(false);
    QApplication::clipboard()->clear();
}

void ImageInsertTests::realExports_data()
{
    QTest::addColumn<int>("format");
    using Format = ExportService::Format;
    for (const auto format : {Format::Html, Format::Odt, Format::Epub, Format::Fb2, Format::Pdf}) {
        QTest::newRow(qPrintable(ExportService::extension(format))) << static_cast<int>(format);
    }
}

void ImageInsertTests::realExports()
{
    QFETCH(int, format);
    const auto kind = static_cast<ExportService::Format>(format);
    const QString pandoc = QStandardPaths::findExecutable("pandoc");
    const QString engine = QStandardPaths::findExecutable("xelatex");
    if (pandoc.isEmpty() || (kind == ExportService::Format::Pdf && engine.isEmpty())) {
        QSKIP("Export tools unavailable");
    }
    QTemporaryDir directory;
    QVERIFY(QDir().mkpath(directory.filePath("project/notes")));
    const QString document = directory.filePath("project/notes/doc.md");
    const QString original = directory.filePath(QStringLiteral("Картинка [1] (#25%).png"));
    QVERIFY(sample().save(original));
    const auto imported = DocumentImages::importFile(original, document, directory.filePath("project"));
    QVERIFY2(imported.error.isEmpty(), qPrintable(imported.error));
    const QString source = "# Document\n\n" + imported.markdown;
    QVERIFY(write(document, source.toUtf8()));
    const QString path = directory.filePath("output." + ExportService::extension(kind));
    ExportService service(nullptr, pandoc, engine);
    QSignalSpy finished(&service, &ExportService::finished);
    QString error;
    QVERIFY2(service.start(source, document, path, kind, {}, &error), qPrintable(error));
    QVERIFY(finished.wait(60000));
    QVERIFY2(finished.first().first().toBool(), qPrintable(finished.first().at(1).toString()));
    const auto bytes = read(path);
    QVERIFY(!bytes.isEmpty());
    QList<QImage> images;
    if (kind == ExportService::Format::Html) {
        const QByteArray marker("data:image/png;base64,");
        const auto start = bytes.indexOf(marker);
        QVERIFY(start >= 0);
        const auto end = bytes.indexOf('"', start);
        images.append(QImage::fromData(QByteArray::fromBase64(bytes.mid(start + marker.size(), end - start - marker.size()))));
    } else if (kind == ExportService::Format::Odt || kind == ExportService::Format::Epub) {
        images = zipImages(path);
    } else if (kind == ExportService::Format::Fb2) {
        QXmlStreamReader xml(bytes);
        while (!xml.atEnd()) {
            xml.readNext();
            if (xml.isStartElement() && xml.name() == QStringLiteral("binary")) {
                images.append(QImage::fromData(QByteArray::fromBase64(xml.readElementText().toLatin1())));
            }
        }
        QVERIFY(!xml.hasError());
    } else {
        QProcess process;
        process.start("pdfimages", {"-png", path, directory.filePath("pdf-image")});
        QVERIFY(process.waitForFinished(10000));
        QCOMPARE(process.exitCode(), 0);
        for (const auto& name : QDir(directory.path()).entryList({"pdf-image-*.png"}, QDir::Files)) {
            images.append(QImage(directory.filePath(name)));
        }
    }
    bool found = false;
    for (const auto& image : images) {
        if (image.convertToFormat(QImage::Format_RGB32) == sample()) { found = true; }
    }
    QVERIFY2(found, "Imported image pixels must survive the export");
}

QTEST_MAIN(ImageInsertTests)
#include "image_insert_tests.moc"
