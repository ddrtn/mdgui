#include "workspace_controller.h"
#include "workspace_model.h"

#include <QDir>
#include <QFileInfo>
#include <QFile>
#include <QStorageInfo>
#include <QSet>

namespace {
QString remap(const QString& path, const QMap<QString, QString>& renames)
{
    QString result = path;
    qsizetype bestLength = 0;
    for (auto it = renames.begin(); it != renames.end(); ++it) {
        if ((path == it.key() || path.startsWith(it.key() + QLatin1Char('/')))
            && it.key().size() > bestLength) {
            result = it.value() + path.mid(it.key().size());
            bestLength = it.key().size();
        }
    }
    return result;
}

void remapLayout(WorkspaceLayout* layout, const QMap<QString, QString>& renames)
{
    QMap<QString, QStringList> order;
    for (auto it = layout->order.begin(); it != layout->order.end(); ++it) {
        const QString newParent = remap(it.key(), renames);
        QStringList children;
        for (const auto& name : it.value()) {
            const QString oldPath = it.key() == QStringLiteral(".") ? name
                                      : it.key() + QLatin1Char('/') + name;
            const QString newPath = remap(oldPath, renames);
            const int slash = static_cast<int>(newPath.lastIndexOf(QLatin1Char('/')));
            const QString parent = slash < 0 ? QStringLiteral(".") : newPath.left(slash);
            if (parent == newParent) {
                children.append(slash < 0 ? newPath : newPath.mid(slash + 1));
            }
        }
        order.insert(newParent, children);
    }
    layout->order = order;
    for (auto& path : layout->expanded) {
        path = remap(path, renames);
    }
    layout->selected = remap(layout->selected, renames);
    layout->activeDocument = remap(layout->activeDocument, renames);
}
} // namespace

WorkspaceController::WorkspaceController(QObject* parent, const QString& localStorageRoot)
    : QObject(parent), m_model(new WorkspaceModel(this)), m_store(localStorageRoot)
{
    m_refreshTimer.setSingleShot(true);
    m_refreshTimer.setInterval(250);
    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(150);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this,
            [this] { m_refreshTimer.start(); });
    connect(&m_refreshTimer, &QTimer::timeout, this, &WorkspaceController::refresh);
    connect(&m_saveTimer, &QTimer::timeout, this, [this] { flush(); });
    connect(m_model, &WorkspaceModel::orderChanged, this, [this] {
        m_layout.order = m_model->order();
        scheduleSave();
    });
}

WorkspaceModel* WorkspaceController::model() const { return m_model; }
QString WorkspaceController::rootPath() const { return m_rootPath; }
QString WorkspaceController::storagePath() const
{
    return m_rootPath.isEmpty() ? QString() : m_store.storagePath();
}
const WorkspaceLayout& WorkspaceController::layout() const { return m_layout; }

bool WorkspaceController::openDirectory(const QString& path, QString* error)
{
    const QFileInfo info(path);
    if (!info.isDir() || !info.isReadable()) {
        if (error) {
            *error = tr("Каталог не существует или недоступен: %1").arg(path);
        }
        return false;
    }
    // Do not discard a previous workspace's unsaved order on a failed switch.
    if (!m_rootPath.isEmpty() && !flush(error)) {
        return false;
    }
    const QString root = info.canonicalFilePath();
    if (root.isEmpty()) {
        if (error) {
            *error = tr("Каталог исчез во время открытия: %1").arg(path);
        }
        return false;
    }
    const auto previousStore = m_store;
    WorkspaceLayout layout;
    QString layoutWarning;
    m_store.load(root, &layout, &layoutWarning);
    auto scanned = WorkspaceModel::scan(root, layout.order.keys());
    if (!QFileInfo(root).isDir() || !QFileInfo(root).isReadable()) {
        if (error) {
            *error = tr("Каталог исчез или стал недоступен во время сканирования: %1").arg(root);
        }
        m_store = previousStore;
        return false;
    }
    m_refreshTimer.stop();
    m_saveTimer.stop();
    emit treeAboutToChange();
    m_rootPath = root;
    m_layout = layout;
    m_model->replaceTree(root, std::move(scanned.root), m_layout.order);
    reconcile();
    watchDirectories(scanned.watchDirectories);
    emit treeChanged();
    if (!layoutWarning.isEmpty()) {
        emit warning(layoutWarning);
    }
    for (const auto& text : scanned.warnings) {
        emit warning(text);
    }
    scheduleSave();
    return true;
}

