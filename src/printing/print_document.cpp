#include "print_document.h"
#include "preview/preview_worker.h"
#include "preview/mermaid_renderer.h"

#include <QAbstractTextDocumentLayout>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QHash>
#include <QSet>
#include <algorithm>
#include <QPainter>
#include <QPrinter>
#include <QSaveFile>
#include <QScopeGuard>
#include <QTextTable>
#include <QTemporaryDir>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextFragment>
#include <QTextImageFormat>
#include <cmath>

namespace DocumentPrinting {
namespace {
constexpr qreal dpi = 96;
constexpr int originalWidth = QTextFormat::UserProperty + 310;
constexpr int originalHeight = QTextFormat::UserProperty + 311;

DiagramOptions diagrams(const ExportOptions& options)
{
    auto result = options.diagrams;
    result.maximumWidthMm = options.page.contentSizeMm().width();
    result.maximumHeightMm = qMax(1.0, options.page.contentSizeMm().height() - 36);
    return result;
}

void fitImages(QTextDocument& document, const QSizeF& page)
{
    for (auto block = document.begin(); block.isValid(); block = block.next()) {
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const auto fragment = it.fragment();
            if (!fragment.charFormat().isImageFormat()) { continue; }
            auto format = fragment.charFormat().toImageFormat();
            const QSizeF natural(format.doubleProperty(originalWidth), format.doubleProperty(originalHeight));
            QTextCursor cursor(&document);
            cursor.setPosition(fragment.position());
            qreal width = page.width();
            for (auto* frame = cursor.currentFrame(); frame; frame = frame->parentFrame()) {
                if (auto* table = qobject_cast<QTextTable*>(frame)) {
                    width = qMax(1.0, width / table->columns() - 2 * table->format().cellPadding() - 4);
                }
            }
            const qreal scale = std::min({qreal(1), width / qMax(1.0, natural.width()),
                                     qMax(1.0, page.height() - 40) / qMax(1.0, natural.height())});
            format.setWidth(natural.width() * scale);
            format.setHeight(natural.height() * scale);
            cursor.setPosition(fragment.position() + fragment.length(), QTextCursor::KeepAnchor);
            cursor.setCharFormat(format);
        }
    }
}

bool output(QTextDocument& document, QPrinter& printer, QString* error,
            const std::function<bool()>& cancelled, bool preview)
{
    const auto fail = [error](const QString& text) { if (error) { *error = text; } return false; };
    if (cancelled && cancelled()) { return fail(QStringLiteral("Печать отменена.")); }
    auto layout = printer.pageLayout();
    layout.setMode(QPageLayout::StandardMode);
    const QRectF area = layout.paintRect(QPageLayout::Millimeter);
    if (area.width() < 10 || area.height() < 10) { return fail(QStringLiteral("Недопустимая область печати.")); }
    const QSizeF page = area.size() * (dpi / 25.4);
    document.setLayoutEnabled(false);
    fitImages(document, page);
    document.setDocumentMargin(0);
    document.setPageSize(page);
    document.setLayoutEnabled(true);
    const int pages = document.pageCount();
    const bool range = !preview && printer.printRange() == QPrinter::PageRange;
    const int first = range ? qMax(1, printer.fromPage()) : 1;
    const int last = range ? qMin(pages, printer.toPage()) : pages;
    QList<int> order;
    const auto ranges = printer.pageRanges();
    for (int number = 1; number <= pages; ++number) {
        if (range && (ranges.isEmpty() ? number < first || number > last : !ranges.contains(number))) { continue; }
        order.append(number);
    }
    if (order.isEmpty()) { return fail(QStringLiteral("В выбранном диапазоне нет страниц.")); }
    if (!preview && printer.pageOrder() == QPrinter::LastPageFirst) { std::reverse(order.begin(), order.end()); }
    const int copies = preview || printer.supportsMultipleCopies() ? 1 : qMax(1, printer.copyCount());
    QList<int> sequence;
    if (printer.collateCopies()) {
        for (int copy = 0; copy < copies; ++copy) { sequence.append(order); }
    } else {
        for (const int number : order) { for (int copy = 0; copy < copies; ++copy) { sequence.append(number); } }
    }
    const bool fullPage = printer.fullPage();
    const auto restorePage = qScopeGuard([&] { printer.setFullPage(fullPage); });
    // Qt supplies the printable-area origin in both printer and preview engines.
    printer.setFullPage(false);
    QPainter painter;
    if (!painter.begin(&printer)) { return fail(QStringLiteral("Не удалось начать печать. Проверьте принтер или путь файла.")); }
    painter.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing
                           | QPainter::SmoothPixmapTransform);
    bool firstSheet = true;
    for (const int number : sequence) {
        if (cancelled && cancelled()) {
            printer.abort(); painter.end(); return fail(QStringLiteral("Печать отменена."));
        }
        if (!firstSheet && !printer.newPage()) {
            painter.end(); return fail(QStringLiteral("Не удалось напечатать следующую страницу."));
        }
        firstSheet = false;
        painter.save();
        painter.scale(printer.logicalDpiX() / dpi, printer.logicalDpiY() / dpi);
        painter.setClipRect(QRectF(QPointF(), page));
        const qreal y = (number - 1) * page.height();
        painter.translate(0, -y);
        QAbstractTextDocumentLayout::PaintContext context;
        context.palette.setColor(QPalette::Text, Qt::black);
        context.clip = QRectF(0, y, page.width(), page.height());
        document.documentLayout()->draw(&painter, context);
        painter.restore();
    }
    if (!painter.end() || printer.printerState() == QPrinter::Error) {
        return fail(QStringLiteral("Принтер сообщил об ошибке печати."));
    }
    return true;
}
} // namespace

