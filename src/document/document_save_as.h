#pragma once

#include "document_links.h"
#include "document_session.h"
#include <functional>

namespace DocumentSaveAs {
enum class Mode { Rebase, CopyAttachments };
using Progress = std::function<bool(int completed, int total)>; // false cancels before publication

// Writes the document last, rolls back only newly created, unchanged attachments.
DocumentSession::SaveResult save(DocumentSession& session, const QString& path, Mode mode,
                                 bool overwrite, QString* error = nullptr,
                                 const Progress& progress = {});
} // namespace DocumentSaveAs
