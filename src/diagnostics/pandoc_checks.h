#pragma once
#include "tool_probe.h"

namespace PandocChecks {
QList<ToolSpec> requests(const QString& program);
QString summary(const QList<ToolResult>& results);
}
