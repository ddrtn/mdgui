#include "document_session.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QPlainTextDocumentLayout>
#include <QSaveFile>
#include <QStringDecoder>
#include <QTextDocument>
#include <QTextCursor>
#include <algorithm>

namespace {
void setError(QString* error, const QString& message)
{
    if (error) {
        *error = message;
    }
}

QByteArray hash(const QByteArray& bytes)
{
    return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
}

} // namespace

QString DocumentSession::normalizedPath(const QString& path)
{
    if (path.isEmpty()) { return {}; }
    const QFileInfo info(path);
    const QString canonical = info.canonicalFilePath();
    if (!canonical.isEmpty()) { return canonical; }
    const QString parent = info.dir().canonicalPath();
    return parent.isEmpty() ? info.absoluteFilePath() : QDir(parent).filePath(info.fileName());
}

DocumentSession::DocumentSession(QObject* parent)
    : QObject(parent), m_document(new QTextDocument(this))
{
    m_document->setDocumentLayout(new QPlainTextDocumentLayout(m_document));
}

QTextDocument* DocumentSession::document() const { return m_document; }
QString DocumentSession::filePath() const { return m_filePath; }
bool DocumentSession::isModified() const { return m_document->isModified(); }

QString DocumentSession::sourceText() const
{
    // toPlainText() replaces non-breaking spaces. Keep them in Markdown source.
    QString text = m_document->toRawText();
    text.replace(QChar::ParagraphSeparator, QLatin1Char('\n'));
    return text;
}

QString DocumentSession::encodingDescription() const
{
    return QStringLiteral("UTF-8%1 · %2")
        .arg(m_hasBom ? QStringLiteral(" BOM") : QString(),
             m_lineEnding == QStringLiteral("\r\n") ? QStringLiteral("CRLF")
             : m_lineEnding == QStringLiteral("\r") ? QStringLiteral("CR")
                                                    : QStringLiteral("LF"));
}

void DocumentSession::newDocument()
{
    emit aboutToReplace();
    m_filePath.clear();
    m_diskHash.clear();
    m_originalBytes.clear();
    m_originalText.clear();
    m_lineEnding = QStringLiteral("\n");
    m_hasBom = false;
    m_document->setPlainText({});
    m_document->setModified(false);
    emit filePathChanged(m_filePath);
}

bool DocumentSession::openFile(const QString& path, QString* error)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        setError(error, tr("Не удалось открыть файл: %1").arg(file.errorString()));
        return false;
    }
    const QByteArray bytes = file.readAll();
    if (file.error() != QFileDevice::NoError) {
        setError(error, tr("Не удалось прочитать файл: %1").arg(file.errorString()));
        return false;
    }
    const bool hasBom = bytes.startsWith(QByteArray::fromHex("efbbbf"));
    const QByteArray payload = hasBom ? bytes.mid(3) : bytes;
    QStringDecoder decoder(QStringDecoder::Utf8, QStringConverter::Flag::Stateless);
    QString text = decoder.decode(payload);
    if (decoder.hasError() || text.contains(QChar::Null)) {
        setError(error, tr("Файл должен содержать текст в UTF-8. Текущий документ сохранён в редакторе."));
        return false;
    }
    QString lineEnding = QStringLiteral("\n");
    const qsizetype firstCr = text.indexOf(QLatin1Char('\r'));
    const qsizetype firstLf = text.indexOf(QLatin1Char('\n'));
    if (firstCr >= 0 && (firstLf < 0 || firstCr < firstLf)) {
        lineEnding = text.mid(firstCr, 2) == QStringLiteral("\r\n")
                         ? QStringLiteral("\r\n") : QStringLiteral("\r");
    }
    text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    text.replace(QLatin1Char('\r'), QLatin1Char('\n'));

    // Only replace the active session after every validation has succeeded.
    emit aboutToReplace();
    m_filePath = normalizedPath(path);
    m_lineEnding = lineEnding;
    m_hasBom = hasBom;
    m_diskHash = hash(bytes);
    m_originalBytes = bytes;
    m_document->setPlainText(text);
    m_originalText = sourceText();
    m_document->setModified(false);
    emit filePathChanged(m_filePath);
    return true;
}

DocumentSession::Snapshot DocumentSession::snapshot() const
{
    return {m_filePath, sourceText(), m_originalBytes, m_lineEnding, m_hasBom};
}

bool DocumentSession::validateSnapshot(const Snapshot& snapshot, QString* error)
{
    const bool hasBom = snapshot.originalBytes.startsWith(QByteArray::fromHex("efbbbf"));
    const QByteArray payload = hasBom ? snapshot.originalBytes.mid(3) : snapshot.originalBytes;
    QStringDecoder decoder(QStringDecoder::Utf8, QStringConverter::Flag::Stateless);
    const QString original = decoder.decode(payload);
    if (decoder.hasError() || original.contains(QChar::Null) || snapshot.text.contains(QChar::Null)
        || hasBom != snapshot.hasBom
        || (snapshot.lineEnding != QStringLiteral("\n")
            && snapshot.lineEnding != QStringLiteral("\r\n")
            && snapshot.lineEnding != QStringLiteral("\r"))
        || (!snapshot.filePath.isEmpty() && !QDir::isAbsolutePath(snapshot.filePath))
        || (snapshot.filePath.isEmpty() && !snapshot.originalBytes.isEmpty())) {
        setError(error, tr("Черновик содержит недопустимые данные документа."));
        return false;
    }
    return true;
}