QPageLayout pageLayout(const PageOptions& options)
{
    const QPageSize paper(QSizeF(options.landscape ? options.sizeMm().height() : options.sizeMm().width(),
                                options.landscape ? options.sizeMm().width() : options.sizeMm().height()),
                          QPageSize::Millimeter);
    return QPageLayout(paper, options.landscape ? QPageLayout::Landscape : QPageLayout::Portrait,
        QMarginsF(options.leftMm, options.topMm, options.rightMm, options.bottomMm), QPageLayout::Millimeter);
}

Preparation::Preparation(const QString& source, QString sourcePath, const QString& directory,
                         ExportOptions options, QString mermaidProgram)
    : ExportPreparation(source, directory, false, mermaidProgram.isEmpty() ? MermaidRenderer::findProgram()
        : std::move(mermaidProgram), diagrams(options)),
      m_sourcePath(std::move(sourcePath)), m_options(std::move(options))
{
}

void Preparation::run()
{
    if (!m_options.page.isValid(&result.error) || !m_options.paragraph.isValid(&result.error)
        || !m_options.pdfText.isValid(&result.error)) { return; }
    ExportPreparation::run();
    const auto cancelled = [this] { return isInterruptionRequested(); };
    if (cancelled() || !result.error.isEmpty()) { return; }
    PreviewRequest request;
    request.source = result.markdown;
    request.documentPath = m_sourcePath;
    request.width = qRound(m_options.page.contentSizeMm().width() / 25.4 * dpi);
    request.font = QFont(m_options.pdfFont);
    const int points = static_cast<int>(m_options.pdfText.size);
    request.font.setPointSize(points == 0 ? 12 : points);
    request.textOption.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    request.styleSheet = QStringLiteral("a { color:#006b8c; } th { font-weight:bold; } td,th { padding:4px; }");
    document = preparePreview(request, cancelled);
    if (!document) { return; }
    document->setLayoutEnabled(false);
    QSet<QString> captions;
    for (const auto& line : result.figureManifest.split('\n')) {
        const auto fields = line.split('\t');
        if (fields.size() >= 2) { captions.insert(QString::fromUtf8(fields[1])); }
    }
    QHash<QString, QSizeF> math;
    QSet<QString> displays;
    for (const auto& line : result.mathManifest.split('\n')) {
        const auto fields = line.split('\t');
        if (fields.size() == 5) {
            math.insert(QString::fromUtf8(fields[0]), QSizeF(fields[1].toDouble(), fields[2].toDouble()));
            if (fields[4] == "1") { displays.insert(QString::fromUtf8(fields[0])); }
        }
    }
    for (auto block = document->begin(); block.isValid(); block = block.next()) {
        if (cancelled()) { document.reset(); return; }
        QTextCursor cursor(block);
        auto format = block.blockFormat();
        format.setNonBreakableLines(false);
        if (format.hasProperty(QTextFormat::BlockCodeLanguage)) {
            QTextCharFormat mono;
            mono.setFontFamilies({m_options.pdfMonoFont});
            cursor.select(QTextCursor::BlockUnderCursor); cursor.mergeCharFormat(mono);
        } else if (m_options.paragraph.enabled && format.headingLevel() == 0 && !cursor.currentTable()
                   && !cursor.currentList() && format.intProperty(QTextFormat::BlockQuoteLevel) == 0
                   && block.text().trimmed() != QString(QChar::ObjectReplacementCharacter)
                   && !captions.contains(block.text())) {
            const auto& p = m_options.paragraph;
            const Qt::Alignment align[] = {Qt::AlignLeft, Qt::AlignJustify, Qt::AlignHCenter, Qt::AlignRight};
            format.setAlignment(align[static_cast<int>(p.alignment)]);
            format.setTextIndent(p.firstLineMm / 25.4 * dpi);
            format.setTopMargin(p.beforePt / 72 * dpi);
            format.setBottomMargin(p.afterPt / 72 * dpi);
            format.setLineHeight(p.lineSpacing * 100, QTextBlockFormat::ProportionalHeight);
        }
        cursor.setBlockFormat(format);
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const auto fragment = it.fragment();
            if (!fragment.charFormat().isImageFormat()) { continue; }
            auto imageFormat = fragment.charFormat().toImageFormat();
            const QUrl url(imageFormat.name());
            const auto resource = document->resource(QTextDocument::ImageResource, url);
            const auto image = qvariant_cast<QImage>(resource);
            if (image.isNull()) {
                result.error = QStringLiteral("Не удалось загрузить изображение для печати: %1").arg(imageFormat.name());
                document.reset(); return;
            }
            // Generated images retain their physical print density; ordinary pictures
            // use their own density and are bounded by the printable page later.
            const QSizeF size = math.value(imageFormat.name(), QSizeF(
                image.width() * dpi / qMax(1, image.logicalDpiX()),
                image.height() * dpi / qMax(1, image.logicalDpiY())));
            if (math.contains(imageFormat.name())) {
                imageFormat.setVerticalAlignment(QTextCharFormat::AlignMiddle);
                if (displays.contains(imageFormat.name())
                    && block.text().trimmed() == QString(QChar::ObjectReplacementCharacter)) {
                    auto display = block.blockFormat();
                    display.setAlignment(Qt::AlignHCenter);
                    display.setTopMargin(8); display.setBottomMargin(8);
                    cursor.setBlockFormat(display);
                }
            }
            imageFormat.setProperty(originalWidth, size.width());
            imageFormat.setProperty(originalHeight, size.height());
            cursor.setPosition(fragment.position());
            cursor.setPosition(fragment.position() + fragment.length(), QTextCursor::KeepAnchor);
            cursor.setCharFormat(imageFormat);
            // Snapshot resources while the base path and preparation directory exist.
            document->addResource(QTextDocument::ImageResource, url, image);
        }
    }
    document->setLayoutEnabled(true);
    document->documentLayout()->documentSize();
    QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents | QEventLoop::ExcludeSocketNotifiers);
    document->moveToThread(QCoreApplication::instance()->thread());
}

