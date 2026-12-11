#pragma once
#include "diagnostics/tool_paths.h"
#include <functional>
class QWidget;
// Applies only on explicit Save; the callback may reject a busy application.
bool editToolPaths(const ToolPaths& initial, const std::function<QString(const ToolPaths&)>& apply,
                   QWidget* parent);
