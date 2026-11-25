#pragma once

#include <QByteArray>
#include <QSizeF>
#include <QString>
#include <functional>

struct MathPdfResult {
    QByteArray data;
    QSizeF size; // Actual PDF canvas in logical 96-DPI pixels, including rounding.
    QString error;
    qreal descent = 0;
};

namespace MathPdf {
constexpr qint64 MaximumBytes = 4 * 1024 * 1024;
// MicroTeX drawing with embedded fonts. No TeX executable or user code is run.
MathPdfResult render(const QString& tex, bool display, qreal fontPixels, qreal maximumWidth,
                     const std::function<bool()>& cancelled = {});
} // namespace MathPdf
