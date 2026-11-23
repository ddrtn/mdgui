#include "app/attachment_dialog.h"
#include "app/main_window.h"
#include "document/document_session.h"
#include "editor/markdown_editor.h"
#include "preview/markdown_preview.h"
#include "preview/math_markup.h"
#include "workspace/attachment_check.h"

#include <QAction>
#include <QApplication>
#include <QContextMenuEvent>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QSignalSpy>
#include <QSpinBox>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QTest>
#include <QTextBlock>
#include <QTextDocument>
#include <QTextImageFormat>
#include <QTimer>
#include <QTreeWidget>

namespace {
bool write(const QString& path, const QByteArray& bytes)
{
    if (!QDir().mkpath(QFileInfo(path).absolutePath())) { return false; }
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
}
QByteArray read(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}
QPoint imagePoint(MarkdownPreview& preview)
{
    const QImage pixels = preview.viewport()->grab().toImage();
    QRect found;
    for (int y = 0; y < pixels.height(); ++y) {
        for (int x = 0; x < pixels.width(); ++x) {
            if (pixels.pixelColor(x, y).rgb() == QColor("#27b44e").rgb()) {
                found |= QRect(x, y, 1, 1);
            }
        }
    }
    return found.isEmpty() ? QPoint(-1, -1)
        : QPoint(qRound(found.center().x() / pixels.devicePixelRatio()),
                 qRound(found.center().y() / pixels.devicePixelRatio()));
}
} // namespace

class AttachmentTests : public QObject {
    Q_OBJECT
private slots:
    void documentReport();
    void projectReport();
    void limitsAndErrors();
    void deletedSourceUsesBuffer();
    void unavailableTargets();
    void dialogNavigation();
    void staleReport();
    void otherDocumentNavigation();
    void imageZoom_data();
    void imageZoom();
    void linkedImageContextMenu();
    void mathIsNotAnAttachment();
    void unavailableImage();
};

void AttachmentTests::documentReport()
{
    QTemporaryDir d;
    QVERIFY(write(d.filePath("assets/a b.png"), "image bytes"));
    QVERIFY(QDir().mkdir(d.filePath("folder")));
    const QByteArray bytes = QByteArray::fromHex("efbbbf")
        + "# Doc\r\n\r\n![ok](assets/a%20b.png)\r\n\r\n"
          "![missing](missing.png)\r\n\r\n[pdf](docs/missing.pdf#page=2)\r\n\r\n"
          "[folder](folder/)\r\n\r\n![wrong](folder/)\r\n\r\n"
          "[web](https://example.test/no.png) [self](#doc)\r\n\r\n"
          "`![code](code.png)`\r\n\r\n```md\r\n![fence](fence.png)\r\n```\r\n\r\n"
          "$$\\text{[x](math.png)}$$\r\n";
    QVERIFY(write(d.filePath("doc.md"), bytes));
    DocumentSession document;
    QVERIFY(document.openFile(d.filePath("doc.md")));
    const auto report = AttachmentCheck::document(document);
    QVERIFY2(report.complete, qPrintable(report.error));
    QCOMPARE(report.checkedFiles, 1);
    QCOMPARE(report.issues.size(), 3);
    QCOMPARE(report.issues[0].address, QString("missing.png"));
    QCOMPARE(report.issues[0].line, 5);
    QCOMPARE(document.sourceText().mid(report.issues[0].position, report.issues[0].length), QString("missing.png"));
    QCOMPARE(report.issues[1].address, QString("docs/missing.pdf#page=2"));
    QVERIFY(report.issues[2].problem.contains("каталог"));
    QCOMPARE(report.issues[0].sourceHash, AttachmentCheck::sourceHash(document.sourceText()));
    QCOMPARE(read(d.filePath("doc.md")), bytes);
    QVERIFY(!document.isModified());
    QVERIFY(!document.document()->isUndoAvailable());
}

