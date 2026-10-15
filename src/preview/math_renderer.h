#pragma once

#include <QColor>
#include <QImage>
#include <QSizeF>
#include <QString>

struct MathResult {
    QImage image;
    QSizeF size;
    QString error;
    qreal descent = 0;
};

namespace MathRenderer {
// A bounded TeX-math subset, painted entirely by Qt. Never executes TeX commands.
MathResult render(const QString& tex, bool display, qreal fontPixels, const QColor& color,
                  qreal pixelRatio = 1, qreal maximumWidth = 800);
} // namespace MathRenderer
