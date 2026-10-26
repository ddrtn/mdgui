#pragma once

#include <QByteArray>

// Call only after SVG safety validation. Unsupported text layouts remain unchanged.
namespace SvgText {
QByteArray normalizeLines(const QByteArray& svg);
QByteArray separateStateLoopLabels(const QByteArray& svg);
double minimumExplicitFontSize(const QByteArray& svg);
}
