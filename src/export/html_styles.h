#pragma once

#include "page_options.h"
#include <QByteArray>

namespace HtmlStyles {
// Self-contained, print-only header. Invalid page values produce no CSS.
QByteArray printHeader(const PageOptions& page);
} // namespace HtmlStyles
