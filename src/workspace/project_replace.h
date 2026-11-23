#pragma once

#include "document/text_search.h"
#include "project_transaction.h"

namespace ProjectReplace {
struct Limits {
    int files = 20000, matches = 10000, changedFiles = 64;
    qint64 bytesPerFile = 4 * 1024 * 1024;
    qint64 totalBytes = 256 * 1024 * 1024;
    qint64 backupBytes = 16 * 1024 * 1024;
};
struct Request {
    QString root;
    TextSearch::Query query;
    QString replacement;
    Limits limits;
};
struct Change { QString path; int line, column; QString before, after; };
struct Plan : ProjectTransaction::Plan {
    TextSearch::Query query;
    QString replacement;
    QList<Change> changes;
};

// Preparation reads disk only; an affected active document blocks application.
Plan prepare(const Request& request, const ProjectFiles::Cancel& cancelled = {},
             const ProjectTransaction::Progress& progress = {});
bool touches(const Plan& plan, const QString& activePath, const QString& activeText);
} // namespace ProjectReplace
