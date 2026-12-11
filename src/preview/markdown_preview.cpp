#include "markdown_preview.h"
#include "preview_worker.h"
#include "mermaid_renderer.h"
#include "preview_markup.h"
#include "math_markup.h"
#include "image_viewer.h"

#include <QEvent>
#include <QAction>
#include <QPixmap>
#include <QAbstractTextDocumentLayout>
#include <QContextMenuEvent>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QDialog>
#include <QLabel>
#include <QPainter>
#include <QFileInfo>
#include <QPointer>
#include <QResizeEvent>
#include <QScrollBar>
#include <QScrollArea>
#include <QSlider>
#include <QSvgRenderer>
#include <QTextDocument>
#include <QTextBlock>
#include <QTextImageFormat>
#include <QTextLayout>
#include <QVBoxLayout>
#include <QtMath>

namespace {
constexpr qsizetype asynchronousThreshold = 16 * 1024;
class DiagramCanvas : public QWidget {
public:
    explicit DiagramCanvas(const QByteArray& svg, QWidget* parent)
        : QWidget(parent), m_renderer(svg)
    {
        setObjectName(QStringLiteral("diagramCanvas"));
        setAutoFillBackground(true);
        setScale(100);
    }
    void setScale(int percent)
    {
        QSizeF size = m_renderer.viewBoxF().size() * (percent / 100.0);
        const qreal largest = qMax(size.width(), size.height());
        if (largest > 16384) {
            size *= 16384 / largest;
        }
        setFixedSize(qMax(1, qCeil(size.width())), qMax(1, qCeil(size.height())));
        update();
    }
protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        m_renderer.render(&painter, QRectF(rect()));
    }
private:
    QSvgRenderer m_renderer;
};
bool asynchronous(const QString& source)
{
    // Any possible Mermaid fence is offloaded; the Markdown parser decides validity.
    return source.size() >= asynchronousThreshold
        || source.contains(QLatin1Char('$'))
        || source.contains(QStringLiteral("mermaid"), Qt::CaseInsensitive);
}
}

MarkdownPreview::MarkdownPreview(QWidget* parent) : QTextBrowser(parent)
{
    setObjectName(QStringLiteral("markdownPreview"));
    setAccessibleName(tr("Превью Markdown"));
    setOpenLinks(false);
    setOpenExternalLinks(false);
    setReadOnly(true);
    // Keep layout width stable when a large result requires a scrollbar.
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
    document()->setDocumentMargin(18);
    updateStyle();
    m_resizeTimer.setSingleShot(true);
    m_resizeTimer.setInterval(150);
    connect(&m_resizeTimer, &QTimer::timeout, this, [this] {
        if (m_hasSnapshot && !isHidden()) {
            render(m_source, m_documentPath);
        }
    });
    connect(this, &QTextBrowser::anchorClicked, this, &MarkdownPreview::navigate);
}

MarkdownPreview::~MarkdownPreview() = default;

QString MarkdownPreview::styleSheetForPalette() const
{
    const bool dark = palette().color(QPalette::Base).lightness() < 128;
    return QStringLiteral("a { color: %1; } pre { background-color: %2; } "
                       "th { font-weight: bold; } td, th { padding: 4px; }")
            .arg(dark ? QStringLiteral("#7dd3fc") : QStringLiteral("#006b8c"),
                 dark ? QStringLiteral("#25322b") : QStringLiteral("#edf5ee"));
}

void MarkdownPreview::updateStyle()
{
    if (m_hasSnapshot) {
        if (asynchronous(m_source)) {
            document()->setLayoutEnabled(false);
        }
        render(m_source, m_documentPath);
    } else {
        document()->setDefaultStyleSheet(styleSheetForPalette());
    }
}

void MarkdownPreview::setRendering(bool rendering)
{
    if (m_rendering != rendering) {
        m_rendering = rendering;
        emit renderingChanged(rendering);
    }
}

bool MarkdownPreview::isRendering() const { return m_rendering || m_installing; }
const QString& MarkdownPreview::displayedSource() const { return m_displayedSource; }

void MarkdownPreview::invalidate()
{
    ++m_generation;
    m_resizeTimer.stop();
    m_hasSnapshot = false;
    m_pendingAnchor.clear();
    if (m_worker) {
        m_worker->cancel(m_generation);
    }
    setRendering(false);
}

void MarkdownPreview::reset()
{
    invalidate(); m_source.clear(); m_documentPath.clear(); m_displayedSource.clear();
    m_largeDocument = false;
    auto blank = std::make_unique<QTextDocument>();
    blank->setDefaultStyleSheet(styleSheetForPalette());
    installDocument(std::move(blank));
}

void MarkdownPreview::setMermaidProgram(const QString& program)
{
    if (m_mermaidProgram == program) { return; }
    m_mermaidProgram = program;
    invalidate();
}

