#include "document_file_monitor.h"

#include <QDir>
#include <QFileInfo>
#include <QTextDocument>

DocumentFileMonitor::DocumentFileMonitor(DocumentSession* session, QObject* parent)
    : QObject(parent), m_session(session)
{
    m_timer.setSingleShot(true);
    m_timer.setInterval(200);
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, [this] { m_timer.start(); });
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, [this] { m_timer.start(); });
    connect(&m_timer, &QTimer::timeout, this, &DocumentFileMonitor::checkNow);
    connect(session, &DocumentSession::filePathChanged, this, &DocumentFileMonitor::checkNow);
    checkNow();
}

DocumentSession::ExternalStatus DocumentFileMonitor::status() const { return m_status; }

void DocumentFileMonitor::watch()
{
    QStringList wanted;
    const QString path = m_session->filePath();
    if (!path.isEmpty()) {
        if (QFileInfo::exists(path)) { wanted.append(path); }
        QDir parent(QFileInfo(path).absolutePath());
        while (!parent.exists()) {
            const QDir next(QFileInfo(parent.absolutePath()).absolutePath());
            if (next.absolutePath() == parent.absolutePath()) { break; }
            parent = next;
        }
        if (parent.exists()) { wanted.append(parent.absolutePath()); }
    }
    const auto current = m_watcher.files() + m_watcher.directories();
    for (const auto& pathToRemove : current) {
        if (!wanted.contains(pathToRemove)) { m_watcher.removePath(pathToRemove); }
    }
    for (const auto& pathToAdd : wanted) {
        if (!current.contains(pathToAdd)) { m_watcher.addPath(pathToAdd); }
    }
}

void DocumentFileMonitor::checkNow()
{
    m_timer.stop();
    watch(); // Atomic replacement removes the file watch; always re-arm it.
    const auto current = m_session->externalStatus();
    if (current.state == DocumentSession::ExternalState::Missing) {
        // The editor may now hold the only remaining copy, even without local edits.
        m_session->document()->setModified(true);
    }
    if (current.state != m_status.state || current.fingerprint != m_status.fingerprint
        || current.error != m_status.error) {
        m_status = current;
        emit changed();
    }
}