void AttachmentTests::projectReport()
{
    QTemporaryDir d, outside;
    QVERIFY(write(d.filePath("A.md"), "[a](lost.pdf)"));
    QVERIFY(write(d.filePath("notes/B.MARKDOWN"), "![b](../images/lost.png)"));
    QVERIFY(write(d.filePath(".git/private.md"), "[ignore](no.pdf)"));
    QVERIFY(write(d.filePath(".mdgui/private.md"), "[ignore](no.pdf)"));
    QVERIFY(write(outside.filePath("other.md"), "[ignore](no.pdf)"));
    QVERIFY(QFile::link(outside.path(), d.filePath("outside")));
    DocumentSession active;
    QVERIFY(active.openFile(d.filePath("A.md")));
    QTextCursor cursor(active.document());
    cursor.movePosition(QTextCursor::End);
    cursor.insertText("\n\n[unsaved](new.pdf)");
    const auto report = AttachmentCheck::project(d.path(), &active);
    QVERIFY2(report.complete, qPrintable(report.error));
    QCOMPARE(report.checkedFiles, 2);
    QCOMPARE(report.issues.size(), 3);
    QCOMPARE(read(d.filePath("A.md")), QByteArray("[a](lost.pdf)"));
    QVERIFY(!QFile::exists(d.filePath(".mdgui/layout.json")));
    QVERIFY(active.isModified());
    active.document()->undo();
    QVERIFY(!active.isModified());
}

void AttachmentTests::limitsAndErrors()
{
    QTemporaryDir d;
    QVERIFY(write(d.filePath("A.md"), "[a](a.pdf) [b](b.pdf)"));
    QVERIFY(write(d.filePath("B.md"), "[b](b.pdf)"));
    DocumentSession document;
    QVERIFY(document.openFile(d.filePath("A.md")));
    AttachmentCheck::Limits limits;
    limits.issues = 1;
    auto report = AttachmentCheck::document(document, limits);
    QVERIFY(!report.complete);
    QCOMPARE(report.issues.size(), 1);
    QVERIFY(!report.error.isEmpty());
    limits = {}; limits.files = 1;
    report = AttachmentCheck::project(d.path(), nullptr, limits);
    QVERIFY(!report.complete);
    QCOMPARE(report.checkedFiles, 1);
    limits = {}; limits.bytesPerFile = 2;
    QVERIFY(!AttachmentCheck::document(document, limits).complete);
    limits = {}; limits.totalBytes = 2;
    QVERIFY(!AttachmentCheck::project(d.path(), nullptr, limits).complete);
    QVERIFY(write(d.filePath("B.md"), QByteArray::fromHex("ff")));
    report = AttachmentCheck::project(d.path());
    QVERIFY(!report.complete);
    QVERIFY(!report.issues.isEmpty()); // Partial findings are retained, not reported as success.
    DocumentSession untitled;
    QVERIFY(!AttachmentCheck::document(untitled).complete);
    QVERIFY(!AttachmentCheck::project(d.filePath("absent")).complete);
}

void AttachmentTests::deletedSourceUsesBuffer()
{
    QTemporaryDir d;
    QVERIFY(write(d.filePath("doc.md"), "![x](missing.png)"));
    DocumentSession document;
    QVERIFY(document.openFile(d.filePath("doc.md")));
    QVERIFY(QFile::remove(d.filePath("doc.md")));
    const auto report = AttachmentCheck::document(document);
    QVERIFY(report.complete);
    QCOMPARE(report.issues.size(), 1);
    QVERIFY(!QFile::exists(d.filePath("doc.md")));
}

