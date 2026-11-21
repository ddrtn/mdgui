#include "document_recovery.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QRegularExpression>
#include <QSaveFile>
#include <QScopedValueRollback>
#include <QTextDocument>
#include <QUuid>
#include <algorithm>

namespace {
constexpr qint64 maximumRecordBytes = 64 * 1024 * 1024;

bool validId(const QString& id)
{
    static const QRegularExpression pattern(QStringLiteral(
        "^[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}$"));
    return pattern.match(id).hasMatch();
}

bool fail(QString* error, const QString& message)
{
    if (error) {
        *error = message;
    }
    return false;
}
} // namespace

DocumentRecovery::DocumentRecovery(DocumentSession* session, const QString& directory,
                                   QObject* parent)
    : QObject(parent), m_session(session), m_directory(directory),
      m_id(QUuid::createUuid().toString(QUuid::WithoutBraces))
{
    m_timer.setInterval(5000);
    m_timer.setSingleShot(true);
    connect(&m_timer, &QTimer::timeout, this, [this] {
        QString error;
        if (!checkpoint(&error)) {
            if (error != m_lastError) {
                emit warning(error);
                m_lastError = error;
            }
            if (m_session->isModified()) {
                m_timer.start();
            }
        } else {
            m_lastError.clear();
        }
    });
    connect(session->document(), &QTextDocument::contentsChanged, this,
            &DocumentRecovery::schedule);
    connect(session->document(), &QTextDocument::modificationChanged, this, [this](bool modified) {
        if (modified) {
            schedule();
        } else if (!m_restoring) {
            QString error;
            if (!discard(&error)) {
                emit warning(error);
            }
        }
    });
    connect(session, &DocumentSession::aboutToReplace, this, [this] {
        if (!m_restoring) {
            QString error;
            if (!discard(&error)) {
                emit warning(error);
            }
        }
    });
    connect(session, &DocumentSession::filePathChanged, this, &DocumentRecovery::schedule);
    schedule();
}

DocumentRecovery::~DocumentRecovery() = default;

QString DocumentRecovery::recordPath(const QString& id) const
{
    return QDir(m_directory).filePath(id + QStringLiteral(".json"));
}

std::unique_ptr<QLockFile> DocumentRecovery::acquire(const QString& id) const
{
    if (!validId(id)) {
        return {};
    }
    auto lock = std::make_unique<QLockFile>(QDir(m_directory).filePath(id + QStringLiteral(".lock")));
    // A long-running editor is not stale. QLockFile still detects dead local PIDs.
    lock->setStaleLockTime(0);
    return lock->tryLock(0) ? std::move(lock) : nullptr;
}

bool DocumentRecovery::ensureStorage(QString* error)
{
    if (m_lock) {
        return true;
    }
    const bool existed = QFileInfo::exists(m_directory);
    if (m_directory.isEmpty() || !QDir().mkpath(m_directory)) {
        return fail(error, tr("Не удалось создать каталог черновиков: %1").arg(m_directory));
    }
    if (!existed && !QFile::setPermissions(m_directory, QFile::ReadOwner | QFile::WriteOwner
                                                          | QFile::ExeOwner)) {
        return fail(error, tr("Не удалось ограничить доступ к каталогу черновиков: %1")
                               .arg(m_directory));
    }
    m_lock = acquire(m_id);
    if (!m_lock) {
        return fail(error, tr("Не удалось заблокировать черновик: %1").arg(m_directory));
    }
    return true;
}

void DocumentRecovery::schedule()
{
    // Do not restart on every keystroke: continuous typing must also checkpoint.
    if (!m_restoring && m_session->isModified() && !m_timer.isActive()) {
        m_timer.start();
    }
}

void DocumentRecovery::setCursorPosition(int position)
{
    m_cursorPosition = std::max(0, position);
}

