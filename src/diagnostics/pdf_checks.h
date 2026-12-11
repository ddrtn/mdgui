#pragma once
#include "tool_probe.h"

namespace PdfChecks {
ToolSpec request(const QString& program);
QString prepare(const QString& program, const QString& directory);
// Basic file-shape checks, not a PDF parser or a visual quality assessment.
QString readArtifact(const QString& directory, QByteArray* artifact);
QString summary(const QList<ToolResult>& results);
}
