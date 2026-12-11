#pragma once
#include "tool_probe.h"

namespace MermaidChecks {
ToolSpec request(const QString& program);
QString svgError(const QByteArray& svg);
QString summary(const QList<ToolResult>& results);
}
