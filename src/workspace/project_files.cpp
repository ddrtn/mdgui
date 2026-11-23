#include "project_files.h"
#include "layout_store.h"

#include <QDir>
#include <QFileInfo>
#include <QObject>

bool ProjectFiles::safePath(const QString& root, const QString& relative)
{
    if (!LayoutStore::isSafeRelativePath(relative) || relative.contains('\\') || relative.contains(':')
        || root.isEmpty() || QFileInfo(root).canonicalFilePath() != root) { return false; }
    QString path = root;
    for (const auto& part : relative.split('/')) {
        if (part.compare(".git", Qt::CaseInsensitive) == 0
            || part.compare(".mdgui", Qt::CaseInsensitive) == 0) { return false; }
        path = QDir(path).filePath(part);
        const QFileInfo info(path);
        if (info.isSymLink()) { return false; }
#ifdef Q_OS_WIN
        if (info.isJunction()) { return false; }
#endif
    }
    return true;
}

bool ProjectFiles::visit(const QString& root, const Visit& file, const Cancel& cancelled, QString* error)
{
    QStringList pending{root};
    int directories = 0;
    while (!pending.isEmpty()) {
        if (cancelled && cancelled()) { return false; }
        const QString path = pending.takeLast();
        const QFileInfo info(path);
        if (++directories > 50000 || !info.isDir() || !info.isReadable() || info.isSymLink()) {
            if (error) { *error = QObject::tr("Каталог недоступен или достигнут лимит обхода: %1").arg(path); }
            return false;
        }
        const auto entries = QDir(path).entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot
            | QDir::Hidden | QDir::System, QDir::Name);
        for (const auto& entry : entries) {
            if (cancelled && cancelled()) { return false; }
            if (entry.isSymLink() || entry.fileName().compare(".git", Qt::CaseInsensitive) == 0
                || entry.fileName().compare(".mdgui", Qt::CaseInsensitive) == 0) { continue; }
#ifdef Q_OS_WIN
            if (entry.isJunction()) { continue; }
#endif
            if (entry.isDir()) { pending.append(entry.absoluteFilePath()); }
            else if (entry.isFile() && (entry.suffix().compare("md", Qt::CaseInsensitive) == 0
                || entry.suffix().compare("markdown", Qt::CaseInsensitive) == 0)) {
                if (!file(entry.absoluteFilePath())) { return false; }
            }
        }
    }
    return true;
}