void MarkdownPreview::render(const QString& source, const QString& documentPath)
{
    m_resizeTimer.stop();
    ++m_generation;
    m_source = source;
    m_documentPath = documentPath;
    m_hasSnapshot = true;
    PreviewRequest request;
    request.generation = m_generation;
    request.source = source;
    request.documentPath = documentPath;
    request.font = font();
    request.styleSheet = styleSheetForPalette();
    request.textOption = document()->defaultTextOption();
    request.width = viewport()->width();
    request.dpiX = viewport()->logicalDpiX();
    request.dpiY = viewport()->logicalDpiY();
    request.dark = palette().color(QPalette::Base).lightness() < 128;
    request.pixelRatio = viewport()->devicePixelRatioF();
    request.mermaidProgram = m_mermaidProgram.isEmpty() ? MermaidRenderer::findProgram() : m_mermaidProgram;
    if (!asynchronous(source)) {
        if (m_worker) {
            m_worker->cancel(m_generation);
        }
        installDocument(preparePreview(request, [] { return false; }));
        return;
    }
    if (!m_worker) {
        m_worker = std::make_unique<PreviewWorker>();
        connect(m_worker.get(), &PreviewWorker::ready, this, &MarkdownPreview::acceptPrepared,
                Qt::QueuedConnection);
    }
    setRendering(true);
    m_worker->submit(std::move(request));
}

void MarkdownPreview::acceptPrepared()
{
    auto result = m_worker->takeResult();
    if (!result.document || result.generation != m_generation) {
        return;
    }
    if (result.document->pageSize().width() != viewport()->width()) {
        render(m_source, m_documentPath);
        return;
    }
    installDocument(std::move(result.document));
}

void MarkdownPreview::installDocument(std::unique_ptr<QTextDocument> renderedDocument)
{
    const int previousScroll = verticalScrollBar()->value();
    const QPointer<QTextDocument> previous(document());
    auto* renderedDocumentPointer = renderedDocument.release();
    renderedDocumentPointer->setParent(this);
    m_largeDocument = asynchronous(m_source);
    m_installing = true;
    setDocument(renderedDocumentPointer);
    if (previous && previous->parent() == this) {
        delete previous.data();
    }
    verticalScrollBar()->setValue(previousScroll);
    m_displayedSource = m_source;
    const QString pendingAnchor = m_pendingAnchor;
    m_pendingAnchor.clear();
    m_installing = false;
    setRendering(false);
    emit rendered();
    // Apply explicit navigation after consumers have bound the new document;
    // scroll synchronization must follow the requested anchor, not undo it.
    if (!pendingAnchor.isEmpty()) { navigateToAnchor(pendingAnchor); }
}

void MarkdownPreview::navigateToAnchor(const QString& anchor)
{
    if (m_rendering) {
        m_pendingAnchor = anchor;
    } else {
        scrollToAnchor(anchor);
    }
}

void MarkdownPreview::resizeEvent(QResizeEvent* event)
{
    const bool widthChanged = event->size().width() != event->oldSize().width();
    const bool large = m_hasSnapshot && asynchronous(m_source)
                       && !m_installing && widthChanged;
    if (large || (m_largeDocument && widthChanged && !m_installing)) {
        document()->setLayoutEnabled(false);
    }
    QTextBrowser::resizeEvent(event);
    if (large) {
        ++m_generation;
        if (m_worker) {
            m_worker->cancel(m_generation);
        }
        setRendering(true);
        m_resizeTimer.start();
    }
}

void MarkdownPreview::navigate(const QUrl& url)
{
    if (url.scheme() == QStringLiteral("mdgui-mermaid-svg")) {
        const QByteArray svg = document()->resource(PreviewMarkup::DiagramSvgResource, url).toByteArray();
        if (svg.isEmpty()) {
            return;
        }
        auto* dialog = new QDialog(this);
        dialog->setObjectName(QStringLiteral("diagramViewer"));
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->setWindowTitle(tr("Диаграмма Mermaid — масштабирование"));
        dialog->resize(760, 520);
        auto* layout = new QVBoxLayout(dialog);
        auto* scroll = new QScrollArea(dialog);
        auto* canvas = new DiagramCanvas(svg, scroll);
        canvas->setPalette(palette());
        scroll->setWidget(canvas);
        auto* zoom = new QSlider(Qt::Horizontal, dialog);
        zoom->setObjectName(QStringLiteral("diagramZoom"));
        zoom->setRange(25, 400);
        zoom->setValue(100);
        zoom->setAccessibleName(tr("Масштаб диаграммы в процентах"));
        auto* label = new QLabel(tr("Масштаб: 100%"), dialog);
        connect(zoom, &QSlider::valueChanged, dialog, [canvas, label](int value) {
            canvas->setScale(value);
            label->setText(tr("Масштаб: %1%").arg(value));
        });
        layout->addWidget(scroll, 1);
        layout->addWidget(label);
        layout->addWidget(zoom);
        dialog->show();
        return;
    }
    if (url.isRelative() && url.path().isEmpty() && url.hasFragment()) {
        navigateToAnchor(url.fragment());
        return;
    }
    const QUrl resolved = document()->baseUrl().resolved(url);
    if (resolved.isLocalFile()) {
        const QFileInfo target(resolved.toLocalFile());
        const QString extension = target.suffix().toLower();
        if (extension == QStringLiteral("md") || extension == QStringLiteral("markdown")) {
            emit markdownLinkRequested(target.absoluteFilePath(), resolved.fragment());
            return;
        }
    }
    // Only explicit user clicks reach this signal; do not auto-open URLs while rendering.
    emit externalLinkRequested(resolved);
}

