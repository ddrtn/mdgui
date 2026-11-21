#pragma once

#include "document_session.h"
#include <QFileSystemWatcher>
#include <QTimer>

class DocumentFileMonitor : public QObject {
    Q_OBJECT
public:
    explicit DocumentFileMonitor(DocumentSession* session, QObject* parent = nullptr);
    DocumentSession::ExternalStatus status() const;
    void checkNow();

signals:
    void changed();

private:
    void watch();
    DocumentSession* m_session;
    QFileSystemWatcher m_watcher;
    QTimer m_timer;
    DocumentSession::ExternalStatus m_status;
};
