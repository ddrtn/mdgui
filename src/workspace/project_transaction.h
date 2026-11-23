#pragma once

#include "project_files.h"
#include <QByteArray>
#include <QList>
#include <QMap>
#include <QStringList>

// Reviewed byte replacements. No Markdown/link interpretation belongs in this layer.
// Version 1 journals remain compatible with existing link-transactions storage.
namespace ProjectTransaction {
inline constexpr int maximumChangedFiles = 64;
inline constexpr qint64 maximumBackupBytes = 16 * 1024 * 1024;
using Progress = std::function<void(const QString&, int)>;
struct File { QString relative; QByteArray original; QByteArray replacement; };
struct Plan {
    QString root, error;
    QMap<QString, QByteArray> checked;
    QList<File> files;
};
struct Result { bool success = false; QString error; QString journal; };
struct Pending { QString id, root, error; int files = 0; };

QByteArray hash(const QByteArray& bytes);
bool read(const QString& path, QByteArray* bytes);
Result apply(const Plan& plan, const QString& journalDirectory, const QString& activePath = {},
             const ProjectFiles::Cancel& cancelled = {}, const Progress& progress = {},
             const std::function<QString()>& validate = {}, const QStringList& protectedPaths = {});
QList<Pending> pending(const QString& directory);
Result recover(const QString& directory, const QString& id);
} // namespace ProjectTransaction