bool WorkspaceController::closeDirectory(QString* error)
{
    if (!flush(error)) {
        return false;
    }
    m_refreshTimer.stop();
    m_saveTimer.stop();
    watchDirectories({});
    emit treeAboutToChange();
    m_rootPath.clear();
    m_layout = {};
    m_dirty = false;
    auto root = std::make_unique<WorkspaceNode>();
    root->directory = true;
    root->relativePath = QStringLiteral(".");
    m_model->replaceTree({}, std::move(root), {});
    emit treeChanged();
    return true;
}

void WorkspaceController::watchDirectories(const QStringList& paths)
{
    const auto previous = m_watcher.directories();
    if (!previous.isEmpty()) {
        m_watcher.removePaths(previous);
    }
    if (!paths.isEmpty()) {
        const auto failures = m_watcher.addPaths(paths);
        if (!failures.isEmpty()) {
            emit warning(tr("Не удалось наблюдать %1 каталогов. Доступно ручное обновление дерева.")
                             .arg(failures.size()));
        }
    }
}

void WorkspaceController::reconcile()
{
    m_layout.order = m_model->order();
    QStringList expanded;
    for (const auto& path : m_layout.expanded) {
        if (m_model->isDirectory(m_model->indexForPath(path))) {
            expanded.append(path);
        }
    }
    m_layout.expanded = expanded;
    if (!m_model->indexForPath(m_layout.selected).isValid()) {
        m_layout.selected.clear();
    }
    const auto active = m_model->indexForPath(m_layout.activeDocument);
    if (!active.isValid() || m_model->isDirectory(active)) {
        m_layout.activeDocument.clear();
    }
    m_model->setActiveDocument(m_layout.activeDocument);
}

void WorkspaceController::refresh()
{
    m_refreshTimer.stop();
    if (m_rootPath.isEmpty()) {
        return;
    }
    if (!QFileInfo(m_rootPath).isDir() || !QFileInfo(m_rootPath).isReadable()) {
        emit warning(tr("Рабочий каталог исчез или стал недоступен; документ и порядок сохранены в памяти."));
        return;
    }
    const auto previousIdentities = m_model->identities();
    auto scanned = WorkspaceModel::scan(m_rootPath, m_layout.order.keys());
    // Build identity lookup without changing the visible model yet.
    QMap<QString, QString> newIdentities;
    QSet<QString> newPaths;
    QSet<QString> ambiguous;
    const auto visit = [&](auto&& self, const WorkspaceNode* node) -> void {
        newPaths.insert(node->relativePath);
        if (node->inode != 0 && node->relativePath != QStringLiteral(".")) {
            const QString key = QStringLiteral("%1:%2:%3").arg(node->device).arg(node->inode)
                                    .arg(node->directory ? 1 : 0);
            if (newIdentities.contains(key)) {
                ambiguous.insert(key);
            } else {
                newIdentities.insert(key, node->relativePath);
            }
        }
        for (const auto& child : node->children) {
            self(self, child.get());
        }
    };
    visit(visit, scanned.root.get());
    QMap<QString, QString> renames;
    for (auto it = previousIdentities.begin(); it != previousIdentities.end(); ++it) {
        const QString replacement = newIdentities.value(it.key());
        if (!newPaths.contains(it.value()) && !replacement.isEmpty()
            && !ambiguous.contains(it.key()) && replacement != it.value()) {
            renames.insert(it.value(), replacement);
        }
    }
    const QString previousActive = m_layout.activeDocument;
    emit treeAboutToChange();
    remapLayout(&m_layout, renames);
    m_model->replaceTree(m_rootPath, std::move(scanned.root), m_layout.order);
    reconcile();
    watchDirectories(scanned.watchDirectories);
    emit treeChanged();
    if (!previousActive.isEmpty() && !m_layout.activeDocument.isEmpty()
        && previousActive != m_layout.activeDocument) {
        emit activeDocumentRenamed(QDir(m_rootPath).filePath(previousActive),
                                  QDir(m_rootPath).filePath(m_layout.activeDocument));
    }
    for (const auto& text : scanned.warnings) {
        emit warning(text);
    }
    scheduleSave();
}

