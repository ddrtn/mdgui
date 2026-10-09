#pragma once

#include <QByteArray>

namespace SvgGroups {
// Validated SVG + bounded native layout JSON. Disjoint enclosing flowchart groups
// with up to eight plain title lines are supported after SvgText normalisation,
// including automatic wraps at a single ordinary space within each logical line.
// Unknown layouts are preserved unchanged.
QByteArray reserveOuterHeading(const QByteArray& svg, const QByteArray& layout);
}
