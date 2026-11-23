#pragma once

#include "layout_store.h"

#include <QFileSystemWatcher>
#include <QObject>
#include <QTimer>

class WorkspaceModel;

class WorkspaceController : public QObject {
    Q_OBJECT

public:
    explicit WorkspaceController(QObject* parent = nullptr, const QString& localStorageRoot = {});
    WorkspaceModel* model() const;
    bool openDirectory(const QString& path, QString* error = nullptr);
    bool closeDirectory(QString* error = nullptr);
    void refresh();
    bool flush(QString* error = nullptr);
    QString rootPath() const;
    QString storagePath() const;
    const WorkspaceLayout& layout() const;
    QString relativePathForFile(const QString& absolutePath) const;
    void setExpanded(const QString& relativePath, bool expanded);
    void setSelected(const QString& relativePath);
    void setActiveDocument(const QString& absolutePath);
    bool createEntry(const QString& parent, const QString& name, bool directory,
                     QString* error = nullptr);
    bool moveEntry(const QString& source, const QString& target, QString* error = nullptr);
    bool safePath(const QString& relative, bool allowRoot = false) const;

signals:
    void treeAboutToChange();
    void treeChanged();
    void warning(const QString& message);
    void activeDocumentRenamed(const QString& oldPath, const QString& newPath);
    void layoutSaved(const QString& path);

private:
    void scheduleSave();
    void watchDirectories(const QStringList& paths);
    void reconcile();
    WorkspaceModel* m_model;
    LayoutStore m_store;
    WorkspaceLayout m_layout;
    QString m_rootPath;
    QFileSystemWatcher m_watcher;
    QTimer m_refreshTimer;
    QTimer m_saveTimer;
    bool m_dirty = false;
};
