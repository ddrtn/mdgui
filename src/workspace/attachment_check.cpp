#include "attachment_check.h"
#include "workspace_model.h"
#include "document/document_links.h"
#include "document/document_session.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QObject>
#include <algorithm>

namespace {
using namespace AttachmentCheck;

Report inspect(const QStringList& paths, const DocumentSession* active, const Limits& limits)
{
    Report report;
    qint64 totalBytes = 0;
    const auto fail = [&](const QString& error) {
        report.complete = false;
        report.error = error;
    };
    for (const auto& path : paths) {
        if (report.checkedFiles >= limits.files) {
            fail(QObject::tr("Достигнут лимит количества документов (%1).").arg(limits.files)); break;
        }
        QString text;
        qint64 bytes = 0;
        if (active && active->filePath() == path) {
            text = active->sourceText();
            bytes = text.toUtf8().size();
        } else {
            const QFileInfo info(path);
            if (info.isSymLink() || !info.isFile() || info.size() > limits.bytesPerFile) {
                fail(QObject::tr("Документ недоступен или превышает лимит размера: %1").arg(path)); break;
            }
            bytes = info.size();
            if (bytes + totalBytes > limits.totalBytes) {
                fail(QObject::tr("Достигнут суммарный лимит размера документов.")); break;
            }
            DocumentSession source;
            QString error;
            if (!source.openFile(path, &error)) { fail(error); break; }
            text = source.sourceText();
        }
        if (bytes > limits.bytesPerFile || bytes + totalBytes > limits.totalBytes) {
            fail(QObject::tr("Документ или его несохранённый буфер превышает лимит проверки: %1").arg(path));
            break;
        }
        totalBytes += bytes;
        ++report.checkedFiles;
        const QDir base(QFileInfo(path).absolutePath());
        const auto hash = sourceHash(text);
        QList<int> lineStarts{0};
        for (qsizetype start = 0; (start = text.indexOf(QLatin1Char('\n'), start)) >= 0;) {
            lineStarts.append(static_cast<int>(++start));
        }
        for (const auto& link : DocumentLinks::relativeLinks(text)) {
            const QString target = QDir::cleanPath(base.absoluteFilePath(link.url.path()));
            const QFileInfo info(target);
            QString problem;
            if (!info.exists()) { problem = QObject::tr("Не найдено"); }
            else if (!info.isReadable()) { problem = QObject::tr("Нет доступа"); }
            else if (link.image && !info.isFile()) { problem = QObject::tr("Вместо изображения указан каталог"); }
            if (problem.isEmpty()) { continue; }
            if (report.issues.size() >= limits.issues) {
                fail(QObject::tr("Достигнут лимит результатов (%1).").arg(limits.issues)); break;
            }
            const int line = static_cast<int>(std::upper_bound(lineStarts.cbegin(), lineStarts.cend(), link.start)
                                              - lineStarts.cbegin());
            report.issues.append({path, link.start, link.length, line, link.url.toDisplayString(),
                                  target, problem, hash});
        }
        if (!report.complete) { break; }
    }
    return report;
}
} // namespace

QByteArray AttachmentCheck::sourceHash(const QString& text)
{
    return QCryptographicHash::hash(text.toUtf8(), QCryptographicHash::Sha256);
}

AttachmentCheck::Report AttachmentCheck::document(const DocumentSession& document, const Limits& limits)
{
    if (document.filePath().isEmpty()) {
        return {{}, 0, false, QObject::tr("Сначала сохраните документ: для относительных ссылок нужен его каталог.")};
    }
    return inspect({document.filePath()}, &document, limits);
}

AttachmentCheck::Report AttachmentCheck::project(const QString& root, const DocumentSession* active,
                                                 const Limits& limits)
{
    const QFileInfo info(root);
    if (root.isEmpty() || !info.isDir() || !info.isReadable()) {
        return {{}, 0, false, QObject::tr("Каталог проекта недоступен.")};
    }
    const QString canonical = info.canonicalFilePath();
    if (canonical.isEmpty()) { return {{}, 0, false, QObject::tr("Каталог проекта исчез во время проверки.")}; }
    const auto scanned = WorkspaceModel::scan(canonical);
    QStringList paths;
    const auto visit = [&](auto&& self, const WorkspaceNode* node) -> void {
        // One overflow item is sufficient to mark the report incomplete.
        if (paths.size() > limits.files) { return; }
        if (!node->directory) { paths.append(QDir(canonical).filePath(node->relativePath)); }
        for (const auto& child : node->children) { self(self, child.get()); }
    };
    visit(visit, scanned.root.get());
    auto report = inspect(paths, active, limits);
    if (!scanned.warnings.isEmpty()) {
        report.complete = false;
        report.error += (report.error.isEmpty() ? QString() : QStringLiteral("\n"))
            + scanned.warnings.join(QLatin1Char('\n'));
    }
    return report;
}
