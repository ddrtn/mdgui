#pragma once

#include "paragraph_options.h"
#include <QByteArray>

namespace LatexStyles {
// Fixed-schema numeric input for the trusted filter; never TeX or user code.
// Disabled/invalid profiles produce no input.
QByteArray paragraphSettings(const ParagraphOptions& paragraph);
} // namespace LatexStyles
