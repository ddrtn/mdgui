#pragma once

#include "project_files.h"
#include <QByteArray>
#include <QList>
#include <QMap>

namespace LinkRewrite {
using Progress = std::function<void(const QString&, int)>;
struct Change { QString path; int line; QString before; QString after; QString target; };
struct File { QString relative; QByteArray original; QByteArray replacement; };
struct Plan {
    QString root, oldPath, newPath, error;
    QMap<QString, QByteArray> checked;
    QList<File> files;
    QList<Change> changes;
};
struct Result { bool success = false; QString error; QString journal; };
struct Pending { QString id, root, error; int files = 0; };

Plan prepare(const QString& root, const QString& oldPath, const QString& newPath,
             const ProjectFiles::Cancel& cancelled = {}, const Progress& progress = {});
bool touches(const Plan& plan, const QString& path, const QString& source);
Result apply(const Plan& plan, const QString& journalDirectory, const QString& activePath = {},
             const ProjectFiles::Cancel& cancelled = {}, const Progress& progress = {});
QList<Pending> pending(const QString& directory);
Result recover(const QString& directory, const QString& id);
} // namespace LinkRewrite
