#pragma once
#include "tool_probe.h"

namespace PdfChecks {
ToolSpec request(const QString& program);
// Uses ExportService's standard A4 profile; ToolSpec arguments/input are unused.
ToolSpec pipelineRequest(const QString& pandoc, const QString& pdfEngine);
QString pipelineSource();
QString preparePipeline(const QString& directory);
QString prepare(const QString& program, const QString& directory);
// Basic file-shape checks, not a PDF parser or a visual quality assessment.
QString readArtifact(const QString& directory, QByteArray* artifact);
QString summary(const QList<ToolResult>& results);
QString pipelineSummary(const QList<ToolResult>& results);
}