bool DocumentRecovery::checkpoint(QString* error)
{
    m_timer.stop();
    if (!m_session->isModified()) {
        return discard(error);
    }
    if (!ensureStorage(error)) {
        return false;
    }
    const auto snapshot = m_session->snapshot();
    if (!DocumentSession::validateSnapshot(snapshot, error)) {
        return false;
    }
    const QJsonObject object{
        {QStringLiteral("version"), 1},
        {QStringLiteral("savedAt"), QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
        {QStringLiteral("filePath"), snapshot.filePath},
        {QStringLiteral("text"), snapshot.text},
        {QStringLiteral("originalBytes"), QString::fromLatin1(snapshot.originalBytes.toBase64())},
        {QStringLiteral("lineEnding"), snapshot.lineEnding},
        {QStringLiteral("hasBom"), snapshot.hasBom},
        {QStringLiteral("cursorPosition"), m_cursorPosition}};
    const QByteArray bytes = QJsonDocument(object).toJson(QJsonDocument::Compact);
    if (bytes.size() > maximumRecordBytes) {
        return fail(error, tr("Черновик превышает ограничение 64 МиБ; исходный файл не изменён."));
    }
    QSaveFile file(recordPath(m_id));
    if (!file.open(QIODevice::WriteOnly)
        || !file.setPermissions(QFile::ReadOwner | QFile::WriteOwner)
        || file.write(bytes) != bytes.size() || !file.commit()) {
        return fail(error, tr("Не удалось сохранить черновик: %1 — %2")
                               .arg(file.fileName(), file.errorString()));
    }
    return true;
}

bool DocumentRecovery::discard(QString* error)
{
    m_timer.stop();
    // Never remove a record without our session's lock.
    if (m_lock && QFileInfo::exists(recordPath(m_id)) && !QFile::remove(recordPath(m_id))) {
        return fail(error, tr("Не удалось удалить черновик: %1").arg(recordPath(m_id)));
    }
    m_lastError.clear();
    return true;
}

bool DocumentRecovery::retainCheckpoint(QString* error)
{
    if (!m_session->isModified()) { return true; }
    if (!checkpoint(error)) { return false; }
    m_lock.reset();
    m_id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    schedule();
    return true;
}

bool DocumentRecovery::readEntry(const QString& id, Entry* entry,
                                 DocumentSession::Snapshot* restoredSnapshot, QString* error) const
{
    if (!validId(id)) {
        return fail(error, tr("Недопустимый идентификатор черновика."));
    }
    QFile file(recordPath(id));
    if (!file.open(QIODevice::ReadOnly) || file.size() > maximumRecordBytes) {
        return fail(error, tr("Не удалось прочитать черновик: %1").arg(file.fileName()));
    }
    const QByteArray bytes = file.read(maximumRecordBytes + 1);
    QJsonParseError parseError;
    const auto document = QJsonDocument::fromJson(bytes, &parseError);
    const auto object = document.object();
    const auto decoded = QByteArray::fromBase64Encoding(
        object.value(QStringLiteral("originalBytes")).toString().toLatin1(),
        QByteArray::AbortOnBase64DecodingErrors);
    const auto savedAt = QDateTime::fromString(object.value(QStringLiteral("savedAt")).toString(),
                                             Qt::ISODateWithMs);
    if (file.error() != QFileDevice::NoError || bytes.size() > maximumRecordBytes
        || parseError.error != QJsonParseError::NoError || !document.isObject()
        || object.value(QStringLiteral("version")) != QJsonValue(1)
        || !object.value(QStringLiteral("filePath")).isString()
        || !object.value(QStringLiteral("text")).isString()
        || !object.value(QStringLiteral("originalBytes")).isString()
        || !object.value(QStringLiteral("lineEnding")).isString()
        || !object.value(QStringLiteral("hasBom")).isBool()
        || object.value(QStringLiteral("cursorPosition")).toInt(-1) < 0
        || !savedAt.isValid() || !decoded) {
        return fail(error, tr("Повреждён черновик или неизвестна его версия: %1")
                               .arg(file.fileName()));
    }
    DocumentSession::Snapshot snapshot{object.value(QStringLiteral("filePath")).toString(),
        object.value(QStringLiteral("text")).toString(), decoded.decoded,
        object.value(QStringLiteral("lineEnding")).toString(),
        object.value(QStringLiteral("hasBom")).toBool()};
    if (!DocumentSession::validateSnapshot(snapshot)) {
        return fail(error, tr("Черновик содержит недопустимые данные документа: %1")
                               .arg(file.fileName()));
    }
    *entry = {id, snapshot.filePath, savedAt,
              object.value(QStringLiteral("cursorPosition")).toInt()};
    if (restoredSnapshot) {
        *restoredSnapshot = std::move(snapshot);
    }
    return true;
}

QList<DocumentRecovery::Entry> DocumentRecovery::pendingEntries(QStringList* warnings) const
{
    QList<Entry> entries;
    const QFileInfo directory(m_directory);
    if (m_directory.isEmpty()
        || (directory.exists()
            && (!directory.isDir() || !directory.isReadable() || !directory.isWritable()))) {
        if (warnings) {
            warnings->append(tr("Каталог черновиков недоступен: %1").arg(m_directory));
        }
        return entries;
    }
    const auto names = QDir(m_directory).entryList({QStringLiteral("*.json")}, QDir::Files);
    for (const auto& name : names) {
        const QString id = QFileInfo(name).completeBaseName();
        if (id == m_id || !validId(id)) {
            continue;
        }
        auto lock = acquire(id);
        if (!lock) {
            continue;
        }
        Entry entry;
        QString error;
        if (readEntry(id, &entry, nullptr, &error)) {
            entries.append(entry);
        } else if (warnings) {
            warnings->append(error);
        }
    }
    std::sort(entries.begin(), entries.end(), [](const Entry& left, const Entry& right) {
        return left.savedAt > right.savedAt;
    });
    return entries;
}

bool DocumentRecovery::restore(const QString& id, int* cursorPosition, QString* error)
{
    auto lock = acquire(id);
    if (!lock || id == m_id) {
        return fail(error, tr("Черновик используется другим экземпляром или недоступен."));
    }
    Entry entry;
    DocumentSession::Snapshot snapshot;
    if (!readEntry(id, &entry, &snapshot, error)) {
        return false;
    }
    // Claim the existing record before changing the session. A second instance
    // cannot restore it, and a failure leaves the original checkpoint intact.
    if (!discard(error)) {
        return false;
    }
    QScopedValueRollback<bool> restoring(m_restoring, true);
    if (!m_session->restoreSnapshot(snapshot, error)) {
        return false;
    }
    m_lock = std::move(lock);
    m_id = id;
    m_cursorPosition = entry.cursorPosition;
    if (cursorPosition) {
        *cursorPosition = entry.cursorPosition;
    }
    return true;
}

bool DocumentRecovery::removePending(const QString& id, QString* error)
{
    auto lock = acquire(id);
    if (!lock || id == m_id) {
        return fail(error, tr("Черновик используется другим экземпляром или недоступен."));
    }
    if (!QFile::remove(recordPath(id))) {
        return fail(error, tr("Не удалось удалить черновик: %1").arg(recordPath(id)));
    }
    return true;
}
