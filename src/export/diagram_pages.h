#pragma once

#include <QByteArray>
#include <QList>
#include <QRectF>
#include <QString>

namespace DiagramPages {
struct Plan {
    QList<QRectF> regions; // Original SVG coordinates, row-major with overlap.
    double millimetersPerUnit = 0;
    QString error;
};

// Only known, explicitly sized SVG text is accepted. Every label must be whole
// in at least one fragment; the original overview remains authoritative.
Plan prepare(const QByteArray& svg, double widthMm, double heightMm, double targetPoints = 8.2);
QString positionDescription(const QRectF& canvas, const QRectF& region);
} // namespace DiagramPages
