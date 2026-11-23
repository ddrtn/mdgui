#pragma once

#include <QString>
#include <functional>

namespace ProjectFiles {
using Cancel = std::function<bool()>;
using Visit = std::function<bool(const QString&)>;
// Incremental traversal; callbacks returning false stop enumeration.
bool visit(const QString& root, const Visit& file, const Cancel& cancelled, QString* error);
bool safePath(const QString& root, const QString& relative);
} // namespace ProjectFiles
