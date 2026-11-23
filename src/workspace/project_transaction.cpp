#include "project_transaction.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QObject>
#include <QSaveFile>
#include <QSet>
#include <QUuid>

QByteArray ProjectTransaction::hash(const QByteArray& bytes) { return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256); }
bool ProjectTransaction::read(const QString& path, QByteArray* bytes)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > 4 * 1024 * 1024) { return false; }
    *bytes = file.read(4 * 1024 * 1024 + 1);
    return file.error() == QFileDevice::NoError && bytes->size() <= 4 * 1024 * 1024;
}
namespace {
using namespace ProjectTransaction;
bool write(const QString& path, const QByteArray& bytes, bool privateFile = false)
{
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly)
        && (!privateFile || file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner))
        && file.write(bytes) == bytes.size() && file.commit();
}
QString journalPath(const QString& directory, const QString& id)
{
    const auto uuid = QUuid(id);
    return uuid.isNull() || uuid.toString(QUuid::WithoutBraces) != id ? QString()
        : QDir(directory).filePath(id + ".json");
}
bool loadJournal(const QString& path, QJsonObject* object, QString* error)
{
    QFile file(path);
    if (path.isEmpty() || QFileInfo(path).isSymLink() || !file.open(QIODevice::ReadOnly)
        || file.size() > 32 * 1024 * 1024) {
        *error = QObject::tr("Журнал недоступен: %1").arg(path); return false;
    }
    QJsonParseError parse;
    const auto json = QJsonDocument::fromJson(file.readAll(), &parse);
    *object = json.object();
    if (parse.error != QJsonParseError::NoError || object->value("version").toInt() != 1
        || !object->value("files").isArray()
        || (object->value("state") != "pending" && object->value("state") != "committed")) {
        *error = QObject::tr("Повреждён или неизвестен формат журнала: %1").arg(path); return false;
    }
    return true;
}
ProjectTransaction::Result rollback(const QString& path, const QJsonObject& journal)
{
    using namespace ProjectTransaction;
    Result result{false, {}, path};
    if (journal.value("state") == "committed") {
        result.success = QFile::remove(path); return result;
    }
    const QString root = journal.value("root").toString();
    QList<File> files;
    QList<QByteArray> expected;
    qint64 total = 0;
    QMap<QString, bool> seen;
    for (const auto value : journal.value("files").toArray()) {
        const auto object = value.toObject();
        const QString relative = object.value("path").toString();
        const auto decoded = QByteArray::fromBase64Encoding(object.value("original").toString().toLatin1(),
                                                            QByteArray::AbortOnBase64DecodingErrors);
        const QByteArray next = QByteArray::fromHex(object.value("newHash").toString().toLatin1());
        if (!decoded || next.size() != 32 || seen.contains(relative)
            || !ProjectFiles::safePath(root, relative) || ++total > maximumChangedFiles
            || decoded.decoded.size() > 4 * 1024 * 1024
            || hash(decoded.decoded).toHex() != object.value("oldHash").toString().toLatin1()) {
            result.error = QObject::tr("Журнал не прошёл проверку. Исходные копии оставлены в %1.").arg(path); return result;
        }
        seen.insert(relative, true);
        files.append({relative, decoded.decoded, {}}); expected.append(next);
    }
    total = 0;
    for (const auto& file : files) { total += file.original.size(); }
    if (files.isEmpty() || total > maximumBackupBytes) {
        result.error = QObject::tr("Журнал превышает ограничения или пуст."); return result;
    }
    for (int i = 0; i < files.size(); ++i) {
        const QString absolute = QDir(root).filePath(files[i].relative);
        QByteArray current;
        if (!read(absolute, &current)) { result.error += absolute + QObject::tr(": файл недоступен\n"); continue; }
        if (current == files[i].original) { continue; }
        if (hash(current) != expected[i] || !write(absolute, files[i].original)) {
            result.error += absolute + QObject::tr(": чужое изменение или ошибка записи; файл оставлен\n");
        }
    }
    result.success = result.error.isEmpty();
    if (result.success && !QFile::remove(path)) {
        result.success = false; result.error = QObject::tr("Файлы восстановлены; не удалось удалить журнал.");
    }
    return result;
}
} // namespace

