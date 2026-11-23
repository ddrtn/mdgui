#pragma once

#include "project_transaction.h"

namespace LinkRewrite {
using Progress = ProjectTransaction::Progress;
struct Change { QString path; int line; QString before; QString after; QString target; };
using File = ProjectTransaction::File;
struct Plan : ProjectTransaction::Plan {
    QString oldPath, newPath;
    QList<Change> changes;
};
using Result = ProjectTransaction::Result;
using Pending = ProjectTransaction::Pending;

Plan prepare(const QString& root, const QString& oldPath, const QString& newPath,
             const ProjectFiles::Cancel& cancelled = {}, const Progress& progress = {});
bool touches(const Plan& plan, const QString& path, const QString& source);
Result apply(const Plan& plan, const QString& journalDirectory, const QString& activePath = {},
             const ProjectFiles::Cancel& cancelled = {}, const Progress& progress = {},
             const QStringList& protectedPaths = {});
QList<Pending> pending(const QString& directory);
Result recover(const QString& directory, const QString& id);
} // namespace LinkRewrite
