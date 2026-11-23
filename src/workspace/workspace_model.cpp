#include "workspace_model.h"
#include "layout_store.h"

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMimeData>
#include <QSet>
#include <QStyle>
#include <QUuid>
#include <algorithm>
#include <functional>
#include <limits>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#else
#include <sys/stat.h>
#endif

namespace {
constexpr auto mimeType = "application/x-mdgui-sibling";

void readIdentity(WorkspaceNode* node, const QString& path)
{
#ifdef Q_OS_WIN
    QString native = QDir::toNativeSeparators(QFileInfo(path).absoluteFilePath());
    if (!native.startsWith(QStringLiteral("\\\\?\\"))) {
        native = native.startsWith(QStringLiteral("\\\\"))
            ? QStringLiteral("\\\\?\\UNC\\") + native.mid(2)
            : QStringLiteral("\\\\?\\") + native;
    }
    const HANDLE file = CreateFileW(reinterpret_cast<LPCWSTR>(native.utf16()),
        FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return;
    }
    BY_HANDLE_FILE_INFORMATION info{};
    if (GetFileInformationByHandle(file, &info)
        && !(info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
        node->device = info.dwVolumeSerialNumber;
        node->inode = (static_cast<quint64>(info.nFileIndexHigh) << 32) | info.nFileIndexLow;
    }
    CloseHandle(file);
#else
    struct stat info {};
    if (::lstat(QFile::encodeName(path).constData(), &info) == 0) {
        node->device = static_cast<quint64>(info.st_dev);
        node->inode = static_cast<quint64>(info.st_ino);
    }
#endif
}

std::unique_ptr<WorkspaceNode> scanDirectory(const QString& path, const QString& relative,
                                            WorkspaceNode* parent, WorkspaceScan* result,
                                            const QSet<QString>& visibleDirectories)
{
    auto node = std::make_unique<WorkspaceNode>();
    node->name = QFileInfo(path).fileName();
    node->relativePath = relative;
    node->directory = true;
    node->parent = parent;
    readIdentity(node.get(), path);
    if (!QFileInfo(path).isReadable()) {
        result->warnings.append(QObject::tr("Каталог недоступен: %1").arg(path));
        return node;
    }
    result->watchDirectories.append(path);
    const auto entries = QDir(path).entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot
                                                    | QDir::Hidden | QDir::System, QDir::Name);
    for (const auto& entry : entries) {
#ifdef Q_OS_WIN
        if (entry.isJunction()) {
            continue;
        }
#endif
        if (entry.isSymLink() || entry.fileName() == QStringLiteral(".git")
            || entry.fileName() == QStringLiteral(".mdgui")) {
            continue;
        }
        const QString childPath = relative == QStringLiteral(".") ? entry.fileName()
                                    : relative + QLatin1Char('/') + entry.fileName();
        if (entry.isDir()) {
            auto child = scanDirectory(entry.absoluteFilePath(), childPath, node.get(), result,
                                       visibleDirectories);
            if (!child->children.empty() || !entry.isReadable() || visibleDirectories.contains(childPath)) {
                node->children.push_back(std::move(child));
            }
        } else if (entry.isFile() && (entry.suffix().compare(QStringLiteral("md"), Qt::CaseInsensitive) == 0
                                     || entry.suffix().compare(QStringLiteral("markdown"), Qt::CaseInsensitive) == 0)) {
            auto child = std::make_unique<WorkspaceNode>();
            child->name = entry.fileName();
            child->relativePath = childPath;
            child->parent = node.get();
            readIdentity(child.get(), entry.absoluteFilePath());
            node->children.push_back(std::move(child));
        }
    }
    return node;
}

void applyOrder(WorkspaceNode* parent, const QMap<QString, QStringList>& order)
{
    QMap<QString, int> positions;
    const auto saved = order.value(parent->relativePath);
    for (int i = 0; i < saved.size(); ++i) {
        positions.insert(saved.at(i), i);
    }
    std::stable_sort(parent->children.begin(), parent->children.end(),
                     [&positions](const auto& a, const auto& b) {
        const int aRank = positions.value(a->name, std::numeric_limits<int>::max());
        const int bRank = positions.value(b->name, std::numeric_limits<int>::max());
        if (aRank != bRank) {
            return aRank < bRank;
        }
        const int compared = QString::compare(a->name, b->name, Qt::CaseInsensitive);
        return compared == 0 ? a->name < b->name : compared < 0;
    });
    for (const auto& child : parent->children) {
        if (child->directory) {
            applyOrder(child.get(), order);
        }
    }
}
} // namespace

WorkspaceModel::WorkspaceModel(QObject* parent)
    : QAbstractItemModel(parent), m_root(std::make_unique<WorkspaceNode>()),
      m_dragToken(QUuid::createUuid().toString())
{
    m_root->directory = true;
    m_root->relativePath = QStringLiteral(".");
    m_directoryIcon = QApplication::style()->standardIcon(QStyle::SP_DirIcon);
    m_fileIcon = QApplication::style()->standardIcon(QStyle::SP_FileIcon);
}

