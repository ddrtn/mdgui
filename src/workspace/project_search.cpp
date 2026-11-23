#include "project_search.h"
#include "document/document_session.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QObject>
#include <algorithm>

ProjectSearch::Report ProjectSearch::run(const Request& request, const ProjectFiles::Cancel& cancelled,
                                        const Progress& progress)
{
    Report report;
    const auto fail = [&](const QString& error) { report.complete = false; report.error = error; };
    const QString root = QFileInfo(request.root).canonicalFilePath();
    if (request.query.text.isEmpty() || request.root.isEmpty() || root.isEmpty() || !QFileInfo(root).isDir()) {
        fail(QObject::tr("Откройте проект и введите текст для поиска.")); return report;
    }
    qint64 total = 0;
    QString error;
    ProjectFiles::visit(root, [&](const QString& path) {
        if (report.checkedFiles >= request.limits.files || !ProjectFiles::safePath(root, QDir(root).relativeFilePath(path))) {
            fail(QObject::tr("Достигнут лимит документов или путь изменился.")); return false;
        }
        QString text;
        qint64 bytes = 0;
        if (request.openSources.contains(path)) { text = request.openSources.value(path); bytes = text.toUtf8().size(); }
        else if (path == request.activePath) { text = request.activeText; bytes = text.toUtf8().size(); }
        else {
            const QFileInfo info(path);
            bytes = info.size();
            if (!info.isFile() || bytes > request.limits.bytesPerFile || total + bytes > request.limits.totalBytes) {
                fail(QObject::tr("Документ недоступен или превышен лимит размера: %1").arg(path)); return false;
            }
            DocumentSession document;
            if (!document.openFile(path, &report.error)) { report.complete = false; return false; }
            text = document.sourceText();
        }
        if (bytes > request.limits.bytesPerFile || total + bytes > request.limits.totalBytes) {
            fail(QObject::tr("Документ или несохранённый буфер превышает лимит поиска.")); return false;
        }
        total += bytes; ++report.checkedFiles;
        if (progress) { progress(path, report.checkedFiles); }
        const auto matches = TextSearch::all(text, request.query,
            request.limits.matches - static_cast<int>(report.matches.size()), cancelled);
        const auto hash = QCryptographicHash::hash(text.toUtf8(), QCryptographicHash::Sha256);
        QList<int> lines{0};
        for (qsizetype at = 0; (at = text.indexOf('\n', at)) >= 0;) { lines.append(static_cast<int>(++at)); }
        for (const auto& match : matches.items) {
            const int line = static_cast<int>(std::upper_bound(lines.cbegin(), lines.cend(), match.start) - lines.cbegin());
            const int lineStart = lines[line - 1];
            const int lineEnd = line < lines.size() ? lines[line] - 1 : static_cast<int>(text.size());
            int start = qMax(lineStart, match.start - 60), end = qMin(lineEnd, start + 200);
            if (start > 0 && text[start].isLowSurrogate()) { --start; }
            if (end < text.size() && end > start && text[end - 1].isHighSurrogate()) { ++end; }
            const QString context = (start > lineStart ? QString(QChar(0x2026)) : QString())
                + text.mid(start, end - start) + (end < lineEnd ? QString(QChar(0x2026)) : QString());
            report.matches.append({path, match.start, match.length, line, match.start - lineStart + 1, context, hash});
        }
        if (!matches.complete) {
            report.cancelled = matches.cancelled;
            fail(matches.cancelled ? QObject::tr("Поиск отменён.") : QObject::tr("Достигнут лимит совпадений."));
            return false;
        }
        return true;
    }, cancelled, &error);
    if (!error.isEmpty()) { fail(error); }
    if (cancelled && cancelled()) { report.cancelled = true; fail(QObject::tr("Поиск отменён.")); }
    return report;
}
