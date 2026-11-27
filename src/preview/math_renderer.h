#pragma once

#include <QColor>
#include <QImage>
#include <QPicture>
#include <QSizeF>
#include <QString>
#include <functional>

struct MathResult {
    QImage image;
    QSizeF size;
    QString error;
    qreal descent = 0;
    // Width fitting in logical pixels; independent of raster pixel density.
    qreal scale = 1;
};

struct MathVectorResult {
    QPicture picture;
    QSizeF size;
    QString error;
    qreal descent = 0;
};

namespace MathRenderer {
// Bounded MicroTeX rendering with embedded fonts; never runs a TeX executable.
MathResult render(const QString& tex, bool display, qreal fontPixels, const QColor& color,
                  qreal pixelRatio = 1, qreal maximumWidth = 800,
                  const std::function<bool()>& cancelled = {});
// Acceptance prototype only: records the same layout in logical pixels, without
// rasterizing glyphs. Keep the fonts initialized by MicroTeX alive during replay.
// PDF page rounding and placement belong to the caller, not the formula layout.
MathVectorResult renderVector(const QString& tex, bool display, qreal fontPixels,
                            const QColor& color, qreal maximumWidth = 800,
                            const std::function<bool()>& cancelled = {});
} // namespace MathRenderer
