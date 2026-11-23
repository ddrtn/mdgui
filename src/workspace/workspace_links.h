#pragma once

#include <QStringList>

class DocumentSession;
class WorkspaceController;

namespace WorkspaceLinks {
struct Report {
    int affected = 0;
    QStringList examples;
    QString error;
};
// Inspection only; no source document is rewritten. A non-empty error blocks
// the GUI operation, so an incomplete scan cannot masquerade as "no links".
Report inspectMove(const WorkspaceController& workspace, const QString& source,
                   const QString& target, const DocumentSession* active = nullptr);
} // namespace WorkspaceLinks
