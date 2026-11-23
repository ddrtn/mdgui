#include "workspace_links.h"
#include "workspace_controller.h"
#include "workspace_model.h"
#include "document/document_session.h"
#include "document/document_links.h"

#include <QDir>
#include <QFileInfo>
#include <QObject>

WorkspaceLinks::Report WorkspaceLinks::inspectMove(const WorkspaceController& workspace,
    const QString& source, const QString& target, const DocumentSession* active,
    const QMap<QString, QString>& openSources)
{
    Report report;
    const QDir root(workspace.rootPath());
    if (!workspace.safePath(source) || !workspace.safePath(target)) {
        report.error = QObject::tr("Небезопасный путь операции."); return report;
    }
    const QString from = root.filePath(source), to = root.filePath(target);
    const auto relocated = [&](const QString& path) {
        return path == from || path.startsWith(from + '/') ? to + path.mid(from.size()) : path;
    };
    qint64 total = 0;
    int count = 0;
    const auto inspect = [&](auto&& self, const QModelIndex& parent) -> void {
        auto* model = workspace.model();
        for (int row = 0; row < model->rowCount(parent) && report.error.isEmpty(); ++row) {
            const auto index = model->index(row, 0, parent);
            if (model->isDirectory(index)) { self(self, index); continue; }
            const QString path = model->absolutePath(index);
            if (!workspace.safePath(model->relativePath(index))) {
                report.error = QObject::tr("Путь изменился во время проверки: %1").arg(path); return;
            }
            if (++count > 2000 || QFileInfo(path).size() > 4 * 1024 * 1024
                || (total += QFileInfo(path).size()) > 16 * 1024 * 1024) {
                report.error = QObject::tr("Проверка ограничена 2000 документами, 4 МиБ на файл и 16 МиБ суммарно.");
                return;
            }
            QString text;
            if (openSources.contains(path)) { text = openSources.value(path); }
            else if (active && active->filePath() == path) { text = active->sourceText(); }
            else {
                DocumentSession document;
                if (!document.openFile(path, &report.error)) { return; }
                text = document.sourceText();
            }
            if (text.size() > 4 * 1024 * 1024) {
                report.error = QObject::tr("Буфер документа превышает лимит проверки: %1").arg(path);
                return;
            }
            const QDir oldDirectory(QFileInfo(path).absolutePath());
            const QDir newDirectory(QFileInfo(relocated(path)).absolutePath());
            for (const auto& link : DocumentLinks::relativeLinks(text)) {
                const QString before = QDir::cleanPath(oldDirectory.absoluteFilePath(link.url.path()));
                const QString expected = relocated(before);
                const QString after = QDir::cleanPath(newDirectory.absoluteFilePath(link.url.path()));
                if (expected == after) { continue; }
                ++report.affected;
                if (report.examples.size() < 100) {
                    report.examples.append(QObject::tr("%1: %2 → %3")
                        .arg(root.relativeFilePath(path), link.url.toDisplayString(),
                             DocumentLinks::encoded(link.url, newDirectory.relativeFilePath(expected))));
                }
            }
        }
    };
    inspect(inspect, {});
    return report;
}
