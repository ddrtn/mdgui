#include "document_manager.h"
#include "document_file_monitor.h"
#include "document_recovery.h"
#include "document_session.h"

#include <QTextDocument>

OpenDocument::OpenDocument(const QString& directory, int index, QObject* parent)
    : QObject(parent), session(new DocumentSession(this)),
      recovery(new DocumentRecovery(session, directory, this)),
      monitor(new DocumentFileMonitor(session, this)), number(index)
{
}

DocumentManager::DocumentManager(const QString& directory, QObject* parent)
    : QObject(parent), m_recoveryDirectory(directory)
{
    m_active = make();
}
const QList<OpenDocument*>& DocumentManager::documents() const { return m_documents; }
OpenDocument* DocumentManager::active() const { return m_active; }
OpenDocument* DocumentManager::make()
{
    auto* entry = new OpenDocument(m_recoveryDirectory, m_nextNumber++, this);
    m_documents.append(entry);
    connect(entry->session->document(), &QTextDocument::modificationChanged, this,
        [this] { emit documentsChanged(); });
    connect(entry->session->document(), &QTextDocument::contentsChanged, this,
        [this] { emit sourceChanged(); });
    connect(entry->session, &DocumentSession::filePathChanged, this, [this, entry] {
        emit documentsChanged(); emit sourceChanged();
        if (entry == m_active) { emit activePathChanged(); }
    });
    connect(entry->recovery, &DocumentRecovery::warning, this, &DocumentManager::warning);
    return entry;
}
bool DocumentManager::reusable() const
{
    return m_active->session->filePath().isEmpty() && m_active->session->document()->isEmpty()
        && !m_active->session->isModified() && !m_active->session->document()->isUndoAvailable()
        && !m_active->session->document()->isRedoAvailable();
}
OpenDocument* DocumentManager::create()
{
    if (reusable()) { return m_active; }
    auto* entry = make(); activate(entry); emit documentsChanged(); return entry;
}
OpenDocument* DocumentManager::find(const QString& path) const
{
    if (path.isEmpty()) { return nullptr; }
    const auto normalized = DocumentSession::normalizedPath(path);
    for (auto* entry : m_documents) {
        if (entry->session->filePath() == normalized) { return entry; }
    }
    return nullptr;
}
bool DocumentManager::open(const QString& path, QString* error)
{
    if (auto* existing = find(path)) { activate(existing); return true; }
    if (reusable()) { return m_active->session->openFile(path, error); }
    auto* entry = make();
    if (!entry->session->openFile(path, error)) {
        m_documents.removeOne(entry); delete entry; emit documentsChanged(); return false;
    }
    activate(entry); emit documentsChanged(); return true;
}
void DocumentManager::activate(OpenDocument* entry)
{
    if (entry == m_active || !m_documents.contains(entry)) { return; }
    emit aboutToActivate(m_active, entry);
    m_active = entry;
    emit activeChanged();
}
bool DocumentManager::remove(OpenDocument* entry, QString* error)
{
    if (!m_documents.contains(entry) || !entry->recovery->discard(error)) { return false; }
    if (m_documents.size() == 1) {
        entry->view = {}; entry->session->newDocument();
        emit documentsChanged(); emit sourceChanged(); return true;
    }
    const auto index = m_documents.indexOf(entry);
    m_documents.removeAt(index);
    if (m_documents.isEmpty()) { make(); }
    if (entry == m_active) { activate(m_documents[qMin(index, m_documents.size() - 1)]); }
    entry->deleteLater(); emit documentsChanged(); emit sourceChanged(); return true;
}
QMap<QString, QString> DocumentManager::sources() const
{
    QMap<QString, QString> result;
    for (auto* entry : m_documents) {
        if (!entry->session->filePath().isEmpty()) {
            result.insert(entry->session->filePath(), entry->session->sourceText());
        }
    }
    return result;
}