bool DocumentSession::restoreSnapshot(const Snapshot& snapshot, QString* error)
{
    if (!validateSnapshot(snapshot, error)) {
        return false;
    }
    emit aboutToReplace();
    m_filePath = snapshot.filePath;
    m_originalBytes = snapshot.originalBytes;
    m_diskHash = hash(m_originalBytes);
    m_lineEnding = snapshot.lineEnding;
    m_hasBom = snapshot.hasBom;
    // Restore the original baseline, not the current disk contents: external edits
    // after the crash must still produce a conflict on saving the recovered text.
    const QByteArray payload = m_hasBom ? m_originalBytes.mid(3) : m_originalBytes;
    QStringDecoder decoder(QStringDecoder::Utf8, QStringConverter::Flag::Stateless);
    QString original = decoder.decode(payload);
    original.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    original.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    QTextDocument baseline;
    baseline.setPlainText(original);
    m_originalText = baseline.toRawText().replace(QChar::ParagraphSeparator, QLatin1Char('\n'));
    m_document->setPlainText(snapshot.text);
    m_document->setModified(true);
    emit filePathChanged(m_filePath);
    return true;
}

bool DocumentSession::relocateFile(const QString& path)
{
    if (m_filePath.isEmpty()) {
        return false;
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return false;
    }
    const QByteArray bytes = file.readAll();
    if (file.error() != QFileDevice::NoError || hash(bytes) != m_diskHash) {
        return false;
    }
    m_filePath = normalizedPath(path);
    emit filePathChanged(m_filePath);
    return true;
}

DocumentSession::SaveResult DocumentSession::saveFile(const QString& path,
                                                     bool overwriteExternal, QString* error,
                                                     const QList<SourceEdit>& edits)
{
    const QString target = path.isEmpty() ? m_filePath : normalizedPath(path);
    if (target.isEmpty()) {
        setError(error, tr("Выберите путь для сохранения документа."));
        return SaveResult::Error;
    }
    if (!overwriteExternal) {
        if (target == m_filePath) {
            QFile current(target);
            if (!current.open(QIODevice::ReadOnly)) {
                setError(error, tr("Файл исчез или стал недоступен после открытия."));
                return SaveResult::Conflict;
            }
            const QByteArray currentBytes = current.readAll();
            if (current.error() != QFileDevice::NoError || hash(currentBytes) != m_diskHash) {
                setError(error, tr("Файл изменён другой программой после открытия."));
                return SaveResult::Conflict;
            }
        } else if (QFileInfo::exists(target)) {
            setError(error, tr("Файл с таким именем уже существует."));
            return SaveResult::Conflict;
        }
    }

    QString source = sourceText();
    auto ordered = edits;
    std::sort(ordered.begin(), ordered.end(), [](const SourceEdit& a, const SourceEdit& b) {
        return a.start > b.start;
    });
    qsizetype limit = source.size();
    for (const auto& edit : ordered) {
        if (edit.start < 0 || edit.length < 0 || edit.start > limit
            || edit.length > limit - edit.start) {
            setError(error, tr("Не удалось применить изменения ссылок: неверные диапазоны."));
            return SaveResult::Error;
        }
        source.replace(edit.start, edit.length, edit.replacement);
        limit = edit.start;
    }
    QByteArray bytes;
    if (source == m_originalText) {
        bytes = m_originalBytes;
    } else {
        QString output = source;
        if (m_lineEnding != QStringLiteral("\n")) {
            output.replace(QStringLiteral("\n"), m_lineEnding);
        }
        bytes = output.toUtf8();
        if (m_hasBom) {
            bytes.prepend(QByteArray::fromHex("efbbbf"));
        }
    }
    QSaveFile file(target);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
        setError(error, tr("Не удалось сохранить файл: %1").arg(file.errorString()));
        return SaveResult::Error;
    }
    m_filePath = target;
    m_diskHash = hash(bytes);
    m_originalBytes = bytes;
    m_originalText = source;
    if (!ordered.isEmpty()) {
        // Only edit the live document after the atomic write succeeded. Keep
        // existing undo history and make all rewritten URLs one undo operation.
        QTextCursor cursor(m_document);
        cursor.beginEditBlock();
        for (const auto& edit : ordered) {
            cursor.setPosition(edit.start);
            cursor.setPosition(edit.start + edit.length, QTextCursor::KeepAnchor);
            cursor.insertText(edit.replacement);
        }
        cursor.endEditBlock();
    }
    m_document->setModified(false);
    emit filePathChanged(m_filePath);
    return SaveResult::Saved;
}

DocumentSession::ExternalStatus DocumentSession::externalStatus() const
{
    if (m_filePath.isEmpty()) { return {}; }
    if (!QFileInfo(m_filePath).isFile()) {
        return {ExternalState::Missing, {}, tr("Файл отсутствует или больше не является обычным файлом.")};
    }
    QFile file(m_filePath);
    if (!file.open(QIODevice::ReadOnly)) {
        return {QFileInfo::exists(m_filePath) ? ExternalState::Unreadable : ExternalState::Missing,
                {}, file.errorString()};
    }
    QCryptographicHash checksum(QCryptographicHash::Sha256);
    if (!checksum.addData(&file) || file.error() != QFileDevice::NoError) {
        return {ExternalState::Unreadable, {}, file.errorString()};
    }
    const auto fingerprint = checksum.result();
    return {fingerprint == m_diskHash ? ExternalState::Unchanged : ExternalState::Modified,
            fingerprint, {}};
}
