#include "layout_store.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUuid>

namespace {
void message(QString* target, const QString& text)
{
    if (target) {
        *target = text;
    }
}

bool decode(const QByteArray& bytes, WorkspaceLayout* layout)
{
    QJsonParseError error;
    const QJsonDocument json = QJsonDocument::fromJson(bytes, &error);
    if (error.error != QJsonParseError::NoError || !json.isObject()) {
        return false;
    }
    const QJsonObject object = json.object();
    if (!object.value(QStringLiteral("version")).isDouble()
        || object.value(QStringLiteral("version")).toDouble() != 1
        || !object.value(QStringLiteral("order")).isObject()) {
        return false;
    }
    WorkspaceLayout decoded;
    const auto orders = object.value(QStringLiteral("order")).toObject();
    for (auto it = orders.begin(); it != orders.end(); ++it) {
        if (!LayoutStore::isSafeRelativePath(it.key(), true) || !it.value().isArray()) {
            return false;
        }
        QStringList children;
        for (const auto entry : it.value().toArray()) {
            const QString child = entry.toString();
            if (!entry.isString() || !LayoutStore::isSafeRelativePath(child)
                || child.contains(QLatin1Char('/')) || children.contains(child)) {
                return false;
            }
            children.append(child);
        }
        decoded.order.insert(it.key(), children);
    }
    const auto readPath = [&object](const QString& key, QString* target) {
        if (!object.contains(key)) {
            return true;
        }
        const auto value = object.value(key);
        if (!value.isString() || (!value.toString().isEmpty()
                                 && !LayoutStore::isSafeRelativePath(value.toString()))) {
            return false;
        }
        *target = value.toString();
        return true;
    };
    if (!readPath(QStringLiteral("selected"), &decoded.selected)
        || !readPath(QStringLiteral("activeDocument"), &decoded.activeDocument)) {
        return false;
    }
    if (object.contains(QStringLiteral("expanded"))) {
        if (!object.value(QStringLiteral("expanded")).isArray()) {
            return false;
        }
        for (const auto entry : object.value(QStringLiteral("expanded")).toArray()) {
            if (!entry.isString() || !LayoutStore::isSafeRelativePath(entry.toString())) {
                return false;
            }
            if (!decoded.expanded.contains(entry.toString())) {
                decoded.expanded.append(entry.toString());
            }
        }
    }
    *layout = decoded;
    return true;
}

QByteArray encode(const WorkspaceLayout& layout)
{
    QJsonObject order;
    for (auto it = layout.order.begin(); it != layout.order.end(); ++it) {
        order.insert(it.key(), QJsonArray::fromStringList(it.value()));
    }
    return QJsonDocument(QJsonObject{
        {QStringLiteral("version"), 1}, {QStringLiteral("order"), order},
        {QStringLiteral("expanded"), QJsonArray::fromStringList(layout.expanded)},
        {QStringLiteral("selected"), layout.selected},
        {QStringLiteral("activeDocument"), layout.activeDocument}})
        .toJson(QJsonDocument::Indented);
}
} // namespace

LayoutStore::LayoutStore(QString localStorageRoot)
    : m_localStorageRoot(std::move(localStorageRoot))
{
    if (m_localStorageRoot.isEmpty()) {
        m_localStorageRoot = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)
                             + QStringLiteral("/workspaces");
    }
}

bool LayoutStore::isSafeRelativePath(const QString& path, bool allowRoot)
{
    if (allowRoot && path == QStringLiteral(".")) {
        return true;
    }
    if (path.isEmpty() || QDir::isAbsolutePath(path) || path.contains(QChar::Null)) {
        return false;
    }
    const auto components = path.split(QLatin1Char('/'));
    for (const QString& part : components) {
        if (part.isEmpty() || part == QStringLiteral(".") || part == QStringLiteral("..")
            || part == QStringLiteral(".mdgui") || part == QStringLiteral(".git")) {
            return false;
        }
    }
    return true;
}