void WorkspaceController::scheduleSave()
{
    if (!m_rootPath.isEmpty()) {
        m_dirty = true;
        m_saveTimer.start();
    }
}

bool WorkspaceController::flush(QString* error)
{
    m_saveTimer.stop();
    if (!m_dirty) {
        return true;
    }
    QString text;
    if (!m_store.save(m_layout, &text)) {
        if (error) {
            *error = text;
        }
        emit warning(text);
        return false;
    }
    m_dirty = false;
    emit layoutSaved(m_store.storagePath());
    return true;
}

QString WorkspaceController::relativePathForFile(const QString& path) const
{
    if (m_rootPath.isEmpty() || path.isEmpty()) {
        return {};
    }
    const QString relative = QDir(m_rootPath).relativeFilePath(path);
    return m_model->indexForPath(relative).isValid() ? relative : QString();
}

void WorkspaceController::setExpanded(const QString& path, bool expanded)
{
    if (!m_model->isDirectory(m_model->indexForPath(path)) || m_layout.expanded.contains(path) == expanded) {
        return;
    }
    if (expanded) {
        m_layout.expanded.append(path);
    } else {
        m_layout.expanded.removeAll(path);
    }
    scheduleSave();
}

void WorkspaceController::setSelected(const QString& path)
{
    if (m_layout.selected != path) {
        m_layout.selected = m_model->indexForPath(path).isValid() ? path : QString();
        scheduleSave();
    }
}

void WorkspaceController::setActiveDocument(const QString& path)
{
    const QString relative = relativePathForFile(path);
    if (relative != m_layout.activeDocument) {
        m_layout.activeDocument = relative;
        m_model->setActiveDocument(relative);
        scheduleSave();
    }
}

bool WorkspaceController::safePath(const QString& relative, bool allowRoot) const
{
    if (m_rootPath.isEmpty() || !LayoutStore::isSafeRelativePath(relative, allowRoot)
        || relative.contains(QLatin1Char('\\'))
        || QFileInfo(m_rootPath).canonicalFilePath() != m_rootPath) { return false; }
    QString absolute = m_rootPath;
    const auto parts = relative == "." ? QStringList() : relative.split('/');
    for (int i = 0; i < parts.size(); ++i) {
        const auto& name = parts[i];
        if (name.endsWith('.') || name.endsWith(' ')
            || name.compare(".git", Qt::CaseInsensitive) == 0
            || name.compare(".mdgui", Qt::CaseInsensitive) == 0) { return false; }
        for (const auto character : name) {
            if (character.unicode() < 32 || QStringLiteral("<>:\"|?*").contains(character)) { return false; }
        }
        absolute = QDir(absolute).filePath(name);
        const QFileInfo info(absolute);
        if (info.isSymLink()) { return false; }
#ifdef Q_OS_WIN
        if (info.isJunction()) { return false; }
#endif
        if (i + 1 < parts.size() && !info.isDir()) { return false; }
    }
    return true;
}

