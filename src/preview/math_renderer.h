#pragma once

#include <QColor>
#include <QImage>
#include <QSizeF>
#include <QString>
#include <functional>

struct MathResult {
    QImage image;
    QSizeF size;
    QString error;
    qreal descent = 0;
};

namespace MathRenderer {
// Bounded MicroTeX rendering with embedded fonts; never runs a TeX executable.
MathResult render(const QString& tex, bool display, qreal fontPixels, const QColor& color,
                  qreal pixelRatio = 1, qreal maximumWidth = 800,
                  const std::function<bool()>& cancelled = {});
} // namespace MathRenderer