void MarkdownPreview::changeEvent(QEvent* event)
{
    if ((m_largeDocument || (m_hasSnapshot && asynchronous(m_source)))
        && (event->type() == QEvent::FontChange || event->type() == QEvent::PaletteChange)) {
        document()->setLayoutEnabled(false);
    }
    QTextBrowser::changeEvent(event);
    if (event->type() == QEvent::PaletteChange || event->type() == QEvent::FontChange) {
        updateStyle();
    }
}

bool MarkdownPreview::imageAt(const QPoint& position, QTextImageFormat* format) const
{
    if (isRendering() || !viewport()->rect().contains(position)) { return false; }
    const QPointF point = QPointF(position) + QPointF(horizontalScrollBar()->value(), verticalScrollBar()->value());
    auto* layout = document()->documentLayout();
    const int hit = layout->hitTest(point, Qt::ExactHit);
    if (hit < 0) { return false; }
    const auto block = document()->findBlock(hit);
    for (auto it = block.begin(); !it.atEnd(); ++it) {
        const auto fragment = it.fragment();
        if (!fragment.charFormat().isImageFormat() || fragment.charFormat().hasProperty(MathMarkup::SourceProperty)
            || hit < fragment.position() || hit > fragment.position() + fragment.length()) { continue; }
        const int offset = fragment.position() - block.position();
        const auto line = block.layout()->lineForTextPosition(offset);
        if (!line.isValid()) { continue; }
        const qreal left = line.cursorToX(offset), right = line.cursorToX(offset + 1);
        const auto bounds = layout->blockBoundingRect(block);
        const QRectF rect(bounds.left() + qMin(left, right), bounds.top() + line.y(),
                          qAbs(right - left), line.height());
        if (!rect.contains(point)) { continue; }
        *format = fragment.charFormat().toImageFormat();
        return true;
    }
    return false;
}

void MarkdownPreview::showImage(const QTextImageFormat& format)
{
    if (QUrl(format.anchorHref()).scheme() == QStringLiteral("mdgui-mermaid-svg")) {
        navigate(QUrl(format.anchorHref())); return;
    }
    const QUrl url(format.name());
    const auto resource = document()->resource(QTextDocument::ImageResource, url);
    QImage image = resource.value<QImage>();
    if (image.isNull() && resource.canConvert<QPixmap>()) { image = resource.value<QPixmap>().toImage(); }
    if (image.isNull()) {
        QMessageBox::warning(this, tr("Изображение"), tr("Изображение недоступно или его формат не поддерживается."));
        return;
    }
    const QString caption = format.property(QTextFormat::ImageAltText).toString();
    auto* viewer = new ImageViewer(image, caption.isEmpty() ? document()->baseUrl().resolved(url).toDisplayString()
                                                           : caption, this);
    viewer->show();
}

void MarkdownPreview::mouseDoubleClickEvent(QMouseEvent* event)
{
    QTextImageFormat image;
    if (event->button() == Qt::LeftButton && imageAt(event->position().toPoint(), &image)
        && image.anchorHref().isEmpty()) {
        showImage(image); event->accept(); return;
    }
    QTextBrowser::mouseDoubleClickEvent(event);
}

void MarkdownPreview::contextMenuEvent(QContextMenuEvent* event)
{
    auto* menu = createStandardContextMenu();
    QTextImageFormat image;
    const QPoint point = event->reason() == QContextMenuEvent::Keyboard
        ? cursorRect().center() : event->pos();
    if (imageAt(point, &image)) {
        menu->addSeparator();
        auto* zoom = menu->addAction(tr("Увеличить изображение…"));
        zoom->setObjectName(QStringLiteral("enlargePreviewImage"));
        connect(zoom, &QAction::triggered, this, [this, image] { showImage(image); });
    }
    menu->exec(event->globalPos());
    delete menu;
}