WorkspaceNode* WorkspaceModel::node(const QModelIndex& index) const
{
    if (!index.isValid()) {
        return m_root.get();
    }
    return index.model() == this ? static_cast<WorkspaceNode*>(index.internalPointer()) : nullptr;
}

QModelIndex WorkspaceModel::indexForNode(const WorkspaceNode* child) const
{
    if (!child || child == m_root.get() || !child->parent) {
        return {};
    }
    const auto& siblings = child->parent->children;
    for (int row = 0; row < static_cast<int>(siblings.size()); ++row) {
        if (siblings[static_cast<size_t>(row)].get() == child) {
            return createIndex(row, 0, child);
        }
    }
    return {};
}

QModelIndex WorkspaceModel::index(int row, int column, const QModelIndex& parent) const
{
    if (column != 0 || row < 0 || (parent.isValid() && parent.column() != 0)) {
        return {};
    }
    const auto* parentNode = node(parent);
    if (!parentNode || row >= static_cast<int>(parentNode->children.size())) {
        return {};
    }
    return createIndex(row, column, parentNode->children[static_cast<size_t>(row)].get());
}

QModelIndex WorkspaceModel::parent(const QModelIndex& child) const
{
    return child.isValid() && node(child) ? indexForNode(node(child)->parent) : QModelIndex();
}

int WorkspaceModel::rowCount(const QModelIndex& parent) const
{
    const auto* parentNode = node(parent);
    return parentNode && (!parent.isValid() || parent.column() == 0)
               ? static_cast<int>(parentNode->children.size()) : 0;
}

int WorkspaceModel::columnCount(const QModelIndex&) const { return 1; }

QVariant WorkspaceModel::data(const QModelIndex& index, int role) const
{
    const auto* item = index.isValid() ? node(index) : nullptr;
    if (!item) {
        return {};
    }
    switch (role) {
    case Qt::DisplayRole: return item->name;
    case Qt::ToolTipRole: return absolutePath(index);
    case Qt::DecorationRole: return item->directory ? m_directoryIcon : m_fileIcon;
    case Qt::FontRole:
        if (item->relativePath == m_activeDocument) {
            QFont font;
            font.setBold(true);
            return font;
        }
        break;
    case Qt::UserRole: return item->relativePath;
    default: break;
    }
    return {};
}

Qt::ItemFlags WorkspaceModel::flags(const QModelIndex& index) const
{
    if (!index.isValid()) {
        return Qt::ItemIsDropEnabled;
    }
    const auto* item = node(index);
    if (!item) {
        return Qt::NoItemFlags;
    }
    auto result = Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsDragEnabled;
    if (item->directory) {
        result |= Qt::ItemIsDropEnabled;
    }
    return result;
}

QStringList WorkspaceModel::mimeTypes() const { return {QString::fromLatin1(mimeType)}; }

QMimeData* WorkspaceModel::mimeData(const QModelIndexList& indexes) const
{
    auto* mime = new QMimeData;
    if (indexes.size() == 1 && indexes.first().isValid() && indexes.first().model() == this) {
        mime->setData(QString::fromLatin1(mimeType), QJsonDocument(QJsonObject{
            {QStringLiteral("token"), m_dragToken},
            {QStringLiteral("path"), relativePath(indexes.first())}}).toJson(QJsonDocument::Compact));
    }
    return mime;
}

QModelIndex WorkspaceModel::draggedIndex(const QMimeData* mime) const
{
    if (!mime || !mime->hasFormat(QString::fromLatin1(mimeType))) {
        return {};
    }
    const auto json = QJsonDocument::fromJson(mime->data(QString::fromLatin1(mimeType))).object();
    return json.value(QStringLiteral("token")).toString() == m_dragToken
               ? indexForPath(json.value(QStringLiteral("path")).toString()) : QModelIndex();
}

bool WorkspaceModel::canDropMimeData(const QMimeData* mime, Qt::DropAction action, int row,
                                    int column, const QModelIndex& parent) const
{
    const auto source = draggedIndex(mime);
    return action == Qt::MoveAction && source.isValid() && column <= 0 && row >= -1
           && row <= rowCount(parent) && source.parent() == parent
           && (!parent.isValid() || isDirectory(parent));
}

bool WorkspaceModel::dropMimeData(const QMimeData* mime, Qt::DropAction action, int row,
                                 int column, const QModelIndex& parent)
{
    if (action == Qt::IgnoreAction) {
        return true;
    }
    if (!canDropMimeData(mime, action, row, column, parent)) {
        return false;
    }
    const auto source = draggedIndex(mime);
    const int destination = row < 0 ? rowCount(parent) : row;
    if (destination == source.row() || destination == source.row() + 1) {
        return true;
    }
    return moveRows(parent, source.row(), 1, parent, destination);
}

Qt::DropActions WorkspaceModel::supportedDropActions() const { return Qt::MoveAction; }
Qt::DropActions WorkspaceModel::supportedDragActions() const { return Qt::MoveAction; }

