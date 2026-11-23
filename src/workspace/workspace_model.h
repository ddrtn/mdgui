#pragma once

#include <QAbstractItemModel>
#include <QIcon>
#include <QMap>
#include <QStringList>
#include <memory>
#include <vector>

struct WorkspaceNode {
    QString name;
    QString relativePath;
    bool directory = false;
    quint64 device = 0;
    quint64 inode = 0;
    WorkspaceNode* parent = nullptr;
    std::vector<std::unique_ptr<WorkspaceNode>> children;
};

struct WorkspaceScan {
    std::unique_ptr<WorkspaceNode> root;
    QStringList watchDirectories;
    QStringList warnings;
};

class WorkspaceModel : public QAbstractItemModel {
    Q_OBJECT

public:
    explicit WorkspaceModel(QObject* parent = nullptr);
    QModelIndex index(int row, int column, const QModelIndex& parent = {}) const override;
    QModelIndex parent(const QModelIndex& child) const override;
    int rowCount(const QModelIndex& parent = {}) const override;
    int columnCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    Qt::ItemFlags flags(const QModelIndex& index) const override;
    QStringList mimeTypes() const override;
    QMimeData* mimeData(const QModelIndexList& indexes) const override;
    bool canDropMimeData(const QMimeData* data, Qt::DropAction action, int row, int column,
                         const QModelIndex& parent) const override;
    bool dropMimeData(const QMimeData* data, Qt::DropAction action, int row, int column,
                      const QModelIndex& parent) override;
    Qt::DropActions supportedDropActions() const override;
    Qt::DropActions supportedDragActions() const override;
    bool moveRows(const QModelIndex& sourceParent, int sourceRow, int count,
                  const QModelIndex& destinationParent, int destinationChild) override;

    static WorkspaceScan scan(const QString& rootPath, const QStringList& visibleDirectories = {});
    void replaceTree(const QString& rootPath, std::unique_ptr<WorkspaceNode> root,
                     const QMap<QString, QStringList>& order);
    QString rootPath() const;
    QString relativePath(const QModelIndex& index) const;
    QString absolutePath(const QModelIndex& index) const;
    bool isDirectory(const QModelIndex& index) const;
    QModelIndex indexForPath(const QString& relativePath) const;
    QMap<QString, QStringList> order() const;
    QMap<QString, QString> identities() const;
    void setActiveDocument(const QString& relativePath);
    bool moveSibling(const QModelIndex& index, int direction);

signals:
    void orderChanged();

private:
    WorkspaceNode* node(const QModelIndex& index) const;
    QModelIndex indexForNode(const WorkspaceNode* node) const;
    QModelIndex draggedIndex(const QMimeData* data) const;
    void rebuildIndex(WorkspaceNode* parent);
    std::unique_ptr<WorkspaceNode> m_root;
    QMap<QString, WorkspaceNode*> m_nodes;
    QString m_rootPath;
    QString m_dragToken;
    QString m_activeDocument;
    QIcon m_directoryIcon;
    QIcon m_fileIcon;
};
