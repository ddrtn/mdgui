#include "link_rewrite.h"
#include "document/document_links.h"
#include "document/document_session.h"
#include "document/source_patch.h"

#include <QDir>
#include <QFileInfo>
#include <QObject>

namespace {
using ProjectTransaction::hash;
using ProjectTransaction::read;
using ProjectTransaction::maximumChangedFiles;
using ProjectTransaction::maximumBackupBytes;
QString target(const QString& path, const QString& from, const QString& to)
{
    return path == from || path.startsWith(from + '/') ? to + path.mid(from.size()) : path;
}
QList<SourceEdit> edits(const QString& text, const QString& document, const QString& from,
                        const QString& to, QList<LinkRewrite::Change>* changes = nullptr)
{
    QList<SourceEdit> result;
    const QDir base(QFileInfo(document).absolutePath());
    int line = 1, previous = 0;
    for (const auto& link : DocumentLinks::relativeLinks(text)) {
        const QString before = QDir::cleanPath(base.absoluteFilePath(link.url.path()));
        const QString after = target(before, from, to);
        if (before == after) { continue; }
        QString relative = base.relativeFilePath(after);
        if (link.url.path().endsWith('/') && !relative.endsWith('/')) { relative += '/'; }
        const QString replacement = DocumentLinks::encoded(link.url, relative);
        result.append({link.start, link.length, replacement});
        if (changes) {
            line += static_cast<int>(text.mid(previous, link.start - previous).count('\n'));
            previous = link.start;
            changes->append({document, line,
                             text.mid(link.start, link.length), replacement, after});
        }
    }
    return result;
}
} // namespace

LinkRewrite::Plan LinkRewrite::prepare(const QString& root, const QString& oldPath, const QString& newPath,
    const ProjectFiles::Cancel& cancelled, const Progress& progress)
{
    Plan plan; plan.root = QFileInfo(root).canonicalFilePath(); plan.oldPath = oldPath; plan.newPath = newPath;
    if (!ProjectFiles::safePath(plan.root, oldPath) || !ProjectFiles::safePath(plan.root, newPath)
        || oldPath == newPath || !QFileInfo::exists(QDir(plan.root).filePath(newPath))) {
        plan.error = QObject::tr("Укажите разные пути внутри проекта; новое назначение должно существовать."); return plan;
    }
    const QString from = QDir(plan.root).filePath(oldPath), to = QDir(plan.root).filePath(newPath);
    qint64 total = 0, backups = 0;
    QString enumerationError;
    ProjectFiles::visit(plan.root, [&](const QString& path) {
        QByteArray bytes;
        if (plan.checked.size() >= 20000 || !read(path, &bytes) || (total += bytes.size()) > 256 * 1024 * 1024) {
            plan.error = QObject::tr("Превышен лимит проверки или документ недоступен: %1").arg(path); return false;
        }
        DocumentSession document;
        if (!document.openFile(path, &plan.error) || document.snapshot().originalBytes != bytes) {
            if (plan.error.isEmpty()) { plan.error = QObject::tr("Документ изменился при чтении."); } return false;
        }
        const auto source = document.sourceText();
        const auto changes = edits(source, path, from, to, &plan.changes);
        plan.checked.insert(QDir(plan.root).relativeFilePath(path), hash(bytes));
        if (progress) { progress(path, static_cast<int>(plan.checked.size())); }
        if (cancelled && cancelled()) { return false; }
        if (changes.isEmpty()) { return true; }
        const auto replacement = SourcePatch::apply(bytes, source, changes);
        if (!replacement || replacement->isEmpty() || plan.files.size() >= maximumChangedFiles
            || (backups += bytes.size()) > maximumBackupBytes || plan.changes.size() > 10000) {
            plan.error = QObject::tr("Правка ограничена 64 файлами, 16 МиБ копий и 10000 ссылками."); return false;
        }
        plan.files.append({QDir(plan.root).relativeFilePath(path), bytes, *replacement});
        return true;
    }, cancelled, &enumerationError);
    if (!enumerationError.isEmpty()) { plan.error = enumerationError; }
    if (cancelled && cancelled()) { plan.error = QObject::tr("Подготовка отменена."); }
    for (const auto& change : plan.changes) {
        if (!ProjectFiles::safePath(plan.root, QDir(plan.root).relativeFilePath(change.target))
            || !QFileInfo::exists(change.target)) {
            plan.error = QObject::tr("Новое назначение не найдено или недоступно: %1").arg(change.target); break;
        }
    }
    return plan;
}

bool LinkRewrite::touches(const Plan& plan, const QString& path, const QString& source)
{
    if (path.isEmpty()) { return false; }
    for (const auto& file : plan.files) { if (QDir(plan.root).filePath(file.relative) == path) { return true; } }
    return !edits(source, path, QDir(plan.root).filePath(plan.oldPath), QDir(plan.root).filePath(plan.newPath)).isEmpty();
}

LinkRewrite::Result LinkRewrite::apply(const Plan& plan, const QString& directory, const QString& activePath,
    const ProjectFiles::Cancel& cancelled, const Progress& progress, const QStringList& protectedPaths)
{
    return ProjectTransaction::apply(plan, directory, activePath, cancelled, progress, [&plan] {
        for (const auto& change : plan.changes) {
            if (!QFileInfo::exists(change.target)) { return QObject::tr("Новое назначение исчезло."); }
        }
        return QString();
    }, protectedPaths);
}
QList<LinkRewrite::Pending> LinkRewrite::pending(const QString& directory)
{
    return ProjectTransaction::pending(directory);
}
LinkRewrite::Result LinkRewrite::recover(const QString& directory, const QString& id)
{
    return ProjectTransaction::recover(directory, id);
}
