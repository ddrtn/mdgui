#include "project_replace.h"
#include "document/document_session.h"
#include "document/source_patch.h"

#include <QDir>
#include <QFileInfo>
#include <QObject>

namespace {
QString excerpt(const QString& text)
{
    int end = qMin(200, static_cast<int>(text.size()));
    if (end > 0 && end < text.size() && text[end - 1].isHighSurrogate()) { --end; }
    QString result = text.left(end);
    result.replace('\n', QChar(0x23ce));
    return result + (end < text.size() ? QString(QChar(0x2026)) : QString());
}
} // namespace

ProjectReplace::Plan ProjectReplace::prepare(const Request& request, const ProjectFiles::Cancel& cancelled,
    const ProjectTransaction::Progress& progress)
{
    Plan plan;
    plan.root = QFileInfo(request.root).canonicalFilePath();
    plan.query = request.query; plan.replacement = request.replacement;
    const auto& limits = request.limits;
    if (request.root.isEmpty() || !QFileInfo(plan.root).isDir() || request.query.text.isEmpty()
        || limits.files <= 0 || limits.matches <= 0 || limits.changedFiles <= 0
        || limits.bytesPerFile <= 0 || limits.totalBytes <= 0 || limits.backupBytes <= 0) {
        plan.error = QObject::tr("Откройте проект и введите текст для замены."); return plan;
    }
    qint64 total = 0, backups = 0;
    int found = 0;
    QString error;
    ProjectFiles::visit(plan.root, [&](const QString& path) {
        QByteArray bytes;
        if (plan.checked.size() >= qMin(20000, limits.files)
            || !ProjectFiles::safePath(plan.root, QDir(plan.root).relativeFilePath(path))
            || !ProjectTransaction::read(path, &bytes) || bytes.size() > limits.bytesPerFile
            || (total += bytes.size()) > qMin(qint64(256 * 1024 * 1024), limits.totalBytes)) {
            plan.error = QObject::tr("Превышен лимит проверки или документ недоступен: %1").arg(path); return false;
        }
        DocumentSession document;
        if (!document.openFile(path, &plan.error) || document.snapshot().originalBytes != bytes) {
            if (plan.error.isEmpty()) { plan.error = QObject::tr("Документ изменился при чтении."); }
            return false;
        }
        const QString source = document.sourceText();
        const auto matches = TextSearch::all(source, plan.query, qMin(10000, limits.matches) - found, cancelled);
        if (!matches.complete) {
            plan.error = matches.cancelled ? QObject::tr("Подготовка отменена.")
                : QObject::tr("Превышен лимит совпадений. Уточните поиск."); return false;
        }
        found += static_cast<int>(matches.items.size());
        QList<SourceEdit> edits;
        int line = 1, previous = 0, lineStart = 0;
        for (const auto& match : matches.items) {
            if (source.mid(match.start, match.length) == plan.replacement) { continue; }
            for (int i = previous; i < match.start; ++i) { if (source[i] == '\n') { ++line; lineStart = i + 1; } }
            previous = match.start;
            int start = qMax(lineStart, match.start - 50);
            if (start > 0 && source[start].isLowSurrogate()) { --start; }
            int end = static_cast<int>(source.indexOf('\n', match.start + match.length));
            if (end < 0) { end = static_cast<int>(source.size()); }
            end = qMin(end, match.start + match.length + 60);
            if (end > 0 && end < source.size() && source[end - 1].isHighSurrogate()) { --end; }
            const QString prefix = (start > lineStart ? QString(QChar(0x2026)) : QString())
                + source.mid(start, match.start - start);
            const QString suffix = source.mid(match.start + match.length, end - match.start - match.length);
            plan.changes.append({path, line, match.start - lineStart + 1,
                excerpt(prefix + source.mid(match.start, match.length) + suffix),
                excerpt(prefix + plan.replacement + suffix)});
            edits.append({match.start, match.length, plan.replacement});
        }
        plan.checked.insert(QDir(plan.root).relativeFilePath(path), ProjectTransaction::hash(bytes));
        if (progress) { progress(path, static_cast<int>(plan.checked.size())); }
        if (cancelled && cancelled()) { return false; }
        if (edits.isEmpty()) { return true; }
        const auto replacement = SourcePatch::apply(bytes, source, edits, document.snapshot().lineEnding);
        if (!replacement || replacement->size() > 4 * 1024 * 1024
            || plan.files.size() >= qMin(ProjectTransaction::maximumChangedFiles, limits.changedFiles)
            || (backups += bytes.size()) > qMin(ProjectTransaction::maximumBackupBytes, limits.backupBytes)) {
            plan.error = QObject::tr("Правка превышает ограничения размера, файлов или копий восстановления."); return false;
        }
        plan.files.append({QDir(plan.root).relativeFilePath(path), bytes, *replacement});
        return true;
    }, cancelled, &error);
    if (!error.isEmpty()) { plan.error = error; }
    if (cancelled && cancelled()) { plan.error = QObject::tr("Подготовка отменена."); }
    return plan;
}

bool ProjectReplace::touches(const Plan& plan, const QString& path, const QString& source)
{
    if (path.isEmpty() || !ProjectFiles::safePath(plan.root, QDir(plan.root).relativeFilePath(path))) { return false; }
    for (const auto& file : plan.files) { if (QDir(plan.root).filePath(file.relative) == path) { return true; } }
    const auto matches = TextSearch::all(source, plan.query, 10000);
    if (!matches.complete) { return true; }
    for (const auto& match : matches.items) {
        if (source.mid(match.start, match.length) != plan.replacement) { return true; }
    }
    return false;
}
