#include "attachment_check.h"
#include "project_files.h"
#include "document/document_links.h"
#include "document/document_session.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QObject>
#include <algorithm>

namespace {
using namespace AttachmentCheck;

Report inspect(const Request& request, const ProjectFiles::Cancel& cancelled, const Progress& progress)
{
    const auto& limits = request.limits;
    Report report;
    qint64 totalBytes = 0;
    const auto fail = [&](const QString& error) {
        report.complete = false;
        report.error = error;
    };
    const auto file = [&](const QString& path) -> bool {
        if (cancelled && cancelled()) { report.cancelled = true; return false; }
        if (report.checkedFiles >= limits.files) {
            fail(QObject::tr("Достигнут лимит количества документов (%1).").arg(limits.files)); return false;
        }
        QString text;
        qint64 bytes = 0;
        if (request.openSources.contains(path)) {
            text = request.openSources.value(path); bytes = text.toUtf8().size();
        } else if (request.activePath == path) {
            text = request.activeText;
            bytes = text.toUtf8().size();
        } else {
            const QFileInfo info(path);
            if (info.isSymLink() || !info.isFile() || info.size() > limits.bytesPerFile) {
                fail(QObject::tr("Документ недоступен или превышает лимит размера: %1").arg(path)); return false;
            }
            bytes = info.size();
            if (bytes + totalBytes > limits.totalBytes) {
                fail(QObject::tr("Достигнут суммарный лимит размера документов.")); return false;
            }
            DocumentSession source;
            QString error;
            if (!source.openFile(path, &error)) { fail(error); return false; }
            text = source.sourceText();
        }
        if (bytes > limits.bytesPerFile || bytes + totalBytes > limits.totalBytes) {
            fail(QObject::tr("Документ или его несохранённый буфер превышает лимит проверки: %1").arg(path));
            return false;
        }
        totalBytes += bytes;
        ++report.checkedFiles;
        if (progress) { progress(path, report.checkedFiles); }
        const QDir base(QFileInfo(path).absolutePath());
        const auto hash = sourceHash(text);
        QList<int> lineStarts{0};
        for (qsizetype start = 0; (start = text.indexOf(QLatin1Char('\n'), start)) >= 0;) {
            lineStarts.append(static_cast<int>(++start));
        }
        for (const auto& link : DocumentLinks::relativeLinks(text)) {
            if (cancelled && cancelled()) { report.cancelled = true; return false; }
            const QString target = QDir::cleanPath(base.absoluteFilePath(link.url.path()));
            const QFileInfo info(target);
            QString problem;
            if (!info.exists()) { problem = QObject::tr("Не найдено"); }
            else if (!info.isReadable()) { problem = QObject::tr("Нет доступа"); }
            else if (link.image && !info.isFile()) { problem = QObject::tr("Вместо изображения указан каталог"); }
            if (problem.isEmpty()) { continue; }
            if (report.issues.size() >= limits.issues) {
                fail(QObject::tr("Достигнут лимит результатов (%1).").arg(limits.issues)); return false;
            }
            const int line = static_cast<int>(std::upper_bound(lineStarts.cbegin(), lineStarts.cend(), link.start)
                                              - lineStarts.cbegin());
            report.issues.append({path, link.start, link.length, line, link.url.toDisplayString(),
                                  target, problem, hash});
        }
        return report.complete;
    };
    if (request.project) {
        const QFileInfo root(request.root);
        const QString canonical = root.canonicalFilePath();
        if (canonical.isEmpty() || !root.isDir() || !root.isReadable()) {
            fail(QObject::tr("Каталог проекта недоступен."));
        } else {
            QString error;
            ProjectFiles::visit(canonical, file, cancelled, &error);
            if (!error.isEmpty()) { fail(error); }
        }
    } else if (request.activePath.isEmpty()) {
        fail(QObject::tr("Сначала сохраните документ: для относительных ссылок нужен его каталог."));
    } else { file(request.activePath); }
    if (report.cancelled || (cancelled && cancelled())) {
        report.cancelled = true;
        fail(QObject::tr("Проверка отменена."));
    }
    return report;
}
} // namespace

QByteArray AttachmentCheck::sourceHash(const QString& text)
{
    return QCryptographicHash::hash(text.toUtf8(), QCryptographicHash::Sha256);
}

AttachmentCheck::Report AttachmentCheck::run(const Request& request,
    const ProjectFiles::Cancel& cancelled, const Progress& progress)
{
    return inspect(request, cancelled, progress);
}

AttachmentCheck::Report AttachmentCheck::document(const DocumentSession& document, const Limits& limits)
{
    return run({{}, document.filePath(), document.sourceText(), false, limits});
}

AttachmentCheck::Report AttachmentCheck::project(const QString& root, const DocumentSession* active,
                                                 const Limits& limits)
{
    return run({root, active ? active->filePath() : QString(),
                active ? active->sourceText() : QString(), true, limits});
}
