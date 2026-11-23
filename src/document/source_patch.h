#pragma once

#include "source_edit.h"
#include <QByteArray>
#include <QList>
#include <optional>

namespace SourcePatch {
// Offsets refer to normalized source; bytes outside edits (including mixed EOLs)
// and the BOM are preserved. Empty output is valid, nullopt indicates failure.
std::optional<QByteArray> apply(const QByteArray& bytes, const QString& source,
                                const QList<SourceEdit>& edits, const QString& lineEnding = "\n",
                                qint64 maximumBytes = 4 * 1024 * 1024);
} // namespace SourcePatch
