#include "preview_worker.h"
#include "mermaid_renderer.h"
#include "preview_markup.h"
#include "math_markup.h"
#include "image_markup.h"

#include <QAbstractTextDocumentLayout>
#include <QCoreApplication>
#include <QEventLoop>
#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QImage>
#include <QMutexLocker>
#include <QRegularExpression>
#include <QSet>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>

namespace {
// Match widget DPI without accessing a QWidget from the worker thread.
class PreviewDocument : public QTextDocument {
public:
    explicit PreviewDocument(const PreviewRequest& request)
        : m_metrics(1, 1, QImage::Format_ARGB32)
    {
        m_metrics.setDotsPerMeterX(qRound(request.dpiX / 0.0254));
        m_metrics.setDotsPerMeterY(qRound(request.dpiY / 0.0254));
        documentLayout()->setPaintDevice(&m_metrics);
    }

    ~PreviewDocument() override
    {
        documentLayout()->setPaintDevice(nullptr);
    }

private:
    QImage m_metrics;
};
} // namespace

std::unique_ptr<QTextDocument> preparePreview(const PreviewRequest& request,
                                            const std::function<bool()>& cancelled,
                                            MermaidRenderer* mermaidRenderer)
{
    if (cancelled()) {
        return {};
    }
    auto rendered = std::make_unique<PreviewDocument>(request);
    rendered->setLayoutEnabled(false);
    rendered->setUndoRedoEnabled(false);
    rendered->setDefaultFont(request.font);
    rendered->setDefaultTextOption(request.textOption);
    rendered->setDefaultStyleSheet(request.styleSheet);
    rendered->setDocumentMargin(18);
    const QString directory = request.documentPath.isEmpty() ? QDir::currentPath()
        : QFileInfo(request.documentPath).absolutePath();
    rendered->setBaseUrl(QUrl::fromLocalFile(directory + QDir::separator()));
    QTextDocument::MarkdownFeatures features(QTextDocument::MarkdownDialectGitHub);
    features.setFlag(QTextDocument::MarkdownNoHTML);
    const auto math = MathMarkup::annotate(request.source);
    const auto source = PreviewMarkup::annotateFences(math.markdown);
    if (!ImageMarkup::setMarkdown(*rendered, source.markdown, features, cancelled)) { return {}; }
    if (cancelled()) {
        return {};
    }
    std::unique_ptr<MermaidRenderer> localRenderer;
    if (!mermaidRenderer) {
        localRenderer = std::make_unique<MermaidRenderer>();
        mermaidRenderer = localRenderer.get();
    }
    if (!PreviewMarkup::decorate(*rendered, request, source,
                                *mermaidRenderer, cancelled)) {
        return {};
    }
    if (!MathMarkup::decorate(*rendered, request, math, cancelled)) { return {}; }
    QSet<QString> usedAnchors;
    QHash<QString, int> nextSuffix;
    QTextCursor anchorBatch(rendered.get());
    anchorBatch.beginEditBlock();
    const QRegularExpression punctuation(QStringLiteral("[^\\p{L}\\p{N}_\\-\\s]"));
    const QRegularExpression whitespace(QStringLiteral("\\s+"));
    for (QTextBlock block = rendered->begin(); block.isValid(); block = block.next()) {
        if (cancelled()) {
            anchorBatch.endEditBlock();
            return {};
        }
        if (block.blockFormat().headingLevel() == 0 || block.text().isEmpty()) {
            continue;
        }
        QString slug = block.text().trimmed().toLower();
        slug.remove(punctuation);
        slug.replace(whitespace, QStringLiteral("-"));
        if (slug.isEmpty()) {
            slug = QStringLiteral("section");
        }
        int suffix = nextSuffix.value(slug, 0);
        QString anchor = suffix == 0 ? slug : slug + QStringLiteral("-%1").arg(suffix);
        while (usedAnchors.contains(anchor)) {
            anchor = slug + QStringLiteral("-%1").arg(++suffix);
        }
        nextSuffix.insert(slug, suffix + 1);
        usedAnchors.insert(anchor);
        QTextCursor cursor(block);
        cursor.movePosition(QTextCursor::NextCharacter, QTextCursor::KeepAnchor);
        QTextCharFormat format;
        format.setAnchor(true);
        format.setAnchorNames({anchor});
        cursor.mergeCharFormat(format);
    }
    anchorBatch.endEditBlock();
    rendered->setPageSize(QSizeF(qMax(1, request.width), -1));
    rendered->setLayoutEnabled(true);
    // Force lazy layout to finish before the GUI adopts or scrolls the document.
    rendered->documentLayout()->documentSize();
    if (cancelled()) {
        return {};
    }
    return rendered;
}

PreviewWorker::PreviewWorker()
{
    setObjectName(QStringLiteral("markdownPreviewWorker"));
}

PreviewWorker::~PreviewWorker()
{
    {
        QMutexLocker lock(&m_mutex);
        m_stopping = true;
        m_generation.fetch_add(1);
        m_pending.reset();
        m_changed.wakeOne();
    }
    // Qt parsing/layout cannot be interrupted midway through an individual call.
    wait();
}

void PreviewWorker::submit(PreviewRequest request)
{
    QMutexLocker lock(&m_mutex);
    m_generation.store(request.generation);
    m_pending = std::move(request);
    m_changed.wakeOne();
    if (!isRunning()) {
        start(QThread::LowPriority);
    }
}

void PreviewWorker::cancel(quint64 generation)
{
    QMutexLocker lock(&m_mutex);
    m_generation.store(generation);
    m_pending.reset();
    m_changed.wakeOne();
}

PreparedPreview PreviewWorker::takeResult()
{
    QMutexLocker lock(&m_mutex);
    PreparedPreview result = std::move(m_result);
    m_changed.wakeOne();
    return result;
}

void PreviewWorker::run()
{
    MermaidRenderer mermaidRenderer;
    for (;;) {
        PreviewRequest request;
        {
            QMutexLocker lock(&m_mutex);
            while (!m_stopping && (!m_pending || m_result.document)) {
                m_changed.wait(&m_mutex);
            }
            if (m_stopping) {
                return;
            }
            request = std::move(*m_pending);
            m_pending.reset();
        }
        auto document = preparePreview(request, [this, generation = request.generation] {
            return m_generation.load() != generation;
        }, &mermaidRenderer);
        if (!document) {
            continue;
        }
        // Complete zero-delay layout notifications on the creating thread.
        // Moving a live layout timer can otherwise leave a stale QBasicTimer ID.
        QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents | QEventLoop::ExcludeSocketNotifiers);
        {
            QMutexLocker lock(&m_mutex);
            if (m_stopping || m_generation.load() != request.generation) {
                continue;
            }
            document->moveToThread(thread());
            m_result = {request.generation, std::move(document)};
        }
        emit ready();
    }
}