void AttachmentTests::dialogNavigation()
{
    QTemporaryDir d;
    QVERIFY(write(d.filePath("doc.md"), "# Doc\n"));
    QSettings settings(d.filePath("settings.ini"), QSettings::IniFormat);
    MainWindow window(settings);
    window.show();
    auto* action = window.findChild<QAction*>("checkDocumentAttachments");
    QVERIFY(action && !action->isEnabled());
    QVERIFY(!window.findChild<QAction*>("checkProjectAttachments")->isEnabled());
    QVERIFY(window.openDocument(d.filePath("doc.md")));
    window.editor()->moveCursor(QTextCursor::End);
    window.editor()->insertPlainText("\n![unsaved](images/missing.png)\n");
    const auto text = window.session()->sourceText();
    window.setDisplayMode(MainWindow::DisplayMode::Preview);
    action->trigger();
    auto* dialog = window.findChild<AttachmentDialog*>();
    QTRY_VERIFY_WITH_TIMEOUT(dialog && !dialog->isScanning(), 15000);
    QVERIFY(dialog && dialog->isVisible());
    auto* results = dialog->findChild<QTreeWidget*>("attachmentResults");
    QCOMPARE(results->topLevelItemCount(), 1);
    results->setCurrentItem(results->topLevelItem(0));
    const QString screenshot = qEnvironmentVariable("MDGUI_ATTACHMENTS_SCREENSHOT");
    if (!screenshot.isEmpty()) { QVERIFY(dialog->grab().save(screenshot)); }
    dialog->findChild<QPushButton*>("locateAttachment")->click();
    QCOMPARE(window.displayMode(), MainWindow::DisplayMode::Split);
    QCOMPARE(window.editor()->textCursor().selectedText(), QString("images/missing.png"));
    QCOMPARE(window.session()->sourceText(), text);
    QVERIFY(window.session()->isModified());
    window.editor()->undo();
    QCOMPARE(window.session()->sourceText(), QString("# Doc\n"));
    QVERIFY(!window.session()->isModified());
}

void AttachmentTests::staleReport()
{
    QTemporaryDir d;
    QVERIFY(write(d.filePath("doc.md"), "![x](missing.png)\n"));
    QSettings settings(d.filePath("settings.ini"), QSettings::IniFormat);
    MainWindow window(settings);
    QVERIFY(window.openDocument(d.filePath("doc.md")));
    auto* action = window.findChild<QAction*>("checkDocumentAttachments");
    action->trigger();
    auto* dialog = window.findChild<AttachmentDialog*>();
    QTRY_VERIFY_WITH_TIMEOUT(dialog && !dialog->isScanning(), 15000);
    auto* results = dialog->findChild<QTreeWidget*>("attachmentResults");
    results->setCurrentItem(results->topLevelItem(0));
    window.editor()->insertPlainText("changed ");
    const int position = window.editor()->textCursor().position();
    dialog->findChild<QPushButton*>("locateAttachment")->click();
    QCOMPARE(window.editor()->textCursor().position(), position);
    QVERIFY(window.statusBar()->currentMessage().contains("изменился"));
    // A refreshed report uses the new snapshot and observes newly restored resources.
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    action->trigger();
    dialog = window.findChild<AttachmentDialog*>();
    QTRY_VERIFY_WITH_TIMEOUT(dialog && !dialog->isScanning(), 15000);
    QVERIFY(write(d.filePath("missing.png"), "resource"));
    dialog->findChild<QPushButton*>("refreshAttachments")->click();
    QTRY_VERIFY_WITH_TIMEOUT(!dialog->isScanning(), 15000);
    QCOMPARE(dialog->findChild<QTreeWidget*>("attachmentResults")->topLevelItemCount(), 0);
    QVERIFY(!dialog->findChild<QPushButton*>("locateAttachment")->isEnabled());
    window.editor()->undo();
    QVERIFY(!window.session()->isModified());
}

