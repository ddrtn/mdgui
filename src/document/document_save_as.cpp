#include "document_save_as.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QObject>
#include <QTemporaryFile>
#include <algorithm>

namespace {
using Result = DocumentSession::SaveResult;

Result fail(QString* error, const QString& message, Result result = Result::Error)
{
    if (error) { *error = message; }
    return result;
}

QByteArray digest(const QString& path)
{
    QFile file(path);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    return file.open(QIODevice::ReadOnly) && hash.addData(&file) ? hash.result() : QByteArray();
}

struct Created { QString path; QByteArray hash; };
struct Copies {
    QList<Created> files;
    QStringList directories;
    bool committed = false;
    ~Copies()
    {
        if (committed) { return; }
        for (auto it = files.crbegin(); it != files.crend(); ++it) {
            // A concurrent writer may have changed a newly published file.
            if (!QFileInfo(it->path).isSymLink() && digest(it->path) == it->hash) {
                QFile::remove(it->path);
            }
        }
        for (auto it = directories.crbegin(); it != directories.crend(); ++it) {
            QDir().rmdir(*it); // Only empty directories; never remove existing contents.
        }
    }
};

bool markdownDocument(const QString& path)
{
    const QString suffix = QFileInfo(path).suffix().toLower();
    return suffix == "md" || suffix == "markdown" || suffix == "html" || suffix == "htm";
}

bool publish(const QString& source, const QString& directory, Copies& copies,
             QString* published, QString* error, const std::function<bool()>& cancelled)
{
    QFile input(source);
    if (!input.open(QIODevice::ReadOnly)) {
        fail(error, QObject::tr("Не удалось прочитать вложение: %1 — %2").arg(source, input.errorString()));
        return false;
    }
    QTemporaryFile temporary(QDir(directory).filePath(QStringLiteral(".mdgui-copy-XXXXXX")));
    if (!temporary.open()) {
        fail(error, QObject::tr("Не удалось создать копию вложения в %1.").arg(directory));
        return false;
    }
    QCryptographicHash hash(QCryptographicHash::Sha256);
    while (!input.atEnd()) {
        if (cancelled()) { return false; }
        const auto bytes = input.read(128 * 1024);
        if (bytes.isEmpty() || temporary.write(bytes) != bytes.size()) {
            fail(error, QObject::tr("Ошибка копирования вложения: %1").arg(source));
            return false;
        }
        hash.addData(bytes);
    }
    if (input.error() != QFileDevice::NoError || !temporary.flush()) {
        fail(error, QObject::tr("Ошибка записи копии вложения: %1").arg(source));
        return false;
    }
    const auto checksum = hash.result();
    if (digest(source) != checksum) {
        fail(error, QObject::tr("Вложение изменилось во время копирования: %1").arg(source));
        return false;
    }
    temporary.close();
    const QFileInfo name(source);
    for (int number = 1; number <= 10000; ++number) {
        const QString filename = number == 1 ? name.fileName()
            : name.completeBaseName() + QStringLiteral("-%1").arg(number)
                + (name.suffix().isEmpty() ? QString() : "." + name.suffix());
        const QString target = QDir(directory).filePath(filename);
        if (QFileInfo::exists(target) || QFileInfo(target).isSymLink()) { continue; }
        if (temporary.rename(target)) {
            temporary.setAutoRemove(false);
            copies.files.append({target, checksum});
            *published = target;
            return true;
        }
        if (!QFileInfo::exists(target) && !QFileInfo(target).isSymLink()) { break; }
    }
    fail(error, QObject::tr("Не удалось опубликовать копию вложения: %1").arg(source));
    return false;
}
} // namespace

