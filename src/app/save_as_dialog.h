#pragma once

#include "document/document_save_as.h"
#include <optional>

class QWidget;

std::optional<DocumentSaveAs::Mode> chooseSaveAsMode(const QList<DocumentLinks::Link>& links,
                                                   QWidget* parent);