bool WorkspaceModel::moveRows(const QModelIndex& sourceParent, int sourceRow, int count,
                              const QModelIndex& destinationParent, int destinationChild)
{
    if (sourceParent != destinationParent || count != 1 || sourceRow < 0
        || sourceRow >= rowCount(sourceParent) || destinationChild < 0
        || destinationChild > rowCount(sourceParent) || destinationChild == sourceRow
        || destinationChild == sourceRow + 1) {
        return false;
    }
    auto* parentNode = node(sourceParent);
    if (!parentNode || !beginMoveRows(sourceParent, sourceRow, sourceRow,
                                     destinationParent, destinationChild)) {
        return false;
    }
    auto moving = std::move(parentNode->children[static_cast<size_t>(sourceRow)]);
    parentNode->children.erase(parentNode->children.begin() + sourceRow);
    const int actualDestination = destinationChild > sourceRow ? destinationChild - 1
                                                               : destinationChild;
    parentNode->children.insert(parentNode->children.begin() + actualDestination, std::move(moving));
    endMoveRows();
    emit orderChanged();
    return true;
}

WorkspaceScan WorkspaceModel::scan(const QString& rootPath, const QStringList& visibleDirectories)
{
    WorkspaceScan result;
    QSet<QString> visible;
    for (QString path : visibleDirectories) {
        while (LayoutStore::isSafeRelativePath(path)) {
            visible.insert(path);
            const int slash = static_cast<int>(path.lastIndexOf('/'));
            if (slash < 0) { break; }
            path.truncate(slash);
        }
    }
    result.root = scanDirectory(rootPath, QStringLiteral("."), nullptr, &result, visible);
    return result;
}

void WorkspaceModel::rebuildIndex(WorkspaceNode* parent)
{
    m_nodes.insert(parent->relativePath, parent);
    for (const auto& child : parent->children) {
        rebuildIndex(child.get());
    }
}

void WorkspaceModel::replaceTree(const QString& rootPath, std::unique_ptr<WorkspaceNode> root,
                                 const QMap<QString, QStringList>& order)
{
    beginResetModel();
    m_rootPath = rootPath;
    m_root = std::move(root);
    applyOrder(m_root.get(), order);
    m_nodes.clear();
    rebuildIndex(m_root.get());
    m_dragToken = QUuid::createUuid().toString();
    endResetModel();
}

QString WorkspaceModel::rootPath() const { return m_rootPath; }
QString WorkspaceModel::relativePath(const QModelIndex& index) const
{
    return index.isValid() && node(index) ? node(index)->relativePath : QString();
}
QString WorkspaceModel::absolutePath(const QModelIndex& index) const
{
    return index.isValid() && node(index) ? QDir(m_rootPath).filePath(node(index)->relativePath)
                                        : QString();
}
bool WorkspaceModel::isDirectory(const QModelIndex& index) const
{
    return index.isValid() && node(index) && node(index)->directory;
}
QModelIndex WorkspaceModel::indexForPath(const QString& path) const
{
    return indexForNode(m_nodes.value(path, nullptr));
}

QMap<QString, QStringList> WorkspaceModel::order() const
{
    QMap<QString, QStringList> result;
    for (auto it = m_nodes.begin(); it != m_nodes.end(); ++it) {
        if (it.value()->directory) {
            QStringList names;
            for (const auto& child : it.value()->children) {
                names.append(child->name);
            }
            result.insert(it.key(), names);
        }
    }
    return result;
}

QMap<QString, QString> WorkspaceModel::identities() const
{
    QMap<QString, QString> result;
    QSet<QString> ambiguous;
    for (auto it = m_nodes.begin(); it != m_nodes.end(); ++it) {
        if (it.value()->inode == 0 || it.key() == QStringLiteral(".")) {
            continue;
        }
        const auto* item = it.value();
        const QString identity = QStringLiteral("%1:%2:%3").arg(item->device).arg(item->inode)
                                     .arg(item->directory ? 1 : 0);
        if (result.contains(identity)) {
            ambiguous.insert(identity);
        } else {
            result.insert(identity, it.key());
        }
    }
    for (const auto& identity : ambiguous) {
        result.remove(identity);
    }
    return result;
}

void WorkspaceModel::setActiveDocument(const QString& path)
{
    const auto previous = indexForPath(m_activeDocument);
    m_activeDocument = path;
    if (previous.isValid()) {
        emit dataChanged(previous, previous, {Qt::FontRole});
    }
    const auto current = indexForPath(path);
    if (current.isValid()) {
        emit dataChanged(current, current, {Qt::FontRole});
    }
}

bool WorkspaceModel::moveSibling(const QModelIndex& index, int direction)
{
    if (!index.isValid() || (direction != -1 && direction != 1)) {
        return false;
    }
    return moveRows(index.parent(), index.row(), 1, index.parent(),
                    direction < 0 ? index.row() - 1 : index.row() + 2);
}
