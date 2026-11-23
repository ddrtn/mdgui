#pragma once

#include <QMap>
#include <QObject>

class DocumentSession;
class DocumentRecovery;
class DocumentFileMonitor;

class OpenDocument : public QObject {
public:
    OpenDocument(const QString& recoveryDirectory, int number, QObject* parent);
    DocumentSession* session;
    DocumentRecovery* recovery;
    DocumentFileMonitor* monitor;
    const int number;
    struct View {
        int position = 0, anchor = 0;
        int editorVertical = 0, editorHorizontal = 0;
        int previewVertical = 0, previewHorizontal = 0;
        int previewPosition = 0, previewAnchor = 0;
    } view;
};

// Owns source documents and recovery independently from the shared GUI panes.
class DocumentManager : public QObject {
    Q_OBJECT
public:
    explicit DocumentManager(const QString& recoveryDirectory, QObject* parent = nullptr);
    const QList<OpenDocument*>& documents() const;
    OpenDocument* active() const;
    OpenDocument* find(const QString& path) const;
    OpenDocument* create();
    bool open(const QString& path, QString* error = nullptr);
    void activate(OpenDocument* document);
    // The caller confirms saving/discarding before removing a document.
    bool remove(OpenDocument* document, QString* error = nullptr);
    QMap<QString, QString> sources() const;
signals:
    void aboutToActivate(OpenDocument* previous, OpenDocument* next);
    void activeChanged();
    void documentsChanged();
    void sourceChanged();
    void activePathChanged();
    void warning(const QString& message);
private:
    OpenDocument* make();
    bool reusable() const;
    QString m_recoveryDirectory;
    QList<OpenDocument*> m_documents;
    OpenDocument* m_active = nullptr;
    int m_nextNumber = 1;
};