void AttachmentTests::otherDocumentNavigation()
{
    QTemporaryDir d;
    QVERIFY(write(d.filePath("A.md"), "# A\n"));
    QVERIFY(write(d.filePath("B.md"), "[b](missing.pdf)\n"));
    QSettings settings(d.filePath("settings.ini"), QSettings::IniFormat);
    MainWindow window(settings);
    QVERIFY(window.openWorkspace(d.path()));
    QVERIFY(window.openDocument(d.filePath("A.md")));
    window.editor()->insertPlainText("unsaved ");
    window.findChild<QAction*>("checkProjectAttachments")->trigger();
    auto* dialog = window.findChild<AttachmentDialog*>();
    QTRY_VERIFY_WITH_TIMEOUT(dialog && !dialog->isScanning(), 15000);
    auto* results = dialog->findChild<QTreeWidget*>("attachmentResults");
    QCOMPARE(results->topLevelItemCount(), 1);
    results->setCurrentItem(results->topLevelItem(0));
    QTimer::singleShot(0, &window, [] {
        auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
        QVERIFY(box); box->button(QMessageBox::Cancel)->click();
    });
    dialog->findChild<QPushButton*>("locateAttachment")->click();
    QCOMPARE(window.session()->filePath(), d.filePath("A.md"));
    QVERIFY(window.session()->isModified());
    QCOMPARE(window.session()->sourceText(), QString("unsaved # A\n"));
    window.editor()->undo();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    window.findChild<QAction*>("checkProjectAttachments")->trigger();
    dialog = window.findChild<AttachmentDialog*>();
    QTRY_VERIFY_WITH_TIMEOUT(dialog && !dialog->isScanning(), 15000);
    results = dialog->findChild<QTreeWidget*>("attachmentResults");
    results->setCurrentItem(results->topLevelItem(0));
    dialog->findChild<QPushButton*>("locateAttachment")->click();
    QCOMPARE(window.session()->filePath(), d.filePath("B.md"));
    QCOMPARE(window.editor()->textCursor().selectedText(), QString("missing.pdf"));
    QVERIFY(!window.session()->isModified());
}

void AttachmentTests::imageZoom_data()
{
    QTest::addColumn<QSize>("size");
    QTest::newRow("small") << QSize(240, 140);
    QTest::newRow("large") << QSize(1800, 1100);
    QTest::newRow("canvas-limit") << QSize(5000, 100);
}

void AttachmentTests::imageZoom()
{
    QFETCH(QSize, size);
    QTemporaryDir d;
    QImage image(size, QImage::Format_ARGB32);
    image.fill(QColor("#27b44e"));
    QVERIFY(image.save(d.filePath("image.png")));
    MarkdownPreview preview;
    preview.resize(520, 340);
    preview.show();
    const QString source = "![Зелёный прямоугольник](image.png)\n\nAfter\n";
    preview.render(source, d.filePath("doc.md"));
    QTest::qWait(50);
    const QPoint point = imagePoint(preview);
    QVERIFY(point.x() >= 0);
    QVERIFY(QFile::remove(d.filePath("image.png"))); // Viewer uses the displayed snapshot.
    const int scroll = preview.verticalScrollBar()->value();
    QSignalSpy rendered(&preview, &MarkdownPreview::rendered);
    QTest::mouseDClick(preview.viewport(), Qt::LeftButton, Qt::NoModifier, point);
    auto* viewer = preview.findChild<QDialog*>("imageViewer");
    QVERIFY(viewer && viewer->isVisible());
    auto* zoom = viewer->findChild<QSpinBox*>("imageZoom");
    auto* canvas = viewer->findChild<QWidget*>("imageCanvas");
    QVERIFY(zoom && canvas);
    QTest::qWait(30);
    viewer->findChild<QPushButton*>("originalImageSize")->click();
    QCOMPARE(canvas->size(), size);
    zoom->setValue(200);
    QCOMPARE(canvas->size(), size * 2);
    zoom->setValue(400);
    QVERIFY(canvas->width() <= 16384 && canvas->height() <= 16384);
    const auto pixels = canvas->grab(QRect(0, 0, 20, 20)).toImage();
    QCOMPARE(pixels.pixelColor(5, 5).rgb(), QColor("#27b44e").rgb());
    viewer->findChild<QPushButton*>("fitImage")->click();
    QVERIFY(zoom->value() <= 100);
    auto* area = viewer->findChild<QScrollArea*>();
    QVERIFY(canvas->width() <= area->viewport()->width());
    QVERIFY(canvas->height() <= area->viewport()->height());
    const QString screenshot = qEnvironmentVariable("MDGUI_IMAGE_SCREENSHOT");
    if (!screenshot.isEmpty()) { QVERIFY(viewer->grab().save(screenshot)); }
    QCOMPARE(preview.displayedSource(), source);
    QCOMPARE(preview.verticalScrollBar()->value(), scroll);
    QCOMPARE(rendered.size(), 0);
    viewer->close();
    QTRY_VERIFY(preview.findChildren<QDialog*>().isEmpty());
}