ProjectTransaction::Result ProjectTransaction::apply(const Plan& plan, const QString& directory, const QString& activePath,
    const ProjectFiles::Cancel& cancelled, const Progress& progress, const std::function<QString()>& validate,
    const QStringList& protectedPaths)
{
    Result result;
    const auto fail = [&](const QString& error) { result.error = error; return result; };
    if (!plan.error.isEmpty() || plan.root.isEmpty() || QFileInfo(plan.root).canonicalFilePath() != plan.root
        || !QFileInfo(plan.root).isDir() || plan.files.isEmpty() || plan.files.size() > maximumChangedFiles) {
        return fail(QObject::tr("Нет проверенного набора изменений."));
    }
    QMap<QString, QByteArray> current;
    QString error;
    ProjectFiles::visit(plan.root, [&](const QString& path) {
        QByteArray bytes;
        if (!read(path, &bytes)) { error = QObject::tr("Файл недоступен: %1").arg(path); return false; }
        const QString relative = QDir(plan.root).relativeFilePath(path);
        const auto checksum = hash(bytes);
        if (!plan.checked.contains(relative) || plan.checked.value(relative) != checksum) {
            error = QObject::tr("Проект изменился после просмотра: %1").arg(path); return false;
        }
        current.insert(relative, checksum);
        return current.size() <= 20000;
    }, cancelled, &error);
    if (!error.isEmpty() || current != plan.checked || (cancelled && cancelled())) {
        return fail(QObject::tr("Проект изменился после просмотра или проверка отменена. Подготовьте правку снова.\n%1").arg(error));
    }
    QJsonArray records;
    QSet<QString> changed;
    qint64 size = 0;
    for (const auto& file : plan.files) {
        if (changed.contains(file.relative) || !ProjectFiles::safePath(plan.root, file.relative) || QDir(plan.root).filePath(file.relative) == activePath
            || protectedPaths.contains(QDir(plan.root).filePath(file.relative))
            || hash(file.original) != current.value(file.relative) || file.original == file.replacement
            || file.replacement.size() > 4 * 1024 * 1024 || (size += file.original.size()) > maximumBackupBytes) {
            return fail(QObject::tr("Закройте изменяемый документ; проверьте пути и ограничения правки."));
        }
        changed.insert(file.relative);
        records.append(QJsonObject{{"path", file.relative}, {"original", QString::fromLatin1(file.original.toBase64())},
            {"oldHash", QString::fromLatin1(hash(file.original).toHex())},
            {"newHash", QString::fromLatin1(hash(file.replacement).toHex())}});
    }
    if (validate) {
        const auto validationError = validate();
        if (!validationError.isEmpty()) { return fail(validationError); }
    }
    if (QFileInfo(directory).isSymLink() || !QDir().mkpath(directory)
        || !QFile::setPermissions(directory, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner)) {
        return fail(QObject::tr("Хранилище журналов недоступно."));
    }
    result.journal = journalPath(directory, QUuid::createUuid().toString(QUuid::WithoutBraces));
    QLockFile lock(result.journal + ".lock");
    if (!lock.tryLock(0)) { return fail(QObject::tr("Не удалось заблокировать журнал.")); }
    QJsonObject journal{{"version", 1}, {"root", plan.root}, {"state", "pending"}, {"files", records}};
    if (!write(result.journal, QJsonDocument(journal).toJson(), true)) { return fail(QObject::tr("Журнал не записан; исходники не изменены.")); }
    int done = 0;
    for (const auto& file : plan.files) {
        const QString absolute = QDir(plan.root).filePath(file.relative);
        QByteArray bytes;
        if ((cancelled && cancelled()) || !ProjectFiles::safePath(plan.root, file.relative)
            || !read(absolute, &bytes) || bytes != file.original || !write(absolute, file.replacement)) {
            error = QObject::tr("Правка отменена или файл изменился/недоступен: %1").arg(absolute); break;
        }
        if (progress) { progress(absolute, ++done); }
    }
    for (const auto& file : plan.files) {
        QByteArray bytes;
        if (!read(QDir(plan.root).filePath(file.relative), &bytes) || bytes != file.replacement) {
            error = QObject::tr("Файл изменился во время записи."); break;
        }
    }
    if (cancelled && cancelled()) { error = QObject::tr("Правка отменена."); }
    if (error.isEmpty()) {
        journal["state"] = "committed";
        if (!write(result.journal, QJsonDocument(journal).toJson(), true)) { error = QObject::tr("Не удалось завершить журнал."); }
    }
    if (!error.isEmpty()) {
        const auto restored = rollback(result.journal, QJsonObject{{"version", 1}, {"root", plan.root},
            {"state", "pending"}, {"files", records}});
        if (restored.success) { result.journal.clear(); }
        return fail(error + (restored.success ? QObject::tr("\nПрежние версии восстановлены.")
                                             : QObject::tr("\nВосстановление не завершено: %1").arg(restored.error)));
    }
    result.success = true;
    if (!QFile::remove(result.journal)) { result.error = QObject::tr("Правка сохранена; журнал будет очищен при восстановлении."); }
    return result;
}

QList<ProjectTransaction::Pending> ProjectTransaction::pending(const QString& directory)
{
    QList<Pending> entries;
    for (const auto& name : QDir(directory).entryList({"*.json"}, QDir::Files, QDir::Name)) {
        const QString id = name.chopped(5), path = journalPath(directory, id);
        QJsonObject object; QString error;
        loadJournal(path, &object, &error);
        entries.append({id, object.value("root").toString(), error, static_cast<int>(object.value("files").toArray().size())});
    }
    return entries;
}

ProjectTransaction::Result ProjectTransaction::recover(const QString& directory, const QString& id)
{
    const QString path = journalPath(directory, id);
    QJsonObject object; QString error;
    if (QFileInfo(directory).isSymLink() || !loadJournal(path, &object, &error)) { return {false, error, path}; }
    if (QFileInfo(path + ".lock").isSymLink()) { return {false, QObject::tr("Недопустимый путь блокировки."), path}; }
    QLockFile lock(path + ".lock");
    if (!lock.tryLock(0)) { return {false, QObject::tr("Операция выполняется другим экземпляром."), path}; }
    return rollback(path, object);
}
