#include "math_pdf.h"
#include "preview/math_renderer.h"

#include <QBuffer>
#include <QPageSize>
#include <QPainter>
#include <QPdfWriter>
#include <QtMath>
#include <cmath>
#include <utility>

namespace {
class BoundedBuffer : public QBuffer {
public:
    explicit BoundedBuffer(QByteArray* bytes) : QBuffer(bytes) {}
    bool exceeded = false;

protected:
    qint64 writeData(const char* data, qint64 length) override
    {
        if (length < 0 || pos() < 0 || pos() > MathPdf::MaximumBytes
            || length > MathPdf::MaximumBytes - pos()) {
            exceeded = true;
            return -1;
        }
        return QBuffer::writeData(data, length);
    }
};
} // namespace

MathPdfResult MathPdf::render(const QString& tex, bool display, qreal fontPixels,
                             qreal maximumWidth, const std::function<bool()>& cancelled)
{
    const auto failure = [](const QString& message) -> MathPdfResult {
        return {{}, {}, QStringLiteral("Формула: ") + message};
    };
    if (!std::isfinite(maximumWidth) || maximumWidth < 4) {
        return failure(QStringLiteral("некорректная ширина PDF."));
    }
    // Qt pages have integer point sizes. Reserve rounding space without letting
    // a formula at the width limit extend beyond the document's text area.
    const qreal boundedWidth = std::floor(maximumWidth * 0.75) / 0.75;
    auto formula = MathRenderer::renderVector(tex, display, fontPixels, Qt::black,
                                              boundedWidth, cancelled);
    if (!formula.error.isEmpty()) { return {{}, {}, formula.error}; }
    if (cancelled && cancelled()) { return failure(QStringLiteral("отменено")); }
    const QSize points(qCeil(formula.size.width() * 0.75), qCeil(formula.size.height() * 0.75));
    const QSizeF size(points.width() / 0.75, points.height() / 0.75);
    QByteArray bytes;
    BoundedBuffer buffer(&bytes);
    if (!buffer.open(QIODevice::WriteOnly)) {
        return failure(QStringLiteral("не удалось открыть буфер PDF."));
    }
    bool painted = false;
    {
        QPdfWriter writer(&buffer);
        writer.setCreator(QStringLiteral("MDGUI MicroTeX"));
        writer.setResolution(96);
        if (!writer.setPageSize(QPageSize(points, QStringLiteral("Formula"), QPageSize::ExactMatch))
            || !writer.setPageMargins(QMarginsF(), QPageLayout::Point)) {
            return failure(QStringLiteral("не удалось задать размер PDF."));
        }
        QPainter painter(&writer);
        if (!painter.isActive()) { return failure(QStringLiteral("не удалось начать PDF.")); }
        painter.drawPicture(QPointF(), formula.picture);
        painted = painter.end();
    }
    if (cancelled && cancelled()) { return failure(QStringLiteral("отменено")); }
    if (buffer.exceeded) { return failure(QStringLiteral("превышен лимит PDF (4 МиБ).")); }
    if (!painted || !bytes.startsWith("%PDF-") || !bytes.contains("%%EOF")) {
        return failure(QStringLiteral("не удалось завершить PDF."));
    }
    return {std::move(bytes), size, {}, formula.descent + size.height() - formula.size.height()};
}