void LayoutStore::load(const QString& workspaceRoot, WorkspaceLayout* layout, QString* warning)
{
    *layout = {};
    m_expectedBytes.clear();
    m_expectedExists = false;
    m_protectPrimary = false;
    m_workspaceRoot = workspaceRoot;
    m_primaryPath = QDir(workspaceRoot).filePath(QStringLiteral(".mdgui/layout.json"));
    const QString id = QString::fromLatin1(QCryptographicHash::hash(workspaceRoot.toUtf8(),
                                          QCryptographicHash::Sha256).toHex());
    m_localPath = QDir(m_localStorageRoot).filePath(id + QStringLiteral("/layout.json"));
    m_storagePath = m_primaryPath;
    // Refuse symlinked metadata, including a symlinked .mdgui directory.
    if (QFileInfo(QFileInfo(m_primaryPath).absolutePath()).isSymLink()
        || QFileInfo(m_primaryPath).isSymLink()) {
        m_protectPrimary = true;
        message(warning, QObject::tr("Служебный layout является символьной ссылкой; используется локальное хранилище."));
    } else if (QFileInfo::exists(m_primaryPath)) {
        if (read(m_primaryPath, layout, warning)) {
            return;
        }
        m_protectPrimary = true;
    }
    if (m_protectPrimary || QFileInfo::exists(m_localPath)) {
        m_storagePath = m_localPath;
        if (!read(m_localPath, layout, warning)) {
            // A protected local file may belong to a newer client. Keep it intact too.
            m_storagePath = QFileInfo(m_localPath).absolutePath()
                            + QStringLiteral("/layout-recovery-v1.json");
            if (!read(m_storagePath, layout, warning)) {
                m_storagePath.clear();
            }
        }
    }
}

bool LayoutStore::read(const QString& path, WorkspaceLayout* layout, QString* warning)
{
    m_expectedExists = QFileInfo::exists(path);
    m_expectedBytes.clear();
    if (!m_expectedExists) {
        return true;
    }
    QFile file(path);
    if (file.size() > 8 * 1024 * 1024 || !file.open(QIODevice::ReadOnly)) {
        message(warning, QObject::tr("Не удалось прочитать layout: %1. Исходный файл сохранён.").arg(path));
        return false;
    }
    const QByteArray bytes = file.readAll();
    if (file.error() != QFileDevice::NoError) {
        message(warning, QObject::tr("Ошибка чтения layout: %1").arg(file.errorString()));
        return false;
    }
    m_expectedBytes = bytes;
    if (decode(bytes, layout)) {
        return true;
    }
    // Preserve unknown future schemas too; never silently replace another version.
    const QString backup = path + QStringLiteral(".invalid-")
                           + QString::fromLatin1(QCryptographicHash::hash(bytes,
                                 QCryptographicHash::Sha256).toHex().left(16));
    const bool preserved = !QFileInfo(path).isSymLink()
                           && (QFileInfo::exists(backup) || QFile::copy(path, backup));
    message(warning, QObject::tr("Layout повреждён или имеет неподдерживаемую версию. %1")
                         .arg(preserved ? QObject::tr("Копия сохранена: %1").arg(backup)
                                        : QObject::tr("Исходный файл оставлен без изменений: %1").arg(path)));
    // Primary metadata is protected even after backup; write the recovery state locally.
    return false;
}

bool LayoutStore::write(const QString& path, const WorkspaceLayout& layout, QString* error)
{
    if (path == m_primaryPath && !QFileInfo(m_workspaceRoot).isDir()) {
        message(error, QObject::tr("Рабочий каталог исчез; его нельзя создавать заново при сохранении layout."));
        return false;
    }
    if (QFileInfo(path).isSymLink() || QFileInfo(QFileInfo(path).absolutePath()).isSymLink()) {
        message(error, QObject::tr("Запись layout через символьную ссылку запрещена."));
        return false;
    }
    if (!QDir().mkpath(QFileInfo(path).absolutePath())) {
        message(error, QObject::tr("Не удалось создать каталог для layout: %1").arg(path));
        return false;
    }
    const QByteArray bytes = encode(layout);
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
        message(error, QObject::tr("Не удалось сохранить layout: %1").arg(file.errorString()));
        return false;
    }
    m_storagePath = path;
    m_expectedExists = true;
    m_expectedBytes = bytes;
    return true;
}

bool LayoutStore::save(const WorkspaceLayout& layout, QString* error)
{
    if (m_storagePath.isEmpty()) {
        message(error, QObject::tr("Рабочий каталог не открыт."));
        return false;
    }
    QFile current(m_storagePath);
    const bool exists = QFileInfo::exists(m_storagePath);
    if (exists != m_expectedExists
        || (exists && (current.size() > 8 * 1024 * 1024 || !current.open(QIODevice::ReadOnly)
                       || current.readAll() != m_expectedBytes
                       || current.error() != QFileDevice::NoError))) {
        message(error, QObject::tr("Layout изменён извне или недоступен. Внешний файл оставлен без изменений; текущий порядок сохранён только в памяти."));
        return false;
    }
    if (write(m_storagePath, layout, error)) {
        return true;
    }
    if (m_storagePath == m_primaryPath && !m_protectPrimary) {
        if (QFileInfo::exists(m_localPath)) {
            message(error, QObject::tr("Локальный layout уже существует; откройте каталог заново перед сохранением."));
            return false;
        }
        return write(m_localPath, layout, error);
    }
    return false;
}

QString LayoutStore::storagePath() const { return m_storagePath; }
bool LayoutStore::isLocalStorage() const { return !m_storagePath.isEmpty() && m_storagePath != m_primaryPath; }