bool paint(QTextDocument& document, QPrinter& printer, QString* error,
           const std::function<bool()>& cancelled, bool preview)
{
    if (preview || printer.outputFormat() != QPrinter::PdfFormat) { return output(document, printer, error, cancelled, preview); }
    const QString target = printer.outputFileName();
    QTemporaryDir temporary(QFileInfo(target).absolutePath() + QStringLiteral("/.mdgui-print-XXXXXX"));
    if (target.isEmpty() || !temporary.isValid()) {
        if (error) { *error = QStringLiteral("Не удалось создать временный файл печати."); } return false;
    }
    const bool existed = QFileInfo::exists(target);
    QFile previous(target);
    if (existed && !previous.open(QIODevice::ReadOnly)) {
        if (error) { *error = QStringLiteral("Не удалось проверить прежний файл печати."); } return false;
    }
    QCryptographicHash snapshot(QCryptographicHash::Sha256);
    if (existed && !snapshot.addData(&previous)) {
        if (error) { *error = QStringLiteral("Не удалось прочитать прежний файл печати."); } return false;
    }
    const auto hash = existed ? snapshot.result() : QByteArray();
    previous.close();
    printer.setOutputFileName(temporary.filePath(QStringLiteral("print.pdf")));
    const bool success = output(document, printer, error, cancelled, false);
    const auto completed = printer.outputFileName();
    printer.setOutputFileName(target);
    if (!success) { return false; }
    if (cancelled && cancelled()) {
        if (error) { *error = QStringLiteral("Печать отменена."); } return false;
    }
    QFile current(target);
    QCryptographicHash currentHash(QCryptographicHash::Sha256);
    if (QFileInfo::exists(target) != existed || (existed && (!current.open(QIODevice::ReadOnly)
        || !currentHash.addData(&current) || currentHash.result() != hash))) {
        if (error) { *error = QStringLiteral("Файл печати изменился извне. Повторите печать с другим именем."); } return false;
    }
    current.close();
    QFile file(completed);
    QSaveFile published(target);
    if (!file.open(QIODevice::ReadOnly) || !published.open(QIODevice::WriteOnly)) {
        if (error) { *error = QStringLiteral("Не удалось сохранить результат печати."); } return false;
    }
    while (!file.atEnd()) {
        const auto bytes = file.read(1024 * 1024);
        if ((bytes.isEmpty() && file.error() != QFile::NoError) || published.write(bytes) != bytes.size()) {
            if (error) { *error = QStringLiteral("Ошибка записи результата печати."); } return false;
        }
    }
    if (!published.commit()) { if (error) { *error = published.errorString(); } return false; }
    return true;
}
} // namespace DocumentPrinting
