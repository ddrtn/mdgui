#pragma once

#include <QByteArray>

namespace SvgGroups {
// Validated SVG + bounded native layout JSON. Only a single enclosing flowchart
// group is supported; unrecognised layouts are preserved byte for byte.
QByteArray reserveOuterHeading(const QByteArray& svg, const QByteArray& layout);
}
