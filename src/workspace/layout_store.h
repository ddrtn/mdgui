#pragma once

#include <QByteArray>
#include <QMap>
#include <QStringList>

struct WorkspaceLayout {
    QMap<QString, QStringList> order;
    QStringList expanded;
    QString selected;
    QString activeDocument;
};

class LayoutStore {
public:
    explicit LayoutStore(QString localStorageRoot = {});
    void load(const QString& workspaceRoot, WorkspaceLayout* layout, QString* warning = nullptr);
    bool save(const WorkspaceLayout& layout, QString* error = nullptr);
    QString storagePath() const;
    bool isLocalStorage() const;
    static bool isSafeRelativePath(const QString& path, bool allowRoot = false);

private:
    bool read(const QString& path, WorkspaceLayout* layout, QString* warning);
    bool write(const QString& path, const WorkspaceLayout& layout, QString* error);
    QString m_localStorageRoot;
    QString m_workspaceRoot;
    QString m_primaryPath;
    QString m_localPath;
    QString m_storagePath;
    QByteArray m_expectedBytes;
    bool m_expectedExists = false;
    bool m_protectPrimary = false;
};