bool WorkspaceController::createEntry(const QString& parent, const QString& name,
                                      bool directory, QString* error)
{
    const auto fail = [&](const QString& message) { if (error) { *error = message; } return false; };
    const QString relative = parent == "." ? name : parent + '/' + name;
    if (name.isEmpty() || name.contains('/') || name.contains('\\')
        || !safePath(parent, true) || !safePath(relative)
        || !QFileInfo(QDir(m_rootPath).filePath(parent)).isDir()) {
        return fail(tr("Выберите обычный каталог проекта и допустимое имя без разделителей пути."));
    }
    if (!directory && QFileInfo(name).suffix().compare("md", Qt::CaseInsensitive) != 0
        && QFileInfo(name).suffix().compare("markdown", Qt::CaseInsensitive) != 0) {
        return fail(tr("Для документа нужно расширение .md или .markdown."));
    }
    const QString absolute = QDir(m_rootPath).filePath(relative);
    if (QFileInfo::exists(absolute) || QFileInfo(absolute).isSymLink()) {
        return fail(tr("Файл или каталог с таким именем уже существует."));
    }
    if (!flush(error)) { return false; }
    bool created = false;
    if (directory) { created = QDir().mkdir(absolute); }
    else { QFile file(absolute); created = file.open(QIODevice::WriteOnly | QIODevice::NewOnly); }
    if (!created) { return fail(tr("Не удалось создать: %1").arg(relative)); }
    auto next = m_layout;
    next.order[parent].append(name);
    if (directory) { next.order[relative] = {}; }
    if (parent != "." && !next.expanded.contains(parent)) { next.expanded.append(parent); }
    next.selected = relative;
    if (!m_store.save(next, error)) {
        const bool reverted = directory ? QDir().rmdir(absolute)
            : (!QFileInfo(absolute).isSymLink() && QFileInfo(absolute).size() == 0 && QFile::remove(absolute));
        if (!reverted) {
            if (error) { *error += tr("\nСозданный объект не удалён: он изменён или недоступен."); }
            refresh();
        }
        return false;
    }
    m_layout = next;
    m_dirty = false;
    refresh();
    return true;
}

bool WorkspaceController::moveEntry(const QString& source, const QString& target, QString* error)
{
    const auto fail = [&](const QString& message) { if (error) { *error = message; } return false; };
    const QString parent = QFileInfo(target).path();
    if (!safePath(source) || !safePath(target) || source == target
        || target.startsWith(source + '/') || !safePath(parent, true)) {
        return fail(tr("Нельзя переместить корень, служебный путь, ссылку или каталог внутрь себя."));
    }
    const QString from = QDir(m_rootPath).filePath(source), to = QDir(m_rootPath).filePath(target);
    const QFileInfo info(from);
    if ((!info.isFile() && !info.isDir()) || !QFileInfo(QDir(m_rootPath).filePath(parent)).isDir()) {
        return fail(tr("Источник или каталог назначения недоступен."));
    }
    if (QFileInfo::exists(to) || QFileInfo(to).isSymLink()) {
        return fail(tr("Назначение уже существует; перезапись не выполняется."));
    }
    const QStorageInfo sourceStorage(from), targetStorage(QFileInfo(to).absolutePath());
    if (sourceStorage.device() != targetStorage.device()
        || sourceStorage.rootPath() != targetStorage.rootPath()) {
        return fail(tr("Перемещение между файловыми системами пока не поддерживается."));
    }
    if (!info.isDir() && QFileInfo(target).suffix().compare("md", Qt::CaseInsensitive) != 0
        && QFileInfo(target).suffix().compare("markdown", Qt::CaseInsensitive) != 0) {
        return fail(tr("Сохраните расширение .md или .markdown."));
    }
    if (!flush(error)) { return false; }
    auto next = m_layout;
    const QString previousActive = next.activeDocument;
    remapLayout(&next, {{source, target}});
    const QString name = QFileInfo(target).fileName();
    if (!next.order[parent].contains(name)) { next.order[parent].append(name); }
    if (parent != "." && !next.expanded.contains(parent)) { next.expanded.append(parent); }
    next.selected = target;
    if (!QDir(m_rootPath).rename(source, target)) { return fail(tr("Не удалось переместить: %1").arg(source)); }
    if (!m_store.save(next, error)) {
        if (!QDir(m_rootPath).rename(target, source)) {
            if (error) { *error += tr("\nНе удалось вернуть объект на прежнее место; дерево обновлено."); }
            refresh();
        }
        return false;
    }
    m_layout = next;
    m_dirty = false;
    refresh();
    if (!previousActive.isEmpty() && previousActive != m_layout.activeDocument) {
        emit activeDocumentRenamed(QDir(m_rootPath).filePath(previousActive),
                                  QDir(m_rootPath).filePath(m_layout.activeDocument));
    }
    return true;
}