void AttachmentTests::linkedImageContextMenu()
{
    QTemporaryDir d;
    QImage image(220, 130, QImage::Format_ARGB32);
    image.fill(QColor("#27b44e"));
    QVERIFY(image.save(d.filePath("image.png")));
    MarkdownPreview preview;
    preview.resize(500, 300); preview.show();
    preview.render("[![linked](image.png)](https://example.test)\n", d.filePath("doc.md"));
    QTest::qWait(30);
    const QPoint point = imagePoint(preview);
    QVERIFY(point.x() >= 0);
    QSignalSpy external(&preview, &MarkdownPreview::externalLinkRequested);
    QTimer::singleShot(0, &preview, [&] {
        auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
        QVERIFY(menu);
        auto* action = menu->findChild<QAction*>("enlargePreviewImage");
        QVERIFY(action); action->trigger(); menu->close();
    });
    QContextMenuEvent event(QContextMenuEvent::Mouse, point, preview.viewport()->mapToGlobal(point));
    QApplication::sendEvent(preview.viewport(), &event);
    auto* viewer = preview.findChild<QDialog*>("imageViewer");
    QVERIFY(viewer && viewer->isVisible());
    QCOMPARE(external.size(), 0);
    viewer->close();
    QTRY_VERIFY(preview.findChildren<QDialog*>().isEmpty());
}

void AttachmentTests::mathIsNotAnAttachment()
{
    MarkdownPreview preview;
    preview.resize(500, 300); preview.show();
    QImage image(150, 90, QImage::Format_ARGB32);
    image.fill(QColor("#27b44e"));
    auto* document = new QTextDocument(&preview);
    document->addResource(QTextDocument::ImageResource, QUrl("formula"), image);
    QTextCursor cursor(document);
    QTextImageFormat format;
    format.setName("formula");
    format.setProperty(MathMarkup::SourceProperty, QStringLiteral("x^2"));
    cursor.insertImage(format);
    preview.setDocument(document);
    QTest::qWait(30);
    const QPoint point = imagePoint(preview);
    QVERIFY(point.x() >= 0);
    QTest::mouseDClick(preview.viewport(), Qt::LeftButton, Qt::NoModifier, point);
    QVERIFY(!preview.findChild<QDialog*>("imageViewer"));
}

void AttachmentTests::unavailableTargets()
{
    QTemporaryDir d;
    QVERIFY(write(d.filePath("doc.md"), "[x](unreadable.pdf)\n\n![x](broken.png)\n"));
    QVERIFY(write(d.filePath("unreadable.pdf"), "data"));
    QVERIFY(QFile::link(d.filePath("absent.png"), d.filePath("broken.png")));
    const auto permissions = QFileInfo(d.filePath("unreadable.pdf")).permissions();
    QVERIFY(QFile::setPermissions(d.filePath("unreadable.pdf"), QFileDevice::WriteOwner));
    DocumentSession document;
    QVERIFY(document.openFile(d.filePath("doc.md")));
    const auto report = AttachmentCheck::document(document);
    QVERIFY(QFile::setPermissions(d.filePath("unreadable.pdf"), permissions));
    QVERIFY(report.complete);
    QCOMPARE(report.issues.size(), 2);
    QVERIFY(report.issues[0].problem.contains("доступ"));
    QVERIFY(report.issues[1].problem.contains("найдено"));
}

void AttachmentTests::unavailableImage()
{
    MarkdownPreview preview;
    preview.resize(400, 250); preview.show();
    auto* document = new QTextDocument(&preview);
    QTextImageFormat format;
    format.setName("/nonexistent-mdgui-test-image.png");
    format.setWidth(128); format.setHeight(80);
    QTextCursor cursor(document);
    cursor.insertImage(format);
    preview.setDocument(document);
    QTest::qWait(20);
    bool warned = false;
    QTimer::singleShot(0, &preview, [&] {
        if (auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
            warned = true; box->accept();
        }
    });
    QTest::mouseDClick(preview.viewport(), Qt::LeftButton, Qt::NoModifier, QPoint(25, 25));
    QVERIFY(warned);
    QVERIFY(!preview.findChild<QDialog*>("imageViewer"));
}

QTEST_MAIN(AttachmentTests)
#include "attachment_tests.moc"
