#pragma once

#include <QByteArray>

// Call only after SVG safety validation. Unsupported paths remain unchanged.
namespace SvgRoutes {
QByteArray straightenBranchStubs(const QByteArray& svg);
}
