#include "document_images.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QObject>
#include <QTemporaryFile>
#include <QUrl>
#include <functional>

namespace {
using Result = DocumentImages::Result;

Result failure(const QString& message)
{
    return {{}, {}, message};
}

QString escapedDescription(QString description)
{
    description.replace(QChar::ParagraphSeparator, QLatin1Char(' '));
    description.replace(QLatin1Char('\n'), QLatin1Char(' '));
    description.replace(QLatin1Char('\r'), QLatin1Char(' '));
    QString escaped;
    for (const QChar character : description) {
        if (QStringLiteral("\\`*_{}[]()#+.!|<>-&$").contains(character)) {
            escaped += QLatin1Char('\\');
        }
        escaped += character;
    }
    return escaped;
}

Result reference(const QString& path, const QString& documentPath, const QString& description)
{
    const QString relative = QDir(QFileInfo(documentPath).absolutePath()).relativeFilePath(path);
    if (QDir::isAbsolutePath(relative)) {
        return failure(QObject::tr("Изображение и документ должны находиться на одном диске."));
    }
    QUrl url;
    url.setPath(QDir::fromNativeSeparators(relative));
    return {path, QStringLiteral("![%1](<%2>)")
        .arg(escapedDescription(description), url.toString(QUrl::FullyEncoded)), {}};
}

Result store(const QString& documentPath, const QString& workspaceRoot, const QString& filename,
             const QString& description, const QString& original,
             const std::function<bool(QFileDevice&)>& write)
{
    if (documentPath.isEmpty()) {
        return failure(QObject::tr("Сначала сохраните Markdown-документ."));
    }
    const QDir root(workspaceRoot.isEmpty() ? QFileInfo(documentPath).absolutePath() : workspaceRoot);
    if (root.canonicalPath().isEmpty()) {
        return failure(QObject::tr("Каталог для изображений недоступен."));
    }
    const QString directory = root.absoluteFilePath(QStringLiteral("images"));
    // Validate the relative reference before creating a directory or copying data.
    auto initial = reference(QDir(directory).filePath(filename), documentPath, description);
    if (!initial.error.isEmpty()) { return initial; }
    if (!QDir(directory).exists() && !root.mkdir(QStringLiteral("images"))) {
        return failure(QObject::tr("Не удалось создать каталог изображений: %1").arg(directory));
    }
    const QString relative = QDir(root.canonicalPath()).relativeFilePath(QDir(directory).canonicalPath());
    if (relative == ".." || relative.startsWith("../") || QDir::isAbsolutePath(relative)) {
        return failure(QObject::tr("Каталог images должен находиться внутри рабочего каталога."));
    }
    if (!original.isEmpty() && !QFileInfo(initial.filePath).isSymLink()
        && QFileInfo(initial.filePath).canonicalFilePath() == original) {
        return initial;
    }
    QTemporaryFile temporary(QDir(directory).filePath(QStringLiteral(".mdgui-image-XXXXXX")));
    if (!temporary.open() || !write(temporary) || !temporary.flush()) {
        return failure(QObject::tr("Не удалось сохранить изображение в %1: %2")
            .arg(directory, temporary.errorString()));
    }
    temporary.close();
    const QFileInfo name(filename);
    const QString suffix = name.suffix().isEmpty() ? QString() : "." + name.suffix();
    for (int number = 1; number <= 10000; ++number) {
        const QString unique = number == 1 ? filename
            : name.completeBaseName() + QStringLiteral("-%1").arg(number) + suffix;
        const QString target = QDir(directory).filePath(unique);
        if (QFileInfo::exists(target) || QFileInfo(target).isSymLink()) { continue; }
        // Rename in the same directory publishes a complete file and never overwrites a collision.
        if (temporary.rename(target)) {
            temporary.setAutoRemove(false);
            return reference(target, documentPath, description);
        }
        if (!QFileInfo::exists(target) && !QFileInfo(target).isSymLink()) {
            return failure(QObject::tr("Не удалось сохранить изображение: %1")
                .arg(temporary.errorString()));
        }
    }
    return failure(QObject::tr("Не удалось подобрать свободное имя изображения."));
}
} // namespace

DocumentImages::Result DocumentImages::importFile(const QString& source, const QString& documentPath,
                                                 const QString& workspaceRoot, const QString& description)
{
    QFile file(source);
    if (!file.open(QIODevice::ReadOnly)) {
        return failure(QObject::tr("Не удалось открыть изображение: %1").arg(file.errorString()));
    }
    QImageReader reader(&file);
    reader.setDecideFormatFromContent(true);
    if (reader.read().isNull()) {
        return failure(QObject::tr("Не удалось прочитать изображение: %1").arg(reader.errorString()));
    }
    if (!file.seek(0)) { return failure(QObject::tr("Не удалось прочитать файл изображения.")); }
    const QFileInfo info(source);
    QString filename = info.fileName();
    if (info.suffix().isEmpty()) { filename += "." + QString::fromLatin1(reader.format()); }
    return store(documentPath, workspaceRoot, filename,
        description.isEmpty() ? info.completeBaseName() : description, info.canonicalFilePath(),
        [&file](QFileDevice& target) {
            while (!file.atEnd()) {
                const auto bytes = file.read(64 * 1024);
                if (bytes.isEmpty() || target.write(bytes) != bytes.size()) { return false; }
            }
            return file.error() == QFileDevice::NoError;
        });
}

DocumentImages::Result DocumentImages::importImage(const QImage& image, const QString& documentPath,
                                                  const QString& workspaceRoot, const QString& description)
{
    if (image.isNull()) { return failure(QObject::tr("В буфере обмена нет изображения.")); }
    const QString filename = QStringLiteral("image-%1.png")
        .arg(QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMdd-hhmmsszzz")));
    return store(documentPath, workspaceRoot, filename,
        description.isEmpty() ? QObject::tr("Изображение") : description, {},
        [&image](QFileDevice& target) { return image.save(&target, "PNG"); });
}