DocumentSession::SaveResult DocumentSaveAs::save(DocumentSession& session, const QString& path,
                                                Mode mode, bool overwrite, QString* error,
                                                const Progress& progress)
{
    if (error) { error->clear(); }
    if (path.isEmpty()) { return fail(error, QObject::tr("Выберите путь документа.")); }
    const QString target = DocumentSession::normalizedPath(path);
    const QDir destination(QFileInfo(target).absolutePath());
    if (!destination.exists() || QFileInfo(target).isDir()) {
        return fail(error, QObject::tr("Каталог назначения недоступен или выбран каталог вместо файла."));
    }
    const QString originalPath = session.filePath();
    const QString original = session.sourceText();
    const QDir sourceDirectory(originalPath.isEmpty() ? QDir::currentPath()
                                                     : QFileInfo(originalPath).absolutePath());
    if (sourceDirectory.absolutePath() == destination.absolutePath()) {
        return session.saveFile(target, overwrite, error);
    }
    if (QFileInfo::exists(target) && !overwrite) {
        return fail(error, QObject::tr("Файл с таким именем уже существует."), Result::Conflict);
    }
    const auto links = DocumentLinks::relativeLinks(original);
    Copies copies;
    QHash<QString, bool> resources;
    for (const auto& link : links) {
        const QString resource = QDir::cleanPath(sourceDirectory.absoluteFilePath(
            QDir::fromNativeSeparators(link.url.path())));
        if (mode == Mode::CopyAttachments && !QFileInfo(resource).isDir()
            && (link.image || !markdownDocument(resource))) {
            resources[resource] = resources.value(resource) || link.image;
        }
    }
    auto cancelled = [&](int done) {
        if (progress && !progress(done, static_cast<int>(resources.size()))) {
            fail(error, QObject::tr("Сохранение отменено; текст редактора не изменён."));
            return true;
        }
        return false;
    };
    // Preflight before creating anything, including resources reached by symlinks.
    for (auto it = resources.cbegin(); it != resources.cend(); ++it) {
        if (!QFileInfo(it.key()).isFile() || !QFileInfo(it.key()).isReadable()) {
            return fail(error, QObject::tr("Вложение не найдено или недоступно: %1").arg(it.key()));
        }
    }
    QHash<QString, QString> relocated;
    int completed = 0;
    QStringList ordered = resources.keys();
    std::sort(ordered.begin(), ordered.end());
    for (const auto& source : ordered) {
        if (cancelled(completed)) { return Result::Error; }
        const QString directory = destination.filePath(resources.value(source) ? "images" : "attachments");
        if (QFileInfo(directory).isSymLink()
            || (QFileInfo::exists(directory) && !QFileInfo(directory).isDir())) {
            return fail(error, QObject::tr("Каталог вложений должен быть обычным каталогом: %1").arg(directory));
        }
        if (!QDir(directory).exists()) {
            if (!QDir().mkdir(directory)) {
                return fail(error, QObject::tr("Не удалось создать каталог вложений: %1").arg(directory));
            }
            copies.directories.append(directory);
        }
        const QString existing = QDir(directory).filePath(QFileInfo(source).fileName());
        QString stored;
        if (!QFileInfo(existing).isSymLink()
            && QFileInfo(existing).canonicalFilePath() == QFileInfo(source).canonicalFilePath()) {
            stored = existing;
        } else if (!publish(source, directory, copies, &stored, error,
                             [&] { return cancelled(completed); })) {
            return Result::Error;
        }
        relocated.insert(source, stored);
        ++completed;
    }
    if (cancelled(completed)) { return Result::Error; }
    if (session.filePath() != originalPath || session.sourceText() != original) {
        return fail(error, QObject::tr("Документ изменился во время подготовки сохранения. Повторите операцию."));
    }
    QList<SourceEdit> edits;
    for (const auto& link : links) {
        const QString resource = QDir::cleanPath(sourceDirectory.absoluteFilePath(
            QDir::fromNativeSeparators(link.url.path())));
        QString relative = destination.relativeFilePath(relocated.value(resource, resource));
        if (link.url.path().endsWith(QLatin1Char('/')) && !relative.endsWith(QLatin1Char('/'))) {
            relative += QLatin1Char('/');
        }
        const QString replacement = DocumentLinks::encoded(link.url, relative);
        if (original.mid(link.start, link.length) != replacement) {
            edits.append({link.start, link.length, replacement});
        }
    }
    const auto result = session.saveFile(target, overwrite, error, edits);
    copies.committed = result == Result::Saved;
    return result;
}
