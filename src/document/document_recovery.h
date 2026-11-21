#pragma once

#include "document_session.h"

#include <QDateTime>
#include <QList>
#include <QObject>
#include <QTimer>
#include <memory>

class QLockFile;

// One locked record per live session. Destruction intentionally preserves the
// last checkpoint; only successful saving or an accepted close discards it.
class DocumentRecovery : public QObject {
    Q_OBJECT

public:
    struct Entry {
        QString id;
        QString filePath;
        QDateTime savedAt;
        int cursorPosition = 0;
    };

    explicit DocumentRecovery(DocumentSession* session, const QString& directory,
                              QObject* parent = nullptr);
    ~DocumentRecovery() override;
    QList<Entry> pendingEntries(QStringList* warnings = nullptr) const;
    bool restore(const QString& id, int* cursorPosition = nullptr, QString* error = nullptr);
    bool removePending(const QString& id, QString* error = nullptr);
    bool checkpoint(QString* error = nullptr);
    bool discard(QString* error = nullptr);
    // Keep an immutable, unlocked checkpoint before explicitly reloading from disk.
    bool retainCheckpoint(QString* error = nullptr);
    void setCursorPosition(int position);

signals:
    void warning(const QString& message);

private:
    void schedule();
    bool ensureStorage(QString* error);
    bool readEntry(const QString& id, Entry* entry, DocumentSession::Snapshot* snapshot,
                   QString* error) const;
    std::unique_ptr<QLockFile> acquire(const QString& id) const;
    QString recordPath(const QString& id) const;

    DocumentSession* m_session;
    QString m_directory;
    QString m_id;
    std::unique_ptr<QLockFile> m_lock;
    QTimer m_timer;
    int m_cursorPosition = 0;
    bool m_restoring = false;
    QString m_lastError;
};
